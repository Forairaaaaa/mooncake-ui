# Board Profile: M5Stack StopWatch (C152)

> **Underlying Bus Guides**: [../spi-qspi-cmd.md](../spi-qspi-cmd.md) (primary high-FPS path) · [../m5gfx-lovyangfx.md](../m5gfx-lovyangfx.md) (quick bring-up / panel-FB path)

## 1. Hardware & Similarity Match

- **Representative Board**: M5Stack StopWatch (C152)
- **Also Applies To**: ESP32-S3 round wearable / watch / rotary devices using a CO5300 (or similar even-aligned QSPI AMOLED) with 80 MHz Octal PSRAM, I2C capacitive touch (e.g. CST820), and IMU on ESP-IDF + M5GFX / LovyanGFX.
- **MCU / SoC**: ESP32-S3 @ 240 MHz (dual-core), 16 MB Flash, 80 MHz Octal PSRAM (`CONFIG_SPIRAM_MODE_OCT=y`, `CONFIG_SPIRAM_SPEED_80M=y`), `CONFIG_FREERTOS_HZ=1000`.
- **Display**: CO5300 round QSPI AMOLED (`480×480` GRAM; active firmware canvas **`468×466`** with `offset_x = 6, offset_y = 0` to satisfy even-width addressing; desktop SDL simulator uses `466×466`). SPI2_HOST QSPI @ 80 MHz, 3-wire (`SPI_MODE0`), TE on `GPIO_NUM_38`, pins `SCLK=40, IO0=41, IO1=42, IO2=46, IO3=45, CS=39`.
- **Input Modalities**: CST820 I2C capacitive touch, BMI270/BMM150 IMU, physical buttons (PMIC / IO expander).
- **Framework & Driver Stack**: ESP-IDF 5.5.4 + M5GFX 0.2.19 (`lgfx::Panel_AMOLED` subclass) + shared C++20 views on SDL simulator.

## 2. Verified Configuration Snapshot

- **`PixelFormat` & Offline Assets**: Align `PixelFormat::kRgb565Swapped` end-to-end across the CO5300 QSPI bus, render strips, and opaque bitmaps (keep SDL simulator on native `PixelFormat::kRgb565`). Bake static color icons, boot logos, and dial art directly into `kRgb565Swapped` / `kRgb565` / premultiplied `kArgb8888` headers using MooncakeUI's built-in stdlib-only `tools/asset_baker/bake_image.py` (no custom host image baker needed).
- **`DisplayCaps`**: `width = 468`, `height = 466`, `align_x = 2`, `align_y = 2`, `format = kRgb565Swapped`, `mask = &round_screen_mask` (static 466-row circular span LUT).
- **Two Verified Display Paths**:
  1. **Conservative Bring-Up (`M5GfxBackend` + M5GFX panel FB)**: `RenderMode::kPartialStrip` (16-row strips), `M5GfxBackendConfig{.align_x = 2, .align_y = 2, .use_dma = false, .byte_swap_565 = true}`. Wrap `BeginFrame` (`waitDisplay()` + `startWrite()`) and `EndFrame` (`endWrite()` + `display()`), saving/restoring `getSwapBytes()`. Simplest drop-in for multi-app handoff.
  2. **High-Throughput Direct Dual-Strip DMA (`DmaStripBackend`, ~60 fps)**: Disable M5GFX's internal panel PSRAM framebuffer (`enableFrameBuffer(false)`), use `RenderMode::kPartialStrip` with **two 32-row strips** (`468 × 32 × 2 = 29,952 B` each, 32-byte aligned in `MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT`), `device.setSwapBytes(false)`, slot-only `WaitSurfaceReady()`, and deferred trailing DMA released via `ReleaseCompletedFrame()` on idle poll / next `BeginFrame()` / teardown.
- **Memory Domain Split**:
  - `kDmaSram` (`MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA`): Dual 32-row strips (`2 × 29,952 B`).
  - `kPsramPreferred` (`MALLOC_CAP_SPIRAM`): Static dial plates, cached wheel sectors, decoded JPEG badges, and low-frequency `OwnedSurface` caches.
- **Stack & Build Flags**:
  - `CONFIG_ESP_MAIN_TASK_STACK_SIZE=10240` (10 KiB recommended for complex L3 screens; also scope `PageBuilder` inside `{ ... }` before `Compositor::RenderFrame()`).
  - Compile `mooncake-ui` with **`-O2`** even when app code stays at `-Og`.
  - Enable `CONFIG_MCUI_RENDER_VECTOR=y` when using L1 `FillPath` watch hands / FFT radials.

## 3. Pipeline, TE Sync & Input Deltas

- **CO5300 TE Synchronization**: Attach `GPIO_INTR_POSEDGE` on `GPIO_NUM_38` using a static binary semaphore (`xSemaphoreCreateBinaryStatic`) with a **25 ms bounded timeout** (`pdMS_TO_TICKS(25)`). Program CO5300 command `0x44` to `0x01, 0xD2` (line 466) at init, or tune to **scanline `380`** for 60 fps full-screen dual-strip updates. Wait for TE only before the first strip of a full-frame transfer (`area.Contains({0, 0, 468, 466})`).
- **Off-Core I2C Input Sampler**: Never poll CST820 touch or IMU synchronously inside the UI render loop. Spawn a 4 KiB FreeRTOS task pinned to the **opposite core** (`1 - xPortGetCoreID()`) polling touch every **8 ms** and coalescing on-demand IMU reads via an atomic flag. Publish timestamped snapshots under a spinlock; treat touch samples older than **50 ms** as empty, falling back to synchronous polling only if task creation fails. Pinning to the opposite core lifted concurrent probe + input throughput from **44.9–52.3 fps** to **58.9–59.9 fps**.
- **Overlay & Hit-Table Handoff**: When an alarm or system overlay draws over the screen, flag the display so the resuming view calls `compositor.InvalidateAll()` and clears stale gestures. Always call `next_hits.Clear()` before rebuilding scrollable hit tables so buttons never respond at pre-scroll coordinates.

## 4. Board-Specific Gotchas

- **Even-Coordinate Hardware Window (`align_x = 2, align_y = 2`)**: CO5300 rejects or corrupts odd-aligned QSPI windows. Keep canvas width even (`468`, not `466`, with `offset_x = 6`) and validate `((area.x | area.y | area.width | area.height) & 1) == 0` in custom backends.
- **Half-Swapped RGB565 Hurts FPS**: Switching only strip buffers to `kRgb565Swapped` while leaving opaque icons unswapped pushed Launcher settle P95 from `38.12 ms` to `52.85 ms`; aligning opaque assets (via `tools/asset_baker/bake_image.py`) and strip targets together dropped it to `33.20 ms`.
- **Tight UI Task Stack Discipline (8–10 KiB)**: On MooncakeUI v1.10, an 8 KiB task stack overflowed on an 8-row Alarm list due to `DirtyTracker::AddChanges` (`DirtyTracker::Compute` reached `1,296 B` on ESP32-S3 `-O2`), and v1.11's initial inline 256-slot `PageBuilder` duplicate-ID table pushed `AlarmClockView::render` to `5,024 B`. Upstream **Spec 42** shrank `DirtyTracker::Compute` to **`432 B`** (64 B active-layer cache), and **Spec 44** made `PageBuilder` duplicate-ID tracking opt-in via `PageContext::seen_id_buffer` / `seen_id_capacity`, bringing `AlarmClockView::render` back to **`3,024 B`** (`SettingsView::drawDateTimePreview` `2,464 → 1,472 B`) with **`1,920 B`** minimum headroom on the 10 KiB 1,210-step replay (up from `1,756 B` on v1.10). Still keep `PageBuilder` in an inner `{ ... }` scope before `RenderFrame()`, keep any opt-in `seen_id_buffer` in static/member storage (reusable across sequential builders) rather than on the UI task stack, budget **10 KiB** for rich L3 apps, and track `uxTaskGetStackHighWaterMark()`.
- **PSRAM Cache ROI — Cache Compute, Not Flat Fills**: On 80 MHz Octal PSRAM, caching full flat settings buttons used ~90 KB extra PSRAM and *regressed* scroll P50 (`45.98 → 52.23 ms`). Rely on L1's built-in solid-span `DrawRoundRect` (or cache only the 4 small AA corners + live `FillRect` middles). By contrast, caching the screen-aligned arc clock surface cut top-bar collapse P50 from `37.03 → 3.38 ms`, and replacing rotated pointer bitmaps with L1 `FillPath` cut Classic second-tick P50 from `62.27 → 36.52 ms` (and saved ~633 KiB Flash + ~54 KiB PSRAM on Lucky Wheel).
- **RGB565 Banding on Large Gradients**: Large smooth gradients band visibly on CO5300 RGB565; use flat/matte dial plates or pre-dithered baked assets.

## 5. Measured Baseline (ESP32-S3 240 MHz, `mooncake-ui` `-O2`, App `-Og`)

*(Render FPS baseline recorded on v1.8–v1.10; Spec 40–44 add built-in `DirtyBounds` clipping, RGB565 hotpaths, 64 B `DirtyTracker` cache / `432 B` `Compute` frame, stdlib `bake_image.py`, and opt-in `PageContext::seen_id_buffer` giving `1,920 B` stack HWM on the 10 KiB 1,210-step replay.)*

- **Full-screen dual-strip DMA + `RoundScreenMask` + TE (scanline 380)**: **`58.9–59.9 fps`** (360/360 frames matched TE, 0 timeouts, tear-free on glass; vs `14.6–14.7 fps` unoptimized full-screen and `~31 fps` strided PSRAM DMA-staging probe).
- **Settings scroll dual 32-row direct DMA trial**: P50 dropped from `34.50 ms` (panel FB) to **`15.88 ms`** with bit-exact strip-reassembled CRCs.
- **Scripted full-app replay P50 (MooncakeUI vs prior LVGL 9.5 baseline)**:
  - Stopwatch tick: **`3.1 ms`** (`936 px` dirty; down from `13.2 ms` / `27,945 px`)
  - Launcher drag: **`28.0 ms`** (down from `100.8 ms`)
  - Settings list drag: **`38.9 ms`** (down from `83.2 ms`)
  - Lucky Wheel spin (18 sectors, cached plate + L1 `FillPath` pointer): **`19.3 ms`** (down from `40.3 ms`)
  - FFT dynamic (40 radial `FillPath`): **`48.6 ms`** (down from `102.0 ms`)
