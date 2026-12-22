/* VT11 WebSocket framebuffer transport. SPDX-License-Identifier: MIT
 * Binary frame: 0x01, width:u16 BE, height:u16 BE,
 * width*height bytes of intensity (0..7), row-major.
 */
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <set>
#include <map>
#include <string>
#include <vector>
#include "civetweb.h"
#include "webws.hpp"
#include "webvt11.hpp"
#include "vte2_ordered_queue.hpp"
#include <chrono>
#include <atomic>
#include <cstdio>

static std::mutex pen_mutex;
static webvt11_pen_state pen_state{false,false,0,0};
static const mg_connection *pen_owner=nullptr;
void webvt11_pen_submit(bool enabled,bool pressed,int x,int y) {
 std::lock_guard<std::mutex> lock(pen_mutex);
 const bool valid=enabled && x>=0 && x<1024 && y>=0 && y<1024;
 pen_state={valid,valid && pressed,x,y};
}
webvt11_pen_state webvt11_pen_snapshot(void) {
 std::lock_guard<std::mutex> lock(pen_mutex);return pen_state;
}
static std::mutex event_mutex;
static std::condition_variable event_cv;
static bool event_pending=false;
static std::mutex event_clients_mutex;
static std::atomic<bool> event_has_clients{false};
static vt11events::OrderedQueue event_batches(64,4096);
static thread_local vt11events::Encoder local_points;
static void flush_local_points() {
 if(local_points.empty())return;
 bool notify=false;
 {
  std::lock_guard<std::mutex> lock(event_mutex);
  if(event_has_clients.load()) {
   local_points.finish();
   event_batches.append(local_points);
   notify=!event_pending; // wake the sender only once per batch
   event_pending=true;
  }
  local_points.clear();
 }
 if(notify)event_cv.notify_one();
}
extern "C" void vt11_event_flush(void) { flush_local_points(); }

struct EventClientState {
 bool synced;
 uint32_t joined_generation;
};
static std::map<mg_connection *, EventClientState> event_clients;
extern "C" int vt11_event_clients_ready(void) { return event_has_clients.load() ? 1 : 0; }
static std::thread event_sender;
static bool event_running=false;
// Best-effort protocol error notification. Never wait for a slow client.
static void event_try_close(mg_connection *conn) {
    const char code[2] = {char(0x03), char(0xF3)}; // 1011
    web_ws_try_send(conn, MG_WEBSOCKET_OPCODE_CONNECTION_CLOSE, code, 2);
}
static void event_send_loop() {
 auto diag_last=std::chrono::steady_clock::now();
 uint64_t wakes=0,sent=0,bytes=0,backpressure=0,errors=0,overflows=0;
 size_t max_queue=0;
 while (true) {
 std::vector<std::vector<uint8_t>> packets;
 {
 std::unique_lock<std::mutex> lock(event_mutex);
 event_cv.wait(lock, [] {return !event_running || event_pending;});
 if (!event_running) break;
 // Experimental 10 ms coalescing window; releases event_mutex while waiting.
        event_cv.wait_for(lock, std::chrono::milliseconds(10), [] {return !event_running;});
        if (!event_running) break;
        event_pending=false;
 ++wakes;
 if (!event_has_clients.load()) continue;
   event_batches.flush();
 if(event_batches.queued()>max_queue)max_queue=event_batches.queued();
 if (!event_batches.valid()) {
 ++overflows;
  std::lock_guard<std::mutex> clients_lock(event_clients_mutex);
 fprintf(stderr,"VTE2_WS_DIAG reason=QUEUE_OVERFLOW generation=%u queued=%zu clients=%zu\n",event_batches.generation(),event_batches.queued(),event_clients.size());
  for (auto &entry : event_clients) event_try_close(entry.first);
  event_clients.clear();
  event_has_clients.store(false);
  continue;
 }
 std::vector<uint8_t> packet;
   while (event_batches.take(packet)) {
    packets.push_back(std::move(packet));
    packet.clear();
   }
  }
  for (const auto &packet : packets) {
   std::lock_guard<std::mutex> lock(event_clients_mutex);
   for (auto it=event_clients.begin();it!=event_clients.end();) {
  const bool begin = packet.size() >= 17 && packet[4] == vt11packet::FRAME_BEGIN;
  const uint32_t packet_generation = packet.size() >= 17 ? vt11packet::get32(packet,5) : 0;
  if (!it->second.synced && (!begin || packet_generation <= it->second.joined_generation)) {
    ++it;
    continue;
  }
  int rc=web_ws_try_send(it->first,MG_WEBSOCKET_OPCODE_BINARY,
      reinterpret_cast<const char*>(packet.data()),packet.size());
  if(rc==1){++sent;bytes+=packet.size();}
 else if(rc==0)++backpressure;
 else ++errors;
 if(rc!=1){
 if (rc < 0) fprintf(stderr,"VTE2_WS_DIAG reason=SEND_ERROR generation=%u packet_bytes=%zu\n",packet_generation,packet.size());
    if (rc == 0) {
                    // Drop this generation, keep the connection.
                    // Resume only at a newer FRAME_BEGIN.
                    it->second.synced = false;
                    it->second.joined_generation = packet_generation;
                    ++it;
                    continue;
                }
                it = event_clients.erase(it);
  }
  else { it->second.synced=true; ++it; }
 }
   event_has_clients.store(!event_clients.empty());
 }
 auto now=std::chrono::steady_clock::now();
 if(now-diag_last>=std::chrono::seconds(10)){
  fprintf(stderr,"VTE2_METRICS10 wakes=%llu sent=%llu bytes=%llu backpressure=%llu errors=%llu overflow=%llu queue_max=%zu\n",
   (unsigned long long)wakes,(unsigned long long)sent,
   (unsigned long long)bytes,(unsigned long long)backpressure,
   (unsigned long long)errors,(unsigned long long)overflows,max_queue);
  wakes=sent=bytes=backpressure=errors=overflows=0;
  max_queue=0;diag_last=now;
 }
 }
}

void webvt11_event_dpc_begin(bool resume) {
 flush_local_points();
 bool notify=false;
 {
  std::lock_guard<std::mutex> lock(event_mutex);
  if(!event_has_clients.load())return;
  if(resume)event_batches.resume();
  else event_batches.start();
  notify=!event_pending;
  event_pending=true;
 }
 if(notify)event_cv.notify_one();
}
extern "C" void vt11_event_point(unsigned x,unsigned y,unsigned intensity) {
 if(!event_has_clients.load()) return;
 if(x>=1024 || y>=1024 || intensity<1 || intensity>7) return;
 local_points.add(x,y,intensity);
 if(local_points.count()>=1024) flush_local_points();
}
#ifdef VTE2_TEST_INJECT_OVERFLOW
extern "C" void vte2_test_inject_overflow(void) {
    std::lock_guard<std::mutex> lock(event_mutex);
    event_batches.start();
    for (unsigned i=0;i<9u*4096u;i++)
        event_batches.point(100+i%100,200+(i/100)%100,7);
}
#endif
static int event_connect(const mg_connection *,void *) {return 0;}
static void event_ready(mg_connection *c,void *) {
 // Serialize registration against generation changes and sender dequeue.
 std::lock_guard<std::mutex> event_lock(event_mutex);
 std::lock_guard<std::mutex> client_lock(event_clients_mutex);
 event_clients.emplace(c,EventClientState{false,event_batches.generation()});
 event_has_clients.store(true);
}
static int pen_input_data(mg_connection *conn,int opcode,char *data,size_t len,void *) {
    if ((opcode & 0x0f) == MG_WEBSOCKET_OPCODE_BINARY) {
  // LP, flags, X and Y (big-endian). Bit 0=enabled, bit 1=pressed.
  if(len!=7 || (unsigned char)data[0]!='L' || (unsigned char)data[1]!='P') return 1;
  unsigned flags=(unsigned char)data[2];
  unsigned x=((unsigned char)data[3]<<8)|(unsigned char)data[4];
  unsigned y=((unsigned char)data[5]<<8)|(unsigned char)data[6];
  if((flags&~3u) || x>=1024 || y>=1024) return 1;
  std::lock_guard<std::mutex> lock(pen_mutex);
  pen_owner=conn;
  pen_state={(flags&1u)!=0,(flags&3u)==3u,(int)x,(int)y};
  return 1;
 }
 if ((opcode & 0x0f) == MG_WEBSOCKET_OPCODE_CONNECTION_CLOSE) {
        // Echo the client's close payload before CivetWeb releases the socket.
        // This callback runs on the connection's own worker thread.
        if (len <= 125)
            mg_websocket_write(conn, MG_WEBSOCKET_OPCODE_CONNECTION_CLOSE,
                               data, len);
        return 0;
    }
    return 1;
}
static int event_data(mg_connection *conn,int opcode,char *data,size_t len,void *) {
 if ((opcode & 0x0f)==MG_WEBSOCKET_OPCODE_CONNECTION_CLOSE) {
  if(len<=125) mg_websocket_write(conn,MG_WEBSOCKET_OPCODE_CONNECTION_CLOSE,data,len);
  return 0;
 }
 return 1;
}
static void event_close(const mg_connection *c,void *) {
 { std::lock_guard<std::mutex> lock(pen_mutex);
   if(pen_owner==c) {pen_owner=nullptr;pen_state={false,false,0,0};}
 }

 std::lock_guard<std::mutex> lock(event_clients_mutex);
 event_clients.erase(const_cast<mg_connection *>(c));
 event_has_clients.store(!event_clients.empty());
}
// Input-only WebSocket: never registers as a VTE2 graphics subscriber.
static void pen_input_ready(mg_connection *,void *) {}
static void pen_input_close(const mg_connection *c,void *) {
 std::lock_guard<std::mutex> lock(pen_mutex);
 if(pen_owner==c) {pen_owner=nullptr;pen_state={false,false,0,0};}
}
static std::mutex clients_mutex;
static std::set<mg_connection *> clients;
static std::mutex frame_mutex;
static std::condition_variable frame_cv;
static std::string latest_frame;
static unsigned long long generation = 0;
static bool running = false;
static std::thread sender;

static void send_loop() {
 unsigned long long seen = 0;
 for (;;) {
  std::string frame;
  {
   std::unique_lock<std::mutex> lock(frame_mutex);
   frame_cv.wait(lock, [&] { return !running || generation != seen; });
   if (!running) break;
   seen = generation;
   frame = latest_frame;
  }
  if (frame.empty()) continue;
  std::lock_guard<std::mutex> lock(clients_mutex);
  std::vector<mg_connection *> dead;
  for (auto *c : clients) {
   int r = web_ws_try_send(c, MG_WEBSOCKET_OPCODE_BINARY,
                           frame.data(), frame.size());
   if (r < 0) dead.push_back(c);
  }
  for (auto *c : dead) clients.erase(c);
 }
}

bool webvt11_watching(void) {
 std::lock_guard<std::mutex> lock(clients_mutex);
 return !clients.empty();
}
// Type 2: complete sparse snapshot, 24-bit BE pixel index + intensity.
// Missing pixels are zero. No dependency on previously received frames.
void webvt11_publish(unsigned w, unsigned h, const uint8_t *pixels) {
 if (!pixels || !w || !h || w > 2048 || h > 2048) return;
 const size_t count = size_t(w) * h;
 std::string frame;
 frame.reserve(5 + 4 * 2048);
 frame.push_back(char(2));
 frame.push_back(char(w >> 8)); frame.push_back(char(w));
 frame.push_back(char(h >> 8)); frame.push_back(char(h));
 for (size_t i = 0; i < count; ++i) {
  const uint8_t level = pixels[i];
  if (!level) continue;
  frame.push_back(char(i >> 16));
  frame.push_back(char(i >> 8));
  frame.push_back(char(i));
  frame.push_back(char(level));
 }
 {
  std::lock_guard<std::mutex> lock(frame_mutex);
  if (!running) return;
  latest_frame.swap(frame);
  ++generation;
 }
 frame_cv.notify_one();
}
static int ws_connect(const mg_connection *, void *) { return 0; }
static void ws_ready(mg_connection *c, void *) {
 {
  std::lock_guard<std::mutex> lock(clients_mutex);
  clients.insert(c);
 }
 {
  std::lock_guard<std::mutex> lock(frame_mutex);
  if (running) ++generation;
 }
 frame_cv.notify_one();
}
static int ws_data(mg_connection *, int, char *, size_t, void *) { return 1; }
static void ws_close(const mg_connection *c, void *) {
 std::lock_guard<std::mutex> lock(clients_mutex);
 auto *conn = const_cast<mg_connection *>(c);
 clients.erase(conn);
}

// Optional offline preview. Never reads guest memory or touches the bus.
// Only an explicitly configured local file is loaded.
static void webvt11_load_preview(void) {
    const char *path = std::getenv("QUNILATOR_VT11_PREVIEW_FRAME");
    if (!path || !*path) return;
    std::ifstream f(path, std::ios::binary);
    if (!f) return;
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)),
                              std::istreambuf_iterator<char>());
    if (data.size() < 5 || data[0] != 1) return;
    unsigned w = (unsigned(data[1]) << 8) | data[2];
    unsigned h = (unsigned(data[3]) << 8) | data[4];
    if (!w || !h || w > 2048 || h > 2048 ||
        data.size() != 5 + size_t(w) * h) return;
    webvt11_publish(w, h, data.data() + 5);
}

void webvt11_register(mg_context *ctx) {
 {
  std::lock_guard<std::mutex> lock(event_mutex);
  event_running=true;
 }
 event_sender=std::thread(event_send_loop);
 {
  std::lock_guard<std::mutex> lock(frame_mutex);
  running = true;
  ++generation;
 }
 sender = std::thread(send_loop);
 mg_set_websocket_handler(ctx,"/ws/vt11-input",event_connect,
 pen_input_ready,pen_input_data,pen_input_close,nullptr);
 mg_set_websocket_handler(ctx,"/ws/vt11-events",event_connect,
 event_ready,event_data,event_close,nullptr);
 mg_set_websocket_handler(ctx, "/ws/vt11", ws_connect,
                          ws_ready, ws_data, ws_close, nullptr);
 webvt11_load_preview();
}
void webvt11_shutdown(void) {
 {
  std::lock_guard<std::mutex> lock(event_mutex);
  event_running=false;
  event_pending=false;
 }
 event_cv.notify_all();
 if (event_sender.joinable()) event_sender.join();
 {
  std::lock_guard<std::mutex> lock(event_clients_mutex);
  event_clients.clear();
  event_has_clients.store(false);
 }
 {
  std::lock_guard<std::mutex> lock(frame_mutex);
  running = false;
 }
 frame_cv.notify_all();
 if (sender.joinable()) sender.join();
 {
  std::lock_guard<std::mutex> lock(clients_mutex);
  clients.clear();
 }
 {
  std::lock_guard<std::mutex> lock(frame_mutex);
  latest_frame.clear();
 }
}
