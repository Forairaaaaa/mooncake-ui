# Design: Resizable All-Examples WASM Workbench with WebGL 2.0 GPU Acceleration

## 1. Multi-Example Linking & State-Preserving Resize

1. **Entry-point macro (`examples/common/example_app.h`)**:
   - Define `MCUI_EXAMPLE_ENTRY_FN` defaulting to `GetExampleApp`.
   - Every `examples/apps/<app>/app.cc` defines `IExampleApp& MCUI_EXAMPLE_ENTRY_FN()`.
   - Single-app builds leave `MCUI_EXAMPLE_ENTRY_FN` undefined, exporting the exact existing `GetExampleApp()` symbol with zero changes to other platforms.
   - When `MCUI_EXAMPLE_APP=all`, `examples/platforms/wasm/CMakeLists.txt` adds all 8 apps and assigns `target_compile_definitions(mcui_example_<app> PRIVATE MCUI_EXAMPLE_ENTRY_FN=GetExampleApp_<app>)`, then registers all 8 descriptors (id, title, layer tag, default width/height/radius, factory pointer) in `main.cc`.
2. **Optional `IExampleApp::Resize(const ExampleHostContext& host)`**:
   - Default implementation calls `Shutdown(); return Init(host);` so stateless demos (`l1_confetti`, `l1_benchmark`, `l1_thinking_orb`, `l3_meters`) automatically support dynamic resizing without modification.
   - Stateful interactive examples preserve user state across `Resize()`:
     - `l3_settings`: preserves `page_` and `settings_` (theme, brightness, volume, toggles) and distinguishes near-circular masks from small-radius rounded rectangles.
     - `l1_m3_chat`: preserves `theme_index_` and message count/scroll follow while re-baking scaled bubble sprites.
     - `l1_dynamic_island`: preserves `track_`, `playing_`, `favorited_`, `audio_route_`, `dark_mode_`, `state_`, `progress_`, `manual_` while re-baking scaled covers and corner buffers.
     - `l1_cover_flow`: preserves `selected_item_`, `flip_item_`, `state_`, `selected_track_`, `playing_`, `interactive_`, `demo_ms_` across landscape/portrait transitions.

## 2. Dual WebGL 2.0 GPU + CPU Software Host (`examples/platforms/wasm/main.cc`)

- **Rounded-rectangle `IMaskSpanProvider` & aspect-clamped corner radius**:
  - `MaxCornerRadius(w, h)` allows full circles (`short_side / 2`) at `1:1` aspect ratio and smoothly clamps down to `short_side * 0.25` for rectangular viewports (`aspect >= 1.2`) so rectangular screens never deform into clipped capsules.
  - `RoundedRectMask` computes outward-conservative horizontal spans `[x_min, x_max)` (`floor`/`ceil`) for any `width × height` and clamped `corner_radius` so CPU rendering has no dark 1 px seam inside CSS `border-radius`. When `corner_radius == 0`, `caps.mask = nullptr`.
- **Per-frame scratch buffers**:
  - Allocates a 64 KiB `FrameArena` (passed to `Canvas` and reset after every frame), plus 64 KiB `VectorScratch` (`#if MCUI_RENDER_VECTOR`) and 128 KiB `EffectsScratch` (`#if MCUI_RENDER_EFFECTS`).
- **WebGL 2.0 `GlesRenderer` integration (`#if defined(__EMSCRIPTEN__) && MCUI_BUILD_GLES`)**:
  - Creates a WebGL 2.0 context on `#canvas-gl` via `emscripten_webgl_create_context` (`majorVersion = 2`, `minorVersion = 0`, `alpha = false`, `antialias = false`, `depth = false`, `stencil = false`).
  - Populates `mcui::backend::GlApi` directly from `<GLES3/gl3.h>` functions (`PolygonMode = nullptr`, `GlProfile::kGles300`), initializes `GlesRenderer`, and replays `current_->List()` directly onto the default GPU framebuffer (`GlesFrameTarget{.framebuffer = 0, .width = w, .height = h, .round_mask = false}`; CSS `.display` `border-radius` performs anti-aliased corner clipping cleanly without ellipse-vs-stadium mismatch).
  - Falls back automatically to CPU `WasmBackend` + `SoftwareRasterizer` if WebGL 2.0 context creation or shader initialization fails, and exposes `_mcui_set_renderer(mode)` (`0 = CPU`, `1 = WebGL2`) for live runtime switching.
  - Because `GlesRenderer` caches textures by surface pointer and `content_version`, switching apps or resizing calls `gles_.InvalidateTextureCache()` so stale textures are never reused across apps.

## 3. Resizable Shell & Sidebar UI (`examples/platforms/wasm/web/`)

- **Left Sidebar** (collapsible on narrow screens; hides example list when built with a single app):
  - All 8 examples with layer badge (`L1` / `L3`) and concise subtitle; clicking switches immediately and applies the example's recommended initial viewport (`w × h, r`).
  - Theme segmented toggle (`Auto` following system `prefers-color-scheme`, plus manual `Light` / `Dark`), renderer segmented toggle (`WebGL2` / `CPU`), **Lock viewport** toggle (disables resize handles/presets and keeps current dimensions when switching examples), Dirty Rects checkbox (active in CPU mode), quick viewport presets (`Phone 390×750·r60`, `Watch`, `Landscape`, `Compact`), and live stats (`W×H · R`, FPS, dirty % or GPU draw calls).
- **Main Stage**:
  - Ports the historical `fecec705` centered floating screen with 8 hover/focus edge & corner resize handles + top-left Figma-style corner-radius drag grip (`data-handle="r"`), supporting both mouse/touch drag and keyboard arrow nudging.
  - Stacks `#canvas-gl` (WebGL 2.0), `#canvas-2d` (CPU RGBA), and `#canvas-dirty` (CPU dirty-rect overlay) inside `.display` with CSS `border-radius: var(--screen-r); overflow: hidden;`, forwarding pointer, keyboard, and wheel events cleanly to WASM.
