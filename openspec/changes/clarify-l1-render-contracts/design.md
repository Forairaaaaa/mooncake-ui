# Design: Clarify L1 Render Contracts

## Files to Modify

- `docs/L1_ARCHITECTURE.md`
- `docs/api/render-core.md`
- `docs/api/render-extensions.md`
- `docs/api/backends.md`
- `skills/mooncake-ui/references/api/{render-core,render-extensions,backends}.md` (synced via `python3 tools/sync_skill_refs.py`)

## Technical Approach

1. **`kPartialStrip` + `IMaskSpanProvider` contract**:
   - In `docs/L1_ARCHITECTURE.md` (§3.3), `docs/api/render-core.md` (`IMaskSpanProvider` / `kPartialStrip`), and `docs/api/backends.md` (`M5GfxBackend`), state clearly that `IMaskSpanProvider` targets physically invisible regions (such as circular displays), out-of-mask pixels in reused strip buffers are undefined, `M5GfxBackend` submits full strip rectangles for DMA throughput, and rectangular panels needing software clipping should use `Alpha8` masks or per-span `Present`.
2. **GIF direct-write vs. opt-in atomic commit**:
   - In `docs/L1_ARCHITECTURE.md` (§4 GIF table row) and `docs/api/render-extensions.md` (`GifDecoder` / `GifPlayerOptions`), clarify that two-phase atomic commit (`staging` + `CommitStaged`) is enabled only when `disposal_backup` is bound (`GifPlayerOptions::enable_disposal_backup = true`); default (`false`) streams scanlines directly to the canvas to save RAM on constrained MCUs.
3. **TTF `kIdle` diagnostic lifecycle**:
   - In `docs/L1_ARCHITECTURE.md` (§4 TTF table row) and `docs/api/render-extensions.md` (`LastTtfDiag` / `LastTtfDroppedGlyphs`), note that diagnostics reflect the most recent `PrepareFrame` execution and are unchanged on `RenderStatus::kIdle` frames.
4. **Skill reference sync**:
   - Run `python3 tools/sync_skill_refs.py` and verify `python3 tools/sync_skill_refs.py --check` passes cleanly.

## Constraints

- Do not modify any C++ headers or `.cc` files.
- Do not modify `docs/api/render-memory.md` (reserved for `harden-l1-render-aliasing-and-ttf-lru` so parallel changes stay conflict-free).
