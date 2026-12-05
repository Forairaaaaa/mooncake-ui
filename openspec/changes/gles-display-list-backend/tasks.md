# Tasks: `gles-display-list-backend`

## 1. Self-Contained GL Loader & Dual-Profile Shaders (`backends/gles/`)
- [x] 1.1 Create `backends/gles/gl_api.h` and `backends/gles/gl_api.cc` defining standard GL types/constants, `GlProfile`, `GlProcLoader`, `GlApi` (with `Complete()`), and `LoadGlApi(...)` with zero external GL headers or third-party dependencies.
- [x] 1.2 Create `backends/gles/gles_shaders.h` and `backends/gles/gles_shaders.cc` providing shared dual-profile GLSL (`#version 300 es` / `#version 330 core`) sources for:
  - Analytical SDF shapes (`kFillRect`, `kRoundRect`, `kLine`, `kArc`) with optional `AlphaMaskDesc` and round-screen clipping.
  - Perspective-correct / affine textured quad & mesh blitting (`kBlit`, `kBlitSurface`, `kBlitMesh`) with per-vertex RGBA modulation, clamp/transparent edge modes, opacity, and optional `AlphaMaskDesc`.
  - Dual-Kawase downsample/upsample shaders and rounded frosted-glass composite shader (`kBackdropBlur`) with tint, deterministic screen-space noise, and analytical SDF rounded corners.
  - Fullscreen FBO blit shader.

## 2. `GlesRenderer` Implementation & CMake Integration
- [x] 2.1 Create `backends/gles/gles_backend.h` and `backends/gles/gles_backend.cc` implementing `GlesRenderer`:
  - `Init`, `Shutdown`, `Initialized`, `InvalidateTextureCache`, `RenderDisplayList`, `LastError`.
  - Strict `z_layer` (0..255) & submission order replay, `glScissor` clipping, premultiplied alpha blend modes, and zero `glReadPixels` calls during `RenderDisplayList`.
  - Bounded LRU source texture cache keyed by `(data, width, height, stride_bytes, format)` with nonzero version tracking and version-zero row-content hashing.
  - Internal scene FBO + ping-pong blur FBO chain lazily created/resized for `kBackdropBlur` and destination-aware `kMultiply`.
  - L1-compatible mask clearing for affine blits and meshes, straight-alpha rounded blur edges, and consistent GL state ownership across exits.
  - Bounded LRU cached-fallback bridge via `SoftwareRasterizer` for `kText`, `kAlphaMask`, `kTtfText`, `kFillPath`, and `kStrokePath`, plus upfront preflight rejection (`RenderStatus::kInvalidConfig`) for CPU-only `kCustomPass`.
- [x] 2.2 Wire `mcui_gles` (`option(MCUI_BUILD_GLES ... OFF)`) and `test_gles_backend` in root `CMakeLists.txt` without touching `mcui_render`, `mcui_core`, or `mcui_kit`.

## 3. Mock-GL Unit Tests
- [x] 3.1 Create `tests/unit/test_gles_backend.cc` using a deterministic mock `GlApi` covering:
  - `LoadGlApi` success and missing-symbol rejection (`kInvalidConfig`).
  - Dual-profile shader preamble (`#version 300 es` vs `#version 330 core`) and compile/link failure cleanup.
  - Full `DisplayList` replay order (`z_layer`), scissor rect Y-flip, native draw call counts (`kFillRect`, `kRoundRect`, `kLine`, `kArc`, `kBlit`, `kBlitSurface`, and under `MCUI_RENDER_EFFECTS`: `kBlitMesh` + `kBackdropBlur` GPU blur passes), and zero `ReadPixels` calls.
  - LRU texture cache hit on repeated frames, re-upload on `content_version` change, eviction at capacity, and zero leaked GL handles after `Shutdown()`.
  - Cached fallback reuse for `kText`, same-address bitmap font replacement, and multi-instance isolation. Verify unversioned `Canvas::Blit` uploads after visible texel changes.
  - Upfront `kCustomPass` rejection without draws, uploads, clears, or readbacks.

## 4. Platform Hosts (`sdl_gles` & `linux_drm_gles`)
- [x] 4.1 Create `examples/platforms/sdl_gles/` (`CMakeLists.txt`, `main.cc`, `README.md`) supporting `l1_cover_flow`, `l1_benchmark`, `l1_confetti`, `l1_thinking_orb`, `l3_settings`, and `l3_meters`, with interactive mode and `--offscreen --width W --height H --frames N --round --save-png PATH --json PATH` real-GPU capture mode.
- [x] 4.2 Create `examples/platforms/linux_drm_gles/` (`CMakeLists.txt`, `drm_egl_display.h`, `drm_egl_display.cc`, `main.cc`, `README.md`) targeting Raspberry Pi / Embedded Linux DRM/KMS + GBM + EGL + GLES 3.0 + `evdev` input with clean CRTC restoration, EGL and core GLES symbol lookup, and build/deployment docs.

## 5. Verification & Gates
- [x] 5.1 Run `python3 tools/check_gates.py` and verify 6/6 PASS (zero warnings on both `headless` and `headless-all`, including `test_gles_backend` passing in both matrices).
- [x] 5.2 Build `examples/platforms/sdl_gles` with `-DMCUI_EXAMPLE_APP=l1_cover_flow` and run `--offscreen --width 480 --height 320 --frames 180`, confirming exit 0. Run `--self-test` for real-GPU parity, including rounded blur with nonzero `gpu_blur_passes`.
- [x] 5.3 Also build and run `examples/platforms/sdl_gles` with `-DMCUI_EXAMPLE_APP=l1_benchmark` (offscreen 30 frames) to verify `kArc`/`kLine`/`kRoundRect`/`kText` native + fallback paths on real GPU.
- [x] 5.4 Verify minimal invariant-only comments outside `examples/`, strict unidirectional dependency, and clean git status (no untracked build artifacts).
