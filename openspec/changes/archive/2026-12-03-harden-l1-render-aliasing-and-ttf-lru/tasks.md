# Tasks

- [x] 1.1 Expand `SourceOverlaps` in `src/render/compositor.cc` to check `BitmapFont` descriptor and `glyphs[0..glyph_count)` with overflow-safe size math.
- [x] 1.2 Replace pointer-equality check in `Compositor::RenderFrameImpl` (`src/render/compositor.cc`) with full `ByteRange::Overlaps` storage overlap detection and prevent overlapping `CopyFrom`/`Swap`.
- [x] 1.3 Lvalue-qualify `MemoryReadStream::AsStream(bool allow_seek = true) &` and delete `&&` overload in `include/mooncake_ui/render/stream.h`; update `docs/api/render-memory.md` and run `python3 tools/sync_skill_refs.py`.
- [x] 1.4 Implement two-phase TTF preparation (Pass 1 pin hits across all visible `kTtfText` commands, Pass 2 rasterize misses and evict unpinned) in `src/render/software_rasterizer.cc`, `src/render/ttf_font.cc` (and private declaration in `include/mooncake_ui/render/software_rasterizer.h` if needed).
- [x] 1.5 Add `FrameArena` checkpoint/rollback on failed long `Canvas::Text` recordings in `src/render/canvas.cc`.
- [x] 2.1 Add unit tests covering: `RenderToSurface` aliasing `BitmapFont`/`glyphs[]`, `RenderFrameSwap` partially overlapping command buffers, `MemoryReadStream` lvalue-only `requires` check, 2-slot TTF LRU `A,B -> C,A` pinning without re-rasterizing `A`, and `Canvas::Text` `FrameArena` rollback on failure.
- [x] 2.2 Run zero-warning `headless` and `headless-all` CMake builds, all affected `tests/unit/` suites, `python3 tools/sync_skill_refs.py --check`, and `python3 tools/check_gates.py`.
