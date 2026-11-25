# Host Simulation & Hardware-in-the-Loop (HIL) Testing

Validate layout, dirty-rect correctness, and visual polish on the host before flashing hardware. Run a tight two-stage loop: **Host Simulation (seconds) -> Deterministic On-Device Profiling (minutes)**.

## 1. Zero-Dependency Headless Verification (Host)

Build and run native tests on macOS/Linux with no MCU toolchain required:

```sh
cmake --preset headless
cmake --build --preset headless
ctest --preset headless --output-on-failure
```

### Mandatory Headless Checks Before Flashing

1. **Incremental vs full-frame pixel equivalence**: Replay scripted input sequences through `Compositor` in your target `RenderMode` and `PixelFormat` (including `kRgb565Swapped` if your hardware uses SPI/QSPI), asserting that every incremental frame matches a forced `InvalidateAll()` full-frame render bit-for-bit.
2. **Idle zero-commit verification**: After all animations settle (`!HasActiveAnimations()`), step additional frames and assert `stats.status == RenderStatus::kIdle` with zero additional `Present()` calls.
3. **Visual & dirty-rect inspection**: Export diagnostics from `HeadlessBackend`:
   - `backend.SavePng("frame.png")` for visual review and external design critique.
   - `backend.SaveDirtyOverlayPng("dirty.png")` to verify only genuinely modified regions repaint.
   - `backend.ExportStatsJson(stats)` to audit `dirty_rect_count`, `dirty_pixels`, `replayed_pixels`, and `culled_cmds`.
4. **Feature-flag build hygiene**: Verify clean zero-warning compilation under the exact subset of L1 optional flags (`VECTOR`, `EFFECTS`, `TTF`, `CODEC_*`) enabled by your product.

## 2. Interactive Browser Iteration (`WasmBackend`)

Use the repository-local Emscripten preset to iterate quickly on layouts, touch/key/encoder flows, and bezel masks in a browser:

```sh
./tools/setup_emsdk.sh
source .tools/emsdk/emsdk_env.sh
cmake --preset wasm
cmake --build --preset wasm
python3 -m http.server 8080 -d build/wasm
```

- Inspect live dirty-rect overlays and custom device bezels (rectangular, wide, or circular) without waiting for flash cycles.
- Wire `WasmBackend::Channels()` (`ChannelBus`) and `window.__mcui` hooks to drive automated browser screenshot tests and state transitions.

## 3. Deterministic Hardware-in-the-Loop (HIL) Profiling

Manual touch or encoder gestures are non-repeatable and hide regressions. For reliable on-device benchmarking:

1. **Inject deterministic input scripts**: Add an optional diagnostic mode that feeds a fixed timestamped sequence of `InputEvent`s (warm-up -> active interaction -> release/coast -> settled idle) into the real firmware UI.
2. **Emit structured per-frame telemetry**: Log one compact CSV or JSON line per submitted frame over serial:
   - `total_us`, `render_us`, `present_wait_us`, `end_frame_us`
   - `commit_interval_us` (actual wall-clock interval between consecutive commits)
   - `dirty_pixels`, `replayed_pixels`, `present_calls`, `sent_pixels`
   - `free_internal_sram`, `free_external_ram`
   - Optional framebuffer/strip CRC (disable during timing runs or subtract measured CRC overhead)
3. **Aggregate P50 and P95 by phase**: Parse logs on the host, separating active interaction, inertial coast, and settled idle phases, and excluding cross-phase boundary intervals.
4. **Run same-binary A/B tests**: Compare candidate optimizations on the same board under identical compiler flags (`-O2`), bus clocks, and input scripts before keeping any complexity.
5. **Live visual sign-off**: Pixel CRCs validate buffer contents, not scanout synchronization. Always verify tearing, flicker, hardware `offset_x/y` alignment, and screen handoffs visually on the real display.
