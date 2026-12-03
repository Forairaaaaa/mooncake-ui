# Proposal: Clarify L1 Render Contracts for Strip Row Masks, GIF Commit Modes, and Idle TTF Diagnostics

## Why

The L1 horizontal audit identified three documentation/contract gaps where implementation trade-offs are intentional (to protect embedded DMA FPS and no-PSRAM RAM budgets) but are underspecified or overstated in architecture and API docs:

1. **`kPartialStrip` + `IMaskSpanProvider` out-of-mask pixels**: Under `kPartialStrip`, rasterization skips pixels outside `RowSpan(y)` in reused strip buffers, leaving prior tile data outside the mask. Rectangular backends such as `M5GfxBackend` present the full strip rectangle via DMA for maximum throughput. The contract must state explicitly that `IMaskSpanProvider` is intended for physically invisible display regions (e.g., circular-panel corners), out-of-mask strip pixels are undefined, and rectangular screens needing software clipping should use `Alpha8` masks or clip per-span in custom backends.
2. **GIF direct-write vs. opt-in atomic commit**: `docs/L1_ARCHITECTURE.md` currently implies unconditional two-phase atomic commit for `GifDecoder` / `GifPlayer`, whereas staging (`CommitStaged`) is only active when `disposal_backup` / `enable_disposal_backup = true` is provided (default `false` writes scanlines directly to save >2x RAM on no-PSRAM MCUs).
3. **`LastTtfDiag()` / `LastTtfDroppedGlyphs()` on `RenderStatus::kIdle`**: Idle frames skip `PrepareFrame`, so TTF diagnostics retain the values from the most recent `PrepareFrame` call rather than resetting on idle frames.

## What Changes

- Update `docs/L1_ARCHITECTURE.md`, `docs/api/render-core.md`, `docs/api/render-extensions.md`, and `docs/api/backends.md` to document all three contracts accurately.
- Run `python3 tools/sync_skill_refs.py` to keep `skills/mooncake-ui/references/api/` in sync.

## Capabilities

### New Capabilities

- `l1-render-docs`: Documented L1 rendering and backend contracts for strip row-mask ownership, GIF direct vs. atomic commit modes, and TTF diagnostic sampling lifecycle.

## Impact & Non-Goals

- **Public API / Runtime impact**: Documentation only; zero C++ code or runtime behavior changes.
- **Non-Goals**: Does not change `M5GfxBackend` DMA presentation path, does not flip `GifPlayerOptions::enable_disposal_backup` default, and does not touch `docs/api/render-memory.md` (owned by `harden-l1-render-aliasing-and-ttf-lru`).
