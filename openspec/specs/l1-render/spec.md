# l1-render Specification

## Purpose

Defines core L1 (`mcui::render`) safety, aliasing, stream lifetime, TTF glyph cache, and `FrameArena` invariants.

## Requirements

### Requirement: Offscreen and scratch alias checks cover BitmapFont metadata
The compositor SHALL reject any `RenderToSurface` target or `EffectsScratch` buffer that overlaps a referenced `BitmapFont` struct or its `glyphs[0..glyph_count)` table before clearing or writing pixels.

#### Scenario: Offscreen target overlaps BitmapFont descriptor or glyph table
- **WHEN** `RenderToSurface` is called with a `DisplayList` containing a `kText` command whose `BitmapFont` struct or `glyphs` array overlaps `target.ByteSpan()`
- **THEN** `RenderToSurface` returns `RenderStatus::kInvalidConfig` without modifying `target`

#### Scenario: Overflow-safe glyph table byte span
- **WHEN** `font->glyph_count * sizeof(Glyph)` would overflow `std::size_t` or `font->glyphs == nullptr` with non-zero count
- **THEN** alias checking does not invoke undefined behavior or wrap around

### Requirement: Compositor detects partially overlapping history and current DisplayList buffers
`Compositor::RenderFrame` and `Compositor::RenderFrameSwap` SHALL treat any partial byte-range overlap between `prev_` and `curr` command storage (or optional index tables) as history aliasing, invalidating full-frame dirty state and preventing `Swap` or overlapping `CopyFrom`.

#### Scenario: Partially overlapping DisplayList buffers in RenderFrameSwap
- **WHEN** `prev_` uses `[buf, buf + N)` and `curr` uses `[buf + 1, buf + 1 + M)` with `prev_.Data() != curr.Data()`
- **THEN** `RenderFrameSwap` invalidates the full frame instead of returning `RenderStatus::kIdle` with stale pixels, does not swap overlapping buffers, and invalidates history cleanly

### Requirement: MemoryReadStream prevents dangling ReadStream from rvalue temporaries
`MemoryReadStream::AsStream` SHALL only be callable on lvalue instances, rejecting rvalue calls at compile time.

#### Scenario: Lvalue call succeeds and rvalue call is rejected
- **WHEN** code calls `mem.AsStream()` on a named `MemoryReadStream` lvalue
- **THEN** compilation succeeds and returns a valid `ReadStream`
- **WHEN** code attempts `MemoryReadStream{data, size}.AsStream()` on a temporary rvalue
- **THEN** compilation fails due to the deleted rvalue overload

### Requirement: Two-phase frame-pinned TTF glyph cache preparation
`SoftwareRasterizer::PrepareFrame` SHALL pin all already-cached glyphs needed by visible `kTtfText` commands in the current frame before evicting any slot for cache misses, with zero implicit heap allocation.

#### Scenario: Earlier cache miss does not evict a cached glyph needed later in the same frame
- **WHEN** a 2-slot `TtfGlyphCache` holds glyphs `A` (older) and `B` (newer) and the next frame draws visible `kTtfText` commands requiring `C` followed by `A`
- **THEN** Pass 1 pins `A` before Pass 2 rasterizes `C`, so `C` evicts `B` instead of `A`, and `A` is reused without re-rasterization

### Requirement: Failed long Canvas::Text recording rolls back FrameArena
`Canvas::Text` overloads that copy strings longer than 24 bytes into `FrameArena` SHALL roll back the arena allocation if command recording fails.

#### Scenario: Duplicate ID or empty bitmap ink rewinds arena usage
- **WHEN** `Canvas::Text` copies a string longer than 24 bytes into `FrameArena` and then returns `false` due to duplicate ID, full `DisplayList`, or zero drawable bitmap glyphs
- **THEN** `FrameArena::UsedBytes()` returns to its pre-call value
