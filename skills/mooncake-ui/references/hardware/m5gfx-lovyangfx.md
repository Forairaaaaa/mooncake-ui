# M5GFX / LovyanGFX Adapter (`M5GfxBackend`)

For LovyanGFX or M5GFX displays, put `backends/m5gfx` on the include path and use
`#include "m5gfx_backend.h"`. The ESP-IDF component already exports this path.

> See [../api/backends.md](../api/backends.md) for the exact `M5GfxBackend` and `M5GfxBackendConfig` signatures.

## 1. Quick Configuration & Pixel Format Alignment

Configure `M5GfxBackendConfig` to match your panel's physical constraints:

- **`byte_swap_565 = true` (default)**: Selects `PixelFormat::kRgb565Swapped` for big-endian SPI/QSPI RGB565 panels. Keep strip targets and baked opaque assets in `kRgb565Swapped` as well so blits avoid per-pixel byte swapping.
- **`align_x` / `align_y`**: Set to panel window alignment constraints (e.g. `2` on QSPI AMOLEDs).
- **`mask`**: Attach a static `IMaskSpanProvider` for circular or non-rectangular displays.
- **`use_dma = true`**: Enables async DMA submission where the underlying LovyanGFX/M5GFX device supports it.

## 2. `kPartialStrip` vs `kDirectBuffer` + DMA Staging

Choose the transfer mode that matches how your host owns framebuffers:

- **Contiguous RGB565 (`RenderMode::kPartialStrip`)**: Contiguous strip buffers are sent directly to the panel without staging copies.
- **Strided PSRAM framebuffer (`RenderMode::kDirectBuffer` + `dma_staging_pixels`)**: When the host renders into a strided framebuffer and presents narrow dirty sub-rects, supply DMA-accessible internal-SRAM staging storage via `dma_staging_pixels` and `dma_staging_capacity_px`.
  - When the primary staging buffer fits at least one row, `M5GfxBackend` packs up to `dma_staging_capacity_px / width` rows per DMA burst (otherwise it falls back to synchronous row transfers).
  - Keep staging storage separate from render surfaces and valid through `EndFrame()`.
  - Supply a separate `dma_staging_pixels_alt` buffer (same capacity) to overlap CPU row-packing with the previous DMA transfer. A null alternate or one aliasing the primary uses single buffering.

## 3. Built-In Conservatism & When to Graduate to a Custom Backend

`M5GfxBackend` prioritizes safety and broad compatibility across LovyanGFX/M5GFX devices:

- Each DMA dispatch waits for the previous transfer.
- `WaitSurfaceReady()` waits whenever the given surface starts at the active DMA buffer.
- `EndFrame()` always drains pending DMA before returning.
- No TE pin synchronization or trailing-DMA deferral is built in.

**When to switch**: If three-bucket profiling shows `present_wait_us + end_frame_us` dominating on a high-FPS SPI/QSPI or AMOLED panel, implement a dedicated host `IDisplayBackend` following [spi-qspi-cmd.md](spi-qspi-cmd.md) (disabling any panel PSRAM framebuffer, using dual internal-SRAM strips, slot-only `WaitSurfaceReady()`, and optional TE sync / trailing-DMA deferral).
