# VT11 / GT40

This integration adds a VT11 display processor and a browser-based GT40 display to QUniLator on UNIBUS. The dashboard widget uses VTE2 event streaming and supports fullscreen display.

## Build and installation

Build the UNIBUS application using the normal ARM crossbuild procedure. Build the frontend in `10.05_web/3_frontend` with `npm ci && npm run build`. The standard Debian package includes the dashboard frontend; no separate GT40 fullscreen test page is needed.

Back up a known-good installation before deployment.

## Device setup

| Device | UNIBUS address (octal) | Vector (octal) | Priority |
| --- | --- | --- | --- |
| VT11 | 772000 | 000320 | BR4 |
| KW11-L line clock (`KW11`), if required | 777546 | 000100 | BR6 |

Lunar Lander requires a working KW11-L compatible line clock. On a real PDP-11/05 with KD11-B, the CPU may already provide it. Do not configure a second emulated clock at the same address and vector. The setup dialog does not add a clock automatically.

VT11 is disabled by default. Physical UNIBUS operation requires explicit `physical_enable=1` authorization. Internal test-bus operation uses `test_enable=1`. DMA fault and ownership protections remain in effect.

The example `lunar-lander.json` includes a clock for setups that need an emulated one. Review all devices before applying a configuration. The exported configurations in this directory document tested Lunar Lander and RT-11 setups; disk images are distributed separately.

## Display

Open the VT11 / GT40 widget on the QUniLator dashboard. Use its fullscreen control for the CRT display. The widget receives vector events over `/ws/vt11-events` and light-pen input uses `/ws/vt11-input`.

## Hardware validation

The GT40 display has been tested on a physical DEC PDP-11/05 with KD11-B and UniBone connected to UNIBUS, using Lunar Lander and RT-11 for GT40. RT-11 requires a physical serial console terminal on this setup.

## Known limitations

DC OFF may leave VT11 enabled or installed; safe shutdown and DMA ownership recovery remain under investigation. The Lunar Lander title screen can fade before the game's introductory delay ends. These issues are documented in the pull request.
