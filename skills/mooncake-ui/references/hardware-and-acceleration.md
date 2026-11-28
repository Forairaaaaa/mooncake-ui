# Hardware Integration, Memory Domains & 2D Acceleration

This reference covers connecting displays, choosing rendering modes, partitioning MCU memory domains, and adding hardware 2D/SIMD acceleration without forking MooncakeUI.

## 1. Display Bus & Backend Architecture

Keep all board-specific pins, bus initialization, panel commands, and tear-effect (TE) interrupts in the host project, exposed to MooncakeUI through `mcui::render::IDisplayBackend`.

| Display / Bus Class | Recommended `RenderMode` | Backend Strategy |
| :--- | :--- | :--- |
| **Command-mode SPI / QSPI panels** (OLED / IPS / AMOLED) | `RenderMode::kPartialStrip` | Disable any intermediate full-screen PSRAM framebuffer in the panel driver. Allocate two DMA-capable internal-SRAM strips (typically 16-48 rows) so CPU rasterization overlaps bus DMA. |
| **Video-mode RGB / MIPI-DSI panels** (large resolutions, external RAM) | `RenderMode::kDirectBuffer` | Render into the display framebuffer (or double buffer with VSYNC swap). Combine with hardware 2D acceleration (PPA / DMA2D / PXP) when pixel counts are high. |
| **Quick bring-up / desktop simulation** | `kPartialStrip` or `kDirectBuffer` | Use built-in `M5GfxBackend` (for LovyanGFX/M5GFX), `HeadlessBackend` (CI/CLI), or `WasmBackend` (browser). |

### High-Throughput Async Dual-Strip Pipeline vs DMA Staging

Choose the strip/DMA strategy that matches your actual framebuffer ownership:

- **Direct dual internal-SRAM strips (`kPartialStrip`, preferred when no PSRAM framebuffer is needed)**: Render directly into two DMA-capable internal-SRAM strips and stream straight to the SPI/QSPI panel while CPU rasterizes the next strip.
- **`M5GfxBackend` DMA staging (`kDirectBuffer` + `dma_staging_pixels`)**: Use when the host already renders into a strided PSRAM framebuffer and needs to pack narrow dirty sub-rects into contiguous internal-SRAM bursts for DMA transfer.

`M5GfxBackend` is intentionally conservative (it waits for DMA at `Present()` entry and `EndFrame()`, without TE sync). When targeting smooth high-FPS updates on SPI/QSPI panels, implement a host `IDisplayBackend`:

1. **Wait only on slot collision**: In `WaitSurfaceReady(surface)`, block only when that exact strip buffer is still in flight on DMA. Never drain the pipeline unconditionally at the start of `Present()`.
2. **Overlap strip 0 with TE sync**: If the panel exposes a TE pin, let the CPU rasterize the first strip during the previous scanout, then wait on the TE semaphore (always with a bounded timeout) right before submitting the first `Present()`. Tune the panel's tear-effect scanline register based on measured `render_us`.
3. **Optional trailing-DMA deferral**: `EndFrame()` may return without blocking on the last strip's DMA so the CPU can advance app logic and record the next frame. If you defer trailing DMA, explicitly flush and verify all four lifecycle paths:
   - Same-slot reuse inside `WaitSurfaceReady()`
   - Idle polling when no frame is rendered
   - Next frame's `BeginFrame()`
   - Screen teardown or strip buffer deallocation
4. **Hardware window alignment & masks**: Set `DisplayCaps::align_x` / `align_y` to match panel addressing constraints (e.g. 2-pixel alignment on QSPI AMOLEDs). For circular or non-rectangular displays, attach a static per-row `IMaskSpanProvider` LUT on `DisplayCaps::mask` so rasterization and clears automatically skip invisible pixels.

### Video-Mode RGB / MIPI-DSI Double-Buffer Ownership & Dirty-Rect Replay

Never push dirty rects directly into a video-mode framebuffer that the display controller is actively scanning out—Headless pixel CRCs will pass while physical hardware exhibits tearing and stutter. Structure video-mode backends around three explicit ownership roles:

1. **Map ownership clearly**: Separate the logical canvas (or compositor target), the **front scanout buffer** (owned by the panel controller), and the **back writable buffer** (owned by the UI task). Collect dirty rects for the frame, write only to the back buffer, and submit a single flip once compositing finishes.
2. **Distinguish copy completion from scanout handoff**: A DMA/PPA copy completing only means pixels reached the back buffer—not that the old front buffer is safe to overwrite. Track the driver's real frame-boundary swap event (for example, ESP-IDF DPI `on_frame_buf_complete`) before recycling the previously scanned buffer.
3. **Compensate alternating-buffer dirty rects**: When alternating buffers A and B, if frame N updates the left side in A and frame N+1 updates the right side in B, buffer B still holds stale pixels on the left. Replay `prev_frame_dirty ∪ curr_frame_dirty` from the latest logical surface (or keep both frames' dirty lists) so both buffers stay pixel-coherent across swaps.
4. **Guard external-RAM bandwidth & underruns**: High-resolution RGB/MIPI-DSI panels scanning directly from external PSRAM can hit bus underruns (solid-color flashes or corruption) when CPU/DMA traffic saturates PSRAM. Verify L2 cache size/line alignment, PSRAM clock/XIP configuration, and native UART underrun logs on real hardware.
5. **Verify timing on real glass**: Pair Headless pixel equivalence checks with on-device HIL playback logging input-to-present latency, UI build, raster, copy, scanout wait, panel `scanout` rate, and achieved commit FPS.

## 2. Partitioning MCU Memory Domains

Implement a host `mcui::render::IAllocator` mapping `MemoryDomain` to your platform's physical memory tiers:

- **`MemoryDomain::kDmaSram` (fast internal SRAM, DMA-capable)**: Dual strip buffers, small hot scratch buffers (`VectorScratch`, `EffectsScratch`), and frequent lookup tables.
- **`MemoryDomain::kDefault` (internal SRAM preferred)**: `DisplayList` arrays, `UiStateStore`, `FrameArena`, and small UI state.
- **`MemoryDomain::kPsramPreferred` / `kPsramRequired` (external PSRAM / SDRAM)**: Large low-frequency `OwnedSurface` caches (static dial plates, page transition snapshots), decoded photos, `GifPlayer` canvases, and large video-mode framebuffers.

### Platform Memory Pitfalls

- **Slow external RAM (e.g. SPI/OPI PSRAM)**: Avoid rasterizing every-frame CPU UI directly into external PSRAM. CPU read-modify-write blending over external buses is dramatically slower than rasterizing into internal SRAM strips and DMA-transferring out.
- **Cache-coherent DMA (e.g. Cortex-M7, RISC-V ESP32-P4)**: Align DMA buffers and strip strides to the hardware cache line size (query dynamically at runtime where supported, e.g. `esp_cache_get_alignment`). Never clean/invalidate partial unaligned cache lines that overlap unrelated heap allocations.
- **Byte-order alignment**: On big-endian SPI/QSPI RGB565 buses, configure `DisplayCaps::format`, strip `Surface::format`, and baked opaque assets identically to `PixelFormat::kRgb565Swapped` so blits stay pure `memcpy` with zero per-pixel byte swapping.

## 3. Zero-Fork Hardware 2D & SIMD Acceleration

MooncakeUI supports hardware 2D engines (PPA, DMA2D, PXP) and CPU SIMD (NEON, Helium, Xtensa PIE) through two zero-fork hooks:

1. **Fine-grained delegation (`IBlitFillAccelerator` + `SoftwareRasterizer::SetAccelerator`)**: Preferred for PPA / DMA2D / SIMD fills and blits. Implement `TryFillRect`, `TryBlitSurface`, and `FinishSurface` (defaulting to `false`/no-op). `SoftwareRasterizer` handles clipping, row/alpha mask guards, rounded-rect interior splitting (CPU corners/borders first, then HW middle fill), and automatic `FinishSurface(target)` before any CPU fallback write.
2. **Full `IRasterizer` decorator (`IRasterizer::FinishSurface`)**: Wrap `SoftwareRasterizer` when you need full command-stream interception.

```cpp
virtual void FinishSurface(const Surface& target) {}
```

`Compositor` and `RenderToSurface` call `FinishSurface(target)` at every write-then-read or present boundary (before `Present`, before `Effects` input snapshots, before borrowing `CustomPixelPass` output, and at `RenderToSurface` completion).

### Implementing a Host Accelerator or `IRasterizer` Decorator

Wrap `SoftwareRasterizer` in your host project without modifying `mooncake-ui`:

1. **Copy command data by value**: Enqueue into a fixed-capacity command ring; never store `&cmd` pointers (clear paths pass stack temporaries).
2. **Forward `PrepareFrame`**: Delegate `PrepareFrame(list, viewport)` to the wrapped `SoftwareRasterizer`.
3. **Preserve strict ordering**: Whenever falling back to `SoftwareRasterizer::Draw()` on a target that has pending async HW operations, call `FinishSurface(target)` first.
4. **Manage cache & ownership safely**:
   - Track parent allocations and ensure every cache-aligned HW transfer window lies strictly inside its allocation.
   - Distinguish read-only sources from read-write targets so read-only textures do not incur redundant cache invalidations.
   - Use non-blocking HW submission with bounded timeouts (never infinite waits that trigger watchdogs).
5. **Separate exact vs approximate verification**:
   - Verify fills, 1:1 blits, and orthogonal rotations as **bit-exact** (`0` mismatched pixels against `SoftwareRasterizer`).
   - Verify alpha blends, A8 tinting, and bilinear scaling with explicit per-channel LSB error bounds.
6. **Profile before writing SIMD/HW code**: If `render_us` is already shorter than DMA transfer time under `-O2`, CPU rasterization is already hidden behind the bus and hardware acceleration will not raise FPS.
