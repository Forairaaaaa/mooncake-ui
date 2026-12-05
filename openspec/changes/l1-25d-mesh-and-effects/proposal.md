# Change: Add 2.5D perspective mesh blitting, declarative backdrop blur, and Cover Flow showcase

## Why

Embedded Linux boards (e.g., Raspberry Pi) and high-performance MCUs with 2D/2.5D hardware acceleration increasingly target rich tactile UIs—such as iPod-style Cover Flow, skeuomorphic cards with real-time frosted glass, and elastic/3D page warp transitions—while keeping the rendering pipeline lightweight, deterministic, and easy for coding agents to build and verify headlessly.

Today, `mcui::render` (`MCUI_RENDER_EFFECTS`) only supports 2D affine transforms (`Matrix2D`) and callback-driven `CustomPixelPass` effects. It cannot express perspective-correct quads or deformable triangle meshes, and real-time frosted glass requires manually managing `StackBlurPassParams` lifetimes and opaque function pointers that future GPU backends (such as OpenGL ES) cannot inspect declaratively.

## What Changes

1. **2.5D Perspective & Deformable Mesh Blitting (`MCUI_RENDER_EFFECTS`)**:
   - Add `MeshVertex`, `MeshView`, `ProjectQuad3D` helper, `CmdType::kBlitMesh`, and `Canvas::BlitMesh` / `Canvas::BlitQuad` recording APIs under `#if MCUI_RENDER_EFFECTS`.
   - Support perspective-correct UV sampling (`w > 0`), per-vertex color/alpha modulation (for 3D shading and reflection fadeouts), bilinear/nearest sampling, clamp/transparent edge modes, blend modes, dithering, and `AlphaMaskDesc` clipping in `SoftwareRasterizer`.
   - Copy caller vertex/index buffers into `FrameArena` when an arena is bound (with automatic checkpoint rollback on recording failure) or borrow stable storage when no arena is bound, plus full alias validation in `Compositor` / `RenderToSurface` and exact content hashing in `DrawCmdContentEquals`.
2. **Declarative Rounded Backdrop Blur (`MCUI_RENDER_EFFECTS`)**:
   - Add `BackdropBlurParams` (including `corner_radius`, `radius`, `tint`, `noise_amplitude`, `noise_seed`), `CmdType::kBackdropBlur`, and `Canvas::BackdropBlur` under `#if MCUI_RENDER_EFFECTS`.
   - Execute `kBackdropBlur` natively inside `Compositor`'s `EffectsPlan` padded-tile pipeline (reusing `EffectsPassStackBlur` with anti-aliased rounded-corner compositing when `corner_radius > 0`), without requiring `FrameArena` or opaque `user_data` pointers, enabling exact `DirtyTracker` value diffing and direct GPU shader translation in future backends.
3. **Cover Flow Flagship Example (`examples/apps/l1_cover_flow`)**:
   - Add a self-contained `l1_cover_flow` example showcasing perspective 3D album covers, gradient-faded reflections, skeuomorphic lighting/depth shading, and a live rounded frosted-glass overlay bar, runnable on `examples/platforms/headless` with `--verify-pixels` and PNG/JSON export.

## Scope & Non-Goals

- **In Scope**:
  - Public L1 API additions strictly gated by `#if MCUI_RENDER_EFFECTS` (zero binary size or `sizeof(DrawCmd)` impact on minimal `headless` builds where `MCUI_RENDER_EFFECTS=OFF`).
  - Zero implicit heap allocation on all L1 hot paths; all functions in `src/render/` remain within the 1024 B stack-frame gate.
  - Full unit tests in `tests/unit/test_effects.cc` covering perspective correctness, reflection vertex alpha, mesh deformation, alias checks, arena rollback, strip-mode pixel parity, and rounded backdrop blur.
  - `l1_cover_flow` example app + headless host support for `MCUI_RENDER_EFFECTS` / `MCUI_RENDER_VECTOR` scratch and `FrameArena`.
- **Non-Goals**:
  - OpenGL ES / GPU backend implementation (deferred to Phase 2 change `gles-display-list-backend`).
  - Platform-specific SIMD or MCU 2D hardware drivers (deferred to Phase 3).
  - Changes to `mcui::core`, `mcui::kit`, or `SurfaceView` ABI layout.

## Impact

- **Public C++20 API**: Additive under `#if MCUI_RENDER_EFFECTS` in `include/mooncake_ui/render/effects.h`, `include/mooncake_ui/render/draw_cmd.h`, and `include/mooncake_ui/render/canvas.h`.
- **ABI / Memory Budget**: `headless` (`MCUI_RENDER_EFFECTS=OFF`) has zero ABI/size change. Under `MCUI_RENDER_EFFECTS=ON`, `DrawCmd::payload` union size does not grow beyond existing `vector_path`.
- **Cross-Layer Impact**: Strictly confined to L1 (`mcui::render`) and `examples/`. Unidirectional `L3 -> L2 -> L1 -> HAL` boundary preserved.
