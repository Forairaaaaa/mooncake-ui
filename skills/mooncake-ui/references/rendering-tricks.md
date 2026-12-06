# Practical Rendering Tricks & Controlled Motion Proxies

Apply these techniques **after** verifying your display backend, compiler flags (`-O2`), and pixel-format alignment (see [performance-and-caching.md](performance-and-caching.md)). Keep every optimization localized to application or custom-view code — never distort shared library primitives.

## 1. Static / Dynamic Layer Separation

Whenever a screen mixes complex static graphics with fast-moving elements (instruments, dashboards, media players, smart-home thermostats):

- Bake the static backdrop (ticks, grids, vector emblems, complex multi-layer cards, static drop shadows) once into an `OwnedSurface` using `RenderToSurface()`.
- At runtime, blit the cached backdrop and draw only the moving foreground elements (needles, cursors, waveforms, active readouts) on top with stable `DrawId`s.
- Use `dirty_hint` on small moving elements when their bounding box is larger than the region that actually changed.

## 2. Snapshot Page Transitions

Re-laying out and rasterizing two full L3 widget trees simultaneously during a slide, fade, or scale transition doubles CPU work.

- Capture the outgoing screen once into an `OwnedSurface` and the incoming screen once into a second `OwnedSurface` (in external PSRAM if available).
- Drive the transition with `mcui::core::SnapshotTransition` (`kFade`, `kSlideLeft/Right/Up/Down`, `kScaleFade`) at zero heap cost.
- Switch back to live rendering as soon as `!transition.Active()`.

## 3. Controlled Motion-Phase Proxies (Large-Area Rapid Movement)

When a large portion of the viewport moves rapidly (fast list fling, full-screen drawer pull, map/canvas pan, zoom gesture), use **explicit, reversible motion proxies** in app code:

1. **Suspend expensive pixel passes while moving**: Prefer declarative `Canvas::BackdropBlur` (compatible with both software and GPU `GlesRenderer`) over callback-driven `CustomPixelPass`, and on constrained MCUs swap frosted glass to a solid translucent tint while `ScrollState::dragging || ScrollState::active || SpringState::active`, restoring live blur on settle.
2. **Swap heavy visual detail for lightweight proxies during high-velocity travel**:
   - During rapid scrolling or zooming of complex cards (layered badges, fine vector illustrations, multi-pass overlays), render simplified card silhouettes or pre-baked low-cost sprites while velocity is above threshold.
   - **Restore on full settle, not on finger-up**: Restoring heavy rendering the instant a finger lifts while inertial scrolling is still fast creates a jarring mid-deceleration frame drop. Gate restoration on `!scroll.dragging && !scroll.active` (and `!spring.active`), verify the settled frame matches the full-quality reference pixel-for-pixel, and verify subsequent idle frames emit zero dirty rects.
3. **Prefer lossless fast paths over aliased hacks**: Rely on L1's lossless solid-span `DrawRoundRect` and 2-crossing `FillPath` optimizations before sacrificing edge antialiasing.

- **Cover Flow reference**. Constrained CPU-only 2.5D hosts can opt into
  `MCUI_COVER_FLOW_SHELF_CACHE`. The Tab5 host caches lit side covers together with their reflections
  in RGB565, then reuses pre-rendered side groups during flips and a 1:1 surface for the settled
  tracklist. Moving meshes use `kNearest` and restore `kBilinear` on settle. The shared example
  defaults to live bilinear rendering on desktop, headless, and GPU hosts.

## 4. Viewport Virtualization for Long Lists & Grids

Fixed-capacity `DisplayList` and `HitRegistry` buffers should never be sized for hundreds of offscreen items:

- Compute the visible index window `[first_visible, last_visible]` from `ScrollState::offset`, item height/width, and viewport extent.
- Record draw commands and hit entries **only** for visible items (plus at most 1 item of overscan if needed), using stable item-derived IDs (`PushId(item_index)` or `DrawIdGen`) so scrolling does not invalidate unrelated slots.

## 5. High-Frequency Specialized Visuals (Plots, Gauges, Counters)

- **Live plots, oscilloscopes & audio spectrums**: Generic 8x sub-scanline vector rasterization (`MCUI_RENDER_VECTOR`) is ideal for icons, curves, and moderate path counts, but replaying dozens of dynamic paths across many strips every frame can saturate a 200-300 MHz MCU. For 60 FPS live plots, prefer L1 `Canvas::Line` / `Canvas::Arc` primitives, clipped convex spans, or a compact local `OwnedSurface` filled by a dedicated scanline loop.
- **Rotating elements & slender pointers built from a few primitives**: Benchmark drawing L1 `FillPath` / `RoundRect` / `Line` / `Arc` primitives directly against rotating a transparent texture. A filtered affine blit still samples the bounding area, so sparse needles or wheel pointers with large transparent margins often run 2–3× faster as L1 primitives while saving hundreds of KiB of Flash and PSRAM. Cache complex multi-layer artwork only when measurements show the blit wins.
- **Cache anti-aliased corners only, not full solid buttons**: On external-PSRAM MCUs, caching entire solid-color buttons/cards in PSRAM wastes RAM and can be *slower* than live rendering due to PSRAM read bandwidth. If optimizing repeated rounded controls, cache only the 4 small anti-aliased corners and draw solid interiors live with `FillRect` (or rely on L1's lossless solid-span `DrawRoundRect`).
- **Short moving arcs**. Record each arc with a stable ID and let its padded sector bounds drive invalidation. A short sweep can keep dirty and replayed pixels near the old and new sectors. Compare these counters with the full-circle case when tuning a gauge or segmented indicator.
- **High-frequency numeric readouts**:
  - For rapid counters (milliseconds, RPM, voltage, frequency), split individual digits into separate `Canvas::Text` commands with stable `DrawId`s and a monospace `BitmapFont` so unchanging leading digits generate zero dirty area.
  - For expressive dashboard metrics where rolling transitions add clarity, use L3 `NumberFlow` (per-digit rolling slots with stable sub-IDs).
- **Large media assets**: Always call `ProbePngHeader` / `ProbeJpegHeader` before decoding unknown files, and use `JpegScale::kHalf`/`kQuarter`/`kEighth` to decode thumbnails directly at display size rather than decoding full camera resolution into RAM.

## 6. Continuous Corners (Superellipse / Squircle), Morphing & Asymmetric Caps

`Canvas::RoundRect` renders circular arcs (`n = 2`), which is fast and crisp for standard controls. When a hero capsule, media card, or album sleeve calls for Apple-style continuous corners (`n ≈ 2.05` on compact pills smoothly blending up to `n = 2.50` on expanded cards) or asymmetric grouped corners without enabling `MCUI_RENDER_VECTOR`:

- **`powf`-free continuous-corner LUT**: Avoid `std::powf()` in per-pixel SDF loops on MCUs. Blend the normalized corner boundary analytically from `u²` (`n = 2`) to `u²√u` (`n = 2.5`, using only `sqrtf`) into a small 1D height LUT, then bake the 4 small anti-aliased corner quadrants (and optional dark-mode continuous-corner keyline stroke) into compact `kAlpha8` surfaces. Fill the straight horizontal/vertical center spans live with `Canvas::FillRect`.
- **1:1 `Matrix2D::Translate` (`DrawTranslatedSurface`) instead of scaling an `Alpha8` mask**: Do **not** scale one oversized corner `Alpha8` mask with float bilinear `AlphaMaskTransform` every frame during a spring morph — `AlphaMaskTransform` with non-identity scale falls back to per-pixel float inverse-matrix resampling. Instead, quantize `(reach, border, shape_q)`, re-bake the small corner buffer only when quantized keys change, increment `content_version`, and draw each corner via pure integer `Matrix2D::Translate` so `SoftwareRasterizer` stays on `DrawTranslatedSurface`. In `l1_dynamic_island`, this lifted ESP32-P4 Tab5 morph frame rate from ~33 FPS to 107–292 FPS.
- **Zero-bake morphing for rounded artwork (`BlitTransform` fast path)**: Pre-bake settled sizes (e.g. Compact and Expanded album covers) once per asset using the same `u²√u` continuous-corner SDF mask. During live spring transitions, scale the pre-baked opaque RGB565 cover via `Canvas::BlitTransform(..., BlendMode::kSrc, EdgeMode::kClamp)` with `opacity = 255` (and no active `AlphaMaskDesc` or dithering) to hit `DrawAxisAlignedRgb565Surface` (fixed-point integer scaling) instead of re-baking SDF pixels every frame.
- **Asymmetric grouped bubbles & tails (`l1_m3_chat` pattern)**: For grouped chat bubbles or asymmetric cards with per-corner radii and tails, cache only the small corner caps and tail `Alpha8` masks while rendering solid bubble interiors live with `FillRect`.

## 7. Occlusion & Mask Discipline

- **Enable occlusion culling**: Make full-screen backgrounds opaque (`a == 255`, `kSrcOver`/`kSrc`, no active `AlphaMaskDesc`) so `Compositor` can cull completely hidden commands underneath.
- **Scope `AlphaMaskDesc` tightly**: An active `AlphaMaskDesc` disables occlusion culling (`Covers()`) and RGB565 fast `memcpy` blits. Wrap only the exact clipped element (e.g. a circular avatar or rounded viewport) inside `WithAlphaMask` / `EnterClipScope`.
- **Non-rectangular screens**: Always supply a static per-row `IMaskSpanProvider` LUT on `DisplayCaps::mask` for circular or notched displays so every primitive automatically skips off-glass pixels.
