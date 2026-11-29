# Board Profile: M5Stack StopWatch (C152)

> **Underlying Bus Guides**: [../spi-qspi-cmd.md](../spi-qspi-cmd.md) (primary high-FPS path) · [../m5gfx-lovyangfx.md](../m5gfx-lovyangfx.md) (quick bring-up / panel-FB path)

## 1. Hardware & Similarity Match

- **Representative Board**: M5Stack StopWatch (C152)
- **Reference Host Project**: `examples/platforms/m5stack_stopwatch_c152/` (`main/co5300_display.h` for `Panel_CO5300`, `M5StopWatchDisplay`, `RoundScreenMask`, `TearSync`, `DmaStripBackend`; `main/main.cc` for PM1/IOE1 power bring-up and `Compositor` loop; `sdkconfig.defaults`)
- **Also Applies To**: ESP32-S3 round wearables, watches, and rotary displays using a CO5300 (or similar even-aligned QSPI AMOLED) with 80 MHz Octal PSRAM, I2C capacitive touch (e.g. CST820), and IMU on ESP-IDF + M5GFX / LovyanGFX.
- **MCU / SoC**: ESP32-S3 @ 240 MHz (dual-core), 16 MB Flash, 80 MHz Octal PSRAM (`CONFIG_SPIRAM_MODE_OCT=y`, `CONFIG_SPIRAM_SPEED_80M=y`), `CONFIG_FREERTOS_HZ=1000`.
- **Display**: CO5300 round QSPI AMOLED (`480×480` GRAM; active canvas **`468×466`** with `offset_x = 6, offset_y = 0` to satisfy even-width addressing). SPI2_HOST QSPI @ 80 MHz, 3-wire (`SPI_MODE0`), TE on `GPIO_NUM_38`, pins `SCLK=40, IO0=41, IO1=42, IO2=46, IO3=45, CS=39`.
- **Input Modalities**: CST820 I2C capacitive touch, BMI270/BMM150 IMU, physical buttons (PMIC / IO expander).
- **Framework & Driver Stack**: ESP-IDF 5.4+ + M5GFX (`lgfx::Panel_AMOLED` subclass).

## 2. Verified Configuration Snapshot

- **`PixelFormat` & Offline Assets**: Align `PixelFormat::kRgb565Swapped` end-to-end across the CO5300 QSPI bus, render strips, and opaque bitmaps. Bake static color icons, boot logos, and dial art into `kRgb565Swapped` / `kRgb565` / premultiplied `kArgb8888` headers using `tools/asset_baker/bake_image.py`.
- **`DisplayCaps`**: `width = 468`, `height = 466`, `align_x = 2`, `align_y = 2`, `format = kRgb565Swapped`, `mask = &round_screen_mask` (static 466-row circular span LUT).
- **Two Verified Display Paths**:
  1. **Conservative Bring-Up (`M5GfxBackend` + M5GFX panel FB)**: `RenderMode::kPartialStrip` (16-row strips), `M5GfxBackendConfig{.align_x = 2, .align_y = 2, .use_dma = false, .byte_swap_565 = true}`. Wrap `BeginFrame` (`waitDisplay()` + `startWrite()`) and `EndFrame` (`endWrite()` + `display()`), saving/restoring `getSwapBytes()`.
  2. **High-Throughput Direct Dual-Strip DMA (`DmaStripBackend`, ~60 fps)**: Disable M5GFX's internal panel PSRAM framebuffer (`enableFrameBuffer(false)`), use `RenderMode::kPartialStrip` with **two 32-row strips** (`468 × 32 × 2 = 29,952 B` each, 32-byte aligned in `MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT`), `device.setSwapBytes(false)`, slot-only `WaitSurfaceReady()`, and deferred trailing DMA released via `ReleaseCompletedFrame()` on idle poll / next `BeginFrame()` / teardown.
- **Memory Domain Split**:
  - `kDmaSram` (`MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA`): Dual 32-row strips (`2 × 29,952 B`).
  - `kPsramPreferred` (`MALLOC_CAP_SPIRAM`): Static dial plates, decoded image assets, and low-frequency `OwnedSurface` caches.
- **Stack & Build Flags**:
  - `CONFIG_ESP_MAIN_TASK_STACK_SIZE=10240` (10 KiB recommended for rich L3 screens; scope `PageBuilder` inside `{ ... }` before `Compositor::RenderFrameSwap()`, and place `StaticDisplayList` and any opt-in `PageContext::seen_id_buffer` in static or member storage rather than on the task stack).
  - Compile `mooncake-ui` with **`-O2`** even when app code stays at `-Og`.
  - Enable `CONFIG_MCUI_RENDER_VECTOR=y` when using L1 `FillPath` vector hands or gauges.

## 3. Pipeline, TE Sync & Input Deltas

- **CO5300 TE Synchronization**: Attach `GPIO_INTR_POSEDGE` on `GPIO_NUM_38` using a static binary semaphore (`xSemaphoreCreateBinaryStatic`) with a **25 ms bounded timeout** (`pdMS_TO_TICKS(25)`). Program CO5300 command `0x44` to `0x01, 0xD2` (line 466) at init, or tune to **scanline `380`** for 60 fps full-screen dual-strip updates. Wait for TE only before the first strip of a full-frame transfer (`area.Contains({0, 0, 468, 466})`).
- **Off-Core I2C Input Sampler**: Avoid polling CST820 touch or IMU synchronously inside the UI render loop. Spawn a 4 KiB FreeRTOS task pinned to the **opposite core** (`1 - xPortGetCoreID()`) polling touch every **8 ms** and coalescing on-demand IMU reads via an atomic flag. Publish timestamped snapshots under a spinlock and treat touch samples older than **50 ms** as empty, falling back to synchronous polling only if task creation fails.
- **Overlay & Hit-Table Handoff**: When a system overlay draws over the display, have the resuming view call `compositor.InvalidateAll()` and clear stale gesture state. Always clear `HitRegistry` before rebuilding scrollable hit tables so controls never respond at pre-scroll coordinates.

## 4. Board-Specific Gotchas

- **PM1 / IOE1 Cold-Boot Power Bring-Up**: On complete power-off cold boot (short-press power-on), IOE1 (`0x4F`, fallback `0x6F` on `I2C_NUM_0`, `SDA=47, SCL=48`) can NACK its first identity read until woken. Send a wake-up address probe (`i2c_master_probe(..., 10 ms)` + 10 ms settle) before reading identity registers (`0x00, 0x02`); if the initial `100 kHz` read fails, wait `800 ms`, wake again, and retry once before falling back to `400 kHz` / `0x6F`, then disable I2C sleep (`0x23` low nibble) and confirm `L3B_EN` (`1 << 7`) reads back high before `display.init_without_reset()`. See `examples/platforms/m5stack_stopwatch_c152/main/main.cc`.
- **Even-Coordinate Hardware Window (`align_x = 2, align_y = 2`)**: CO5300 rejects or corrupts odd-aligned QSPI windows. Keep canvas width even (`468`, not `466`, with `offset_x = 6`) and validate `((area.x | area.y | area.width | area.height) & 1) == 0` in custom backends.
- **Half-Swapped RGB565 Hurts FPS**: Switching only strip buffers to `kRgb565Swapped` while leaving opaque textures in little-endian `kRgb565` forces per-pixel byte swapping in software blit loops. Convert opaque assets (via `tools/asset_baker/bake_image.py`) and strip targets together.
- **PSRAM Cache ROI — Cache Compute, Not Flat Fills**: On 80 MHz Octal PSRAM, caching flat rounded buttons or simple fills can cost more read bandwidth than rendering them live in internal SRAM strips. Reserve PSRAM `OwnedSurface` caches for complex static dial plates or compute-heavy graphics, and rely on L1's built-in solid-span, translucent RGB565, and vector paths for dynamic elements.
- **RGB565 Banding on Large Gradients**: Large smooth gradients band visibly on CO5300 RGB565; prefer flat/matte surfaces or pre-dithered baked assets.

## 5. Measured Baseline (`examples/platforms/m5stack_stopwatch_c152/`, ESP32-S3 240 MHz, `-O2`)

Measured with `examples/apps/l1_benchmark` on ESP-IDF 5.4 (`468×466`, `kRgb565Swapped`, dual 32-row internal DMA SRAM strips + TE scanline 380):

- **Idle & dirty-rect scaling**: `C01_Static` **`0.18 ms`** p50 (`0.0%` dirty, 40/40 idle); `C05_Cov01` (`1.1%`) **`0.79 ms`** vs `C05_Cov100` (`100%`) **`16.08 ms`** (~20× speedup); `C02_SmallPatch` (`4.1%`) **`2.12 ms`**; `C03_Fragmented` (`2.2%`, ~7.5 rects) **`2.32 ms`**.
- **Rasterization hotpaths (p50)**: `P01_SolidRect` **`7.49 ms`**, `P06_MaskText` **`9.58 ms`**, `C04_OverlapAlpha` **`13.49 ms`**, `P03_SdfRoundRect` **`31.20 ms`**, `P05_BlitNineSlice` **`33.59 ms`**, `P02_AlphaRect` **`38.76 ms`**.
- **Headroom**: `~256 KiB` free internal DMA SRAM; `stack_hwm = 4,800 B` on the 10 KiB main task stack; full-screen tear-free dual-strip DMA sustains **~59–60 fps**.
