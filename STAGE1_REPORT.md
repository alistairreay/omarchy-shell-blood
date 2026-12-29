# Blood Orchard v2 — Stage 1 Completion Report

**Workspace:** `/Users/ali/.gemini/antigravity/scratch/omarchy-shell-blood-v2/` (`18,647` LOC across `30` Blood modules & `5` C shim/header files)  
**Authoring Engine:** Codex (`gpt-6.3-astra`, `model_reasoning_effort="xhigh"`) in 2 verified waves (Wave 1A: GPU/Motion/Protocol Spine; Wave 1B: Monochrome Omarchy-Logo Menubar, Smooth Rotation & 840 ms Slanted Wallpaper Wipe)  
**Build & Verification Environment:** Daytona sandbox `blood-armv7-port` (`sbx_3GLaCEXNcNN3ngTbKqtv4G-us-east-iad-2`), paused after verification. All v1 checkpoints (`omarchy-shell-native`, `omarchy-shell-blood`, `omarchy-shell-blood-orchard`), sibling sandboxes, and live iPad 3 untouched.

---

## Verified ARMv7 Artifact & ELF Audit

| Metric | Value |
|---|---|
| Stripped binary | `/Users/ali/.gemini/antigravity/scratch/omarchy-shell-blood-v2/omarchy-shell-blood-v2.stripped` |
| Stripped size | **2,432,368 bytes (2.32 MiB)** (`blood build --target linux-armv7 --release --opt s` + `arm-linux-gnueabihf-strip -s`) |
| SHA-256 | `2f7569010f4648971d1194cb198258dbce2e08f7394ebd06cf32c8035ceff256` |
| Target / ABI | `ELF 32-bit LSB pie executable, ARM, EABI5 version 1 (SYSV)`, `Tag_CPU_name: "7-A"`, `Thumb-2`, `VFPv3-D16`, `Tag_ABI_VFP_args: VFP registers`, `/lib/ld-linux-armhf.so.3` |
| `DT_NEEDED` | **`libm.so.6`**, **`libc.so.6`** ONLY *(Wayland, EGL, GLES2, FreeType, Fontconfig, libxkbcommon, libturbojpeg, libjpeg, libpng, libwebp all loaded lazily via `dlopen`)* |
| Unresolved `__atomic_*` | **0** |
| Blood unit tests (`blood test`) | **43 / 43 passed** |
| Cortex-A9 QEMU `--self-test` | **114 / 114 passed** (both clean AND hostile host env with failing `wallpaper-copy.sh` & `light.mode`) |
| SGX543MP4 GLSL ES 1.00 shaders | **5 / 5 passed** (`rect_opaque`, `rect_rounded`, `glyph_plain`, `gradient_linear`, `textured_rgba` with `<= 3 vec4` varyings, `<= 16` frag temps, branchless `texture2D`) |
| Batch reduction verified | OSK `<= 4` draws/frame (down from ~88), Lock `<= 3` draws/frame (down from 13), **1 VBO upload/frame**, **0 `glGetError()`** in production draw path |
| Local Mac build artifacts | **0** (zero `.o`, `.a`, `target`, `build`, or cache directories) |

---

## Stage 1 Deliverables Completed

### 1. 60 FPS Shared-Context GLES2 Renderer (`c/gles2_shim.c`, `src/shaders.blood`, `src/text.blood`, `src/render.blood`, `src/shell.blood`)
- **Shared `EGLContext` per config class**: One shared `EGLDisplay` per `wl_display` with two shared context classes (`XR24` opaque `A=0,D=0,S=0` and `AR24` transparent `A=8,D=0,S=0`, attempting cross-config sharing on creation). Shader programs, static `QUAD_EBO`, 3-VBO streaming ring, glyph atlas, and RGBA icon atlas live on the shared class; lazy surface open/close creates/destroys ONLY `wl_egl_window` + `EGLSurface` (`0` shader recompiles, `0` glyph re-uploads, `0 B` CMA when hidden).
- **1 persistent streaming VBO ring upload per frame + 0 production `glGetError()`**: Commands stage into contiguous CPU scratch and flush once per frame into `ring_vbo[ring_idx % 3]` (`glGetError()` gated behind `GlSys.set_debug_errors`, default `0`).
- **Partial damage**: Resolves `eglSwapBuffersWithDamageKHR` -> `eglSwapBuffersWithDamageEXT` -> `eglSwapBuffers`, exposed via `GlSys.end_frame_damage`.
- **SGX543MP4 `TEXTURED_RGBA` shader + RGBA icon atlas + `glScissor` clip stack**: Added `shader_textured_rgba_vs/fs` (3 `vec4` varyings, <= 16 frag temps, branchless `texture2D`, straight-alpha RGBA8888 input with tint/alpha + optional SDF rounded-rect clip), `RgbaQuad` (64 B), `GlSys.upload_rgba_region`, `GlSys.draw_rgba`, `painter_rgba_icon`, CPU `RgbaAtlas` shelf packer, and `painter_push_clip` / `painter_pop_clip` with exact logical top-left to physical bottom-left GL coordinate conversion (`painter_clip_to_gl`).
- **Overlap-safe Painter batch sorting**: Exact topological wave/kind coalescing per clip segment collapsing OSK to `<= 4` draws/frame and Lock to `<= 3` draws/frame while preserving intersecting draw order.
- **Glyph atlas hygiene & opaque-rect caching**: Added `omarchy_ft_measure_advance` (`FT_LOAD_DEFAULT`) + `text_measure_advance_only` so `painter_fit_face` never packs throwaway glyphs; removed full atlas wipe on `shell_unlock`; skipped `text_engine_reload_fonts` when `FontSpec` is unchanged; cached `opaque_rect` on `Host` so `wl_surface.set_opaque_region` is never sent every frame.

### 2. Wayland Protocol Spine (`c/wl_shim.c`, `src/ffi.blood`, `src/wl.blood`, `src/ipc.blood`, `src/shell.blood`)
- **`zwlr_foreign_toplevel_manager_v1` (v3)**: Emits `WL_EV_TOPLEVEL_{NEW,TITLE,APP_ID,STATE,DONE,CLOSED}`; exposes `toplevel_get_title`, `toplevel_get_app_id`, `toplevel_activate`, `toplevel_set_minimized`, `toplevel_close`, `toplevel_destroy`; wired live `shell windowCount`, `shell focusWindow <pattern>`, and `shell closeAllWindows` IPC.
- **`zwlr_gamma_control_manager_v1` (v1)**: Exposes `WlSys.gamma_set_temp(mgr, output, kelvin)` (Tanner Helland 16-bit RGB LUT for 4000K Night Light and neutral restore at >= 6500K / 0) + testable `WlSys.gamma_kelvin_rgb`.
- **Dynamic layer manipulation**: Added `WlSys.layer_set_margin(layer, top, right, bottom, left)` and `WlSys.layer_set_layer(layer, layer)` for zero-reallocation panel slides and Overlay->Top OSK stacking.
- **Atomic output & input coalescing**: Added `WL_EV_OUTPUT_DONE`, `WL_EV_TOUCH_FRAME`, `WL_EV_PTR_AXIS` (continuous + discrete), and `dlopen("libxkbcommon.so.0")` keymap/modifiers (`WL_EV_KB_MODIFIERS`)/repeat (`WL_EV_KB_REPEAT_INFO`) with US evdev fallback.

### 3. Pure VBlank 240 Hz Sub-Stepped Spring & Easing Engine (`src/anim.blood`, `src/shell.blood`, `src/ui_lock.blood`)
- Implemented `Spring` (240 Hz sub-stepping, 100 ms frame-gap cap, settle at `|pos - target| < 0.002 && |vel| < 0.02`), presets `SPRING_OPEN (k=260, ζ=0.86)`, `SPRING_CLOSE (k=195, ζ=1.0)`, `SPRING_SNAPPY (k=320, ζ=0.90)`, `EaseTrack` (`OutCubic`, `InOutCubic`, `InCubic`), and `HostAnim`.
- Replaced Lock's drifting `now_ms + 16` poll timer with pure `WL_CB_FRAME`-driven stepping — requesting frame callbacks ONLY while active -> `0%` CPU when settled.

### 4. Strictly Monochrome Redesigned Top Menubar (`src/ui_bar.blood`, `src/ui_core.blood`, `src/theme.blood`, `src/gesture.blood`, `src/shell.blood`)
- **Zero colors ever**: `bar_ground` projects bar text to pure grayscale (`>= 4.5:1` contrast); verified across all 5 themes × hostile `shell.toml` accent overrides × all bar modes × pressed/active widget states.
- **Touch ergonomics**: Default height `34 px` logical (`min 32 px`, max `52 px`); all interactive targets `>= 45×34` (`>= 44×32` guaranteed); subtle monochrome press highlight (`0.14` alpha); top-bar pull split at **2/3 left (Notification Center) vs 1/3 right (Control Center)**; cramped in-bar OSD pill removed.
- **Widgets**: Exact 13-rectangle 15×15 Omarchy logo (`ui_omarchy_logo`, matching `boot/artwork/omarchy-logo.svg`, zero `"Apps"` text, no pill) + vector OSK glyph with active underline + responsive centered clock (`"Mon Dec 28  15:26"` landscape / `"15:26"` portrait) with monochrome unread dot/count badge + conditional monochrome indicators (Mic Muted, Rotation Lock, DND crescent, Stay Awake eye, Volume Muted) + Bluetooth rune (`ui_bt_icon`, zero `"BT"` text) + 3-arc Wi-Fi fan (`ui_wifi_arc_icon`, zero cellular bars, zero SSID) + monochrome Battery with non-overlapping charging bolt (hidden when `hw.battery` is `.None`).

### 5. Smooth Zero-Glitch Rotation + 840 ms Slanted Wallpaper & Theme Wipe (`c/img_shim.c`, `c/wl_shim.c`, `src/wallpaper.blood`, `src/ipc.blood`, `src/shell.blood`)
- **Zero-glitch rotation**: Defers host painting across 90°/270° `WL_EV_OUTPUT_DONE` flips via `awaiting_configure` until `WL_EV_LAYER_CONFIGURE` / `WL_EV_LOCK_SURFACE_CONFIGURE` arrives; `dlopen("libturbojpeg.so.0")` fast BGRX decode with `libjpeg.so.8`/`.62` fallback; area-box downsampling before bilinear crop; requests square `side side crop` (`2048 2048 crop`) from `wallpaper-copy.sh`; caches BOTH landscape and portrait `wl_shm` memfds in RAM for instant zero-decode rotation swaps.
- **840 ms Slanted Center-Out Wipe (0 B CMA)**: Exact `Background.qml` geometry (`duration = 840 ms`, `OutCubic`, `slant = -0.18`, `2.5 px` linear edge feather) in `c/img_shim.c` (`omarchy_img_wipe_render_full`, monotonic delta-strip `omarchy_img_wipe_step` with exact dirty damage bbox) backed by reusable double-buffered `wl_shm` (`omarchy_wl_shm_create_buffer`, `omarchy_wl_shm_commit_damage`, `WL_CB_WALLPAPER_FRAME`).
- **Synchronized IPC**: Wired `background prepare <path>`, `background transition <from> <path>`, `background themeTransition <from> <path> <final> <colors_b64> <shell_b64>` (frame-0 synchronized palette flip + 840 ms wipe), `background set`, `background setInstant`, `shell switchBackground`, and `shell applyTheme`.

---

## Clean API Hooks Ready for Stages 2 & 3

- **Renderer & Icons (`src/render.blood`, `src/shaders.blood`, `src/ffi.blood`)**: `GlSys.upload_rgba_region`, `GlSys.draw_rgba`, `GlSys.end_frame_damage`, `GlSys.release_display`, `painter_rgba_icon`, `rgba_atlas_new` / `rgba_atlas_pack`, `painter_push_clip` / `painter_pop_clip`, `painter_batch_count`.
- **Animation (`src/anim.blood`)**: `Spring`, `SPRING_OPEN`, `SPRING_CLOSE`, `SPRING_SNAPPY`, `spring_start`, `spring_tick`, `EaseKind`, `EaseTrack`, `ease_eval`, `ease_tick`, `HostAnim`, `anim_active`, `anim_tick`.
- **Wayland Protocol (`src/wl.blood`, `src/ffi.blood`)**: `ToplevelTracker`, `toplevel_handle_event`, `toplevel_count`, `toplevel_find_match`, `toplevel_focus_match`, `toplevel_close_all`, `WlSys.gamma_set_temp`, `WlSys.layer_set_margin`, `WlSys.layer_set_layer`, `WL_EV_OUTPUT_DONE`, `WL_EV_TOUCH_FRAME`, `WL_EV_PTR_AXIS`, `WL_EV_KB_MODIFIERS`, `WL_EV_KB_REPEAT_INFO`, `WlSys.kb_key_utf32`.
- **Vector UI & Status Hooks (`src/ui_core.blood`, `src/system.blood`)**: `ui_omarchy_logo`, `ui_bt_icon`, `ui_wifi_arc_icon`, `ui_battery`, `Hardware.mic_muted`, `Model.rotation_locked`, `Model.osd` / `apply_osd`.
- **Wallpaper Engine (`src/wallpaper.blood`, `src/ffi.blood`)**: Dual-orientation cache, `ImgSys.crop_xrgb_shm`, `ImgSys.wipe_render_full`, `ImgSys.wipe_step`, `WlSys.shm_create_buffer`, `WlSys.shm_commit_damage`, `WL_CB_WALLPAPER_FRAME`.

> **Note:** All verification was executed via ARMv7 cross-compilation and Cortex-A9 QEMU emulation; live iPad 3 hardware measurements (sustained 60 FPS, CMA residency, and idle CPU) remain to be validated when deploying onto the target device.
