#include <chrono>
#include "pru.hpp"
/* VT11 UNIBUS vector display processor - initial register scaffold.
 * Copyright (c) 2026 QUniLator contributors.
 * SPDX-License-Identifier: MIT
 * NOTE: Hardware installation remains disabled pending integration testing.
 */
#include <cstdio>
#include <cstring>
#include "vt11.hpp"
#include "vt11_dma_wait.hpp"
#include "vt11_dma_shutdown.hpp"
#include "qunibus.h"
#include "qunibusadapter.hpp"
#include "logger.hpp"
#include "timeout.hpp"
extern "C" {
#include "display.h"
}
#include "vt11.h"
#include "vt11_display.h"
#ifdef WEBUI
#include "webvt11.hpp"
#endif

static vt11_c *active_vt11 = nullptr;

// Display words per worker pass; build with -DVT11_BLOCK_WORDS=1 to compare.
#ifndef VT11_BLOCK_WORDS
#define VT11_BLOCK_WORDS 16
#endif

vt11_c::vt11_c() : qunibusdevice_c() {
    set_workers_count(1);
    name.value = "vt11";
    type_name.value = "VT11";
    log_label = "vt11";
    // VT11 register block: 0772000-0772007 (octal).
    // Vector base 0320 matches SIMH Lunar Lander; configurable for other software.
    // Slot 27 is free among the UNIBUS devices, and behind the disk and tape
    // controllers, whose transfers go ahead of the continuous display fetches.
    set_default_bus_params(0772000, 27, 0320, 4);
    dma_request.set_priority_slot(priority_slot.value);
    irq_request.set_priority_slot(priority_slot.value);
    irq_request.set_level(4);
    irq_request.set_vector(intr_vector.value);
    register_count = 4;
    const char *names[] = {"DPC", "MPR", "XPR", "YPR"};
    for (unsigned i = 0; i < 4; ++i) {
        auto *r = &registers[i];
        std::snprintf(r->name, sizeof(r->name), "%s", names[i]);
        r->active_on_dato = true;
        r->active_on_dati = false;
        // DPC accepts a full START/RESUME word. MPR, XPR and YPR
  // retain their device-generated read values on writes.
  // MPR remains active_on_dato so its bell callback still fires.
  r->writable_bits = (i == 0) ? 0xffff : 0;
        r->reset_value = 0;
    }
    reset_registers();
}

vt11_c::~vt11_c() = default;

void vt11_c::reset_registers() {
    dpc = mpr = xpr = ypr = 0;
    for (unsigned i = 0; i < 4; ++i) {
        registers[i].active_dati_flipflops = 0;
        registers[i].active_dato_flipflops = 0;
    }
}

void vt11_c::on_power_changed(signal_edge_enum aclo_edge,
                              signal_edge_enum dclo_edge) {
    (void)aclo_edge;
    if (dclo_edge == SIGNAL_EDGE_RAISING) {
        {
            std::lock_guard<std::mutex> gate(dpc_queue_mutex);
            pending_reset.store(true);
            dpc_queue.clear();
        }
        pending_bell = false;
    }
}

void vt11_c::on_init_changed(void) {
    if (init_asserted) {
        {
            std::lock_guard<std::mutex> gate(dpc_queue_mutex);
            pending_reset.store(true);
            dpc_queue.clear();
        }
    }
}

uint16_t vt11_c::test_dpc() {
 std::lock_guard<std::mutex> lock(framebuffer_mutex);
 return (uint16_t)vt11_get_dpc();
}
unsigned vt11_c::test_completed(void) const {
 return test_completed_count.load(std::memory_order_acquire);
}

bool vt11_c::start_internal_test(uint16_t address) {

    if (!enabled.value || !test_enable.value || !pru ||
        pru->prucode_id != pru_c::PRUCODE_EMULATION_INTERNAL_BUS ||
        shutdown_requested || ((address & 1) && address != 1)) return false;
    bool ready = false;
    for (unsigned attempt = 0; attempt < 500; ++attempt) {
        if (internal_test_ready.load() && !shutdown_requested &&
            !init_asserted && !qunibusadapter->bus_init_active()) {
            ready = true;
            break;
        }
        timeout_c::wait_ms(1);
    }
    if (!ready) return false;
    bool expected = false;
 if (!test_cycle_active.compare_exchange_strong(expected, true))
  return true; // Existing test cycle still active.
 if (!enqueue_dpc(address)) return false;
    return true;

}
#ifdef VT11_DPC_TEST_HOOKS
extern "C" void vt11_test_after_dpc_dequeue(uint16_t command);
extern "C" void vt11_test_before_dpc_execute(uint16_t command);
#endif
bool vt11_c::enqueue_dpc(uint16_t value) {
    std::lock_guard<std::mutex> lock(dpc_queue_mutex);
    if (shutdown_requested || init_asserted || pending_reset) return false;
    if (dpc_queue.size() >= 256) {
        ERROR("VT11 DPC FIFO overflow: command rejected");
        return false;
    }
    dpc_queue.push_back(value);
    return true;
}
bool vt11_c::dequeue_dpc(uint16_t &value) {
    std::lock_guard<std::mutex> lock(dpc_queue_mutex);
    if (dpc_queue.empty() || pending_reset || shutdown_requested || init_asserted) return false;
    value = dpc_queue.front();
    dpc_queue.pop_front();
    return true;
}
void vt11_c::clear_dpc_queue() {
    std::lock_guard<std::mutex> lock(dpc_queue_mutex);
    dpc_queue.clear();
}
void vt11_c::on_after_register_access(qunibusdevice_register_t *r,
                                     uint8_t cycle, DATO_ACCESS access) {
    (void)access;
    if (cycle != QUNIBUS_CYCLE_DATO) return;
    uint16_t value = r->active_dato_flipflops;
    switch (r->index) {
        case 0:
            enqueue_dpc(value);
            break;
        case 1:
            pending_bell = true;
            break;
        case 2:
        case 3:
            // XPR/YPR writes have no effect on VT11.
            break;
        default:
            return;
    }
    // DATI values belong to the display worker, not this callback.
}

// SIMH is a single-instance C core. Only the installed device owns its
// callbacks; never issue bus DMA from a register-access callback.
// Prevent physical installation until outstanding DMA lifetime is safe.
bool vt11_c::on_before_install(void) {

    if (!pru) {
        ERROR("VT11 installation refused: PRU unavailable");
        return false;
    }
    // Internal test operation requires its own explicit authorization.
    if (pru->prucode_id == pru_c::PRUCODE_EMULATION_INTERNAL_BUS) {
        if (test_enable.value) return true;
        ERROR("VT11 installation refused: test_enable is off");
        return false;
    }

    // Physical UNIBUS operation is independently authorized.
    if (pru->prucode_id == pru_c::PRUCODE_EMULATION) {
        if (physical_enable.value) return true;
        ERROR("VT11 installation refused: physical_enable is off");
        return false;
    }
    ERROR("VT11 installation refused: bus mode or physical authorization missing");
    return false;

}

void vt11_c::on_after_install(void) {
    shutdown_requested = false;
    dma_fault = false;
    irq_state.clear_pending();
 irq_state.inflight = -1;
 irq_state.active = false;
    active_vt11 = this;
}
void vt11_c::test_block_uninstall(bool block) {
 test_uninstall_blocked.store(block);
}
bool vt11_c::on_param_changed(parameter_c *param) {
 if (param == &enabled) {
  std::lock_guard<std::mutex> lock(dma_lifecycle_mutex);
  // A transfer on the bus ends within a bus timeout per word. The fault it
  // left behind keeps the worker from starting another one meanwhile.
  if (!vt11_dma_wait_ready([this] { return !dma_outstanding(); },
                           [](unsigned ms) { timeout_c::wait_ms(ms); })) {
   ERROR("VT11 enable/disable refused: the PRU still holds a DMA transfer");
   return false;
  }
 }
 // The requests carry the slot that installing checks for collisions.
 if (param == &priority_slot) {
  dma_request.set_priority_slot(priority_slot.new_value);
  irq_request.set_priority_slot(priority_slot.new_value);
 }
 return qunibusdevice_c::on_param_changed(param);
}
void vt11_c::on_before_uninstall(void) {
 std::lock_guard<std::mutex> lock(dma_lifecycle_mutex);
 shutdown_requested = true;
 prefetch_invalidate();
 std::lock_guard<std::mutex> irq_lock(irq_lifecycle_mutex);
 if (irq_state.active && qunibusadapter) qunibusadapter->cancel_INTR(irq_request);
 irq_state.reset();
}
void vt11_c::on_after_uninstall(void) {
    if (active_vt11 == this) active_vt11 = nullptr;
}

// Whether the PRU still holds the transfer of a DMA() that gave up on it.
// Caller holds dma_lifecycle_mutex.
bool vt11_c::dma_outstanding(void) {
 if (dma_ownership_uncertain && dma_request.complete.load())
  dma_ownership_uncertain = false;
 return dma_ownership_uncertain;
}

static std::atomic<unsigned> diag_slow_logged{0};
bool vt11_c::fetch_word(uint32_t addr, uint16_t *word) {
 std::lock_guard<std::mutex> lock(dma_lifecycle_mutex);
 if (!word || shutdown_requested || dma_fault || (addr & 1)) return false;
 if (addr <= 0177777 && addr >= 0160000) addr |= 0600000;
 if (addr > 0777777) return false;
 #ifdef VT11_DIAG
 diag_fetches.fetch_add(1, std::memory_order_relaxed);
#endif
 bool cache_hit = prefetch_count && addr >= prefetch_start &&
        (addr - prefetch_start) / 2 < prefetch_count &&
        !((addr - prefetch_start) & 1);
    #ifdef VT11_DIAG
 if (cache_hit) prefetch_cache_hits.fetch_add(1, std::memory_order_relaxed);
#endif
 #ifdef VT11_DIAG
 if(cache_hit)diag_used_mask |= 1u<<((addr-prefetch_start)/2);
#endif
    if (!cache_hit) {
  prefetch_invalidate();
  unsigned count = (unsigned)((01000000u - addr) / 2);
  if (count > 8) count = 8;
  // Do not speculate across the 16-bit I/O-page relocation boundary.
  if (addr < 0160000 && addr + 2 * count > 0160000)
   count = (0160000 - addr) / 2;
  // Physical 18-bit UNIBUS I/O page: never speculatively read registers.
  if (addr >= 0760000) count = 1;
  else if (addr + 2 * count > 0760000)
   count = (0760000 - addr) / 2;
  if (!count) return false;
  dma_request.set_priority_slot(priority_slot.value);
  for (;;) {
#ifdef VT11_DIAG
  struct timespec diag_cpu_start{}, diag_cpu_end{};
 clock_gettime(CLOCK_THREAD_CPUTIME_ID, &diag_cpu_start);
 struct timespec diag_wall_start{};
 clock_gettime(CLOCK_MONOTONIC, &diag_wall_start);
 auto diag_dma_start = std::chrono::steady_clock::now();
#endif
 qunibusadapter->DMA(dma_request, true, QUNIBUS_CYCLE_DATI,
                      addr, prefetch_words, count, 100);
#ifdef VT11_DIAG
 clock_gettime(CLOCK_THREAD_CPUTIME_ID, &diag_cpu_end);
 int64_t diag_cpu_ns = (int64_t)(diag_cpu_end.tv_sec-diag_cpu_start.tv_sec)*1000000000LL + (diag_cpu_end.tv_nsec-diag_cpu_start.tv_nsec);
 uint64_t diag_cpu_us = diag_cpu_ns>0 ? (uint64_t)diag_cpu_ns/1000 : 0;
 auto diag_dma_elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
  std::chrono::steady_clock::now()-diag_dma_start).count();
 uint64_t diag_us = diag_dma_elapsed > 0 ? (uint64_t)diag_dma_elapsed : 0;
 if (diag_us >= 1000) {

  unsigned n = diag_slow_logged.fetch_add(1, std::memory_order_relaxed);
  if (n < 1000) {
   struct timespec diag_wall_end{};
   clock_gettime(CLOCK_MONOTONIC, &diag_wall_end);
   uint64_t start_ns = (uint64_t)diag_wall_start.tv_sec*1000000000ULL + diag_wall_start.tv_nsec;
   uint64_t end_ns = (uint64_t)diag_wall_end.tv_sec*1000000000ULL + diag_wall_end.tv_nsec;
   fprintf(stderr,"VT11_DMA_SLOW start_ns=%llu end_ns=%llu wall_us=%llu cpu_us=%llu\n",
    (unsigned long long)start_ns,(unsigned long long)end_ns,
    (unsigned long long)diag_us,(unsigned long long)diag_cpu_us);
  }
 }

 diag_dma_calls.fetch_add(1,std::memory_order_relaxed);
 diag_dma_us.fetch_add(diag_us,std::memory_order_relaxed);
 unsigned bucket=diag_us<100?0:diag_us<250?1:diag_us<500?2:
                 diag_us<1000?3:diag_us<5000?4:5;
 diag_dma_hist[bucket].fetch_add(1,std::memory_order_relaxed);
 diag_dma_hist_us[bucket].fetch_add(diag_us,std::memory_order_relaxed);
 diag_dma_cpu_us[bucket].fetch_add(diag_cpu_us,std::memory_order_relaxed);
 uint64_t oldmax=diag_dma_max_us.load(std::memory_order_relaxed);
 while(oldmax<diag_us && !diag_dma_max_us.compare_exchange_weak(
  oldmax,diag_us,std::memory_order_relaxed)) {}
#endif
  // A block may run past the end of memory while the requested word exists,
  // so the word is fetched by itself before its absence counts as a fault.
  if (dma_request.success || count == 1 || !dma_request.complete.load())
   break;
  count = 1;
  }
  if (!dma_request.success) {
            // Never reuse a DMA request still owned by the PRU.
            prefetch_invalidate();
            #ifdef VT11_DIAG
 prefetch_dma_failures.fetch_add(1, std::memory_order_relaxed);
#endif
        // DMA() retires a transfer that outlasts its deadline, unless the PRU
 // has it on the bus. "complete" tells the two apart: it is set for every
 // retired transfer, and by the adapter once the PRU lets go of the other.
 if (!dma_request.complete.load()) {
  dma_ownership_uncertain = true;
  ERROR("VT11 DMA still on the bus after its deadline");
 }
 ERROR("VT11 DIAG DMA_FAILED addr=%06o", (unsigned)addr);
            dma_fault = true;
            return false;
        }
        #ifdef VT11_DIAG
 if (count > 1) prefetch_blocks_ok.fetch_add(1, std::memory_order_relaxed);
#endif
        prefetch_start = addr;
        prefetch_count = count;
 #ifdef VT11_DIAG
 diag_used_mask=1u;
#endif
 }
 *word = prefetch_words[(addr - prefetch_start) / 2];
 return true;
}
extern "C" int vt_fetch(unsigned int addr, unsigned short *word) {
    if (active_vt11 && active_vt11->fetch_word(addr, word)) return 0;
    if (word) *word = 0164000; // SIMH's NXM fallback: DNOP
    return 1;
}

void vt11_c::worker_wake(void) {
    // Polling worker: at most 1 ms until shutdown is observed.
}

void vt11_c::worker(unsigned instance) {
    (void)instance;
    // SIMH's global state belongs exclusively to this worker.
    processor_running = false;
 auto last_frame_tick = std::chrono::steady_clock::now();
#ifdef VT11_DIAG
 auto diag_last = std::chrono::steady_clock::now();
 uint64_t diag_cycles=0,diag_cycle_us=0;
 uint64_t prev_fetch=0,prev_hits=0,prev_dma=0,prev_dma_us=0,prev_fail=0;
#endif
    internal_test_ready.store(false);
#ifdef WEBUI
    long long event_flush_us = 0;
#endif
long long vt_time_us = 0;
    while (!workers_terminate) {
#ifdef WEBUI
  { const auto pen=webvt11_pen_snapshot();
    vt11_display_lightpen_set(pen.enabled && pen.pressed,pen.x,pen.y);
    display_lp_sw=(pen.enabled && pen.pressed) ? 1 : 0;
  }
#endif
        if (pending_reset.exchange(false)) {
 test_cycle_active.store(false);
        internal_test_ready.store(false);
            clear_dpc_queue();
            pending_bell = false;
            {
 std::lock_guard<std::mutex> lock(irq_lifecycle_mutex);
 clear_interrupts();
            if (irq_state.active) {
                qunibusadapter->cancel_INTR(irq_request);
                irq_state.active = false;
            }
 irq_state.inflight = -1;
        }
            processor_running = false;
            {
                std::lock_guard<std::mutex> lock(dma_lifecycle_mutex);
                if (!shutdown_requested) {
                    std::lock_guard<std::mutex> frame_lock(framebuffer_mutex);
                vt11_reset(nullptr, 0);
 prefetch_invalidate();
                    reset_registers();
                    if (!dma_outstanding()) dma_fault = false;
                }
            }
        }
        if (!shutdown_requested && !init_asserted && qunibusadapter && !qunibusadapter->bus_init_active() && !qunibusadapter->line_DCLO.load() && pending_bell.exchange(false))
            vt11_set_mpr(0);
        if (!pending_reset.load() &&
        !init_asserted && !shutdown_requested &&
        !qunibusadapter->bus_init_active() && !qunibusadapter->line_DCLO.load())
        internal_test_ready.store(true);
    uint16_t dpc_command = 0;
        if (!dma_fault && dequeue_dpc(dpc_command)) {
#ifdef VT11_DPC_TEST_HOOKS
        vt11_test_after_dpc_dequeue(dpc_command);
#endif
            {
                std::lock_guard<std::mutex> lock(irq_lifecycle_mutex);
                clear_interrupts();
                if (irq_state.active) {
                    qunibusadapter->cancel_INTR(irq_request);
                    irq_state.active = false;
                }
 irq_state.inflight = -1;
            }

 // START begins a new image; RESUME preserves vectors already drawn.
 {
            std::lock_guard<std::mutex> gate(dpc_queue_mutex);
            if (!pending_reset.load() && !init_asserted.load() &&
                !shutdown_requested.load()) {
                std::lock_guard<std::mutex> frame_lock(framebuffer_mutex);
                #ifdef WEBUI
                // Preserve START/RESUME ordering before SIMH emits points.
                webvt11_event_dpc_begin((dpc_command & 1) != 0);
#endif
                if (!(dpc_command & 1)) vt11_display_begin_frame();
                #ifdef VT11_DPC_TEST_HOOKS
                vt11_test_before_dpc_execute(dpc_command);
#endif
                prefetch_invalidate();
 vt11_set_dpc(dpc_command);
                processor_running = true;
            }
        }
        }
        auto frame_now = std::chrono::steady_clock::now();
 auto frame_elapsed = std::chrono::duration_cast<std::chrono::microseconds>(frame_now-last_frame_tick).count();
 last_frame_tick = frame_now;
 if (frame_elapsed < 0) frame_elapsed = 0;
 if (frame_elapsed > 1000000) frame_elapsed = 1000000;
vt_time_us += frame_elapsed;
if (vt_time_us > 1000000) vt_time_us = 1000000;
 bool display_list_completed = false;
 if (processor_running && !shutdown_requested && !init_asserted && !dma_fault) {
            std::lock_guard<std::mutex> frame_lock(framebuffer_mutex);
#ifdef VT11_DIAG
            auto diag_cycle_start=std::chrono::steady_clock::now();
#endif
 // Run several display words per housekeeping pass. Leave the block early
 // for a new interrupt, a fault, reset or shutdown.
 const unsigned irq_before = irq_state.mask();
 int cycle_us = (int)(vt_time_us > 0 ? vt_time_us : 1);
vt_time_us = 0;
 for (unsigned n = 0; n < VT11_BLOCK_WORDS && processor_running; ++n) {
  processor_running = vt11_cycle(cycle_us, 0) != 0;
  cycle_us = 0; // count the elapsed time only once
#ifdef VT11_DIAG
  ++diag_cycles;
#endif
  if (irq_state.mask() != irq_before || dma_fault || pending_reset.load() ||
      init_asserted || shutdown_requested.load())
   break;
 }
#ifdef VT11_DIAG
 diag_cycle_us += (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(
  std::chrono::steady_clock::now()-diag_cycle_start).count();
#endif
 display_list_completed = !processor_running;
 if (display_list_completed) {
  test_completed_count.fetch_add(1, std::memory_order_release);
  test_cycle_active.store(false);
 }
         } else if (dma_fault) {
 test_cycle_active.store(false);
            processor_running = false;
        }
#ifdef WEBUI
        // Hand points to the sender at most every 5 ms (and when drawing
        // stops). A DJMP loop never stops, hence the time limit.
        event_flush_us += frame_elapsed;
        if (!processor_running || event_flush_us >= 5000) {
            vt11_event_flush();
            event_flush_us = 0;
        }
#endif
        // Serialize register publication with uninstall(), which removes
        // the PRU register mapping after taking dma_lifecycle_mutex.
        {
            std::lock_guard<std::mutex> lock(dma_lifecycle_mutex);
            if (!shutdown_requested && !init_asserted && !pending_reset) {
                set_register_dati_value(&registers[0],
                    (uint16_t)vt11_get_dpc(), __func__);
            set_register_dati_value(&registers[1],
                (uint16_t)vt11_get_mpr(), __func__);
            set_register_dati_value(&registers[2],
                (uint16_t)vt11_get_xpr(), __func__);
                set_register_dati_value(&registers[3],
                    (uint16_t)vt11_get_ypr(), __func__);
            }
        }

        if (!init_asserted && !pending_reset)
            service_interrupts();
#ifdef VT11_DIAG
 auto diag_now=std::chrono::steady_clock::now();
 if(diag_now-diag_last>=std::chrono::seconds(10)) {
  auto fetch=diag_fetches.load(std::memory_order_relaxed);
  auto hits=prefetch_cache_hits.load(std::memory_order_relaxed);
  auto dma=diag_dma_calls.load(std::memory_order_relaxed);
  auto dus=diag_dma_us.load(std::memory_order_relaxed);
  auto fail=prefetch_dma_failures.load(std::memory_order_relaxed);
  uint64_t nd=dma-prev_dma, nf=fetch-prev_fetch;
  fprintf(stderr,"VT11_METRICS10 fetch=%llu hit=%llu dma=%llu dma_avg_us=%llu dma_max_us=%llu dma_total_us=%llu cycle=%llu cycle_total_us=%llu dma_fail=%llu\n",
   (unsigned long long)nf,(unsigned long long)(hits-prev_hits),
   (unsigned long long)nd,(unsigned long long)(nd?(dus-prev_dma_us)/nd:0),
   (unsigned long long)diag_dma_max_us.exchange(0),
   (unsigned long long)(dus-prev_dma_us),(unsigned long long)diag_cycles,
   (unsigned long long)diag_cycle_us,(unsigned long long)(fail-prev_fail));
  fprintf(stderr,"VT11_DMA_HIST10 lt100=%llu us100_249=%llu us250_499=%llu us500_999=%llu us1000_4999=%llu ge5000=%llu\n",
   (unsigned long long)diag_dma_hist[0].exchange(0),
   (unsigned long long)diag_dma_hist[1].exchange(0),
   (unsigned long long)diag_dma_hist[2].exchange(0),
   (unsigned long long)diag_dma_hist[3].exchange(0),
   (unsigned long long)diag_dma_hist[4].exchange(0),
   (unsigned long long)diag_dma_hist[5].exchange(0));
  fprintf(stderr,"VT11_PREFETCH10 blocks=%llu used=%llu unused=%llu full=%llu\n",
   (unsigned long long)diag_blocks.exchange(0),
   (unsigned long long)diag_words_used.exchange(0),
   (unsigned long long)diag_words_unused.exchange(0),
   (unsigned long long)diag_blocks_full.exchange(0));
  fprintf(stderr,"VT11_DMA_HIST_TIME10 lt100_us=%llu us100_249_us=%llu us250_499_us=%llu us500_999_us=%llu us1000_4999_us=%llu ge5000_us=%llu\n",
   (unsigned long long)diag_dma_hist_us[0].exchange(0),
   (unsigned long long)diag_dma_hist_us[1].exchange(0),
   (unsigned long long)diag_dma_hist_us[2].exchange(0),
   (unsigned long long)diag_dma_hist_us[3].exchange(0),
   (unsigned long long)diag_dma_hist_us[4].exchange(0),
   (unsigned long long)diag_dma_hist_us[5].exchange(0));
  fprintf(stderr,"VT11_DMA_CPU_TIME10 lt100_us=%llu us100_249_us=%llu us250_499_us=%llu us500_999_us=%llu us1000_4999_us=%llu ge5000_us=%llu\n",
 (unsigned long long)diag_dma_cpu_us[0].exchange(0),
 (unsigned long long)diag_dma_cpu_us[1].exchange(0),
 (unsigned long long)diag_dma_cpu_us[2].exchange(0),
 (unsigned long long)diag_dma_cpu_us[3].exchange(0),
 (unsigned long long)diag_dma_cpu_us[4].exchange(0),
 (unsigned long long)diag_dma_cpu_us[5].exchange(0));
 prev_fetch=fetch;prev_hits=hits;prev_dma=dma;prev_dma_us=dus;prev_fail=fail;
  diag_slow_logged.store(0,std::memory_order_relaxed); diag_cycles=0;diag_cycle_us=0;diag_last=diag_now;
 }
#endif
 // VT11_TURBO_TEST: shorter wait only during experimental drawing.
 if (processor_running && !dma_fault &&
     !shutdown_requested && !init_asserted)
  /* active VT11: no explicit sleep */;
 else
  timeout_c::wait_ms(1);
    }
}

// Latch the three classic VT11 interrupt sources for sequential BR4 delivery.
// The eventual interrupt scheduler must run outside register callbacks.
void vt11_c::note_interrupt(unsigned source) {
    // Classic VT11 has three interrupt vectors; VTNM belongs to VS60.
    if (source < 3)
        irq_state.raise(source);
}
unsigned vt11_c::interrupt_status(void) const {
    return irq_state.mask();
}

extern "C" void vt_stop_intr(void) {
    if (active_vt11) active_vt11->note_interrupt(0);
}
extern "C" void vt_lpen_intr(void) {
    if (active_vt11) active_vt11->note_interrupt(1);
}
extern "C" void vt_char_intr(void) {
    if (active_vt11) active_vt11->note_interrupt(2);
}
extern "C" void vt_name_intr(void) {
    if (active_vt11) active_vt11->note_interrupt(3);
}

// Consume one pending source in SIMH priority order.
// This does not raise a physical UNIBUS interrupt.
int vt11_c::next_interrupt_source(void) {
 return irq_state.next();
}
void vt11_c::clear_interrupts(void) {
    irq_state.clear_pending();
}

// One BR4 request at a time. The configured vector is the base;
// sources 0..2 use base, base+4 and base+8 (VTST, VTLP, VTCH).
void vt11_c::service_interrupts(void) {
 std::lock_guard<std::mutex> lock(irq_lifecycle_mutex);
 if (irq_state.active) {
  if (!irq_request.complete.load()) return;
  irq_state.completed(!init_asserted && !qunibusadapter->bus_init_active());
 }
 if (workers_terminate || shutdown_requested || init_asserted || dma_fault)
  return;
 unsigned base = intr_vector.value;
 if (!base || (base & 7) || base + 8 >= 01000) return;
 int source = irq_state.next();
 if (source < 0) return;
 irq_request.set_priority_slot(priority_slot.value);
 irq_request.set_level(4);
 irq_request.set_vector((uint16_t)(base + 4 * source));
 // Series UniBone: INTR() has no admission result or acknowledged flag.
 if (qunibusadapter->bus_init_active() || qunibusadapter->line_DCLO.load()) return;
 qunibusadapter->INTR(irq_request, nullptr, 0);
 // An INIT concurrent with submission may have rejected the request.
 // Keep its source pending for the next valid bus epoch.
 if (qunibusadapter->bus_init_active() || qunibusadapter->line_DCLO.load()) return;
 irq_state.scheduled(source, vt11_irq_state_t::ACCEPTED);
}
