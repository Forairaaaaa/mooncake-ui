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

## 2. Standalone Host Simulators & Benchmarks (`examples/platforms/`)

The repository ships decoupled `examples/apps/ × examples/platforms/` hosts you can reuse directly as simulation, pixel-verification, and benchmark harnesses:

- **Headless CLI host + pixel gate (`examples/platforms/headless/`)**: Zero external dependencies; runs `IExampleApp` apps (including `l1_benchmark`) with `--verify-pixels` (bit-exact incremental vs forced-full `RenderToSurface` check on every frame), `--save-png`, and `--json`, plus `mcui_l1_microbench` for `N = 16..1024` `DisplayList` Record / O(1) Swap / `DirtyTracker` Diff scaling.
- **Desktop SDL2 & GPU hosts (`examples/platforms/sdl/`, `examples/platforms/sdl_gles/`, `examples/platforms/linux_drm_gles/`)**: `sdl/` provides a CPU desktop window with `--width`/`--height` overrides; `sdl_gles/` (OpenGL 3.3 Core) and `linux_drm_gles/` (Linux DRM/KMS + GBM + EGL + GLES 3.0) replay the same `DisplayList` directly on GPU with offscreen capture and Effects pixel self-tests.
- **Browser WebAssembly workbench (`examples/platforms/wasm/`)**: Built with `emcmake` (`./tools/setup_emsdk.sh` + `source .tools/emsdk/emsdk_env.sh` if Emscripten is not installed globally) and served via `python3 -m http.server --directory build/examples/wasm 8000` (see `examples/platforms/wasm/README.md`). Defaults to `MCUI_EXAMPLE_APP=all` with a sidebar switcher, draggable viewport dimensions and corner radius, and live WebGL 2.0 GPU (`GlesRenderer`) / CPU (`WasmBackend`) toggling.
- **Emscripten 4+ ES module (`-sMODULARIZE=1 -sEXPORT_ES6=1`)**: Explicitly export `HEAPU8` (`-sEXPORTED_RUNTIME_METHODS=UTF8ToString,HEAPU8`) when JS reads `WasmBackend` RGBA pixels directly, and re-read `module.HEAPU8` on every frame draw if `-sALLOW_MEMORY_GROWTH=1` is enabled (cached typed-array views detach when WASM memory grows).

### Cross-Framework Migration Verification (e.g. LVGL -> MooncakeUI)

- **Convert font sizes accurately**: MooncakeUI TTF `size_px` measures `ascent - descent`, whereas LVGL TinyTTF and CSS use `em` height. Use `TtfFont::PixelHeightForEm(em_px)` instead of visual guessing, and position baseline-aligned text at `origin.y = target_baseline_y - font.Metrics(size_px).ascent`.
- **Audit side-by-side screenshots**: Export old and new frames at identical resolutions across light/dark themes and portrait/landscape orientations, checking actual rendered text pixel height, line spacing, container heights, and clipping boundaries.
- **Isolate deterministic vs stochastic scenes**: Lock RNG seeds or separate randomized animation scenes from pixel-hash regression gates, and track `dirty_pixels` alongside pixel hashes to catch hidden over-invalidation regressions.

## 3. Deterministic Hardware-in-the-Loop (HIL) Profiling

Manual touch or encoder gestures are non-repeatable and hide regressions. For reliable on-device benchmarking:

1. **Inject deterministic input scripts**: Add an optional diagnostic mode that feeds a fixed timestamped sequence of `InputEvent`s (warm-up -> active interaction -> release/coast -> settled idle) into the real firmware UI.
2. **Emit structured per-frame telemetry**: Log one compact CSV or JSON line per submitted frame over serial:
   - `total_us`, `render_us`, `present_wait_us`, `end_frame_us`
   - `commit_interval_us` (actual wall-clock interval between consecutive commits)
   - On video-mode RGB/MIPI-DSI displays: also log panel `scanout` completion rate (Hz) and `work_max` (single-frame peak of UI + compose + copy) alongside the input polling period so you can separate scanout cadence, input sampling rate, and frame-work overrun.
   - `dirty_pixels`, `replayed_pixels`, `present_calls`, `sent_pixels`
   - `free_internal_sram`, `free_external_ram`, and task stack high-water mark (e.g. FreeRTOS `uxTaskGetStackHighWaterMark()`) to catch stack-frame regressions on 8–10 KiB UI tasks during library upgrades
   - Optional framebuffer/strip CRC (disable during timing runs or subtract measured CRC overhead)
3. **Aggregate P50 and P95 by phase**: Parse logs on the host, separating active interaction, inertial coast, and settled idle phases, and excluding cross-phase boundary intervals.
4. **Run same-binary A/B tests**: Compare candidate optimizations on the same board under identical compiler flags (`-O2`), bus clocks, and input scripts before keeping any complexity.
5. **Live visual sign-off**: Pixel CRCs validate buffer contents, not scanout synchronization. Always verify tearing, flicker, hardware `offset_x/y` alignment, and screen handoffs visually on the real display.
