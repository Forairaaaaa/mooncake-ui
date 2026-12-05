# gles-backend Specification

## ADDED Requirements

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

#### Scenario: Cached fallback bridge renders non-native commands without dropping elements
- **WHEN** `GlesRenderer::RenderDisplayList` encounters `kText`, `kAlphaMask`, `kTtfText`, `kFillPath`, or `kStrokePath`
- **THEN** `GlesRenderer` rasterizes the command's clipped bounds via `SoftwareRasterizer` into a reusable CPU staging buffer, uploads and caches it as a GL texture keyed by command content identity, and composites it on the GPU in exact draw order without dropping visual elements

#### Scenario: CPU-only `kCustomPass` commands are explicitly rejected without readback
- **WHEN** `GlesRenderer::RenderDisplayList` receives a `DisplayList` containing any `kCustomPass` command
- **THEN** `RenderDisplayList` rejects the frame during preflight with `RenderStatus::kInvalidConfig`, populates `LastError()` explaining that `kCustomPass` is unsupported on the zero-readback GPU backend, and performs zero draw calls or `glReadPixels` calls

#### Scenario: Bounded LRU texture cache reuses unchanged surfaces and invalidates on `content_version` change
- **WHEN** consecutive frames submit `kBlit`, `kBlitSurface`, or `kBlitMesh` commands referencing the same `SurfaceView` tuple `(data, width, height, stride_bytes, format)` and the same `content_version`
- **THEN** `GlesRenderer` hits its bounded LRU texture cache with zero texture re-uploads (`texture_uploads == 0` on the second frame)
- **WHEN** `content_version` increments or cache capacity is exceeded
- **THEN** `GlesRenderer` re-uploads the dirty texture or evicts the least-recently-used texture cleanly without leaking GL texture IDs

#### Scenario: Clean resource teardown and multi-instance isolation
- **WHEN** `GlesRenderer::Shutdown()` or destructor runs
- **THEN** all created GL shaders, programs, VAOs, VBOs, EBOs, FBOs, and cached textures are deleted via `GlApi`, and multiple `GlesRenderer` instances operate independently with zero global mutable singleton state

### Requirement: Desktop & offscreen SDL+GL GPU example host (`examples/platforms/sdl_gles/`)
The repository SHALL provide a standalone `examples/platforms/sdl_gles/` CMake host using SDL2 + `mcui_gles` supporting `l1_cover_flow`, `l1_benchmark`, `l1_confetti`, `l1_thinking_orb`, `l3_settings`, and `l3_meters`, including an `--offscreen --frames N --save-png <path> --json <path>` mode for automated GPU visual verification.

#### Scenario: Offscreen GPU Cover Flow renders cleanly to PNG on host GPU
- **WHEN** `examples/platforms/sdl_gles` is built with `-DMCUI_EXAMPLE_APP=l1_cover_flow` and run with `--offscreen --width 480 --height 320 --frames 60 --save-png <path> --json <path>`
- **THEN** it renders 60 frames through `GlesRenderer` using real OpenGL 3.3 Core / OpenGL ES 3.0 shaders (including native `kBlitMesh` GPU perspective passes), exits 0, writes a valid PNG image matching the visual layout/aesthetics of Cover Flow, and reports non-zero GPU native draw calls and high texture cache hits in JSON

### Requirement: Raspberry Pi / Embedded Linux DRM+GBM+EGL GLES host (`examples/platforms/linux_drm_gles/`)
The repository SHALL provide a standalone `examples/platforms/linux_drm_gles/` CMake host targeting Linux SBCs (e.g., Raspberry Pi) using DRM/KMS + GBM + EGL + OpenGL ES 3.0 + `evdev` input with zero X11/Wayland desktop dependency, along with a concise README documenting build dependencies, CLI options, and deployment.

#### Scenario: Linux DRM+GBM+EGL host validates target platform and app selection
- **WHEN** `examples/platforms/linux_drm_gles` is configured on a non-Linux target without a cross-toolchain, or with an unsupported `MCUI_EXAMPLE_APP`
- **THEN** CMake fails cleanly with an actionable diagnostic message
- **WHEN** configured on Linux with DRM/GBM/EGL development libraries and a supported app (`l1_cover_flow`, `l1_benchmark`, `l1_confetti`, `l1_thinking_orb`, `l3_settings`, `l3_meters`)
- **THEN** it builds `mcui_example_linux_drm_gles` with `-Wall -Wextra -fno-exceptions -fno-rtti` and links `mcui_gles` and `mcui_example_<app>`

### Requirement: Core L1/L2/L3 isolation and release gates remain intact
Adding `backends/gles/` SHALL NOT alter `libmcui_render.a`, `libmcui_core.a`, or `libmcui_kit.a`, and all 6 release gates in `python3 tools/check_gates.py` SHALL continue to pass.

#### Scenario: Mock-GL unit tests pass in both `headless` and `headless-all` matrices
- **WHEN** `python3 tools/check_gates.py` runs
- **THEN** `test_gles_backend` compiles with zero warnings and passes in both `headless` and `headless-all`, and all 6 release gates report `PASS`
