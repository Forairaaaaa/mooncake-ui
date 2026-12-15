# Host simulation and hardware verification

Choose the check that exercises the code you changed. Run the commands below from a
MooncakeUI source checkout. In an application repository, use its own simulator or link
the same UI sources into a host test as described in [host integration](architecture-and-layering.md).

## 1. Library tests

```sh
cmake --preset headless
cmake --build --preset headless --parallel
ctest --preset headless --output-on-failure
```

Use `headless-all` in all three commands to include all seven rendering extensions.
Both presets enable core and kit. For a reduced build, use a separate build directory and
the [layer flags](api/index.md). CTest runs the library tests. It does not build the example CLI.

## 2. Capture a repository example

This self-contained benchmark exercises CPU rendering without downloaded assets.

```sh
cmake -S examples/platforms/headless -B build/skill-bench -DMCUI_EXAMPLE_APP=l1_benchmark
cmake --build build/skill-bench --target mcui_example_headless --parallel 8
build/skill-bench/mcui_example_headless --width 320 --height 240 --frames 670 \
  --strip-rows 16 --verify-pixels --save-png build/skill-bench/frame.png \
  --save-dirty-png build/skill-bench/dirty.png --json build/skill-bench/report.json
cat build/skill-bench/report.json
```

- Check the exit code, `status`, `pixel_verify_enabled`, `frames_executed` and `pixel_mismatches`.
  Zero mismatches is meaningful only when verification ran and the intended scene rendered.
- The PNG shows the final image. The overlay shows the last presentation, even after idle ticks. The JSON
  totals cover the entire run. Use different `--frames` values and output paths to sample motion.
- Omit `--strip-rows` for direct mode. Add `--round` for an elliptical mask and `--swapped`
  for swapped RGB565 when those match the target.
- To inspect another supported example, change `MCUI_EXAMPLE_APP` at configure time and rebuild.
  Use a separate directory per app. For examples with optional downloads,
  `-DMCUI_EXAMPLE_FETCH_ASSETS=OFF` uses fallback assets. Verify final typography and artwork
  with the intended assets.

## 3. Verify application frames

For a CMake subproject, enable `MCUI_BUILD_HEADLESS` before `add_subdirectory` and link
`mcui_headless` as in the [host example](architecture-and-layering.md). Keep the compositor
and its history alive across frames. Run the actual view with fixed inputs, timestamps and
seeds. Cover movement across strip boundaries, removal, interruption and settling as relevant.

1. Record once. Before `RenderFrameSwap` consumes the list, replay it with `RenderToSurface`
   into an independent full-size reference surface. Match the clear color, format, mask and
   enabled features. Check both render statuses. Compare visible pixels row by row against
   `backend.Framebuffer()` after submission, accounting for reference stride.
2. For an unchanged scene with valid history and no pending damage, expect `kIdle` and an
   unchanged `PresentCallCount()`. A host that skips recording altogether has no new frame stats.
3. Check the return values of `SavePng` and `SaveDirtyOverlayPng`. For per-frame diagnostics use
   `backend.ExportStatsJson(stats, canvas.IgnoredTransformCount())`. Inspect command counts,
   dirty area, replayed pixels and unexpected full redraws. Pixel parity alone cannot detect
   a control omitted from both renders.

### Interactive and GPU testing

For the browser workbench, use the checkout's local SDK. Run `./tools/setup_emsdk.sh` if needed.
The root `wasm` preset builds the library. The interactive host has a separate build.

```sh
source .tools/emsdk/emsdk_env.sh
emcmake cmake -S examples/platforms/wasm -B build/examples/wasm -DCMAKE_BUILD_TYPE=Release
cmake --build build/examples/wasm --parallel
python3 -m http.server --bind 127.0.0.1 --directory build/examples/wasm 8000
```

Open `http://127.0.0.1:8000/`, choose the app, set the viewport and compare CPU and WebGL 2.
Confirm the active renderer after fallback. For a custom JS host with memory growth, export
`HEAPU8` and reacquire the view after growth. For native GPU checks, see the checkout's
`examples/platforms/sdl_gles/` or `examples/platforms/linux_drm_gles/` and the
[renderer contract](api/backends.md).

### Cross-Framework Migration Verification (e.g. LVGL -> MooncakeUI)

- **Convert font sizes accurately**: MooncakeUI TTF `size_px` measures `ascent - descent`, whereas LVGL TinyTTF and CSS use `em` height. Use `TtfFont::PixelHeightForEm(em_px)` instead of visual guessing, and position baseline-aligned text at `origin.y = target_baseline_y - font.Metrics(size_px).ascent`.
- **Audit side-by-side screenshots**: Export old and new frames at identical resolutions across light/dark themes and portrait/landscape orientations, checking actual rendered text pixel height, line spacing, container heights, and clipping boundaries.
- **Isolate deterministic vs stochastic scenes**: Lock RNG seeds or separate randomized animation scenes from pixel-hash regression gates, and track `dirty_pixels` alongside pixel hashes to catch hidden over-invalidation regressions.

## 4. Deterministic hardware profiling

Use host instrumentation for the timing fields below. The library’s `FrameStats` reports work counts and status. Only claim hardware performance from measurements on the target.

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
5. **Inspect the real display** for tearing, flicker, panel offsets and handoffs. Framebuffer checks cannot verify scanout timing.
