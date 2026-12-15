# Video-Mode RGB / MIPI-DSI Display Integration

Use this guide for video-mode RGB or MIPI-DSI displays (typically higher resolutions scanning continuously from external PSRAM/SDRAM on MCUs such as ESP32-P4, ESP32-S3 RGB, or STM32 LTDC).

> See [../hardware-and-acceleration.md](../hardware-and-acceleration.md) for shared `IAllocator` memory tiering and cache-line rules, and [hw-accel-simd.md](hw-accel-simd.md) when high pixel counts warrant PPA/DMA2D/PXP acceleration.

## 1. Render targets

Video scanout requires a full image. Render into a persistent surface (`kDirectBuffer`)
or copy reusable strips (`kPartialStrip`) into scanout memory. Two strips can still
feed a single scanout buffer, as on [Tab5](boards/m5stack-tab5-esp32p4.md).

## 2. Double-buffered scanout

- Draw the first frame in full. After each flip, the back buffer lacks the previous frame's changes.
- With a persistent surface, copy the union of previous and current damage. With strips, restore
  previous damage from the front buffer before applying new strips, or redraw in full.
- Finish writes before requesting a flip. Wait for the frame-boundary swap event before
  reusing the old front buffer. DMA completion alone only confirms the copy.

## 3. External-RAM Bandwidth, Cache & Underrun Hygiene

- **Guard against bus underruns**: High-resolution RGB/MIPI-DSI panels scanning directly from external PSRAM can hit bus underruns (solid-color flashes or horizontal corruption) when CPU/DMA/PPA traffic saturates PSRAM. Verify L2 cache size/line alignment, PSRAM clock/XIP configuration, and native UART underrun logs on real hardware.
- **Align DMA & cache boundaries**: Query cache-line alignment dynamically where supported (e.g. `esp_cache_get_alignment`) and ensure framebuffers, strides, and HW transfer windows respect cache-line boundaries without overlapping unrelated allocations.
- **Audit `full_frame_threshold_percent`**: On large multi-card screens, the default `65%` threshold in `DirtyConfig` can silently promote partial updates into full-frame redraws and full-screen copies. Monitor `stats.full_frame` and `stats.dirty_pixels`, and raise the threshold (e.g. to `80–85%`) when partial raster + copy beats full-frame cost.

## 4. Real-Glass Verification Metrics

Pair Headless pixel-equivalence checks with deterministic on-device HIL playback (see [../simulator-and-hil-testing.md](../simulator-and-hil-testing.md)) logging:

- Input-to-present latency and input polling period
- UI build, raster, copy, and scanout wait times (`work_max` single-frame peak)
- Panel `scanout` completion rate (Hz) vs achieved commit FPS
- Free internal SRAM, free external PSRAM, and UI task stack high-water mark
