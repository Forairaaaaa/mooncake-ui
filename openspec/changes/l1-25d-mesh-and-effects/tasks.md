# Tasks: `l1-25d-mesh-and-effects`

## 1. Public L1 API & Data Structures (`MCUI_RENDER_EFFECTS`)
- [x] 1.1 Add `MeshVertex`, `MeshView`, `Quad3DParams`, `ProjectQuad3D`, and `BackdropBlurParams` in `include/mooncake_ui/render/effects.h` under `#if MCUI_RENDER_EFFECTS`.
- [x] 1.2 Add `CmdType::kBlitMesh` (12), `CmdType::kBackdropBlur` (13), and their payload structs in `include/mooncake_ui/render/draw_cmd.h` under `#if MCUI_RENDER_EFFECTS`.
- [x] 1.3 Declare `Canvas::BackdropBlur`, `Canvas::BlitMesh`, and `Canvas::BlitQuad` in `include/mooncake_ui/render/canvas.h` under `#if MCUI_RENDER_EFFECTS`.

## 2. Core Implementation (Zero-Heap, Stack-Safe)
- [x] 2.1 Implement `ProjectQuad3D` (and rounded-rect coverage blend helper if shared) in `src/render/effects.cc`.
- [x] 2.2 Implement `Canvas::BackdropBlur`, `Canvas::BlitMesh`, and `Canvas::BlitQuad` in `src/render/canvas.cc` with input validation, 2D transform application, `FrameArena` copying + checkpoint rollback, FNV-1a `mesh_hash`, and tight bounds computation.
- [x] 2.3 Update `DrawCmdContentEquals` in `src/render/display_list.cc` for `kBlitMesh` and `kBackdropBlur`, and extend `PassOutputAffectedBy` / `PropagatePassChanges` in `src/render/dirty_tracker.cc` for `kBackdropBlur` (preserving `DirtyTracker::Compute` <= 512 B stack frame).
- [x] 2.4 Update `src/render/compositor.cc` for `kBlitMesh` and `kBackdropBlur` (`Covers`, overflow-safe `SourceOverlaps` covering `src`, `vertices`, and `indices`, and `EffectsPlan` scratch reservation + padded-tile execution with anti-aliased `corner_radius`).
- [x] 2.5 Implement `kBlitMesh` triangle rasterization in `src/render/software_rasterizer.cc` with top-left fill convention, perspective-correct vs affine interpolation, per-vertex RGBA modulation, nearest/bilinear sampling, edge modes, `opacity`, `blend_mode`, `dither`, `alpha_mask`, and `IMaskSpanProvider` support while keeping stack frame <= 1024 B.

## 3. Unit Tests
- [x] 3.1 Add unit tests in `tests/unit/test_effects.cc` covering:
  - `ProjectQuad3D` validity/error rejection and perspective-correct quad sampling (no diagonal seam distortion).
  - Per-vertex color/alpha modulation (gradient reflection fade + edge darkening) and shared-edge seam/double-blend check on multi-triangle deformed meshes.
  - `Canvas::BlitMesh` / `BlitQuad` transform stack, `FrameArena` OOM/failure rollback, invalid-input rejection, and `DirtyTracker` hash invalidation.
  - `Compositor` / `RenderToSurface` alias rejection when `target` or `EffectsScratch` overlaps `src`, `vertices`, or `indices`.
  - `Canvas::BackdropBlur` without `FrameArena`, exact value diffing in `DirtyTracker`, anti-aliased `corner_radius > 0` preservation of outer pixels, `kScratchExhausted` handling, and bit-exact parity between `kPartialStrip` (with and without round mask) and `RenderToSurface`.

## 4. Flagship Example (`l1_cover_flow`) & Headless Host Support
- [x] 4.1 Update `examples/platforms/headless/CMakeLists.txt` and `examples/platforms/headless/main.cc` to support `l1_cover_flow` (enabling `MCUI_RENDER_EFFECTS` and `MCUI_RENDER_VECTOR`, and allocating `EffectsScratch`, `VectorScratch`, and `FrameArena` conditionally when those modules are enabled).
- [x] 4.2 Create `examples/apps/l1_cover_flow/CMakeLists.txt` and `examples/apps/l1_cover_flow/app.cc` rendering a rich iPod-style 5-card 3D Cover Flow carousel (procedural placeholder sleeves, perspective quads, fading floor reflections, and a reversible tracklist flip).

## 5. Verification & Gates
- [x] Verify homogeneous depth rescaling and bit-exact RGB565 bilinear quad sampling across a 16-row strip boundary.
- [x] 5.1 Run `python3 tools/check_gates.py` and verify all 6 release gates pass (zero warnings on both `headless` and `headless-all`, zero heap symbols, stack frames <= 1024 B, L3 GC hygiene, Python tests, headless pixel verification).
- [x] 5.2 Build `examples/platforms/headless` with `-DMCUI_EXAMPLE_APP=l1_cover_flow -DMCUI_EXAMPLE_FETCH_ASSETS=OFF` and run `--width 480 --height 320 --strip-rows 16 --frames 180 --verify-pixels --save-png <out.png> --json <out.json>` (plus a direct-mode run) verifying `PIXEL_VERIFY: PASS` and `pixel_mismatches == 0`.
- [x] 5.3 Verify comment hygiene (invariant-only outside `examples/`), strict L1 layer boundaries, and clean git status (no untracked build artifacts).
