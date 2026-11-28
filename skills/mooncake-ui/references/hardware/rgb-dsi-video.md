# Video-Mode RGB / MIPI-DSI Display Integration

Use this guide for video-mode RGB or MIPI-DSI displays (typically higher resolutions scanning continuously from external PSRAM/SDRAM on MCUs such as ESP32-P4, ESP32-S3 RGB, or STM32 LTDC).

> See [../hardware-and-acceleration.md](../hardware-and-acceleration.md) for shared `IAllocator` memory tiering and cache-line rules, and [hw-accel-simd.md](hw-accel-simd.md) when high pixel counts warrant PPA/DMA2D/PXP acceleration.

## 1. Recommended Pipeline (`RenderMode::kDirectBuffer`)

Video-mode panels have no internal GRAM—the display controller continuously scans out pixels from MCU external RAM. Use `RenderMode::kDirectBuffer` paired with double-buffered VSYNC/frame-boundary swaps.

Never push dirty rects directly into a video-mode framebuffer that the display controller is actively scanning out: Headless pixel CRCs will pass while physical hardware exhibits tearing and stutter.

## 2. Three-Role Buffer Ownership & Dirty-Rect Replay

Structure video-mode backends around three explicit ownership roles:

1. **Map ownership clearly**: Separate the **logical canvas** (or compositor target), the **front scanout buffer** (owned by the panel controller), and the **back writable buffer** (owned by the UI task). Collect dirty rects for the frame, write only to the back buffer, and submit a single flip once compositing finishes.
2. **Distinguish copy completion from scanout handoff**: A DMA or PPA copy completing only means pixels reached the back buffer—not that the old front buffer is safe to overwrite. Track the driver's real frame-boundary swap event (for example, ESP-IDF DPI `on_frame_buf_complete`) before recycling the previously scanned buffer.
3. **Compensate alternating-buffer dirty rects**: When alternating buffers A and B, if frame N updates the left side in A and frame N+1 updates the right side in B, buffer B still holds stale pixels on the left. Replay `prev_frame_dirty ∪ curr_frame_dirty` from the latest logical surface (or keep both frames' dirty lists) so both buffers stay pixel-coherent across swaps.

## 3. External-RAM Bandwidth, Cache & Underrun Hygiene

- **Guard against bus underruns**: High-resolution RGB/MIPI-DSI panels scanning directly from external PSRAM can hit bus underruns (solid-color flashes or horizontal corruption) when CPU/DMA/PPA traffic saturates PSRAM. Verify L2 cache size/line alignment, PSRAM clock/XIP configuration, and native UART underrun logs on real hardware.
- **Align DMA & cache boundaries**: Query cache-line alignment dynamically where supported (e.g. `esp_cache_get_alignment`) and ensure framebuffers, strides, and HW transfer windows respect cache-line boundaries without overlapping unrelated allocations.
- **Audit `full_frame_threshold_percent`**: On large multi-card screens, the default `65%` threshold in `DirtyConfig` can silently promote partial updates into full-frame redraws and full-screen copies. Monitor `stats.full_frame` alongside `dirty_pixel_ratio`, and raise the threshold (e.g. to `80–85%`) when partial raster + copy beats full-frame cost.

## 4. Real-Glass Verification Metrics

Pair Headless pixel-equivalence checks with deterministic on-device HIL playback (see [../simulator-and-hil-testing.md](../simulator-and-hil-testing.md)) logging:

- Input-to-present latency and input polling period
- UI build, raster, copy, and scanout wait times (`work_max` single-frame peak)
- Panel `scanout` completion rate (Hz) vs achieved commit FPS
- Free internal SRAM, free external PSRAM, and UI task stack high-water mark
