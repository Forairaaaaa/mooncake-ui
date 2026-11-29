# Board Profile: M5Stack Tab5 (ESP32-P4)

> **Underlying Bus & Acceleration Guides**: [../rgb-dsi-video.md](../rgb-dsi-video.md) (primary video-mode DPI path) · [../hw-accel-simd.md](../hw-accel-simd.md) (hardware 2D/PPA patterns)

## 1. Hardware & Similarity Match

- **Representative Board**: M5Stack Tab5 (`board_M5Tab5` / `board_M5Tab5X`)
- **Reference Host Project**: `examples/platforms/m5stack_tab5_esp32p4/` (`main/tab5_display.h` for `Tab5Display`, `DisplayDamage`, `Tab5DisplayBackend` with `Init(rotation)` 0..3, PPA SRM burst=32 + 16-px align + CPU rotation fallback, and `esp_cache_msync`; `main/main.cc` for NVS init and `Compositor` loop; `sdkconfig.defaults`)
- **Also Applies To**: ESP32-P4 tablets, wall panels, and dashboards with high-resolution MIPI-DSI video-mode panels (ILI9881C / ST7121 / ST7123), 200 MHz Hex PSRAM, hardware PPA rotation, and runtime TTF rendering on ESP-IDF 5.4 / 5.5+.
- **MCU / SoC**: ESP32-P4 @ 360 MHz (`CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_360=y`, or 400 MHz on P4 `v3.x`), 16 MB Flash, 200 MHz Hex PSRAM (`CONFIG_SPIRAM_MODE_HEX=y`, `CONFIG_SPIRAM_SPEED_200M=y`).
  - **Silicon revision split**: ESP-IDF 5.5+ defaults to P4 `v3.x`, which does not boot on early Tab5 (`< v3.0`) silicon. Early hardware requires `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` + `CONFIG_ESP32P4_REV_MIN_0=y`; maintain separate build directories for P4 `< v3.0` vs `v3.x`.
- **Display**: Native `720×1280` MIPI-DSI video-mode panel (~64–66 Hz from 240 MHz DPI clock; `1280×720` in landscape via PPA SRM rotation), native little-endian RGB565.
- **Input Modalities**: Capacitive touch (ST7123 / GT911 via M5GFX), audio codec.
- **Framework & Driver Stack**: ESP-IDF 5.4 / 5.5+ + M5GFX (`lgfx::Panel_DSI`) + ESP-IDF `driver/ppa.h` + optional `CONFIG_MCUI_RENDER_TTF=y`.

## 2. Verified Configuration Snapshot

- **`RenderMode`**: `RenderMode::kDirectBuffer` rendering into a dedicated offscreen logical PSRAM surface (`1280 × 720 × 2 = 1,843,200 B`, allocated with `heap_caps_aligned_alloc(128, frame_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)`), never directly into the active DPI scanout buffer.
- **`PixelFormat`**: `PixelFormat::kRgb565` (native little-endian, non-swapped). Explicitly set `lgfx::color_depth_t::rgb565_nonswapped` on M5GFX `display` and sprites—in M5GFX, `rgb565_2Byte` is byte-swapped.
- **PSRAM, L2 Cache & XIP (`sdkconfig.defaults`)**:
  - `CONFIG_SPIRAM_MODE_HEX=y`, `CONFIG_SPIRAM_SPEED_200M=y`, `CONFIG_SPIRAM_XIP_FROM_PSRAM=y`
  - `CONFIG_CACHE_L2_CACHE_256KB=y`, `CONFIG_CACHE_L2_CACHE_LINE_128B=y`
  - `CONFIG_COMPILER_OPTIMIZATION_PERF=y` (`-O2`), `CONFIG_FREERTOS_HZ=1000`, `CONFIG_ESP_MAIN_TASK_STACK_SIZE=8192`
- **`DirtyConfig` Override**: Set `full_frame_threshold_percent = 85` (the default `65%` can promote multi-region updates covering 65–80% of `1280×720` into unnecessary full-frame redraws and PPA copies).
- **TTF Atlas Split for Mixed Text Sizes (Optional)**:
  - Keep normal UI text in a compact PSRAM atlas (e.g. `512` slots × `52×52` px) and bind a separate small-slot atlas (e.g. `32` slots × `168×192` px) only when displaying oversized clock/gauge numerals, sharing one `128 KiB` `TtfScratch`. Convert `em`-based sizes with `TtfFont::PixelHeightForEm(em_px)` and align baselines via `origin.y = target_baseline_y - font.Metrics(size_px).ascent`.

## 3. DPI Submission, PPA Rotation & Input Deltas

- **Single-Buffer Bring-Up vs Double-Buffer Handoff**:
  - The minimal reference host (`examples/platforms/m5stack_tab5_esp32p4/main/tab5_display.h`) submits dirty rects to the primary scanout buffer and flushes cache lines via `esp_cache_msync`.
  - For tear-free production UIs, use a three-role double-buffer handoff: collect dirty rects in a bounded coalescing list (`DisplayDamage`, 16 rects); wait on `on_frame_buf_complete` (atomic epoch + binary semaphore, **45 ms bounded timeout**; wait for **1** completion when pinned to CPU0 alongside the GDMA ISR, or **2** when unpinned); replay `previous_damage ∪ pending_damage` into the inactive scanout buffer (`fb0`/`fb1`); then present via `dpi_panel->presentFrameBuffer(destination)`.
- **PPA SRM Rotation (Landscape / 90° / 180° / 270°)**:
  - **Burst length**: Force `PPA_DATA_BURST_LENGTH_32`—default 128-byte (and 64-byte) bursts corrupt pixels on Tab5 / P4 v1.
  - **16-pixel block alignment**: Expand every dirty rect's `x`, `y`, `width`, `height` to **16-pixel boundaries** (`32 B` at RGB565) on both axes for 90°/270° rotation, and verify DPI buffers and `frame_bytes` satisfy `esp_cache_get_alignment(MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA)`.
  - **Angle mapping**: M5GFX rotation is clockwise while PPA SRM angles are counter-clockwise (`rot 1 -> 270°`, `rot 3 -> 90°`).
  - **Native portrait & CPU fallback**: At `rotation == 0`, bypass PPA and copy dirty rows directly via `memcpy`. If PPA fails under double buffering, fall back to a CPU rotation loop targeting the **inactive** buffer—never M5GFX's `fb0`-bound drawing calls.
- **Touch & Control Ergonomics**:
  - Reject out-of-bounds or invalid touch samples as `cancelled` so noise never emits a phantom click at the last valid position.
  - Coalesce 16 ms touch backlogs in order through `GestureRecognizer` / `PageBuilder`, then compose and submit **once** per batch.
  - Use `RangeResult` commit/cancel edges for release-triggered actions, and keep any opt-in `PageContext::seen_id_buffer` outside the UI task stack.

## 4. Board-Specific Gotchas

- **P4 Revision Mismatch Fails to Boot**: Early Tab5 boards (P4 `< v3.0`) do not boot ESP-IDF 5.5+ default `v3.x` binaries; set `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` for early units.
- **PPA 128B / 64B Burst Corruption**: Always keep `PPA_DATA_BURST_LENGTH_32` and 16-px alignment on Tab5 / P4 v1. Validate all 4 rotations with odd-sized rects against a full-frame CPU reference (checking pixels outside the dirty rect as well).
- **MIPI-DSI Blue-Flash Underruns & Hidden Logs**: PSRAM bandwidth starvation triggers DPI underruns (`can't fetch data from external memory fast enough, underrun happens`), flashing the screen blue. Enabling `CONFIG_SPIRAM_XIP_FROM_PSRAM=y`, `L2 256 KiB / 128 B line`, and 128 B buffer alignment prevents underruns. Note that IDF DRAM underrun logs print via **UART0 ROM output**, not `vprintf` log hooks or USB Serial/JTAG.
- **M5GFX `rgb565_2Byte` Trap**: Forgetting `rgb565_nonswapped` swaps colors between M5GFX and P4 DSI / MooncakeUI native RGB565.

## 5. Measured Baseline (`examples/platforms/m5stack_tab5_esp32p4/`, ESP32-P4 360 MHz, `-O2`)

Measured with `examples/apps/l1_benchmark` on ESP-IDF 5.4 (single scanout buffer + `esp_cache_msync`):

- **Landscape (`1280×720`, `rotation = 1`, PPA SRM burst=32)**:
  - `C01_Static`: **`0.09 ms`** p50 (`0.0%` dirty, 40/40 idle, `present_us = 0`).
  - Dirty-rect scaling: `C05_Cov01` (`1.0%`) **`0.94 ms`** vs `C05_Cov100` (`100%`) **`78.91 ms`** (`render 18.75 ms` + `present 60.10 ms`; ~84× speedup).
  - `P05_BlitNineSlice`: **`79.64 ms`** p50 (`render 61.80 ms`).
- **Native Portrait (`720×1280`, `rotation = 0`, direct row `memcpy`)**:
  - Full-frame `C05_Cov100` drops to **`47.50 ms`** (~40% faster than landscape: `present` drops from `60.10 ms` to **`28.61 ms`**, while `render` stays `18.85 ms`).
  - Rasterization hotpaths (p50): `C04_OverlapAlpha` **`55.94 ms`**, `P05_BlitNineSlice` **`73.36 ms`**, `P03_SdfRoundRect` **`104.50 ms`**, `P02_AlphaRect` **`169.44 ms`**.
  - **Orientation takeaway**: When product UX allows native portrait (`rotation = 0`), bypassing 90° PPA rotation roughly halves full-frame submission time on Tab5.
- **Headroom**: `~27.4 MB` free PSRAM, `stack_hwm = 5,048 B` on the 8 KiB main task stack.
