/* QUniLator VT11 framebuffer. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vt11_display.h"
#include "display.h"
#ifdef VT11_EVENT_CAPTURE
extern void vt11_event_point(unsigned x, unsigned y, unsigned intensity);
#endif


void vt11_display_begin_frame(void) {}

static unsigned line_calls;
static int line_x0, line_y0, line_x1, line_y1;
void vt11_trace_line(int x0, int y0, int x1, int y1) {
    ++line_calls;
    line_x0=x0; line_y0=y0; line_x1=x1; line_y1=y1;
}
void vt11_get_line_trace(unsigned *calls, int *x0, int *y0, int *x1, int *y1) {
    *calls=line_calls; *x0=line_x0; *y0=line_y0;
    *x1=line_x1; *y1=line_y1;
}
static unsigned point_calls, point_writes;
static int last_x, last_y;
unsigned vt11_display_point_calls(void) { return point_calls; }
unsigned vt11_display_point_writes(void) { return point_writes; }
void vt11_display_last_point(int *x, int *y) { if (x) *x = last_x; if (y) *y = last_y; }
static int lightpen_enabled;
static int lightpen_x, lightpen_y;
static unsigned lightpen_radius = 6;
void vt11_display_lightpen_set(int enabled, int x, int y) {
    lightpen_enabled = enabled && x >= 0 && x < VT11_SCREEN_WIDTH &&
                       y >= 0 && y < VT11_SCREEN_HEIGHT;
    lightpen_x = x;
    lightpen_y = y;
}
void vt11_display_lightpen_radius(unsigned radius) {
    lightpen_radius = radius > 32 ? 32 : radius;
}
void vt11_display_lightpen_disable(void) { lightpen_enabled = 0; }
static int initialized;
static int scale_factor = 1;

unsigned long spacewar_switches;
unsigned char display_last_char, display_lp_sw, display_tablet;

unsigned vt11_display_width(void) { return VT11_SCREEN_WIDTH; }
unsigned vt11_display_height(void) { return VT11_SCREEN_HEIGHT; }
int display_init(enum display_type type, int scale, void *dptr) {
 (void)type; (void)dptr;
 scale_factor = scale > 0 ? scale : 1;


 initialized = 1;
 return 0;
}
void display_close(void *dptr) { (void)dptr; initialized = 0; }
int display_xpoints(void) { return VT11_SCREEN_WIDTH; }
int display_ypoints(void) { return VT11_SCREEN_HEIGHT; }
int display_scale(void) { return scale_factor; }
void display_reset(void) {   }

int display_point(int x, int y, int intensity, int color) {
 point_calls++;
 last_x = x; last_y = y;
    (void)color;
    if (!initialized) display_init(DIS_VR17, 1, 0);
    if (x < 0 || x >= VT11_SCREEN_WIDTH ||
        y < 0 || y >= VT11_SCREEN_HEIGHT) return 0;
    if (intensity < 0) intensity = 0;
    if (intensity > 7) intensity = 7;
    #ifdef VT11_EVENT_CAPTURE
 if (intensity > 0)
  vt11_event_point((unsigned)x, (unsigned)y, (unsigned)intensity);
#endif


    if (lightpen_enabled && intensity > 0) {
        int dx = x - lightpen_x;
        int dy = y - lightpen_y;
        int r = (int)lightpen_radius;
        if (dx >= -r && dx <= r && dy >= -r && dy <= r)
            return 1;
    }
    return 0;
}

void display_line(int x0, int y0, int x1, int y1, int intensity) {

    int dx = x1 > x0 ? x1-x0 : x0-x1;
    int dy = y1 > y0 ? y1-y0 : y0-y1;
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    unsigned steps = 0;
    for (;;) {
        display_point(x0, y0, intensity, 0);
        if (x0 == x1 && y0 == y1) break;
        if (++steps > 8192) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

int display_age(int us, int slowdown) { (void)us; (void)slowdown; return 0; }
int display_is_blank(void) { return 1; }
void display_sync(void) {}
void display_beep(void) {}
void display_lp_radius(int radius) { vt11_display_lightpen_radius(radius < 0 ? 0u : (unsigned)radius); }
void cpu_get_switches(unsigned long *a, unsigned long *b) {
    if (a) *a = 0;
    if (b) *b = 0;
}
void cpu_set_switches(unsigned long a, unsigned long b) {
    (void)a; (void)b;
}
