# Proposal: Harden L1 Render Aliasing, Stream Safety, and Two-Phase TTF LRU

## Why

A horizontal audit of `mcui::render` identified four concrete correctness and safety defects on the `v0.1.1` baseline:

1. `RenderToSurface` and `EffectsPlan::ScratchOverlapsSources` check `BitmapFont::bitmap_data` and external text buffers for memory aliasing, but omit the `BitmapFont` descriptor and its `glyphs[0..glyph_count)` table, allowing `clear=true` offscreen targets or effects scratch to corrupt active font metadata before replay.
2. `Compositor::RenderFrameSwap` / `RenderFrameImpl` only checks `prev_.Data() == curr.Data()` for history aliasing; partially overlapping command buffers with different base addresses bypass invalidation, causing stale screen artifacts and overlapping `CopyFrom` UB.
3. `MemoryReadStream::AsStream()` can be invoked on an rvalue temporary, leaving `ReadStream::user_data` dangling at the end of the full-expression.
4. `SoftwareRasterizer::PrepareFrame` runs a single pass over `kTtfText` commands, pinning hits and evicting unpinned slots interleaved; an earlier miss (`C`) can evict a cached glyph (`A`) needed later in the same frame, violating the documented two-phase frame-pinned LRU contract.
5. Failed long `Canvas::Text` recordings (duplicate ID, full list, or empty bitmap ink) retain their `FrameArena` copy until `Reset()`, leaking per-frame arena budget.

## What Changes

- Expand `SourceOverlaps` in `src/render/compositor.cc` to check `BitmapFont` and `glyphs[0..glyph_count)` with overflow-safe size math.
- Replace base-pointer equality in `Compositor::RenderFrameImpl` with full storage `ByteRange::Overlaps` checks for command storage (and index tables when present).
- Lvalue-qualify `MemoryReadStream::AsStream(bool allow_seek = true) &` and explicitly delete the rvalue overload `AsStream(bool = true) && = delete` in `include/mooncake_ui/render/stream.h` (and sync `docs/api/render-memory.md`).
- Implement true two-phase TTF preparation in `SoftwareRasterizer::PrepareFrame`: Pass 1 pins all existing cache hits across visible `kTtfText` commands; Pass 2 rasterizes misses and evicts only unpinned slots.
- Roll back `FrameArena` checkpoint in `Canvas::Text` when command emission fails after copying a long string.

## Capabilities

### New Capabilities

- `l1-render`: Core L1 rendering safety invariants covering aliasing rejection, swap-buffer overlap defense, `MemoryReadStream` lifetime safety, two-phase frame-pinned TTF glyph caching, and atomic `FrameArena` text rollback.

## Impact & Non-Goals

- **Public API impact**: Tightens `MemoryReadStream::AsStream` to lvalue-only (existing repo call sites already use named lvalues). No `sizeof(DrawCmd)` or ABI layout changes.
- **Non-Goals**: Does not alter `kPartialStrip` + `IMaskSpanProvider` backend behavior (handled as a contract clarification in `clarify-l1-render-contracts`), does not touch `mcui::core` or `mcui::kit`, and does not change `text_layout.cc` `int16_t` extreme-coordinate edge behavior.
