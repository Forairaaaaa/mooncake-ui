# Performance Analysis, Memory Bandwidth & Caching Strategy

Embedded UI performance is governed by three coupled budgets: **CPU rasterization**, **memory bandwidth (SRAM vs external RAM)**, and **display bus transfer**. Always measure which budget dominates before changing code.

## 1. The Three-Bucket Profiling Method

Never diagnose from total FPS alone. Instrument every frame into three non-overlapping durations:

1. **`render_us`**: Input handling, `DisplayList` recording, `DirtyTracker` diff, and CPU/HW rasterization.
2. **`present_wait_us`**: Strip/tile submission (`Present()`), DMA slot waits (`WaitSurfaceReady()`), and TE/VSYNC waits.
3. **`end_frame_us`**: End-of-frame DMA drain and bus release (`EndFrame()`).

Also record per-frame **commit interval** (wall-clock time between consecutive frame commits, excluding intra-frame strip boundaries), **`dirty_pixels`**, **`replayed_pixels`**, **present call count**, and **free internal SRAM / external PSRAM**.

### Diagnostic Decision Tree

- **`present_wait_us + end_frame_us` dominates**: Separate bus transfer time from framebuffer copying and scanout waits. A command-mode panel may allow direct strip transfers; a video-mode panel needs a complete image for [scanout](hardware/rgb-dsi-video.md).
- **`render_us` dominates with low `dirty_pixels`**: Individual draw commands are expensive (e.g. heavy bilinear transforms, large blur passes, unoptimized debug `-Og` builds, or direct rasterization into slow PSRAM).
- **`render_us` dominates with high `dirty_pixels`**: Too much of the screen is invalidating every frame (missing stable `DrawId`s, unintended `InvalidateAll()`, overly aggressive dirty-rect merging, or full-screen animations).
- **Expected damage with repeated overdraw**: When the dirty area is unavoidable but the same region is composited repeatedly, check whether a [specialized strip pass](hardware/hw-accel-simd.md#3-specializing-a-measured-bottleneck) can eliminate redundant reads and writes.

Trace where `Present()` sends a dirty strip. If the backend copies it into an intermediate PSRAM framebuffer before transfer, check whether that buffer can be disabled in favor of direct asynchronous submission from two DMA-capable internal SRAM strips. Verify that `WaitSurfaceReady()` releases each strip only after DMA finishes. Compare copy and wait times, bytes transferred, and the largest free internal DMA block before and after the change.

## 2. Seven First-Principles Performance Rules

1. **Confirm compiler optimization first**: Compare builds using the same production optimization settings, clock rates and asset placement. Check both the library and the application compile commands.
2. **Audit the real display pipeline**: `RenderMode::kPartialStrip` only tells `Compositor` to render in strips; it does not automatically disable a panel driver's PSRAM framebuffer or enable async DMA. Verify the full pixel path from strip buffer to glass.
3. **Align pixel formats end-to-end (never convert only one end)**: On big-endian RGB565 buses (SPI/QSPI), keep panel bus, strip target, and opaque static textures all in `PixelFormat::kRgb565Swapped`. Switching only the strip buffer while leaving opaque assets unswapped shifts byte-swapping into software blit inner loops and can make frame times *worse* than before—convert assets and render targets together.
4. **Keep hot raster targets in fast internal SRAM**: External SPI/OPI PSRAM has high read-modify-write latency. Rasterizing strips in internal SRAM and DMA-copying out is typically far faster than rendering directly into PSRAM.
5. **Preserve fine-grained dirty rects**: Do not force all dirty regions into a single bounding rectangle (`max_rects = 1`) unless your bus setup overhead per transfer is huge. Splitting independent updates into separate stable `DrawId`s and keeping moderate `DirtyConfig::max_rects` (e.g. 6-8) avoids repainting large static gaps.
6. **Cache compute-heavy, low-frequency layers — never solid fills**: Compare **compute cost to re-rasterize** against **memory bandwidth to read the cache**. Reading a large cached solid-color widget from slow PSRAM is often slower than filling it live in internal SRAM.
7. **Always reset state cleanly on display handoff**: When switching between independent `Compositor` instances or overlays, call `InvalidateAll()` on the resuming `Compositor` and clear stale pointer/gesture state.

## 3. Offscreen Caching Decision Matrix (`OwnedSurface`)

| Content Type | Cache in `OwnedSurface`? | Preferred Memory | Reasoning |
| :--- | :--- | :--- | :--- |
| Static complex backgrounds (dial scales, vector emblems, multi-layer cards, static charts) | **Yes** | External PSRAM (`kPsramPreferred`) | Paid once at init; 1:1 blit on dirty strips is cheap. |
| Rotated / arbitrary-affine bilinear elements updating infrequently (<= 1-2 Hz) | **Yes** (bake in screen coordinates) | Internal SRAM (if small) or PSRAM | Avoids per-frame inverse-matrix resampling when overlays cross over them. *(Axis-aligned opaque RGB565 `BlitTransform` / `BlitNineSlice` with positive scale, `opacity == 255`, `EdgeMode::kClamp`, `kSrcOver`/`kSrc`, and no active mask/dither already uses the built-in `DrawAxisAlignedRgb565Surface` fixed-point fast path; scaled `AlphaMaskTransform` does not.)* |
| Continuous-corner (squircle) cards, pills, and asymmetric bubble caps | **Corners only** (`kAlpha8` quadrants) | Internal SRAM | Bake the 4 small corner quadrants (and optional keyline) on quantized `(reach, border, shape_q)` changes, bump `content_version`, and draw via integer `Matrix2D::Translate` (`DrawTranslatedSurface`) while filling straight interiors live with `FillRect`. Never cache entire solid cards or scale one oversized `Alpha8` corner mask per frame. |
| Solid or translucent flat rectangles, circular-arc pills, simple borders, flat backgrounds | **No** | Render live in SRAM strips | Built-in solid-span, bit-exact RGB565 alpha row-blend, and translucent `RoundRect` fastpaths beat external RAM read bandwidth and save memory. |
| Elements changing every frame (live waveforms, animated progress, moving cursors) | **No** | Render live in SRAM strips | Cache misses every frame and adds extra write traffic. |
| Decoded photos (`PNG`/`JPEG`/`QOI`) and `GifPlayer` canvases | **Yes** | External PSRAM (`kPsramPreferred`) | Decoding is orders of magnitude heavier than blitting; bump `content_version` only when the frame changes. |

### Cache Invalidation Hygiene

Key every cache on all inputs that affect its pixels: data value, dimensions, theme colors, scale/rotation, and target `PixelFormat`. When pixel-exact parity with live rendering matters (e.g. cached region overlapping a live transition), bake the offscreen surface aligned to the same screen coordinate grid.

### Sharing large buffers across phases

Draw a timeline of the last reader and next writer before sharing storage across modes. For example, a closing panel may still sample a snapshot while a camera or media pipeline starts, and a stopped producer may still have a frame on loan to the UI. Budget for that overlap, including any DMA in flight.

- If phases rarely overlap, use a fixed pool of compatible surfaces and release each slot only after its last reader finishes. If all slots are busy, defer acquisition or fall back to a cheaper preview with an explicit budget.
- Replay close → immediate reopen while holding the last frame. Verify that its pixels stay intact, stale callbacks cannot overwrite the new session's image, and slots become reusable after release. For display pages, also check [scanout ownership](hardware/rgb-dsi-video.md#2-double-buffered-scanout).

### Oversized Glyphs & Large Clock Digits (TTF Atlas Anti-Pattern)

`TtfGlyphCache` uses fixed-size cells intentionally for zero fragmentation, O(1) slot addressing, and deterministic LRU eviction. Do **not** inflate a body-text TTF atlas's cell dimensions (e.g. from `52×52` to `192×192`) just to render a few oversized digits (`"22:59"` on a screensaver or large gauge readout), and do not expect a single mixed-size atlas:

1. **Few static large characters (e.g. `"0-9:"`)**: Bake a 4-bit `BitmapFont` or `AlphaMaskAsset` with `tools/asset_baker/bake_font.py` (smallest RAM footprint and fastest blitting), or render directly via `TtfFont::BuildGlyphPath` (`MCUI_RENDER_VECTOR`) with zero atlas memory.
2. **Dynamic oversized TTF text**: Bind a second dedicated small-slot `TtfGlyphCache` (e.g. 16–32 slots) only while that screen is active, sharing the same `TtfScratch`.
3. **Diagnose failures before resizing scratch**: Inspect `SoftwareRasterizer::LastTtfDiag()`—if `last_failure == TtfFailureReason::kGlyphExceedsCell`, enlarging `TtfScratch` will never fix it.

## 4. Tuning `DirtyConfig` & Strip Geometry

- **Strip height**: Too short (e.g. 4-8 rows) increases command replay and bus window setup overhead; too tall wastes internal SRAM without proportional speedups once DMA setup overhead is amortized (16-48 rows is the typical sweet spot on 240-480 px panels).
- **`full_frame_threshold_percent`**: Defaults to `65%`. On large displays with multi-card or multi-region updates (e.g. 65-80% total dirty area), this default can silently promote partial updates into unnecessary full-frame redraws and copies. Audit `stats.full_frame` counts alongside `dirty_pixel_ratio` first; raise the threshold (e.g. to `80-85%`) when partial raster + copy beats full-frame cost, and separate static vs dynamic layers if dirty ratios stay high.
- **`merge_overhead_px`**: Increase if your bus has high per-window command overhead; decrease if pixel transfer/raster cost dominates.
