# l1-render-docs Specification

## Purpose

Defines documented L1 (`mcui::render`) and backend contracts for strip row masks, GIF commit modes, and TTF diagnostic lifecycles.

## Requirements

### Requirement: Strip-mode row-mask pixel ownership is explicitly documented
Architecture and API documentation SHALL state that `IMaskSpanProvider` is intended to skip rasterization in physically invisible display regions (such as circular-panel corners), that pixels outside `RowSpan(y)` in reused `kPartialStrip` buffers have undefined contents, and that rectangular panels requiring software clipping should use `Alpha8` masking or clip per-span in their `IDisplayBackend::Present` implementation.

#### Scenario: Developer checks IMaskSpanProvider and M5GfxBackend contract
- **WHEN** a developer reads `docs/L1_ARCHITECTURE.md`, `docs/api/render-core.md`, or `docs/api/backends.md`
- **THEN** the documentation explicitly states the `kPartialStrip` out-of-mask undefined-pixel contract and `M5GfxBackend` whole-tile DMA behavior

### Requirement: GIF direct-write and opt-in atomic-commit modes are distinguished
Architecture and API documentation SHALL distinguish between the default low-RAM direct-write GIF decode path (`disposal_backup` omitted / `enable_disposal_backup = false`) and the opt-in two-phase atomic-commit path (`disposal_backup` provided / `enable_disposal_backup = true`).

#### Scenario: Developer configures GifDecoder or GifPlayer
- **WHEN** a developer reads `docs/L1_ARCHITECTURE.md` or `docs/api/render-extensions.md`
- **THEN** the documentation clearly notes that two-phase atomic commit against partial frames requires `disposal_backup` / `enable_disposal_backup = true`, while the default mode streams directly to the canvas to minimize RAM

### Requirement: TTF diagnostic lifecycle across kIdle frames is documented
Architecture and API documentation SHALL state that `SoftwareRasterizer::LastTtfDiag()` and `LastTtfDroppedGlyphs()` reflect the most recent `PrepareFrame` call and are not reset on `RenderStatus::kIdle` frames.

#### Scenario: Caller collects per-frame TTF drop statistics
- **WHEN** a developer reads `docs/L1_ARCHITECTURE.md` or `docs/api/render-extensions.md`
- **THEN** the documentation advises sampling TTF diagnostics only when `FrameStats::status == RenderStatus::kOk` (when `PrepareFrame` ran)
