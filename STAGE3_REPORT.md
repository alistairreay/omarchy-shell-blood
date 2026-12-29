# Blood Orchard v2 — Stage 3 release report

28 December 2026 · Waves 3A and 3B · Blood v0.0.25

[ARMv7 executable](./omarchy-shell-blood-v2.stripped) · [Self-tests](src/verify.blood) · [Native tests](src/unit_tests.blood)

## Release verification

The Wave 3A baseline passed 94 native tests and 164 Cortex-A9 checks. The final package adds 18 groups to each suite. All final runs used the same 56 source files in Daytona.

| Check | Verified result |
|---|---|
| Native Linux x86_64, verdict cache disabled | **112/112**, zero failed, skipped or refused |
| Clean ARMv7 QEMU, Cortex-A9 | **182/182** |
| Hostile ARMv7 QEMU, Cortex-A9 | **182/182**, byte-identical log, outer ready marker absent |
| Target attributes | ARMv7-A, VFPv3-D16, VFP register arguments |
| Stripped file on Daytona and Mac | **3,137,828 bytes** |
| Stripped SHA-256 | `90374c52282f45d9b51d325b822a9158494bb2a76481b0eefe1c71168119839d` |
| Before the explicit strip step | 3,137,832 bytes, SHA-256 `32f75ec1011643f836b79e1f0b8c14ace948c1ea3921cd38a63b6822ccb9186a` |
| `DT_NEEDED` in both ELFs | `libm.so.6` and `libc.so.6` only |
| `__atomic` symbol matches | **0** before stripping, **0** after stripping |
| `check_bar_monochrome` | **PASS** in both ARM runs |
| SGX543MP4 shader validation | **5/5** GLSL ES 1.00 pairs |
| System and D-Bus shim syntax | **PASS** with native GCC and ARM GCC, `-Wall -Wextra -Werror` |
| Sorted source manifest SHA-256 | `88a54d1a75d09359cce9cbcbcd83e639e60b5d3235d3527e28c3016362d656e1` |
| Clean and hostile log SHA-256 | `5bd9ba7dffdbb55fde1ed0f3142db2760df78d1b3e935a0d50712509bbe3f04d` |
| Daytona after download | **paused** on `blood-armv7-port`, confirmed by `daytona sandbox get` |

The local and remote manifests matched byte for byte, including relative names and SHA-256 values for `package.blood`, `c/` and `src/`. A second remote pass verified every entry with `sha256sum -c`. The downloaded stripped executable was checked for length and hash before replacing the Wave 3A copy. The Mac workspace contains no local build output apart from that release executable.

## Wave 3A foundation

- [D-Bus](src/dbus.blood) decodes the 4,236-byte event ABI through the aligned C adapter. The main loop drains eventfd traffic alongside Wayland, hardware, inotify and IPC. The C shim owns the API close signal so clients receive one close event. Native testing includes a private session bus. ARM testing exercises the missing-library fallback and four event layouts.
- [Power and hardware](src/system.blood) use targeted signal masks for power, network and Bluetooth. Power sampling filters peripheral supplies before smoothing charge direction and issuing a one-shot critical warning. Bluetooth discovery uses adapter-wide device sets and caps additional detail queries at two per refresh.
- Saved Wi-Fi connections try activation before prompting for credentials. New secrets use a private password file. The tests inspect a duplicate descriptor for erasure after unlink. Brightness drags reuse the `omarchy-brightness-display --stream` child. A broken pipe falls back to `brightnessctl` and sysfs. `OMARCHY_BRIGHTNESS_CMD` selects an alternate helper.
- [Notification storage](src/notif_store.blood) preserves replacement identity, groups by application, limits live history to 100 items and detects codes. [Notification Center](src/ui_notif.blood) and [toasts](src/ui_toast.blood) share cards, actions, inline replies and swipe behavior. The left two-thirds of the bar retain the touch or pointer grab through release. Timed banners preserve remaining time while paused. DND status remains `on` or `off` over IPC.
- [OSD and flash](src/ui_osd.blood) use separate click-through layers. Volume and brightness update the model immediately. The OSD marks itself drawn after presentation. Flash uses a 220 ms OutCubic fade. One-shot deadlines cover occlusion and expiry.

## Wave 3B controls and input

### Panel motion, focus and power safety

[Control Center](src/ui_control.blood) fills an all-anchored, zero-requested-size overlay with exclusive keyboard focus. Its dimming scrim absorbs outside taps. The tablet card is 356 pt wide with a 10 pt right margin and an 8 pt gap below the bar. Phones extend to the screen edges below the bar. Short landscape layouts use two columns. The Wi-Fi password prompt keeps its field and actions above the keyboard.

The right third of the top bar opens Control Center. [Motion handling](src/shell_control.blood) tracks the card edge with the original grab, uses a top-center scale of `0.86 + 0.14 × reveal`, and limits overpull to an additional 0.08. Release uses the 400 px/s flick threshold and 0.4 reveal threshold. The [240 Hz integrator](src/anim.blood) receives the normalized velocity with opening stiffness 260 and damping ratio 0.86, or closing stiffness 195 and damping ratio 1. The tests exercise touch, pointer, outside dismissal, upward flicks, both endpoints and host removal.

[Power confirmation](src/ui_power.blood) gates Suspend, Reboot, Power Off and Log out. A first tap selects the action and invalidates old hits. Cancel and Escape clear it. Only a matching confirmation on an open panel queues the command. Duplicate and stale events are rejected. Lock remains immediate. The five-row Home power sheet shares this gate. Its Menu row opens Home search.

### Controls and subpages

The 56 pt Wi-Fi and Bluetooth tiles have separate 48 pt chevrons. Their details reflect the SSID, connected device name or count, and disconnected or off states. The 46 pt filled bars show brightness and Auto, volume and sink, and read-only battery status. The draggable bars have 16 pt end zones, and the speaker and microphone have independent mute targets.

The eight quick actions cover microphone mute, rotation lock, idle inhibition, keyboard, cycling power profiles, Focus, Night Light and MPRIS play/pause. Stay Awake uses Wayland with the worker inhibitor fallback. Night Light applies 4000 K or 6500 K to the outputs and persists the change. Media reflects player status and track title.

[IPC](src/ipc.blood) routes module commands and `omarchy.controlcenter page <module>` into [five native pages](src/ui_subpages.blood). Main and detail content translate in opposite directions within the same card clip over 300 ms OutCubic. Tests check mid-slide clipping, reversal and suppression of moving hit targets.

| Page | Controls |
|---|---|
| [Network](src/ui_wifi_modal.blood) | Scan, saved connection state, password field, Show or Hide, Cancel and Connect |
| [Bluetooth](src/ui_bt_modal.blood) | Power, Scan and full-width 56 pt device rows |
| Audio | Output and input mute, volume, paged sink and source selection |
| Display | Brightness, Auto-Brightness, sizes 9, 10, 11, 12, 14, 16 and 20, three window modes and Overview |
| Power | Battery level, status, external power and balanced, power-saver or performance profiles |

### Keyboard and touch ergonomics

[Inotify watches](src/watch.blood) cover the runtime keyboard marker, XDG and home configuration for rotation lock, and both state paths for display and night light. Trimmed `1` or `true` opens the OSK. `0`, `false` or removal closes it. Opening the OSK moves Control Center, Notification Center and toast layers to TOP and closing it restores OVERLAY. The OSK reserves 264 logical pixels.

The [keyboard](src/ui_osk.blood) tracks all active contacts. Modifier presses affect other fingers immediately. A solitary release latches a modifier for one stroke, and two Shift taps within 400 ms enable Caps Lock. Keys follow the finger until lift and show enlarged clamped previews. The [virtual keyboard](src/virtual_kbd.blood) maps Ctrl, Alt, Home, End and Delete and applies and clears the Shift, Control and Mod1 masks around a stroke. Tests cover alternate lift order, Shift+A, Ctrl+C, Alt and arrow mapping, slide selection, canceled contacts, ASCII and special key symbols.

- The tablet keyboard has 45 targets per layer, including a 44 pt utility row. Widths below 534 pt use six rows in the same 264 pt height. On seven-column layouts below 352 pt, Delete is on the number and symbol layers, and punctuation shares those layers. Checks cover widths 320, 352, 390, 445, 446, 480, 533 and 534, including separation and character coverage.
- The automated 1024×768 and 768×1024 audits inspect rendered hits on the main panel, confirmations, power sheet, five subpages, focused Wi-Fi prompt, notifications, toast, keyboard layers and bar. Minimums are 44×44 logical px and 44×32 on the bar. Quick tiles require 74×64. Additional Control Center and Wi-Fi checks run at 390×844 and 844×390.
- A displacement beyond 16 px permanently cancels an ordinary tap, including a return to the start. Sliders, key slides and Home gestures keep their own motion handling. [Shared feedback](src/ui_core.blood) uses the current hit geometry. Tests exercise press and hover on each interactive view, including both power screens and all five pages.
- The bar audit checks five palettes, explicit chromatic overrides, three background modes, battery levels, Wi-Fi and Bluetooth states, night light, mute, OSK visibility, pressed and hovered widgets. The permitted ink stays monochrome.

## Rendering and verification boundary

The [renderer](src/render.blood) retains the shared EGL context and one streaming VBO upload per frame replay. The GLES trace covers scissor, damage, blend, XRGB conversion, deduplication and zero production error polls. [Shader checks](src/shaders.blood) enforce branchless texture sampling, at most seven vec4 varyings and at most 48 estimated fragment temporaries.

[Host teardown](src/shell.blood) drops input ownership, releases the renderer, destroys the layer or session-lock role and destroys the Wayland surface. Control, Notif, Toast, Osd, Flash, Osk, Lock and LaunchCard use transient hosts. Control and Notif close at spring rest, with a 1,100 ms fallback deadline if frame delivery stalls. Resting animations stop scheduling frames. File changes wake the loop through inotify.

**Measurement boundary.** Native Linux and headless Cortex-A9 QEMU verify state, scheduling, geometry, worker commands and graphics traces. Sustained 60 FPS, physical 0 B hidden-surface CMA and 0% idle CPU were not measured. Live labwc focus and stacking, real PAM policy, display gamma, peripherals and power actions remain hardware-dependent. No live iPad was accessed and no power action was executed against a device.

## Reproduction and evidence

All compilation, testing and ELF inspection ran inside `blood-armv7-port` (`sbx_3GLaCEXNcNN3ngTbKqtv4G-us-east-iad-2`), from `/work/omarchy-shell-blood-v2` with synchronized sources under `omarchy_shell/`. The final logs are `w3b-test.log`, `w3b-build.log`, `w3b-clean.log`, `w3b-hostile.log` and `w3b-manifest`.

```sh
BLOOD_NO_VERDICT_CACHE=1 /tmp/blood-new test
/tmp/blood-new build omarchy_shell --target linux-armv7 --release --opt s -o omarchy-shell-blood-v2-armv7
arm-linux-gnueabihf-strip -s omarchy-shell-blood-v2-armv7 -o omarchy-shell-blood-v2.stripped
for f in omarchy-shell-blood-v2-armv7 omarchy-shell-blood-v2.stripped
do
    arm-linux-gnueabihf-readelf -d "$f" | grep NEEDED
    arm-linux-gnueabihf-readelf -Ws "$f" | grep -c __atomic
    stat -c '%n %s' "$f"
    sha256sum "$f"
done
(cd omarchy_shell && find c src package.blood -type f | LC_ALL=C sort | xargs sha256sum) > w3b-manifest
sha256sum w3b-manifest
env -i HOME=/tmp PATH=/usr/bin:/bin LANG=C.UTF-8 qemu-arm -cpu cortex-a9 -L /usr/arm-linux-gnueabihf ./omarchy-shell-blood-v2.stripped --self-test
```

The hostile fixture in `w3b-hostile-4e0UFC/` contains isolated XDG directories, an executable wallpaper helper returning 73, two light-mode markers, a conflicting PIN preference, and enabled keyboard, rotation lock, auto-brightness and night light markers. The outer ready file remained absent.

```sh
d="$PWD/w3b-hostile-4e0UFC"
env -i HOME="$d" PATH=/usr/bin:/bin LANG=C.UTF-8 \
    XDG_STATE_HOME="$d/.local/state" XDG_CONFIG_HOME="$d/.config" \
    XDG_CACHE_HOME="$d/.cache" XDG_RUNTIME_DIR="$d/runtime" TMPDIR="$d/tmp" \
    OMARCHY_PATH="$d/omarchy" OMARCHY_LOCK_PAM_CMD=/bin/false \
    OMARCHY_START_LOCKED=1 LABWC_STARTUP_READY="$d/outer-ready" \
    OMARCHY_BRIGHTNESS_CMD=/bin/false \
    qemu-arm -cpu cortex-a9 -L /usr/arm-linux-gnueabihf ./omarchy-shell-blood-v2.stripped --self-test
test ! -e "$d/outer-ready"
cmp w3b-clean.log w3b-hostile.log
```
