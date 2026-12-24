# Tested UniBone GT40 machine configurations

These configuration files were exported from a tested DEC PDP-11/05 / UniBone setup:

- `lunar-autoboot.qcfg.json`: RK0 Lunar Lander autostart using M9312 boot label `dk0n`.
- `rt11-gt40.qcfg.json`: RT-11 for GT40 using RL0 boot label `dl0n`, with an additional RK0 graphics disk.

Both configurations enable the physical VT11 interface. They refer to disk images and M9312 ROM listing files that are **not included** in this repository. Supply compatible images and ROM files separately, with appropriate redistribution rights, before importing or using the configurations.

On the tested PDP-11/05, the KD11-B already provides the line-time clock; do not enable a conflicting emulated KW11-L. RT-11 console operation requires a physical serial terminal connected to the CPU.
