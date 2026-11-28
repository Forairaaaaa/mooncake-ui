# Command-Mode SPI / QSPI Display Integration

Use this guide for command-mode SPI or QSPI displays (OLED, IPS, AMOLED) on MCUs such as ESP32-S3, STM32, and RP2350.

> See [../hardware-and-acceleration.md](../hardware-and-acceleration.md) for shared `IAllocator` memory tiering, cache-line alignment, and byte-order rules.

## 1. Recommended Pipeline (`RenderMode::kPartialStrip`)

Command-mode panels hold their own GRAM inside the display controller, so the MCU does not need a full-screen framebuffer:

1. **Disable intermediate PSRAM framebuffers**: Check the panel driver and turn off any full-screen shadow buffer in PSRAM.
2. **Allocate two DMA-capable internal-SRAM strips**: Place both strips in `MemoryDomain::kDmaSram` (typically **16–48 rows** tall on 240–480 px panels). Dual strips let CPU rasterize strip `N+1` while DMA streams strip `N` over SPI/QSPI.
3. **Align byte order end-to-end**: Big-endian SPI/QSPI RGB565 buses should use `PixelFormat::kRgb565Swapped` identically across `DisplayCaps::format`, strip `Surface::format`, and baked opaque assets so blits stay pure `memcpy`.

If you are starting with LovyanGFX/M5GFX for quick bring-up (or already render into a strided PSRAM framebuffer), see [m5gfx-lovyangfx.md](m5gfx-lovyangfx.md).

## 2. High-Throughput Async Dual-Strip `IDisplayBackend`

Built-in `M5GfxBackend` is intentionally conservative (blocking on DMA at `Present()` entry and `EndFrame()`, without TE sync). When targeting smooth high-FPS updates on SPI/QSPI panels, implement a dedicated host `IDisplayBackend`:

1. **Wait only on slot collision**: In `WaitSurfaceReady(surface)`, block only when that exact strip buffer is still in flight on DMA. Never drain the entire pipeline unconditionally at the start of `Present()`.
2. **Overlap strip 0 with TE sync**: If the panel exposes a tear-effect (TE) pin, let the CPU rasterize the first strip during the previous scanout, then wait on the TE semaphore (always with a bounded timeout) right before submitting the first `Present()`. Tune the panel's TE scanline register based on measured `render_us`.
3. **Optional trailing-DMA deferral**: `EndFrame()` may return without blocking on the last strip's DMA so the CPU can advance app logic and record the next frame. If you defer trailing DMA, explicitly flush and verify all four lifecycle paths:
   - Same-slot reuse inside `WaitSurfaceReady()`
   - Idle polling when no frame is rendered
   - Next frame's `BeginFrame()`
   - Screen teardown or strip buffer deallocation
4. **Hardware window alignment & masks**:
   - Set `DisplayCaps::align_x` and `DisplayCaps::align_y` to match panel addressing constraints (e.g. 2-pixel alignment on QSPI AMOLEDs).
   - For circular or non-rectangular displays, attach a static per-row `IMaskSpanProvider` LUT on `DisplayCaps::mask` so rasterization and clears automatically skip invisible pixels.

## 3. Tuning & Verification Checklist

- **Strip height sweet spot**: Too short (4–8 rows) inflates command replay and bus window setup overhead; too tall wastes internal SRAM after DMA setup is amortized. Start at 16–32 rows and measure.
- **Dirty-rect granularity**: Keep moderate `DirtyConfig::max_rects` (e.g. 6–8) unless bus window-setup overhead is unusually high; avoid `max_rects = 1` if it forces repainting large static gaps.
- **Headless parity**: Verify incremental vs full-frame CRCs in `HeadlessBackend` using `RenderMode::kPartialStrip` and `PixelFormat::kRgb565Swapped`.
- **On-device profiling**: Split frame time into `render_us`, `present_wait_us`, and `end_frame_us` (see [../performance-and-caching.md](../performance-and-caching.md)) and visually verify there is no tearing or `offset_x/y` misalignment on real glass.
