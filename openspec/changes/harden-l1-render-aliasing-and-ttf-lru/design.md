# Design: Harden L1 Render Aliasing, Stream Safety, and Two-Phase TTF LRU

## Files to Modify

- `include/mooncake_ui/render/stream.h`
- `include/mooncake_ui/render/software_rasterizer.h` (only if a private helper declaration is needed for Pass 1 pinning)
- `src/render/compositor.cc`
- `src/render/software_rasterizer.cc`
- `src/render/ttf_font.cc`
- `src/render/canvas.cc`
- `docs/api/render-memory.md` (signature line for `MemoryReadStream::AsStream`) + `skills/mooncake-ui/references/api/render-memory.md` via `python3 tools/sync_skill_refs.py`
- `tests/unit/test_compositor.cc`
- `tests/unit/test_ttf.cc`
- `tests/unit/test_codecs.cc` (or a compile-time `requires` check for `MemoryReadStream::AsStream`)

## Technical Approach

### 1. `BitmapFont` Aliasing (`src/render/compositor.cc`)
In `SourceOverlaps(const DrawCmd& cmd, ByteRange bytes)` for `CmdType::kText`:
- When `const BitmapFont* font = cmd.payload.text.font; font != nullptr`:
  - Check `bytes.Overlaps(RawBytes(font, sizeof(BitmapFont)))`.
  - Compute `glyph_table_bytes` via `CheckedMulSize(font->glyph_count, sizeof(Glyph), glyph_table_bytes)` (from `allocator.h` or overflow-safe guard); if `font->glyphs != nullptr` and `font->glyph_count > 0`, check `bytes.Overlaps(RawBytes(font->glyphs, glyph_table_bytes))` (treat multiplication overflow as overlapping/invalid).
- Keep existing `SourceBytes(cmd)` check on `font->bitmap_data` and external text buffer check intact.

### 2. Partial Overlap Detection in `Compositor::RenderFrameImpl` (`src/render/compositor.cc`)
- Replace `prev_.Data() == curr.Data()` with a helper `ListsOverlap(const DisplayList& a, const DisplayList& b)` that checks `RawBytes(a.Data(), a.Capacity() * sizeof(DrawCmd)).Overlaps(RawBytes(b.Data(), b.Capacity() * sizeof(DrawCmd)))` (guarding `Data() != nullptr && Capacity() > 0` and overflow).
- Check whether `DisplayList` exposes its optional index table pointer/capacity; if not exposed publicly, also check `prev_cmd_index_slots` if accessible, or note in implementation if `DisplayList` index storage is private and unreachable across two lists without extra accessor (do not add unnecessary public APIs).
- When `aliases_history` is true, keep the existing invalidation path: `dirty_tracker_.InvalidateAll()`, skip `prev_.Swap(*swap_list)`, and call `InvalidateAll()` instead of `prev_.CopyFrom(curr)` when overlapping.

### 3. `MemoryReadStream::AsStream` Lvalue Qualification (`include/mooncake_ui/render/stream.h`)
```cpp
ReadStream AsStream(bool allow_seek = true) & { ... }
ReadStream AsStream(bool allow_seek = true) && = delete;
```
- Verify with a `static_assert` / C++20 `requires` concept in unit tests that `MemoryReadStream&` satisfies `.AsStream()` and `MemoryReadStream&&` does not.

### 4. Two-Phase TTF Frame-Pinned LRU (`src/render/software_rasterizer.cc`, `src/render/ttf_font.cc`)
- In `SoftwareRasterizer::PrepareFrame`, once the first visible `kTtfText` command validates `ttf_cache_` / `ttf_scratch_` and calls `ttf_cache_->BeginFrame()`:
  - **Pass 1**: Iterate all visible `kTtfText` commands in `list` (`i` from first visible to `list.Count()`), calling a zero-heap helper `PinCachedTtfGlyphs(cmd)` that walks `TtfGlyphRun::NextGlyph(...)` and for each `cache.Find(...) != nullptr`, sets `slot.pinned = true; slot.last_used_frame = cache.frame_counter_;`.
  - **Pass 2**: Iterate all visible `kTtfText` commands and run `PrepareTtfText(cmd)` to rasterize misses and evict only unpinned slots.
- Preserve exact failure diagnostics (`RecordMissingTtfResources`, `kInvalidCommand`, `TtfOverflowPolicy::kSkipGlyph` vs `kStrictFail`) and zero implicit heap allocation (`libmcui_render.a` stays at 0 heap symbols).

### 5. `FrameArena` Checkpoint Rollback in `Canvas::Text` (`src/render/canvas.cc`)
- Before calling `CopyText(...)` in both `Canvas::Text` overloads, capture `const auto checkpoint = arena_ != nullptr ? arena_->Checkpoint() : FrameArena::Checkpoint{};` (verify exact `FrameArena::Checkpoint()` / `Rollback()` API in `frame_arena.h`).
- If the overload returns `false` (empty ink, empty bounds, or `PushCommand(cmd)` failure), invoke `arena_->Rollback(checkpoint)`.

## Constraints

- Zero implicit heap allocations in `mcui::render`.
- Zero new warnings under `-Wall -Wextra -fno-exceptions -fno-rtti`.
- Minimal invariant-only comments outside `examples/`.
