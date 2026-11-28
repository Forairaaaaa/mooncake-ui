# Board Profile: M5Stack Tab5 (ESP32-P4)

> **Underlying Bus & Acceleration Guides**: [../rgb-dsi-video.md](../rgb-dsi-video.md) (primary video-mode DPI path) · [../hw-accel-simd.md](../hw-accel-simd.md) (hardware 2D/PPA patterns)

## 1. Hardware & Similarity Match

- **Representative Board**: M5Stack Tab5 (`board_M5Tab5` / `board_M5Tab5X`)
- **Also Applies To**: ESP32-P4 tablets, wall panels, and smart-home dashboards with high-resolution MIPI-DSI video-mode panels (ILI9881C / ST7121 / ST7123), 200 MHz Hex PSRAM, hardware PPA rotation, and full CJK runtime TTF rendering on ESP-IDF 5.5+.
- **MCU / SoC**: ESP32-P4 @ 360 MHz (`CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_360=y`), 16 MB Flash, 200 MHz Hex PSRAM (`CONFIG_SPIRAM_MODE_HEX=y`, `CONFIG_SPIRAM_SPEED_200M=y`).
  - **Silicon revision split**: ESP-IDF 5.5.5 defaults to P4 v3.1, which cannot boot on early Tab5 (v0.x/v1.x). Early hardware requires `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` + `CONFIG_ESP32P4_REV_MIN_0=y`; maintain separate firmware builds for P4 `< v3.0` vs `v3.x`.
- **Display**: Native `720×1280` MIPI-DSI video-mode panel (ILI9881C ~64.3 Hz, ST7121 ~65.5 Hz, ST7123 ~66.1 Hz from 240 MHz DPI clock; `1280×720` in landscape via PPA SRM rotation), native little-endian RGB565.
- **Input Modalities**: Capacitive touch (ST7123 / GT911 via M5GFX), audio codec, USB Serial/JTAG framed host link (`CONFIG_ESP_CONSOLE_UART_DEFAULT=y`, `CONFIG_ESP_CONSOLE_SECONDARY_NONE=y`).
- **Framework & Driver Stack**: ESP-IDF 5.5.5 + M5GFX (`lgfx::Panel_DSI`) + ESP-IDF `driver/ppa.h` + `CONFIG_MCUI_RENDER_TTF=y`.

## 2. Verified Configuration Snapshot

- **`RenderMode`**: `RenderMode::kDirectBuffer` rendering into a dedicated offscreen logical PSRAM surface (`1280 × 720 × 2 = 1,843,200 B`, allocated with `heap_caps_aligned_alloc(128, frame_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)`), never directly into the active DPI scanout buffer.
- **`PixelFormat`**: `PixelFormat::kRgb565` (native little-endian, non-swapped). Explicitly set `lgfx::color_depth_t::rgb565_nonswapped` on both M5GFX `display` and `LGFX_Sprite`—in M5GFX, `rgb565_2Byte` is byte-swapped.
- **PSRAM, L2 Cache & XIP (`sdkconfig.defaults`)**:
  - `CONFIG_SPIRAM_MODE_HEX=y`, `CONFIG_SPIRAM_SPEED_200M=y`, `CONFIG_SPIRAM_XIP_FROM_PSRAM=y`
  - `CONFIG_CACHE_L2_CACHE_256KB=y`, `CONFIG_CACHE_L2_CACHE_LINE_128B=y`
  - `CONFIG_COMPILER_OPTIMIZATION_PERF=y` (`-O2`), `CONFIG_FREERTOS_HZ=1000`, `CONFIG_ESP_MAIN_TASK_STACK_SIZE=8192`
- **`DirtyConfig` Override**: Set `full_frame_threshold_percent = 85` (default `65%` silently promotes 4-card updates covering ~71% / `652,860 px` of `1280×720` into full-frame `921,600 px` redraws and PPA copies).
- **Dual TTF Atlas Split (Full CJK + Oversized Clock)**:
  - Normal UI atlas (`kUiText`): `512` slots × `52×52` px in PSRAM.
  - Screensaver clock atlas (`kClockText`): `32` slots × `168×192` px (~`0.98 MiB` PSRAM), bound only while the clock is active.
  - Both atlases share one `128 KiB` `TtfScratch`. Convert `em`-based specs (LVGL/CSS) with `TtfFont::PixelHeightForEm(em_px)` (Noto Sans SC ratio `1448 / 1000`) and position baselines via `origin.y = target_baseline_y - font.Metrics(size_px).ascent`.

## 3. DPI Double-Buffer, PPA Rotation & Input Deltas

- **Three-Role DPI Double-Buffer Handoff**:
  1. Render into the offscreen logical `frame_buffer`; collect dirty rects in a bounded coalescing list (`DisplayDamage`, 16 rects).
  2. Before copying to the inactive scanout buffer (`fb0` / `fb1`), wait on `on_frame_buf_complete` (atomic `scanout_epoch` + binary semaphore, **45 ms bounded timeout**). Wait for **1** completion when the UI task is pinned to CPU0 alongside the GDMA ISR, or **2** completions if `CONFIG_ESP_MAIN_TASK_AFFINITY_NO_AFFINITY` is enabled.
  3. Replay `previous_damage ∪ pending_damage` from `frame_buffer` into the inactive buffer so both alternating scanout buffers stay pixel-coherent, then hand off via `dpi_panel->presentFrameBuffer(destination)`.
- **PPA SRM Rotation (Landscape / 90° / 180° / 270°)**:
  - **Burst length**: Force `PPA_DATA_BURST_LENGTH_32`—default 128-byte (and 64-byte) bursts corrupt pixels on Tab5 / P4 v1.
  - **16-pixel block alignment**: Expand every dirty rect's `x`, `y`, `width`, `height` to **16-pixel boundaries** (`32 B` at RGB565) on both axes for 90°/270° rotation, and verify both DPI buffers and `frame_bytes` satisfy `esp_cache_get_alignment(MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA)`.
  - **Angle mapping**: M5GFX rotation is clockwise while PPA SRM angles are counter-clockwise (`rot 1 -> 270°`, `rot 3 -> 90°`).
  - **Native portrait & CPU fallback**: At `rotation == 0`, bypass PPA and use direct `memcpy` into the inactive buffer (explicit `esp_cache_msync` is only needed in single-buffer fallback, since DPI handoff writes back the back buffer). If PPA fails under double buffering, fall back to a CPU rotation loop writing to the **inactive** buffer—never M5GFX's `fb0`-bound drawing calls.
- **Touch & Control Ergonomics**:
  - Reject out-of-bounds or invalid touch samples as `cancelled` so noise never emits a phantom click at the last valid position.
  - Coalesce 16 ms touch backlogs in order through `GestureRecognizer` / `PageBuilder`, then compose and submit **once** per batch.
  - Use MooncakeUI's `RangeResult` commit/cancel edges (e.g. play volume confirmation sound only on valid release) and opt-in duplicate L3 `WidgetId` diagnostics (via `PageContext::seen_id_buffer` / `seen_id_capacity`, stored outside the UI task stack) when nesting `Card` + `Switch`.

## 4. Board-Specific Gotchas

- **P4 Revision Mismatch Fails to Boot**: Early Tab5 boards (P4 `< v3.0`) will not boot IDF 5.5.5 default v3.1 binaries; verify `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` for early units.
- **PPA 128B / 64B Burst Corruption**: Always keep `PPA_DATA_BURST_LENGTH_32` and 16-px alignment on Tab5 / P4 v1. Validate all 4 rotations with odd-sized rects against a full-frame CPU reference (checking pixels *outside* the dirty rect too).
- **MIPI-DSI Blue-Flash Underruns & Hidden Logs**: PSRAM bandwidth starvation triggers DPI underruns (`can't fetch data from external memory fast enough, underrun happens`), flashing the screen blue. Enabling `CONFIG_SPIRAM_XIP_FROM_PSRAM=y`, `L2 256 KiB / 128 B line`, and 128 B buffer alignment cleared observed blue flashes. Note that IDF DRAM underrun logs print via **UART0 ROM output**, not `vprintf` log hooks or USB Serial/JTAG.
- **M5GFX `rgb565_2Byte` Trap**: Forgetting `rgb565_nonswapped` swaps colors between M5GFX and P4 DSI / MooncakeUI native RGB565.
- **Upstream Spec 40–44 Includes Tab5's Core Fixes**: `DirtyBounds` viewport clipping (`bounds ∩ clip`), RGB565 opaque rounded-rect & TTF hotpaths, `LastTtfDiag()` / `PixelHeightForEm()` (Spec 40), `RangeResult` commit/cancel & opt-in duplicate L3 `WidgetId` diagnostics via `PageContext::seen_id_buffer` (Spec 41 + Spec 44), and 64 B `DirtyTracker` stack frames (Spec 42) are built into current MooncakeUI—no host library patches are required.

## 5. Measured Baseline (Tab5 P4 rev 1.3, ST7123 `1280×720` Landscape, `-O2`, DPI Double-Buffer)

- **Panel scanout rate**: **`65.9–66.4 Hz`** (`0–0.01 ms` average scanout wait; tear-free on glass).
- **Top clock tick (small dirty region)**: **`40.2–40.3 fps`** (`compose 3.45–3.50 ms`, `copy+handoff 0.38–0.40 ms`).
- **2 dashboard cards (~`195,319 px`)**: **`16.8 fps`** (`compose 21.49 ms`, `copy+handoff 15.70 ms`).
- **4 dashboard cards (`full_frame_threshold_percent = 85`, `652,860 px` across 8 rects vs `921,600 px` full-frame)**: **`5.5 fps`** (`compose 83.25 ms`, `copy+handoff 50.60 ms`, `0` full-frame promotions; improved from `4.8–5.0 fps`, `102 ms` compose, `61 ms` copy under the default `65%` threshold).
