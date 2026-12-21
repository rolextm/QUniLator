/* VT11 WebSocket display transport. SPDX-License-Identifier: MIT */
#ifndef WEBVT11_HPP
#define WEBVT11_HPP
#include <cstdint>
struct mg_context;
struct webvt11_pen_state { bool enabled; bool pressed; int x; int y; };
void webvt11_pen_submit(bool enabled,bool pressed,int x,int y);
webvt11_pen_state webvt11_pen_snapshot(void);
void webvt11_register(mg_context *ctx);
void webvt11_shutdown(void);
bool webvt11_watching(void);
void webvt11_publish(unsigned width, unsigned height,
                     const uint8_t *pixels);
void webvt11_event_dpc_begin(bool resume);
#endif

extern "C" void vt11_event_flush(void);
