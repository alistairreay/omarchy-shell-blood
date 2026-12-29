# `omarchy-shell-blood` Shared Module Contract

Every `.blood` file in `src/` belongs to `namespace omarchy_shell` (single package `omarchy_shell`, zero imports needed across files in the same namespace).
All Blood code MUST target Blood `v0.0.25` (check `/Users/ali/.gemini/antigravity/scratch/blood-armv7/blood/skills/blood/SKILL.md`).

## Critical Blood `v0.0.25` Rules (NEVER VIOLATE)
1. **Comments:** `//` and `///` ONLY (`/* */` is a syntax error!).
2. **Semicolons:** Omit `;` (one statement per line).
3. **Mutability:** `let x = 0` IS mutable! NEVER write `let mut`!
4. **Modes:** `mut` and `move` MUST be repeated at call sites (`f(mut x)`, `f(move x)`), except dot receiver `mut` (`v.push(move x)`).
5. **Conversions:** NEVER use `as`! Use `.to_u8()`, `.to_u16()`, `.to_u32()`, `.to_u64()`, `.to_i32()`, `.to_i64()`, `.to_f32()`, `.to_f64()`.
6. **Strings:**
   - NO `.as_bytes()` on `str`! Use `std.bytes.of_str(s)` -> `Vec<u8>` (which has `.view_of()` -> `[u8]`).
   - NO `+` on `str`! Use `s.push(t)` or interpolation `"$a ${b + 1}"`.
   - `s.len()` is a method (with parens!). `s.byte(i)` returns `u8`. `s.is_empty()`, `s.starts_with(p)`, `s.ends_with(p)`, `s.contains(p)`, `s.trim()`, `s.split(sep)`, `s.lines()`, `s.replace(a, b)`, `s.clone()`.
   - To convert `Vec<u8>` or `Bytes` to `str`: `std.text.from_utf8(move v)` (fails `{ std.Malformed }`) or `std.text.from_utf8_slice(slice)` (fails `{ std.Malformed }`). For lossy ASCII/UTF-8, sanitize invalid bytes or catch `std.Malformed`.
   - `s[a..b]` returns `view str` (traps if not UTF-8 boundary!). Convert to owned with `.to_owned()` or copy bytes carefully.
7. **Vec & Slices:**
   - `let v: Vec<T> = []` or `Vec.new<T>()` / `Vec.with_capacity<T>(n)`.
   - `v.push(move x)` (`v.push(x)` if `Copy`), `v.len()`, `v.is_empty()`, `v.clear()`, `v.pop()` (fails `NotFound`), `v.get_cloned(i) -> Option<T>`, `v.get_view(i) -> Option<view T>`.
   - Mutable slice from `Vec<T>`: `v.items.slice_mut(0, v.len())` (or `v.view_of()` for read-only `[T]`).
   - `for x in xs { ... }`, `for x in mut xs { ... }`, `for i in 0..n { ... }`, `for i in 0..=n { ... }`.
   - NO range patterns in `match` (`0..=15 =>` is invalid in Blood `match`! Use `if`/`else if` instead!).
8. **Option & Result:**
   - NEVER write bare `Some(x)` or `None`! Write `Option.Some(x)` / `Option.None` or `.Some(x)` / `.None` when inferred.
   - `if x is .Some(v) { ... }`, `let .Some(v) = x else { return }`, `x ?? fallback`.
   - `try { ... } catch { E { .. } => v }`.
9. **Loops:**
   - `loop (i: u64 = 0) { if i >= n { break } ... continue(i + 1) }` — NEVER `recur(...)`!
   - An infinite `loop { ... }` MUST have a `break` or `return` path!
10. **Function signatures:**
   - `pub fn f(x: T) -> U needs { S } fails { E }` (`needs` and `fails` AFTER `-> U`).
   - `pub fn main() -> u8 needs { ... }` wraps `extern service` usage in `provide { WlSys, GlSys, OsSys } { ... }` (extern services CANNOT be in `main`'s `needs`!).
11. **Arithmetic & Rounding:**
   - Integer `+`, `-`, `*` trap on overflow; use `@overflow(wrap)` on wrapping hash functions!
   - Float math: `std.f32.round(x)`, `std.f32.floor(x)`, `std.f32.ceil(x)`, `std.f32.trunc(x)`, `std.f64.round(x)`, `std.num.min(a, b)`, `std.num.max(a, b)`, `std.num.clamp(x, lo, hi)`. Note: `min`/`max`/`clamp` take `move` args (for `Copy` floats/ints, passing bare `a, b` works).
   - Untyped numeric literals: annotate at least one side (`let x: f32 = 0.0`, `0u32`, `0u64`).
12. **Reserved keywords:** `region`, `recur`, `test` are keywords — never use them as variable/field names (use `r#region` or another name like `area`, `rect`, `bounds`).
13. **Visibility:** Mark every top-level item and struct field `pub` or `priv` explicitly!
14. **Closures:** `xs.sort_by { a, b => ... }` or `{ x => ... }` (NOT `|x|`). Inside `if`/`while`/`for`/`match` headers, parenthesize calls with trailing closures.
15. **Testing:** Avoid `test "..."` needing external host libs that fail under x86_64 sandbox — keep pure unit tests in `self_test.blood` (callable via `--self-test` under `qemu-arm` AND via Blood `test` blocks in `src/unit_tests.blood`!).

---

## Shared Cross-Module Types & Public APIs (`namespace omarchy_shell`)

### 1. `src/ffi.blood` (ALREADY WRITTEN)
Defines `WlEvent`, `OsPollFd`, `OsLocalTime`, `OpaqueVert`, `RoundedQuad`, `GlyphQuad`, `GradientQuad`, `FtMetrics`, all `WL_*` / `OS_*` constants, and `WlSys`, `GlSys`, `OsSys`.

### 2. `src/config.blood`
- **Tokyo Night Palette Constants (`pub const COL_*: u32`):**
  `COL_DEEP = 0x0e0e14`, `COL_DARK = 0x13141c`, `COL_BG = 0x1a1b26`, `COL_CARD = 0x24283b`, `COL_SEL = 0x292e42`, `COL_EDGE = 0x414868`, `COL_DIM = 0x565f89`, `COL_FG = 0xa9b1d6`, `COL_WHITE = 0xc0caf5`, `COL_BLUE = 0x7aa2f7`, `COL_CYAN = 0x0db9d7`, `COL_GREEN = 0x9ece6a`, `COL_YELLOW = 0xe0af68`, `COL_ORANGE = 0xeb927b`, `COL_RED = 0xf7768e`, `COL_PURPLE = 0xad8ee6`, `COL_SHADOW = 0x05060d`.
- `pub struct Options { pub runtime: str, pub display_name: str, pub display_path: str, pub use_env_socket: bool, pub socket_path: str, pub locked: bool, pub software: bool, pub markers: bool, pub self_test: bool, pub exit_early: bool, pub exit_code: u8 }`
- `pub fn parse_options() -> Options needs { std.sys.Env, std.sys.Stdio }`
- `pub fn write_center_notes(opts: Options, control: bool, notifications: bool) needs { std.sys.Fs, OsSys }`
- `pub fn write_ready_markers(opts: Options, startup: bool) needs { std.sys.Env, std.sys.Fs, OsSys }`
- `pub fn atomic_write_file(path: str, data: [u8]) -> bool needs { std.sys.Fs, OsSys }`
- `pub struct ShellConfig { pub bottom: bool, pub dock: Vec<str> }`
- `pub fn parse_shell_config_json(text: str) -> ShellConfig`
- `pub fn load_shell_config() -> ShellConfig needs { std.sys.Env, std.sys.Fs }`

### 3. `src/desktop.blood`
- `pub struct AppEntry { pub id: str, pub name: str, pub argv: Vec<str>, pub cwd: Option<str>, pub search: str }`
- `pub struct Catalog { pub apps: Vec<AppEntry>, pub dock: Vec<u64> }`
- `pub fn parse_desktop_entry(id: str, path: str, raw: str) -> Option<AppEntry>`
- `pub fn build_catalog_from_entries(move raw_apps: Vec<AppEntry>, pins: Vec<str>) -> Catalog`
  - **MUST deduplicate `Files` so `strata` wins over `folio`!** Specifically: if an app with `id == "strata"` is present, drop any other app with lowercase `name == "files"` (like `folio.desktop`); and in general, sort by `(pin_rank, name_lower, id)` so pinned apps come first, then build `dock: Vec<u64>` containing the indices of all pinned apps in pin order!
- `pub fn scan_catalog(pins: Vec<str>) -> Catalog needs { std.sys.Env, std.sys.Fs }`
  - Scans `$HOME/.local/share/applications`, `/usr/local/share/applications`, `/usr/share/applications`.
  - Earlier directory masks later directory for identical `id` (even if hidden/NoDisplay!).
- `pub fn catalog_matches(cat: Catalog, query: str) -> Vec<u64>`
- `pub fn launch_app(app: AppEntry) -> bool needs { OsSys }`
  - Tries `/usr/libexec/omarchy-uwsm-app -a <id> -- <argv...>`, then `uwsm-app -a <id> -- <argv...>`, then direct `<argv...>` via `OsSys.spawn_detached`.

### 4. `src/ipc.blood`
- `@derive(Copy, Eq) pub enum IpcMode { Open, Close, Toggle }`
- `pub enum IpcCommand { Reply { text: str }, Home, Panel { kind: SurfaceKind, mode: IpcMode }, Osd { payload: str }, Lock { locked: bool }, Status, Dnd { toggle: bool }, Push { title: str, body: str }, Refresh, Quit }`
- `pub fn parse_ipc_record(record: str) -> Option<IpcCommand>`
- `pub struct IpcPeer { pub fd: i32, pub input: Vec<u8>, pub reply: Vec<u8>, pub sent: u64, pub expires_ms: u64 }`
- `pub struct IpcServer { pub listen_fd: i32, pub path: str, pub inode: u64, pub peers: Vec<IpcPeer> }`
- `pub fn ipc_bind(path: str) -> Option<IpcServer> needs { OsSys }`
- `pub fn ipc_close(mut srv: IpcServer) needs { OsSys }`
- `pub fn ipc_fill_poll(srv: IpcServer, mut fds: Vec<OsPollFd>, mut deadline_ms: u64)`
- `pub fn ipc_service(mut srv: IpcServer, fds: [OsPollFd], start_idx: u64, now_ms: u64, handler: IpcCommand -> str) needs { OsSys }`
- `pub fn ipc_peer_step(mut peer: IpcPeer, handler: IpcCommand -> str) -> i32 needs { OsSys }` (returns `1` = keep alive/WouldBlock, `0` = done/close; exposed for self-test!)

### 5. `src/system.blood`
- `@derive(Eq) pub struct Hardware { pub battery: Option<u8>, pub status: str, pub plugged: bool, pub brightness: u8, pub volume: u8, pub muted: bool, pub wifi: bool, pub ssid: str, pub signal: u8, pub bluetooth: bool, pub inhibited: bool }`
- `pub fn hardware_default() -> Hardware`
- `pub fn hardware_network(hw: Hardware) -> str`
- `pub fn hardware_battery_label(hw: Hardware) -> str`
- `pub enum HwChange { Wifi { on: bool }, Bluetooth { on: bool }, Brightness { level: u8 }, Volume { level: u8 }, Mute, Inhibit { on: bool }, Power { action: str }, Refresh }`
- `pub fn parse_wpctl_volume(line: str) -> Option<(u8, bool)>`
- `pub fn parse_nmcli_network(lines: str) -> Option<(str, u8)>`
- `pub fn read_clock() -> (str, str) needs { OsSys }` (returns `(HH:mm, "Weekday, Mon D")`)
- `pub struct HwWorker { ... }` (uses `std.sync.Channel` + `std.sys.Thread` OR clean background worker thread notifying `OsSys.wake_signal()`)
  - NOTE: Because `std.sync.Channel` and `std.sys.Thread` are `linear`, keep `HwWorker` cleanly managed in `main.blood`/`shell.blood` OR store linear channel handles in `HwWorker` with `pub linear struct HwWorker` and an explicit `hw_worker_stop(move w)`!
  - `pub fn hw_worker_start() -> Option<HwWorker> needs { std.sys.Threads, std.sys.Fs, OsSys }`
  - `pub fn hw_worker_update(mut w: HwWorker, move change: HwChange)`
  - `pub fn hw_worker_launch(w: HwWorker, app: AppEntry)`
  - `pub fn hw_worker_poll_latest(mut w: HwWorker) -> Option<Hardware>`
  - `pub fn hw_worker_stop(move w: HwWorker)`

### 6. `src/shaders.blood`
- `pub fn shader_rect_opaque_vs() -> str`
- `pub fn shader_rect_opaque_fs() -> str`
- `pub fn shader_rect_rounded_vs() -> str`
- `pub fn shader_rect_rounded_fs() -> str`
- `pub fn shader_glyph_plain_vs() -> str`
- `pub fn shader_glyph_plain_fs() -> str`
- `pub fn shader_gradient_linear_vs() -> str`
- `pub fn shader_gradient_linear_fs() -> str`
- `pub struct ShaderCheckResult { pub ok: bool, pub name: str, pub varying_vec4_count: u32, pub est_frag_temps: u32, pub error: str }`
- `pub fn validate_sgx_shader(name: str, vs: str, fs: str) -> ShaderCheckResult`
- `pub fn validate_all_sgx_shaders() -> Vec<ShaderCheckResult>`
- `pub fn register_gl_shaders() needs { GlSys }`

### 7. `src/text.blood`
- `pub const ATLAS_W: u32 = 2048`
- `pub const ATLAS_INITIAL_H: u32 = 256`
- `pub const ATLAS_MAX_H: u32 = 1024`
- `@derive(Copy) pub struct CachedGlyph { pub u0: f32, pub v0: f32, pub u1: f32, pub v1: f32, pub w: f32, pub h: f32, pub bearing_x: f32, pub bearing_y: f32, pub advance: f32, pub ascender: f32, pub line_height: f32 }`
- `pub struct TextEngine { ... }`
- `pub fn text_engine_new() -> TextEngine needs { GlSys }` (tries `GlSys.ft_init()` and probes iPad 3 TTF paths cleanly; seamlessly falls back to embedded 8x16 crisp bitmap font if FreeType or TTF absent!)
- `pub fn text_engine_destroy(mut te: TextEngine) needs { GlSys }`
- `pub fn text_engine_reset_atlas(mut te: TextEngine)` (resets atlas back to `2048x256` on unlock, bumping `reset_gen`!)
- `pub fn text_engine_measure(mut te: TextEngine, text: str, pixel_size: u32, bold: bool) -> (f32, f32) needs { GlSys }` (returns `(width_px, height_px)`)
- `pub fn text_engine_emit_quads(mut te: TextEngine, text: str, pixel_size: u32, bold: bool, origin_x: f32, origin_y: f32, clip_x0: f32, clip_y0: f32, clip_x1: f32, clip_y1: f32, r: f32, g: f32, b: f32, a: f32, mut out: Vec<GlyphQuad>) needs { GlSys }`
- Accessors for `SurfaceRenderer`:
  `pub fn text_atlas_gen(te: TextEngine) -> u64`
  `pub fn text_atlas_rev(te: TextEngine) -> u64`
  `pub fn text_atlas_height(te: TextEngine) -> u32`
  `pub fn text_atlas_dirty_y0(te: TextEngine) -> u32`
  `pub fn text_atlas_dirty_y1(te: TextEngine) -> u32`
  `pub fn text_atlas_pixels_view(te: TextEngine) -> [u8]`

### 8. `src/render.blood`
- `@derive(Copy) pub struct Rect { pub x: f32, pub y: f32, pub w: f32, pub h: f32 }`
- `pub fn rect(x: f32, y: f32, w: f32, h: f32) -> Rect`
- `pub fn rect_contains(r: Rect, px: f32, py: f32) -> bool`
- `pub fn rect_inset(r: Rect, d: f32) -> Rect`
- `pub struct Painter { pub text: TextEngine, pub opaque_verts: Vec<OpaqueVert>, pub opaque_indices: Vec<u16>, pub rounded_quads: Vec<RoundedQuad>, pub gradient_quads: Vec<GradientQuad>, pub glyph_quads: Vec<GlyphQuad>, pub scale: f32, pub w: f32, pub h: f32 }`
- `pub fn painter_new() -> Painter needs { GlSys }`
- `pub fn painter_destroy(mut p: Painter) needs { GlSys }`
- `pub fn painter_begin(mut p: Painter, w: u32, h: u32, scale: i32)`
- `pub fn painter_release_lock_masks(mut p: Painter)`
- `pub fn painter_rect(mut p: Painter, r: Rect, radius: f32, rgb: u32)`
- `pub fn painter_border(mut p: Painter, r: Rect, radius: f32, fill: u32, edge: u32)`
- `pub fn painter_gradient(mut p: Painter, r: Rect, top_rgb: u32, bottom_rgb: u32)`
- `pub fn painter_shadow(mut p: Painter, r: Rect, radius: f32, sigma: f32)`
- `pub fn painter_line(mut p: Painter, x0: f32, y0: f32, x1: f32, y1: f32, width: f32, rgb: u32)`
- `pub fn painter_triangle(mut p: Painter, ax: f32, ay: f32, bx: f32, by: f32, cx: f32, cy: f32, rgb: u32)`
- `pub fn painter_label(mut p: Painter, r: Rect, text: str, size: f32, rgb: u32) needs { GlSys }`
- `pub fn painter_center(mut p: Painter, r: Rect, text: str, size: f32, rgb: u32) needs { GlSys }`
- `pub struct SurfaceRenderer { pub gl_win: u64, pub phys_w: u32, pub phys_h: u32, pub synced_gen: u64, pub synced_rev: u64, pub synced_h: u32 }`
- `pub fn surface_renderer_new() -> SurfaceRenderer`
- `pub fn surface_renderer_present(mut sr: SurfaceRenderer, wl_display: u64, wl_surface: u64, mut p: Painter, transparent: bool, allow_software: bool) -> bool needs { GlSys }`
- `pub fn surface_renderer_release(mut sr: SurfaceRenderer) needs { GlSys }`

### 9. `src/ui_core.blood` + `src/ui_{bar,dock,lock,control,notif,launcher}.blood`
- `@derive(Copy, Eq) pub enum SurfaceKind { Bar, Dock, Lock, Control, Notif, Launcher }`
- `pub fn surface_kind_is_panel(k: SurfaceKind) -> bool`
- `pub fn surface_kind_size(k: SurfaceKind, dock_count: u64) -> (u32, u32)`
- `@derive(Copy, Eq) pub enum UiAction { Toggle { kind: SurfaceKind }, Close, Lock, Unlock, Launch { index: u64 }, Power { code: u8 }, Wifi, Bluetooth, Dnd, Awake, Brightness, Volume, Mute, Dismiss { id: u64 }, Clear, Page { delta: i32 } }`
  (Power codes: `POWER_SUSPEND = 1`, `POWER_REBOOT = 2`, `POWER_POWEROFF = 3`)
- `@derive(Copy) pub struct Hit { pub bounds: Rect, pub action: UiAction }`
- `pub struct Notification { pub id: u64, pub title: str, pub body: str, pub time: str }`
- `pub struct Model { pub catalog: Catalog, pub hw: Hardware, pub clock: str, pub date: str, pub dnd: bool, pub awake: bool, pub unread: bool, pub notes: Vec<Notification>, pub search: str, pub page: u64, pub osd: str }`
- `pub const APPS_PER_PAGE: u64 = 16`
- `pub const NOTES_PER_PAGE: u64 = 4`
- `pub fn model_new(move catalog: Catalog) -> Model needs { OsSys }`
- `pub fn model_new_headless(move catalog: Catalog) -> Model` (does not require `OsSys`, uses `"12:00"`, `"Sunday, Dec 27"` for tests!)
- `pub fn model_pages(m: Model, kind: SurfaceKind) -> u64`
- `pub fn ui_paint(kind: SurfaceKind, mut p: Painter, m: Model, pressed: Option<UiAction>, mut hits: Vec<Hit>) needs { GlSys }`
- Shared helpers in `ui_core.blood`: `ui_close_btn`, `ui_pager`, `ui_grid_icon`, `ui_app_icon`, `ui_signal_bars`, `ui_battery`.
- Per-view draw functions: `ui_bar_draw`, `ui_dock_draw`, `ui_lock_draw`, `ui_control_draw`, `ui_notif_draw`, `ui_launcher_draw`.

### 10. `src/shell.blood` & `src/main.blood` & `src/self_test.blood`
- `pub fn evdev_printable(key: u32, shift: bool) -> Option<u8>`
- `pub fn run_shell(opts: Options) -> u8 needs { std.sys.Env, std.sys.Fs, std.sys.Stdio, std.sys.Threads, WlSys, GlSys, OsSys }`
- `pub fn run_self_tests() -> u8 needs { std.sys.Env, std.sys.Fs, std.sys.Stdio, GlSys, OsSys }` (runs all verification checks cleanly under `qemu-arm -cpu cortex-a9`, prints structured PASS/FAIL summary, returns `0` on all pass, `1` on any failure!).
