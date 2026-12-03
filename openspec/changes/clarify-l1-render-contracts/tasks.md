# Tasks

- [ ] 1.1 Document the `kPartialStrip` + `IMaskSpanProvider` out-of-mask pixel contract and `M5GfxBackend` whole-tile DMA behavior in `docs/L1_ARCHITECTURE.md`, `docs/api/render-core.md`, and `docs/api/backends.md`.
- [ ] 1.2 Clarify GIF default direct-write mode vs. opt-in `disposal_backup` (`enable_disposal_backup = true`) two-phase atomic-commit mode in `docs/L1_ARCHITECTURE.md` and `docs/api/render-extensions.md`.
- [ ] 1.3 Document that `LastTtfDiag()` and `LastTtfDroppedGlyphs()` reflect the most recent `PrepareFrame` call and are not reset on `RenderStatus::kIdle` frames in `docs/L1_ARCHITECTURE.md` and `docs/api/render-extensions.md`.
- [ ] 2.1 Run `python3 tools/sync_skill_refs.py` and verify `python3 tools/sync_skill_refs.py --check` and `git diff --check` pass cleanly.
