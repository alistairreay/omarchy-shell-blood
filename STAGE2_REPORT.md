# Blood Orchard v2 — Stage 2 completion report

**28 December 2026 · Wave 2A and Wave 2B · ARMv7 release**

The final Stage 2 build passed **76/76 Blood tests** and **146/146 Cortex-A9 QEMU checks** in each of two environments. The local executable and the stripped Daytona build have the same SHA-256. Daytona sandbox `blood-armv7-port` (`sbx_3GLaCEXNcNN3ngTbKqtv4G-us-east-iad-2`) was paused after verification (`status: paused`).

## Verified ARMv7 artifact and ELF audit

| Metric | Verified result |
|---|---|
| Local workspace | `/Users/ali/.gemini/antigravity/scratch/omarchy-shell-blood-v2/` |
| Daytona sandbox | `sbx_3GLaCEXNcNN3ngTbKqtv4G-us-east-iad-2` |
| Daytona workspace | `/work/omarchy-shell-blood-v2/` |
| Stripped executable | [omarchy-shell-blood-v2.stripped](./omarchy-shell-blood-v2.stripped) |
| Stripped size | **2,852,780 bytes** (2.72 MiB) |
| SHA-256, local and remote | `a75a6ff88c5c387b2eb7552e787277bed79921be90314fc1018c3399321953ce` |
| Target | ELF 32-bit LSB PIE, ARM EABI5, ARMv7-A, Thumb-2, VFPv3-D16, VFP register arguments |
| Interpreter | `/lib/ld-linux-armhf.so.3` |
| `DT_NEEDED` | **`libm.so.6` and `libc.so.6` only** on both release files |
| `__atomic` symbol matches | **0** on both release files |
| Blood unit suite | **76/76**, verdict cache disabled, 0 skipped, 0 refused |
| Clean QEMU | **146/146** on the stripped executable |
| Hostile QEMU | **146/146** on the same executable, byte-identical log |
| SGX543MP4 shader validation | **5/5** GLSL ES 1.00 pairs, branchless texture sampling, ≤7 vec4 varyings and ≤48 estimated fragment temporaries, ≤3 and ≤16 for `textured_rgba` |
| Menubar | **PASS** for `check_bar_monochrome` across five palettes, overrides, modes and widget states |
| Local build residue | **0** objects, archives, target, build or cache directories |

All compilation, native tests, C probes, cross-builds, stripping and QEMU runs took place inside the named Daytona sandbox. Local work consisted of source and report edits, inspection, transfer and integrity checks. The two sibling audit documents were read for specifications. No sibling project was modified and no device deployment was performed.

## Stage 2 deliverables

### 1. Opaque lock wallpaper and GLES2 rendering

The lock uses the shared opaque XR24 class with strict alpha, depth and stencil sizes of zero. `wallpaper_for_lock` selects the active output's physical-size landscape or portrait descriptor from the immutable wallpaper pair. It can use a pending wipe destination even when the compositor stops issuing background callbacks. The worker generation and orientation identify the image independently of descriptor reuse.

`draw_host` prepares the EGL window before painting. The GLES shim checks revision and dimensions before mapping, validates the descriptor length, converts little-endian BGRX to opaque RGBA, uploads with linear filtering and clamped edges, then releases the mapping and staging memory. The shared texture survives window destruction and is released with the display. An absent or unusable descriptor selects the theme gradient.

`DrawKind.Wall` occupies slot zero. `TEXTURED_WALL` reuses the existing `TEXTURED_RGBA` program and vertex layout with blending disabled. The exposed wallpaper strip and translated curtain share an exact pixel boundary. Only the curtain receives the scrim. Dark themes multiply its RGB by 0.42 and retain alpha. There is no large blurred button shadow. Stationary frames can use partial damage, while movement or a backdrop change invalidates that optimization.

The headless GLES trace exercised real memfd conversion, deduplication, dimension and revision changes, short-file rejection, texture selection, blend transitions, one streaming VBO upload and zero error polls. The painter checks enforce **≤4 draws** for PIN and swipe layouts with the wallpaper and gradient paths. Shader compilation remains lazy per shared class. Warm lock openings reuse linked programs.

### 2. Adaptive lock screen and VBlank motion

The 24-point top band draws conditional microphone, rotation, DND, stay-awake and Bluetooth indicators, Wi-Fi arcs and an optional battery percentage and icon in lock text ink. The tablet grid uses 160-point landscape column spacing or 48-point portrait row spacing. The phone grid uses 72-point-wide cells with 44-point landscape or 48-point portrait height. Compact displays scale the content to fit.

PIN mode shows six slots, a fixed error line and eleven bare touch targets. The sixth digit immediately marks the challenge busy. Filled slots remain visible while the worker checks the PIN. Failure clears the entry, displays the numbered error and turns the slot outlines red. The top row and numpad share the same input path. Backspace and Delete repeat. Escape and Ctrl+U clear an editable PIN. **Escape never unlocks either mode. Enter, keypad Enter and Space cannot unlock PIN mode.**

PIN-free motion tracks vertical travel 1:1 up to the surface height. The release threshold is `min(140, 0.18 × height)`, or at least 40 points and an upward velocity of at least 450 points/s. The 120–260 ms OutCubic exit adjusts its initial tangent for release velocity, bounded to prevent reversal. Unlock occurs at the endpoint. A short release carries velocity into the critically damped 240 Hz sub-stepped close spring. Frame timestamps handle 32-bit wrap. The chevron animates once on entry or wake and settles above the caption and 134×5 home indicator. No lock animation timer remains armed at rest.

### 3. Background PAM authentication

`PamWorker` blocks on its request channel and signals the shell's eventfd on completion. A sequence number invalidates late replies across resets and preview conversion. The production mode uses the effective user's name and the service `omarchy-lock-password`. The shim dynamically resolves four functions from `libpam.so.0`, checks authentication and account status, and erases application-owned secret storage. The conversation handles echo-on, echo-off and informational prompts according to the [Linux-PAM conversation ABI](https://man7.org/linux/man-pages/man3/pam_conv.3.html). An account restriction prevents success as described in [pam_acct_mgmt](https://man7.org/linux/man-pages/man3/pam_acct_mgmt.3.html).

A PAM infrastructure error can invoke `OMARCHY_LOCK_PAM_CMD` or the default executable `/usr/libexec/omarchy-lock-auth`. A rejected PIN or restricted account cannot be retried through the helper. The helper receives a newline-terminated PIN over private standard input. It must exit successfully within 15 seconds. The deterministic verifier is injected only by tests.

The worker tests exercise two failures followed by success, busy input suppression, eventfd wakeup and rejection of stale success. A separate Daytona C probe verified the effective username, prompt handling, erasure, leading-zero input, helper exit status and invalid-length rejection using synthetic data.

### 4. Lock IPC and startup handover

| Method on `lock` | Behavior |
|---|---|
| `lock` | Requests a session lock, converting an existing preview and resetting its challenge. Explicit locks also work with PIN disabled. |
| `unlock` | Clears the challenge and releases the cover, respecting pending compositor confirmation. |
| `woke` | Refreshes the clock, queues hardware refresh, cancels drag and marks Lock dirty. |
| `isLocked` | Returns a boolean string for the real lock, excluding preview. |
| `status` | Returns `locked`, `state`, `secure`, `requirePin`, `preview`, `busy` and `failed`. |
| `preview` | Opens a layer-shell styling overlay without requesting a session lock. |
| `hidePreview` | Closes only a preview. A real lock remains active. |

The startup policy retains `--locked` as an explicit override. With `OMARCHY_START_LOCKED=1` and PIN required, the shell defers Bar and Home. The headless handover check drives simulated presentation and lock confirmation separately, verifies the runtime receipt and `LABWC_STARTUP_READY` marker, then releases the cover. The existing fallback when the compositor lacks or declines session locking is an **unsecured overlay**. Its status reports `secure:false`. Only a confirmed compositor lock provides session isolation.

### 5. Stage 2 integration, release and regression checks

The Wave 2A coverage remains in the final suites. It includes the desktop catalog and icon workers, Home pagination and drag, dock actions and persistence, Spotlight search, Home and Overview routing, tablet and floating window modes, launch curtain and card animation, toplevel matching, cancellation and timeout. The Stage 1 checks still cover shared rendering, rotation barriers, wallpaper wipes, hardware parsing, OSK, IPC and monochrome menubar output. The older lock checks now exercise the replacement geometry and direct travel.

All **46** package files matched by path and SHA-256 between the Mac and Daytona's `omarchy_shell/`. These comprise `package.blood`, 36 Blood modules and 9 C sources or headers. The sorted SHA-256 manifest digest is `347b5d60b0632cc247a0c7527cd2f5931b961dc662de4c3f5b52a89a9d095a16`. The local directory inventory contains only the project root, `c/` and `src/`.

## Verification record

The following commands ran from `/work/omarchy-shell-blood-v2` through `daytona sandbox exec sbx_3GLaCEXNcNN3ngTbKqtv4G-us-east-iad-2 -- bash -lc`.

```sh
/tmp/blood-new test
BLOOD_NO_VERDICT_CACHE=1 /tmp/blood-new test
/tmp/blood-new build omarchy_shell --target linux-armv7 --release --opt s -o omarchy-shell-blood-v2-armv7
arm-linux-gnueabihf-strip -s omarchy-shell-blood-v2-armv7 -o omarchy-shell-blood-v2.stripped
arm-linux-gnueabihf-readelf -d omarchy-shell-blood-v2.stripped | grep NEEDED
arm-linux-gnueabihf-readelf -Ws omarchy-shell-blood-v2-armv7 | grep __atomic
env -i HOME=/tmp PATH=/usr/bin:/bin LANG=C.UTF-8 qemu-arm -cpu cortex-a9 -L /usr/arm-linux-gnueabihf ./omarchy-shell-blood-v2.stripped --self-test
```

The hostile run used the same CPU and sysroot with an isolated HOME, XDG overrides, a failing `wallpaper-copy.sh`, light-mode markers, a conflicting PIN preference, a failing PAM helper, forced startup-lock environment and a separate ready-marker path. The outer marker stayed absent. Daytona logs are `wave2b-tests-fresh.log`, `wave2b-build.log`, `wave2b-clean.log` and `wave2b-hostile.log`.

## Stage 3 hooks and remaining hardware validation

- **Graphics** — `wallpaper_for_lock`, `GlSys.wallpaper_revision`, both wallpaper upload functions, `painter_wallpaper`, the icon atlas, clip stack and batch counter are available to future surfaces.
- **Motion and input** — `lock_layout_compute`, `Spring`, `EaseTrack`, `HostAnim`, touch-frame coalescing and the frame-callback path support future panel gestures.
- **Shell integration** — Home and search state, `ToplevelTracker`, window modes, the launch state, lock status, worker wakeups and configuration watches remain available.

**Verification boundary.** QEMU and the headless GL trace validate control flow, geometry, shader budgets, draw scheduling and upload counts. Sustained 60 FPS, direct scanout, CMA residency, real idle CPU, target PAM policy and live labwc handover require device measurements. No live iPad or host credentials were used.
