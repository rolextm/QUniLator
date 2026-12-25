/* VT11 UNIBUS vector display processor - initial device scaffold.
 * Copyright (c) 2026 QUniLator contributors.
 * SPDX-License-Identifier: MIT
 */
#ifndef _QUNILATOR_VT11_HPP_
#define _QUNILATOR_VT11_HPP_
#include "qunibusdevice.hpp"
#include <atomic>
#include "vt11_irq_state.hpp"
#include <mutex>
#include <deque>

class vt11_c : public qunibusdevice_c {
public:
    vt11_c();
    virtual ~vt11_c();
    void on_after_register_access(qunibusdevice_register_t *device_reg,
                                  uint8_t unibus_control, DATO_ACCESS access) override;
    void on_power_changed(signal_edge_enum aclo_edge, signal_edge_enum dclo_edge) override;
    void on_init_changed(void) override;
    bool on_before_install(void) override;
    void on_after_install(void) override;
    bool on_param_changed(parameter_c *param) override;
void test_block_uninstall(bool block);
 void on_before_uninstall(void) override;
    void on_after_uninstall(void) override;
    bool fetch_word(uint32_t addr, uint16_t *word);
    void note_interrupt(unsigned source);
    unsigned interrupt_status(void) const;
    int next_interrupt_source(void);
    void clear_interrupts(void);
    bool start_internal_test(uint16_t address);
 unsigned test_completed(void) const;
 uint16_t test_dpc(); void worker(unsigned instance) override;
    void worker_wake(void) override;
    // Physical UNIBUS operation requires explicit opt-in.
    parameter_bool_c physical_enable = parameter_bool_c(this, "physical_enable", "pe",
 false, "Explicit opt-in for physical VT11 operation");
 parameter_bool_c test_enable = parameter_bool_c(this, "test_enable", "te",
        false, "Explicit opt-in for internal VT11 test operation");
private:
    void reset_registers();
    std::atomic<bool> pending_reset{false};

    vt11_irq_state_t irq_state;
    std::mutex dpc_queue_mutex;
    std::deque<uint16_t> dpc_queue;
    bool enqueue_dpc(uint16_t value);
    bool dequeue_dpc(uint16_t &value);
    void clear_dpc_queue();
 std::atomic<bool> test_cycle_active{false};
 std::atomic<unsigned> test_completed_count{0};
 std::atomic<bool> internal_test_ready{false};
    std::atomic<bool> pending_bell{false};

    dma_request_c dma_request{this};
    intr_request_c irq_request{this};
    std::mutex irq_lifecycle_mutex;


    void service_interrupts(void);
    bool dma_outstanding(void);
    uint16_t dma_word = 0;
 uint16_t prefetch_words[8] = {};
 uint32_t prefetch_start = 0;
 unsigned prefetch_count = 0;
 unsigned diag_used_mask = 0;
 std::atomic<uint64_t> diag_blocks{0};
 std::atomic<uint64_t> diag_words_used{0};
 std::atomic<uint64_t> diag_words_unused{0};
 std::atomic<uint64_t> diag_blocks_full{0};
 std::atomic<uint64_t> prefetch_blocks_ok{0};
 std::atomic<uint64_t> prefetch_cache_hits{0};
 std::atomic<uint64_t> diag_fetches{0};
 std::atomic<uint64_t> diag_dma_calls{0};
 std::atomic<uint64_t> diag_dma_us{0};
 std::atomic<uint64_t> diag_dma_max_us{0};
 std::atomic<uint64_t> diag_dma_hist[6]{};
 std::atomic<uint64_t> diag_dma_hist_us[6]{};
 std::atomic<uint64_t> diag_dma_cpu_us[6]{};
 std::atomic<uint64_t> prefetch_fallbacks{0};
 std::atomic<uint64_t> prefetch_dma_failures{0};
 void prefetch_invalidate(void) {
#ifdef VT11_DIAG
  if(prefetch_count) {
   unsigned used=0;
   for(unsigned i=0;i<prefetch_count;i++)used+=(diag_used_mask>>i)&1u;
   diag_blocks.fetch_add(1,std::memory_order_relaxed);
   diag_words_used.fetch_add(used,std::memory_order_relaxed);
   diag_words_unused.fetch_add(prefetch_count-used,std::memory_order_relaxed);
   if(used==prefetch_count)diag_blocks_full.fetch_add(1,std::memory_order_relaxed);
  }
  diag_used_mask=0;

#endif
 prefetch_count=0;
 }

    std::mutex dma_lifecycle_mutex;
 std::mutex framebuffer_mutex;
    std::atomic<bool> shutdown_requested{false};
std::atomic<bool> test_uninstall_blocked{false};
    bool dma_fault = false;
 bool dma_ownership_uncertain = false;
    bool processor_running = false;
    uint16_t dpc = 0;
    uint16_t mpr = 0;
    uint16_t xpr = 0;
    uint16_t ypr = 0;
};
#endif
