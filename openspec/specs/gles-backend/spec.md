# gles-backend Specification

## Purpose

Defines the self-contained dual-profile OpenGL ES 3.0 / OpenGL 3.3 Core `DisplayList` GPU backend (`backends/gles/`), its mock-GL unit test contracts, and its standalone SDL and Embedded Linux DRM+GBM+EGL platform hosts (`examples/platforms/sdl_gles/`, `examples/platforms/linux_drm_gles/`).

## Requirements

### Requirement: Self-contained dual-profile GL function loader (`GlApi`)
`backends/gles/gl_api.h` SHALL define standard OpenGL ES 3.0 / OpenGL 3.3 Core types, constants, and an explicit `GlApi` function-pointer table populated via `LoadGlApi(GlProcLoader, void*, GlApi&)` without requiring system GL headers or third-party loader libraries.

#### Scenario: Missing required GL entry point fails cleanly under `-fno-exceptions`
- **WHEN** `LoadGlApi` is invoked with a loader callback that returns `nullptr` for any required GL function
- **THEN** `LoadGlApi` returns `false`, zeroes or leaves `GlApi` unusable, and `GlesRenderer::Init` rejects an incomplete `GlApi` with `RenderStatus::kInvalidConfig`

#### Scenario: Dual profile shader preamble selection
- **WHEN** `GlesRenderer::Init` is configured with `GlProfile::kGles300` or `GlProfile::kGl330Core`
- **THEN** shader compilation prepends `#version 300 es` (with `precision highp float;`) for `kGles300` and `#version 330 core` for `kGl330Core`, sharing the same shader bodies across both profiles

### Requirement: Direct `DisplayList` GPU rendering with zero per-frame readback
`mcui::backend::GlesRenderer` SHALL render an entire `mcui::render::DisplayList` directly into a target GL framebuffer in strict `z_layer` (0..255) and submission order, respecting `cmd.clip`, `BlendMode`, `AlphaMaskDesc`, and optional `GlesFrameTarget::round_mask`, without calling `glReadPixels` during normal frame rendering.

#### Scenario: Native GPU shaders handle core primitives, 2.5D meshes, and rounded backdrop blur
- **WHEN** `GlesRenderer::RenderDisplayList` processes `kFillRect`, `kRoundRect`, `kLine`, `kArc`, `kBlit`, `kBlitSurface`, `kBlitMesh`, and `kBackdropBlur`
- **THEN** each command executes via native GL shaders (`kRoundRect` analytical SDF fill+border, `kLine`/`kArc` SDF, `kBlitMesh` hardware perspective-correct or affine vertex interpolation with per-vertex RGBA modulation, and `kBackdropBlur` internal scene FBO + Dual-Kawase ping-pong blur + tint + noise + analytical SDF rounded-corner compositing), incrementing `GlesFrameStats::native_draw_calls` and `gpu_blur_passes` accurately

#### Scenario: Destination-aware multiply over any destination alpha
- **WHEN** a visible command uses `kMultiply`
- **THEN** the renderer samples the up-to-date scene on the GPU and applies the L1 premultiplied multiply formula, including the source contribution through transparent and translucent destination pixels

#### Scenario: Masked source and alpha-intersection blends
- **WHEN** a command supplies an invalid non-null `AlphaMaskDesc`
- **THEN** it is skipped
- **WHEN** a surface blit with a valid mask uses `kSrc`, `kDstIn`, or `kSrcIn`
- **THEN** zero mask coverage clears the destination over the clipped command bounds, including corners outside rotated geometry. With nonzero mask coverage, transparent out-of-range samples preserve the destination for `kSrc` and clear it for the intersection modes
- **WHEN** a masked mesh uses these blends with transparent edges
- **THEN** it applies the same UV and mask-zero rules for covered triangle samples

#### Scenario: Rounded blur on a translucent scene
- **WHEN** rounded-corner coverage is partial
- **THEN** the renderer interpolates the un-premultiplied original and filtered RGBA values by that coverage and re-premultiplies the result

#### Scenario: Frame bindings are consistent after replay or rejection
- **WHEN** replay returns after being called with the owning context current, an initialized renderer and positive target dimensions
- **THEN** both framebuffer bindings and the viewport refer to the target. The program, VAO, array buffer and texture/sampler bindings on units 0–3 are cleared, and scissor and blending are disabled

#### Scenario: Cached fallback bridge renders non-native commands without dropping elements
- **WHEN** `GlesRenderer::RenderDisplayList` encounters `kText`, `kAlphaMask`, `kTtfText`, `kFillPath`, or `kStrokePath`
- **THEN** `GlesRenderer` rasterizes the command's clipped bounds via `SoftwareRasterizer` into a reusable CPU staging buffer, uploads and caches it as a GL texture keyed by command content identity, and composites it on the GPU in exact draw order without dropping visual elements

#### Scenario: CPU-only `kCustomPass` commands are explicitly rejected without readback
- **WHEN** `GlesRenderer::RenderDisplayList` receives a `DisplayList` containing any `kCustomPass` command
- **THEN** `RenderDisplayList` rejects the frame during preflight with `RenderStatus::kInvalidConfig`, populates `LastError()` explaining that `kCustomPass` is unsupported on the zero-readback GPU backend, and performs zero draw calls or `glReadPixels` calls

#### Scenario: Bounded LRU texture cache reuses unchanged surfaces and invalidates on `content_version` change
- **WHEN** consecutive frames submit `kBlit`, `kBlitSurface`, or `kBlitMesh` commands referencing the same `SurfaceView` tuple `(data, width, height, stride_bytes, format)` and the same nonzero `content_version`, or use version zero with unchanged visible pixel bytes
- **THEN** `GlesRenderer` hits its bounded LRU texture cache with zero texture re-uploads (`texture_uploads == 0` on the second frame)
- **WHEN** `content_version` changes, visible pixel bytes change at version zero, or cache capacity is exceeded
- **THEN** `GlesRenderer` re-uploads the dirty texture or evicts the least-recently-used texture cleanly without leaking GL texture IDs

#### Scenario: A bitmap font can be replaced at the same address
- **WHEN** a fallback bitmap text command reuses an address with changed glyph metrics or bitmap content
- **THEN** the raster key changes and a new fallback texture is rendered

#### Scenario: Clean resource teardown and multi-instance isolation
- **WHEN** `GlesRenderer::Shutdown()` or destructor runs
- **THEN** all created GL shaders, programs, VAOs, VBOs, EBOs, FBOs, and cached textures are deleted via `GlApi`, and multiple `GlesRenderer` instances operate independently with zero global mutable singleton state

### Requirement: Desktop & offscreen SDL+GL GPU example host (`examples/platforms/sdl_gles/`)
The repository SHALL provide a standalone `examples/platforms/sdl_gles/` CMake host using SDL2 + `mcui_gles` supporting `l1_cover_flow`, `l1_benchmark`, `l1_confetti`, `l1_thinking_orb`, `l3_settings`, and `l3_meters`, including an `--offscreen --frames N --save-png <path> --json <path>` mode for automated GPU visual verification.

#### Scenario: Offscreen GPU Cover Flow renders cleanly to PNG on host GPU
- **WHEN** `examples/platforms/sdl_gles` is built with `-DMCUI_EXAMPLE_APP=l1_cover_flow` and run with `--offscreen --width 480 --height 320 --frames 180 --save-png <path> --json <path>`
- **THEN** it renders 180 frames through `GlesRenderer` using real OpenGL 3.3 Core / OpenGL ES 3.0 shaders (including native `kBlitMesh` GPU perspective passes), exits 0, writes a valid PNG image matching the visual layout/aesthetics of Cover Flow, and reports non-zero GPU native draw calls and high texture cache hits in JSON

#### Scenario: Offscreen GPU pixel self-test
- **WHEN** the SDL host is built with `MCUI_RENDER_EFFECTS=ON` and run with `--self-test`
- **THEN** it reports per-case results against software replay, covering multiply, masked rotated surfaces, masked perspective meshes, rounded backdrop blur including repeat and resize, and padded uploads in all four pixel formats. Positive-radius scenes report nonzero GPU blur passes. Any failed case causes a nonzero exit status

### Requirement: Raspberry Pi / Embedded Linux DRM+GBM+EGL GLES host (`examples/platforms/linux_drm_gles/`)
The repository SHALL provide a standalone `examples/platforms/linux_drm_gles/` CMake host targeting Linux SBCs (e.g., Raspberry Pi) using DRM/KMS + GBM + EGL + OpenGL ES 3.0 + `evdev` input with zero X11/Wayland desktop dependency, along with a concise README documenting build dependencies, CLI options, and deployment.

#### Scenario: Linux DRM+GBM+EGL host validates target platform and app selection
- **WHEN** `examples/platforms/linux_drm_gles` is configured on a non-Linux target without a cross-toolchain, or with an unsupported `MCUI_EXAMPLE_APP`
- **THEN** CMake fails cleanly with an actionable diagnostic message
- **WHEN** configured on Linux with DRM/GBM/EGL development libraries and a supported app (`l1_cover_flow`, `l1_benchmark`, `l1_confetti`, `l1_thinking_orb`, `l3_settings`, `l3_meters`)
- **THEN** it builds `mcui_example_linux_drm_gles` with `-Wall -Wextra -fno-exceptions -fno-rtti` and links `mcui_gles` and `mcui_example_<app>`

#### Scenario: Linux resolves core GLES entry points
- **WHEN** `eglGetProcAddress` returns null for a core entry point
- **THEN** the host looks up the symbol via `dlsym(RTLD_DEFAULT, name)` and reports the first missing required symbol on loader failure

### Requirement: Core L1/L2/L3 isolation and release gates remain intact
Adding `backends/gles/` SHALL NOT alter `libmcui_render.a`, `libmcui_core.a`, or `libmcui_kit.a`, and all 6 release gates in `python3 tools/check_gates.py` SHALL continue to pass.

#### Scenario: Mock-GL unit tests pass in both `headless` and `headless-all` matrices
- **WHEN** `python3 tools/check_gates.py` runs
- **THEN** `test_gles_backend` compiles with zero warnings and passes in both `headless` and `headless-all`, and all 6 release gates report `PASS`

### Requirement: WASM workbench bundles all examples with dynamic resize, corner radius, and WebGL 2.0 GPU replay
`examples/platforms/wasm/` SHALL default to `MCUI_EXAMPLE_APP=all` (bundling all 9 examples alongside single-app builds), support live dynamic resolution and corner-radius resizing via `IExampleApp::Resize` and `IMaskSpanProvider`, provide a sidebar UI to switch examples and renderers, and replay `DisplayList` on WebGL 2.0 via `mcui::backend::GlesRenderer` (`GlProfile::kGles300`) with automatic CPU `WasmBackend` fallback.

#### Scenario: Native WASM smoke verifies all 9 bundled examples and dynamic resizing
- **WHEN** `examples/platforms/wasm` is configured with `-DMCUI_EXAMPLE_APP=all -DMCUI_EXAMPLE_FETCH_ASSETS=OFF` on a native host and `mcui_wasm_smoke` runs
- **THEN** all 9 bundled examples initialize, render frames, survive live `mcui_resize` across rectangular, portrait, and rounded-corner dimensions, and exit 0 with zero warnings

#### Scenario: Emscripten WebGL 2.0 build compiles all examples with GPU and CPU renderers
- **WHEN** `examples/platforms/wasm` is built with Emscripten (`emcmake cmake` using `.tools/emsdk`, `-DMCUI_EXAMPLE_APP=all`, `-DMCUI_WASM_WEBGL=ON`)
- **THEN** the build produces `mcui_example.js`, `mcui_example.wasm`, `index.html`, and `workbench.js` with zero warnings in MooncakeUI and example sources, linking `mcui::gles` (`GlProfile::kGles300`) and `mcui_wasm` for runtime WebGL 2.0 GPU and CPU software rendering

#### Scenario: Resizing preserves interactive state in stateful examples
- **WHEN** `l3_settings`, `l1_m3_chat`, `l1_dynamic_island`, or `l1_cover_flow` receives `IExampleApp::Resize` with updated viewport dimensions or corner-radius mask
- **THEN** the app re-allocates size-dependent surfaces and layouts cleanly while preserving key interactive state (active settings page/theme, chat theme/progress, music track/island state/theme, or selected album/flip state)

#### Scenario: Consistent phone defaults
- **WHEN** App Opening or Dynamic Island loads with default settings in the bundled or standalone workbench, or the user selects Phone
- **THEN** the logical canvas is 402 × 874 with radius 62 and a continuous screen outline on CPU and WebGL
- **WHEN** the stage is smaller than the default phone or grows again
- **THEN** the preview fits proportionally with pointer coordinates mapped back to the same logical resolution
- **WHEN** a custom size, radius, different preset or viewport lock is in use
- **THEN** the workbench respects that selection and preserves the other examples' default settings

#### Scenario: Phone preview details
- **WHEN** an App Opening card fills the phone preview at native or reduced scale
- **THEN** the card and frame follow the same four corners without gaps on CPU and WebGL
- **WHEN** the user switches themes in Dynamic Island
- **THEN** the bottom-right sun or moon has no outer circle and keeps its original touch target

### Requirement: Interactive App Opening example
The WASM workbench and single-app builds SHALL offer `l1_app_opening` with a responsive home grid, a dock and reversible card motion on CPU and WebGL. The demo SHALL keep its own fixed-capacity storage, use public rendering and spring interfaces, and add no tuning controls or non-Web platform registrations.

#### Scenario: Launch and return
- **WHEN** the user taps any of the sixteen grid or four dock icons
- **THEN** a card of the same color expands from that icon and covers the viewport, with direction-dependent deformation and the home layer receding behind it
- **WHEN** the user taps the card again
- **THEN** the card returns to its source, restoring the original home screen and stopping redraws at rest

#### Scenario: Interrupt and resize
- **WHEN** a tap reverses an active transition or the viewport changes
- **THEN** the same source icon stays selected and motion continues from the current spring state with geometry adapted to the viewport

#### Scenario: Reduced motion and invalid input
- **WHEN** the browser requests reduced motion
- **THEN** taps reach the same end states without spatial travel
- **WHEN** a tap misses the grid and dock at rest or a release arrives without a press
- **THEN** no card launches
- **WHEN** dimensions are invalid or the fixed card surface cannot be prepared
- **THEN** the example rejects the invalid layout or stays on the home screen without submitting a partial card

#### Scenario: Switch while the previous app is in motion
- **WHEN** a user presses an exposed icon while another card opens or returns
- **THEN** the tapped icon opens immediately as the previous card returns to its own origin
- **WHEN** a press on a moving card ends after its outline has moved
- **THEN** the original press target retains the release unless cancelled, dragged or resized
- **WHEN** inputs exceed the simultaneous card budget
- **THEN** the latest launch wins and no source icon stays hidden after dismissal
- **WHEN** two taps toggle the same resting card before the next frame
- **THEN** the original endpoint stays unchanged, including the corner radius

#### Scenario: Match the two silhouettes and control focus
- **WHEN** a card moves between its icon and the viewport
- **THEN** its shape follows the source and destination radii at the endpoints and swells on closing, with a centered crop through the warped interior
- **WHEN** the home screen recedes, returns or changes the active app
- **THEN** icons and dock progressively blur and refocus with continuous motion while the foreground stays sharp
