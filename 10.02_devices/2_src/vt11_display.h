/* QUniLator VT11 framebuffer. SPDX-License-Identifier: MIT */
#ifndef QUNILATOR_VT11_DISPLAY_H
#define QUNILATOR_VT11_DISPLAY_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define VT11_SCREEN_WIDTH 1024
#define VT11_SCREEN_HEIGHT 1024
void vt11_display_begin_frame(void);
void vt11_trace_line(int x0, int y0, int x1, int y1);
void vt11_get_line_trace(unsigned *calls, int *x0, int *y0, int *x1, int *y1);
unsigned vt11_display_point_calls(void);
unsigned vt11_display_point_writes(void);
void vt11_display_last_point(int *x, int *y);
unsigned vt11_display_width(void);
unsigned vt11_display_height(void);
/* Optional host light-pen input; disabled by default. */
void vt11_display_lightpen_set(int enabled, int x, int y);
void vt11_display_lightpen_radius(unsigned radius);
void vt11_display_lightpen_disable(void);

#ifdef __cplusplus
}
#endif
#endif
