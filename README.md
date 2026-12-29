# omarchy-shell-blood

Native Blood + OpenGL ES 2.0 / Wayland implementation of the Omarchy A tablet shell targeting Linux ARMv7 (`armv7-unknown-linux-gnueabihf`, VFPv3-D16) and PowerVR SGX543MP4 (Apple iPad 3 / S5L8945X).

## Features
- Native `zwlr_layer_shell_v1`, `ext-session-lock-v1`, `zwlr_foreign_toplevel_manager_v1`, `wp_viewporter`, and `zwp_virtual_keyboard_v1` integration with minimal dynamic dependencies (`libm.so.6`, `libc.so.6`).
- SGX543MP4-optimized GLSL ES 1.00 rendering (flat opaque HSR fast paths, 4-byte `1x1` `wl_shm` + `wp_viewporter` scrims, compact Control Center, cached GPU `u_offset` replay).
- Full Omarchy A shell surfaces: monochrome top bar (with modern iOS battery capsule & `opaque`/`glassy`/`none` bar backgrounds), swipeable Home app grid + Dock + Today widgets view (Calendar, Weather, Agents with inner scroll), Control Center with live battery wattage, native 7-page Settings overlay, Notification Center + D-Bus toast banners, Lock screen, OSD, and OSK.
- Instant `AF_NETLINK` `NETLINK_KOBJECT_UEVENT` charger detection and zero-dependency in-memory synthesized charging chime via `dlopen("libpulse-simple.so.0")`.
- Built with [alistairreay/blood](https://github.com/alistairreay/blood) (`port/linux-armv7`).
