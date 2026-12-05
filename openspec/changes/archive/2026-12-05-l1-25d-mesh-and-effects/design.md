# Design: 2.5D Perspective Mesh Blitting & Declarative Backdrop Blur

## Architecture Overview

Both new features live strictly inside L1 (`mcui::render`) behind `#if MCUI_RENDER_EFFECTS`, keeping minimal `headless` builds (`MCUI_RENDER_EFFECTS=OFF`) completely untouched and preparing `DisplayList` as a self-contained IR for the upcoming Phase 2 OpenGL ES backend (`backends/gles/`).

## Public C++20 API Signatures

### 1. `include/mooncake_ui/render/effects.h` (inside `#if MCUI_RENDER_EFFECTS`)

```cpp
struct MeshVertex {
  float x = 0.0f;
  float y = 0.0f;
  float w = 1.0f;
  float u = 0.0f;
  float v = 0.0f;
  Color color = Color::FromHex(0xFFFFFF, 255);
};

struct MeshView {
  const MeshVertex* vertices = nullptr;
  const uint16_t* indices = nullptr;
  uint16_t vertex_count = 0;
  uint16_t index_count = 0;
};

struct Quad3DParams {
  PointF center{};
  float width = 0.0f;
  float height = 0.0f;
  float yaw_rad = 0.0f;
  float pitch_rad = 0.0f;
  float roll_rad = 0.0f;
  float translate_x = 0.0f;
  float translate_y = 0.0f;
  float translate_z = 0.0f;
  float focal_length = 400.0f;
  float src_u0 = 0.0f;
  float src_v0 = 0.0f;
  float src_u1 = 0.0f;
  float src_v1 = 0.0f;
  Color top_left = Color::FromHex(0xFFFFFF, 255);
  Color top_right = Color::FromHex(0xFFFFFF, 255);
  Color bottom_right = Color::FromHex(0xFFFFFF, 255);
  Color bottom_left = Color::FromHex(0xFFFFFF, 255);
};

bool ProjectQuad3D(const Quad3DParams& params, MeshVertex out_quad[4]);

struct BackdropBlurParams {
  uint16_t radius = 0;
  int16_t corner_radius = 0;
  Color tint = Color::FromHex(0x000000, 0);
  uint8_t noise_amplitude = 0;
  uint32_t noise_seed = 0;
};
```

Notes on `ProjectQuad3D`:
- Projects the 4 local corners `(-w/2,-h/2)`, `(+w/2,-h/2)`, `(+w/2,+h/2)`, `(-w/2,+h/2)` in TL, TR, BR, BL order using right-handed rotation (`roll` around Z, `pitch` around X, `yaw` around Y), shifts by `(translate_x, translate_y, translate_z)`, and projects onto `center` with perspective denominator `depth = focal_length + z`.
- Returns `false` if any parameter is non-finite, `width <= 0`, `height <= 0`, `focal_length <= 0`, or any corner has `depth <= 1e-3f` (behind/on camera plane).
- Sets `out_quad[i].w = depth / focal_length` (> 0, so `1/w` equals perspective foreshortening factor), `x = center.x + px * focal_length / depth`, `y = center.y + py * focal_length / depth`, and assigns `(u, v)` and vertex colors.

### 2. `include/mooncake_ui/render/draw_cmd.h` (inside `#if MCUI_RENDER_EFFECTS`)

Add to `CmdType`:
```cpp
#if MCUI_RENDER_EFFECTS
  kCustomPass = 10,
  kBlitMesh = 12,
  kBackdropBlur = 13,
#endif
```
*(Keeping `kTtfText = 11` unchanged so existing numeric enum values stay stable.)*

Add to `DrawCmd::payload` union under `#if MCUI_RENDER_EFFECTS`:
```cpp
    struct {
      SurfaceView src;
      const MeshVertex* vertices;
      const uint16_t* indices;
      uint64_t mesh_hash;
      uint16_t vertex_count;
      uint16_t index_count;
      SampleMode sample_mode;
      EdgeMode edge_mode;
      uint8_t opacity;
      bool perspective_correct;
    } blit_mesh;
    struct {
      BackdropBlurParams params;
    } backdrop_blur;
```
- `sizeof(blit_mesh)` is ~64 bytes (smaller than `vector_path`), and `sizeof(backdrop_blur)` is 16 bytes, so `sizeof(DrawCmd)` does not increase when `MCUI_RENDER_VECTOR` is also enabled and remains modest under `MCUI_RENDER_EFFECTS`.

### 3. `include/mooncake_ui/render/canvas.h` (inside `#if MCUI_RENDER_EFFECTS`)

```cpp
#if MCUI_RENDER_EFFECTS
  bool CustomPixelPass(uint32_t id, const Rect& rect, PixelPassFn fn,
                       const void* user_data = nullptr, uint16_t read_radius = 0,
                       uint32_t content_version = 0, const Rect& dirty_hint = {});
  bool BackdropBlur(uint32_t id, const Rect& rect, const BackdropBlurParams& params,
                    uint32_t content_version = 0, const Rect& dirty_hint = {});
  bool BlitMesh(uint32_t id, const SurfaceView& src, const MeshView& mesh,
                SampleMode sample = SampleMode::kBilinear, uint32_t content_version = 0,
                BlendMode blend = BlendMode::kSrcOver, uint8_t opacity = 255,
                bool dither = false, const Rect& dirty_hint = {},
                EdgeMode edge_mode = EdgeMode::kClamp, bool perspective_correct = true);
  bool BlitQuad(uint32_t id, const SurfaceView& src, const MeshVertex quad[4],
                SampleMode sample = SampleMode::kBilinear, uint32_t content_version = 0,
                BlendMode blend = BlendMode::kSrcOver, uint8_t opacity = 255,
                bool dither = false, const Rect& dirty_hint = {},
                EdgeMode edge_mode = EdgeMode::kClamp, bool perspective_correct = true);
#endif
```

## Ownership, Lifetime & `FrameArena` Semantics

1. **`Canvas::BlitMesh`**:
   - Validates `src.Valid()`, `ValidBlend(blend)`, `sample <= SampleMode::kBilinear`, `edge_mode <= EdgeMode::kClamp`, `mesh.vertices != nullptr`, `mesh.indices != nullptr`, `mesh.vertex_count >= 3`, `mesh.index_count >= 3`, `mesh.index_count % 3 == 0`.
   - Validates every index `< mesh.vertex_count` and every referenced vertex has finite `x, y, u, v, w` (and `w > 1e-6f` when `perspective_correct` is true).
   - Matches `BlitTransform` (`PushSurfaceCommand`) for `opacity == 0`: records the `kBlitMesh` command normally (so duplicate IDs, full lists, and `DirtyTracker` visibility transitions behave identically), while `SoftwareRasterizer` fast-skips drawing only when `opacity == 0` AND the blend mode preserves destination pixels for a zero-alpha source (i.e., never skipping `kSrc`, `kSrcIn`, or `kDstIn`).
   - If `arena_ != nullptr`: checkpoints `arena_->Checkpoint()`, copies `vertices` (with active 2D `transform_` applied to `(x, y)`) and `indices` into `FrameArena`. On any failure (arena OOM, duplicate ID, full `DisplayList`), calls `arena_->Rollback(checkpoint)` and returns `false`.
   - If `arena_ == nullptr`:
     - If `!transform_.IsIdentity()`, returns `false` (cannot mutate caller's const vertex array without an arena).
     - Otherwise borrows `mesh.vertices` and `mesh.indices` directly; caller guarantees lifetime through `Compositor::RenderFrame*` / `RenderToSurface`.
   - Computes 64-bit FNV-1a `mesh_hash` over the finalized `(vertex_count, index_count, vertices[], indices[])` (normalizing `-0.0f` to `+0.0f` for deterministic float hashing).
   - Computes tight integer screen-space `bounds` from min/max `(floor(x), floor(y))` to `(ceil(x), ceil(y))` clamped to `int16_t` range; if `bounds.Intersect(clip).Empty()`, rolls back any arena allocation and returns `true` (matching `Canvas::PushCommand` empty-clip semantics).
2. **`Canvas::BlitQuad`**:
   - Uses static constant index array `static constexpr uint16_t kQuadIndices[6] = {0, 1, 2, 0, 2, 3};` and delegates to `BlitMesh`.
   - Because `quad` is frequently stack-allocated by callers, `BlitQuad` requires `arena_ != nullptr` when caller passes stack storage; if `arena_ == nullptr`, `BlitMesh` borrows `quad` directly (documented invariant: caller must keep `quad[4]` alive until rendering finishes or bind a `FrameArena`).
3. **`Canvas::BackdropBlur`**:
   - Rejects negative `params.corner_radius` (returns `false`).
   - Matches `CustomPixelPass` transform & clipping semantics verbatim: computes `clip = ClipBounds().Intersect(clip_)`, returns `true` without recording if `rect.Empty()` or `clip.Empty()`, computes axis-aligned `bounds = detail::AffineBounds(transform_, rect_lo, rect_hi, clip_lo, clip_hi)`, and returns `true` without recording if `bounds.Empty()`.
   - Clamps stored `corner_radius` to `std::min<int16_t>(params.corner_radius, std::min(bounds.width, bounds.height) / 2)`.
   - Does NOT require `FrameArena`; stores `BackdropBlurParams` by value in `DrawCmd`.

## Rasterization & Compositor Details

### 1. Software Mesh Rasterizer (`src/render/software_rasterizer.cc` or `src/render/effects.cc` helper)
- Keep stack frames small (<= 1024 B) by placing triangle rasterization in a dedicated non-inlined helper function if needed, with no large stack arrays.
- For each triangle `(v0, v1, v2)` in `indices`:
  - Compute signed 2x area `area = Edge(v0, v1, v2)`. Skip degenerate triangles (`std::abs(area) <= 1e-6f`). If `area < 0`, swap `v1` and `v2` so winding is canonical (supports both CW and CCW triangles, including flipped 3D cards!).
  - Compute triangle screen AABB intersected with `clip` (`[x0, x1) x [y0, y1)`). Skip if empty.
  - Use pixel centers `(px + 0.5f, py + 0.5f)` with top-left fill convention so shared edges between adjacent triangles (e.g., the quad diagonal `0-2`) have **zero cracks and zero double-blending**.
  - Perspective-correct mode (`perspective_correct == true`):
    - Precompute `w_scale = max(v[0].w, v[1].w, v[2].w)` as a common depth scale and use `inv_w[i] = w_scale / v[i].w`, `u_w[i] = v[i].u * inv_w[i]`, `v_w[i] = v[i].v * inv_w[i]`, and `c_w[i] = channel * inv_w[i]`.
    - For each covered pixel with barycentric weights `(b0, b1, b2)`:
      - `inv_w = b0 * inv_w0 + b1 * inv_w1 + b2 * inv_w2`; a common positive rescaling of the three depths cancels out of each interpolation.
      - `w = 1.0f / inv_w`; `u = (b0 * u_w0 + b1 * u_w1 + b2 * u_w2) * w`; `v = ... * w`.
      - Interpolate vertex `r, g, b, a` similarly and clamp to `[0, 255]`.
  - Affine mode (`perspective_correct == false`): interpolate `u, v, r, g, b, a` directly via barycentric weights.
  - Sample texel from `src` using the same nearest / bilinear / edge-mode (`kClamp` / `kTransparent`) sampling semantics as `BlitSurface` (reusing `ReadTexel` / bilinear helpers in `software_rasterizer.cc`).
  - Modulate sampled premultiplied texel by interpolated vertex color `(vr, vg, vb, va)` and `cmd.payload.blit_mesh.opacity`, then emit via `area.PutPremul(...)` (honoring `blend_mode`, `dither`, `alpha_mask`, and `IMaskSpanProvider`).
  - Hardware accelerator sync: `SoftwareRasterizer::Draw` already calls `accelerator_->FinishSurface(target)` before falling back to software when `TryDrawAccelerated` returns `false`.

- For the axis-aligned RGB565 bilinear quad fast path, derive fixed-point sampling eligibility and anchors from the stable command bounds. Intersect the quad's pixel-center coverage with the current tile only for writes, so strips and full-frame replay use the same sampling lattice.

### 2. Compositor Integration (`src/render/compositor.cc`)
- **Alias checking (`SourceOverlaps` / `ScratchOverlapsSources`)**:
  - For `kBlitMesh`: check `src.ByteSpan()`, `StorageBytes(vertices, vertex_count, ...)`, and `StorageBytes(indices, index_count, ...)` with overflow-safe helpers.
- **`DrawCmdContentEquals` (`src/render/display_list.cc`)**:
  - `kBlitMesh`: compare `src` geometry/pointer/format, `vertex_count`, `index_count`, `mesh_hash`, `sample_mode`, `edge_mode`, `opacity`, `perspective_correct`.
  - `kBackdropBlur`: compare `z_layer`, `content_version`, `bounds`, `clip`, and all fields of `BackdropBlurParams` (`radius`, `corner_radius`, `tint`, `noise_amplitude`, `noise_seed`).
- **`EffectsPlan` (`src/render/compositor.cc`)**:
  - Treat `kBackdropBlur` alongside `kCustomPass` as a spatial pass with `read_radius = cmd.payload.backdrop_blur.params.radius`.
  - During `Prepare`: account for `StackBlurScratchBytes(work_size.width, work_size.height, radius, format_)` in scratch reservation (matching how `EffectsPassStackBlur` is already handled!).
  - During `RenderTile`:
    - Execute `EffectsPassStackBlur` with a stack-local `StackBlurPassParams{params.radius, params.tint, params.noise_amplitude, params.noise_seed}` into `area` (`output`).
    - If `params.corner_radius > 0`: blend `area` over the unblurred `LocalSurface(input, work, region)` using smooth analytical rounded-rect coverage for `cmd.bounds` and `corner_radius` (pixels with coverage == 0 keep `input`, coverage == 255 keep `area`, anti-aliased edge pixels lerp cleanly in straight RGB/ARGB).
    - Respect `mask_` (round screen mask) identically to `kCustomPass`.

## Files to Add or Modify

### Modified Library & Build Files
- `include/mooncake_ui/render/effects.h`: `MeshVertex`, `MeshView`, `Quad3DParams`, `ProjectQuad3D`, `BackdropBlurParams`.
- `include/mooncake_ui/render/draw_cmd.h`: `CmdType::kBlitMesh`, `CmdType::kBackdropBlur`, payload structs.
- `include/mooncake_ui/render/canvas.h`: `Canvas::BackdropBlur`, `Canvas::BlitMesh`, `Canvas::BlitQuad`.
- `src/render/effects.cc`: `ProjectQuad3D` implementation + rounded-corner backdrop blur coverage blend helper (if placed here or in `compositor.cc`).
- `src/render/canvas.cc`: `BackdropBlur`, `BlitMesh`, `BlitQuad` recording, hashing, bounds, arena rollback.
- `src/render/display_list.cc`: `DrawCmdContentEquals` cases for `kBlitMesh` and `kBackdropBlur`.
- `src/render/dirty_tracker.cc`: Extend `PassOutputAffectedBy` and `PropagatePassChanges` to handle `kBackdropBlur` alongside `kCustomPass` using `read_radius = cmd.payload.backdrop_blur.params.radius` (preserving `DirtyTracker::Compute <= 512 B` stack budget).
- `src/render/compositor.cc`: `Covers`, `SourceBytes`/`SourceOverlaps`, and `EffectsPlan` handling for `kBlitMesh` and `kBackdropBlur`.
- `src/render/software_rasterizer.cc`: `kBlitMesh` software triangle rasterization (zero-heap, stack frame <= 1024 B).
- `tests/unit/test_effects.cc`: Comprehensive unit tests for `kBlitMesh`, `ProjectQuad3D`, and `kBackdropBlur`.

### Added / Updated Example Files
- `examples/apps/l1_cover_flow/CMakeLists.txt`
- `examples/apps/l1_cover_flow/app.cc`: Procedural placeholder sleeves, a 3D Cover Flow carousel with spring animation and fading floor reflections, and a reversible Y-axis flip to the tracklist. The projected sleeve array belongs to the app instance.
- `examples/platforms/headless/CMakeLists.txt`: Add `l1_cover_flow` to `MCUI_HEADLESS_SUPPORTED_APPS` and enable `MCUI_RENDER_EFFECTS` / `MCUI_RENDER_VECTOR` when `MCUI_EXAMPLE_APP STREQUAL "l1_cover_flow"`.
- `examples/platforms/headless/main.cc`: Conditionally allocate `EffectsScratch` (when `MCUI_RENDER_EFFECTS`), `VectorScratch` (when `MCUI_RENDER_VECTOR`), and a `FrameArena` passed to `Canvas`, forwarding `effects_scratch` to both `Compositor` and `RenderToSurface` (for `--verify-pixels` parity!).

## Stack, Heap & Comment Constraints
- Zero implicit heap allocation in `libmcui_render.a` and `libmcui_core.a` (`check_gates.py` heap gate).
- Every function in `src/render/` must stay `<= 1024 B` stack frame under `-O2 -Wframe-larger-than=0`.
- Minimal invariant-only comments outside `examples/`. Clean teaching comments allowed inside `examples/apps/l1_cover_flow/`.
