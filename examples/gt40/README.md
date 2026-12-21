# VT11 / GT40 Mint Fullscreen

This integration adds a VT11 display device and a browser-based GT40 Mint Fullscreen display to the stock QUniLator UNIBUS build. It uses the existing VTE2 event transport and the regular frontend packaging path.

## Build and installation

Build the UNIBUS application using the repository's normal ARM crossbuild procedure. Build the frontend in `10.05_web/3_frontend` with the project's `package-lock.json` (`npm ci && npm run build`). The standard Debian packaging process stages the frontend, including `gt40-mint-fullscreen-test/`, under `/usr/share/qunilator/frontend/`.

No PRU firmware changes are included. Do not overwrite a known-good installation without backing it up and scheduling a controlled test.

## Device setup

| Device | UNIBUS address (octal) | Vector (octal) | Priority |
| --- | --- | --- | --- |
| VT11 | 772000 | 000320 | BR4 |
| KW11-L line clock (`KW11`) | 777546 | 000100 | BR6 |

For Lunar Lander, configure the KW11-L line clock to 60 Hz. The UI recommends it when adding VT11, but does not install it automatically.

VT11 is disabled by default. On a physical UNIBUS, installation requires explicit `physical_enable=1` authorization. Internal test-bus installation independently requires `test_enable=1`. Unsupported bus modes are rejected. DMA fault and unresolved DMA ownership checks remain active.

`lunar-lander.json` is an example configuration containing VT11 and KW11-L. Import it through the normal configuration interface and review the machine's other devices before applying. Importing does not itself enable unattended startup.

## Display

Open `/gt40-mint-fullscreen-test/index.html?vt11=events` on the QUniLator web server. The Mint Fullscreen frontend is copied unchanged from the tested reference; it is packaged as static frontend assets.

## Restart behavior

Stored configurations and the current-machine mirror are restored through the stock configuration startup logic. Device parameters are applied before devices are enabled. Startup normally leaves the machine powered down; only a configuration explicitly marked for autostart requests unattended power-up. Check the selected DIP configuration, `physical_enable`, and the bus before enabling autostart.

The ARM build, frontend build, and isolated package staging have been checked. Physical UNIBUS operation, hardware restart, and recovery after a stalled DMA have **not** been validated by these checks.
