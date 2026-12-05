# Change: Add OpenGL ES 3.0 / OpenGL 3.3 Core `DisplayList` GPU backend (`backends/gles/`) and platform hosts

## Why

Embedded Linux boards with 3D GPUs (such as Raspberry Pi VC4/V3D, RK3566/RK3588, and similar MPUs) can execute 2.5D perspective meshes, analytical rounded rectangles, and multi-pass frosted glass at full 60 fps—even at 720p/1080p—without CPU bottlenecks. However, forcing OpenGL ES into the CPU-memory `Compositor` / `IBlitFillAccelerator` contract would incur heavy `glReadPixels` / cache-flush roundtrips whenever software fallbacks or `FinishSurface` run.

Because `mcui::render::DisplayList` is already a clean, backend-agnostic 2D/2.5D command IR, an independent GPU renderer backend under `backends/gles/` can consume `DisplayList` directly in GPU memory with zero per-frame CPU readback while reusing all existing L1/L2/L3 application code unchanged.

## What Changes

1. **Self-Contained Dual-Profile GL Backend (`backends/gles/`)**:
   - Add `mcui::backend::GlApi` (`backends/gles/gl_api.h`) defining minimal standard OpenGL ES 3.0 / OpenGL 3.3 Core types, constants, and explicit function-pointer table loaded via a host `GlProcLoader` callback—zero third-party GL loader dependencies (no GLAD/GLEW/ANGLE) and zero compile-time system GL header lock-in.
   - Add `mcui::backend::GlesRenderer` (`backends/gles/gles_backend.h`, `backends/gles/gles_backend.cc`, `backends/gles/gles_shaders.cc`) directly consuming `mcui::render::DisplayList` under both `GlProfile::kGles300` (Raspberry Pi / Embedded Linux / WebGL2) and `GlProfile::kGl330Core` (macOS / Linux desktop):
     - Native GPU shaders for `kFillRect`, `kRoundRect` (analytical SDF fill + border), `kLine` (SDF capsule), `kArc` (SDF anti-aliased arc), `kBlit` / `kBlitSurface` (LRU texture cache keyed by `SurfaceView` and nonzero version or unversioned pixel content, hardware `Matrix2D` transform, nearest/bilinear, clamp/transparent edge modes, `AlphaMaskDesc`), `kBlitMesh` (hardware perspective-correct / affine textured triangle mesh with per-vertex RGBA modulation), and `kBackdropBlur` (internal scene FBO + Dual-Kawase ping-pong blur + tint + screen-space anti-banding noise + analytical SDF rounded corners).
     - Seamless cached-texture fallback bridge via `SoftwareRasterizer` for commands not shaded natively (`kText`, `kAlphaMask`, `kTtfText`, `kFillPath`, `kStrokePath`), caching static command rasters in the LRU texture pool so every existing L1/L2/L3 app renders completely with zero dropped elements; CPU-only `kCustomPass` callbacks are rejected upfront with `RenderStatus::kInvalidConfig` to preserve zero-readback GPU execution.
     - Destination-aware premultiplied multiply, L1 alpha-mask clearing semantics, and straight-alpha edge interpolation for rounded backdrop blur.
     - Optional circular/elliptical round-screen clipping (`GlesFrameTarget::round_mask`) in GPU fragment/stencil pass.
   - Register optional CMake target `mcui_gles` (`MCUI_BUILD_GLES`, built when `MCUI_BUILD_GLES=ON` or both headless and testing are enabled in a top-level build) and add unit test `test_gles_backend` using a mock `GlApi` so CI verifies shader compilation plumbing, LRU texture cache eviction/versioning, state management, and error handling without requiring a physical GPU.
2. **Desktop & Offscreen GPU Host (`examples/platforms/sdl_gles/`)**:
   - Add an SDL2 + OpenGL 3.3 Core / OpenGL ES 3.0 example host supporting `l1_cover_flow`, `l1_benchmark`, `l1_confetti`, `l1_thinking_orb`, `l3_settings`, and `l3_meters`, with both interactive window mode and `--offscreen --frames N --save-png <path> --json <path>` mode so macOS/Linux hosts and coding agents can render and visually inspect true GPU PNG output directly. Effects-enabled builds also expose `--self-test` to compare synthetic offscreen GPU scenes with the software reference.
3. **Raspberry Pi / Embedded Linux Direct-to-Display GPU Host (`examples/platforms/linux_drm_gles/`)**:
   - Add a standalone headless-desktop-free DRM/KMS + GBM + EGL + OpenGL ES 3.0 host (reusing `examples/platforms/linux_drm/evdev_input.{h,cc}`) with build/deployment documentation for Raspberry Pi and similar Linux SBCs. Resolve core GLES symbols through EGL or the linked GLES library.

## Scope & Non-Goals

- **In Scope**:
  - `backends/gles/` library (`mcui_gles`) linking only `mcui::render`, compiled with C++20 `-Wall -Wextra -fno-exceptions -fno-rtti`, zero global mutable singletons, MIT-clean with zero third-party code.
  - Mock-`GlApi` unit tests (`tests/unit/test_gles_backend.cc`) running under both `headless` and `headless-all` presets.
  - `examples/platforms/sdl_gles/` built and verified on the host machine with real GPU offscreen PNG output of `l1_cover_flow` (inspected visually and compared against headless software reference).
  - `examples/platforms/linux_drm_gles/` CMake project, source, and README for Raspberry Pi / Linux EGL+GBM+DRM targets.
- **Non-Goals**:
  - Modifying `libmcui_render.a`, `libmcui_core.a`, or `libmcui_kit.a` public APIs or heap/stack budgets.
  - Adding Vulkan, Metal, or vendor-specific MCU GPU drivers.
  - Changing the existing 6 release gate checks in `tools/check_gates.py` (all 6 must continue to pass unchanged).

## Impact

- **Public C++20 API**: New opt-in backend header `backends/gles/gl_api.h` and `backends/gles/gles_backend.h` under `namespace mcui::backend`. Zero changes to `include/mooncake_ui/`.
- **ABI / Memory Budget**: `libmcui_render.a`, `libmcui_core.a`, and `libmcui_kit.a` are completely unaffected. `mcui_gles` uses explicit bounded caches/buffers (no unbounded per-frame leaks).
- **Cross-Layer Impact**: Strictly unidirectional `backends/gles -> mcui::render`. Zero upward dependencies.
