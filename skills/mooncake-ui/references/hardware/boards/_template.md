# Board Profile: <Board Name>

> **Profile Scope**: Keep this file focused on concrete, verified settings and hard-won gotchas for this board and structurally similar hardware. Link to `../spi-qspi-cmd.md`, `../rgb-dsi-video.md`, `../m5gfx-lovyangfx.md`, `../linux-sbc.md`, or `../hw-accel-simd.md` for general pipeline theory instead of duplicating it here.

## 1. Hardware & Similarity Match

- **Representative Board**: `<Exact board model>`
- **Reference Host Project**: `<path under examples/platforms/... or None>`
- **Also Applies To**: `<Similar boards sharing the same MCU + display bus + RAM tier + driver stack>`
- **MCU / SoC**: `<e.g. ESP32-P4 / ESP32-S3 / STM32H7>`
- **Display**: `<Resolution, panel IC, bus (SPI/QSPI/RGB/MIPI-DSI), circular/rect>`
- **Memory**: `<Internal SRAM size, external PSRAM/SDRAM type & speed>`
- **Input Modalities**: `<Touch IC, rotary encoder, physical keys>`
- **Framework & Driver Stack**: `<ESP-IDF / PlatformIO / Arduino; esp_lcd / M5GFX / custom>`

## 2. Verified Configuration Snapshot

- **`RenderMode`**: `<kPartialStrip | kDirectBuffer>`
- **`PixelFormat`**: `<kRgb565 | kRgb565Swapped>` (aligned across bus, render target, and opaque assets)
- **`DisplayCaps`**: `align_x = <N>`, `align_y = <N>`, `mask = <nullptr | LUT>`
- **Buffer / Strip Geometry**: `<e.g. 2x 32-row strips in kDmaSram, or double-buffered PSRAM FB>`
- **`IAllocator` Mapping**: `<How kDmaSram / kDefault / kPsramPreferred map to platform APIs>`
- **`DirtyConfig` Overrides**: `<Any non-default max_rects / full_frame_threshold_percent / merge_overhead_px>`
- **Hardware Acceleration**: `<None | PPA / DMA2D / SIMD details>`

## 3. Pipeline & Synchronization Deltas

> Underlying bus guide: [../spi-qspi-cmd.md](../spi-qspi-cmd.md) or [../rgb-dsi-video.md](../rgb-dsi-video.md)

- **Driver setup**: `<Key sdkconfig / panel driver flags, e.g. disabling shadow FB, PSRAM clock, L2 cache>`
- **Sync & handoff**: `<TE pin / scanline register, or on_frame_buf_complete + prev ∪ curr replay>`
- **Input wiring**: `<Polling rate, task decoupling, focus/gesture quirks>`

## 4. Board-Specific Gotchas

- **<Gotcha 1>**: `<Symptom -> Root cause -> Verified fix>`
- **<Gotcha 2>**: `<Symptom -> Root cause -> Verified fix>`

## 5. Measured Baseline (Optional)

- **Build flags**: `<e.g. -O2, QIO Flash 80 MHz>`
- **Representative scene**: `<Scene description>`
- **Three-bucket timings (P50 / P95)**: `render_us = ...`, `present_wait_us = ...`, `end_frame_us = ...`, commit FPS `= ...`
- **Memory headroom**: Free internal SRAM `= ...`, largest DMA block `= ...`, UI task stack HWM `= ...`
