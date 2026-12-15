# Hardware Integration Router & Shared Fundamentals

Start here whenever bringing up MooncakeUI on a new board, tuning display throughput, partitioning memory, or adding 2D hardware acceleration. Match a verified board profile first for the fastest path; if your hardware is not listed, route by display bus and platform below.

## 1. Fast Path: Verified Board & Archetype Profiles

Many embedded boards share the same MCU, display bus, RAM tier, and driver stack. Before designing a backend from scratch, check `hardware/boards/` for an exact or structurally similar board (same MCU family + bus class + driver stack), then compare the actual panel, clock limits, memory layout and driver behavior. Treat values from a similar board as starting points and verify them on the target.

| Board / Archetype | MCU & Display Bus | Driver Stack | Core Strategy | Reference Host | Recipe |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **M5Stack StopWatch (C152)** *(round QSPI AMOLED watches/wearables)* | ESP32-S3 + 80 MHz Octal PSRAM + CO5300 QSPI AMOLED (`468×466`, TE) | ESP-IDF + M5GFX / custom `DmaStripBackend` | `kPartialStrip`, `2×32`-row internal DMA SRAM strips, `align_x/y=2`, `kRgb565Swapped`, TE scanline `380`, main-loop CST820B polling for `l3_settings` | `examples/platforms/m5stack_stopwatch_c152/` | [m5stack-stopwatch-c152.md](hardware/boards/m5stack-stopwatch-c152.md) |
| **M5Stack Tab5** *(high-res MIPI-DSI tablets/wall panels)* | ESP32-P4 + Hex PSRAM + MIPI-DSI (default `720×1280`) | ESP-IDF 5.4+ + M5GFX (`Panel_DSI`) + PPA SRM | `kPartialStrip`, dual RGB565 strips, CPU1 raster worker, asynchronous PPA SRM (64-byte burst) or CPU fallback into one scanout destination | `examples/platforms/m5stack_tab5_esp32p4/` | [m5stack-tab5-esp32p4.md](hardware/boards/m5stack-tab5-esp32p4.md) |
| *(Add new verified boards here)* | — | — | — | — | [Template](hardware/boards/_template.md) |

When adding a newly tuned board, copy [hardware/boards/_template.md](hardware/boards/_template.md), keep it concise and delta-focused (link back to the bus modules below instead of repeating general theory), and register a one-line row in the table above.

## 2. General Path: Route by Display Bus, Driver & Acceleration

If no board profile matches your hardware, load only the module(s) that match your target:

| Target Display / Platform / Goal | Recommended `RenderMode` | Read |
| :--- | :--- | :--- |
| **Command-mode SPI / QSPI panels** (OLED / IPS / AMOLED) | `RenderMode::kPartialStrip` | [hardware/spi-qspi-cmd.md](hardware/spi-qspi-cmd.md) |
| **Video-mode RGB / MIPI-DSI panels** (high-res, external RAM) | `kDirectBuffer` or `kPartialStrip` with a scanout destination | [hardware/rgb-dsi-video.md](hardware/rgb-dsi-video.md) |
| **LovyanGFX / M5GFX quick bring-up** (`M5GfxBackend`) | `kPartialStrip` or `kDirectBuffer` | [hardware/m5gfx-lovyangfx.md](hardware/m5gfx-lovyangfx.md) |
| **Embedded Linux / SBC** (Raspberry Pi, DRM/KMS, GLES 3.0 `GlesRenderer`, fbdev, SDL2) | `RenderMode::kDirectBuffer` or `GlesRenderer` | [hardware/linux-sbc.md](hardware/linux-sbc.md) |
| **Zero-fork 2D HW acceleration & SIMD** (PPA, DMA2D, PXP, NEON, Helium, PIE) | Any | [hardware/hw-accel-simd.md](hardware/hw-accel-simd.md) |

## 3. Shared Cross-Platform Fundamentals

These rules apply across all MCU and SBC targets regardless of bus type.

### Host Ownership Boundary

Keep board-specific display initialization, pins and synchronization in the host. CPU hosts implement `mcui::render::IDisplayBackend`. GPU hosts own the graphics context and present the output of `GlesRenderer::RenderDisplayList`.

### Partitioning MCU Memory Domains (`IAllocator`)

Implement a host `mcui::render::IAllocator` mapping `MemoryDomain` to your platform's physical memory tiers:

- **`MemoryDomain::kDmaSram` (fast internal SRAM, DMA-capable)**: Dual strip buffers, small hot scratch buffers (`VectorScratch`, `EffectsScratch`), and frequent lookup tables.
- **`MemoryDomain::kDefault` (internal SRAM preferred)**: `DisplayList` arrays, `UiStateStore`, `FrameArena`, and small UI state.
- **`MemoryDomain::kPsramPreferred` / `kPsramRequired` (external PSRAM / SDRAM)**: Large low-frequency `OwnedSurface` caches (static dial plates, page transition snapshots), decoded photos, `GifPlayer` canvases, and large video-mode framebuffers.

### Platform Memory & Pixel-Format Pitfalls

- **Slow external RAM (e.g. SPI/OPI PSRAM)**: Avoid rasterizing every-frame CPU UI directly into external PSRAM. CPU read-modify-write blending over external buses is dramatically slower than rasterizing into internal SRAM strips and DMA-transferring out.
- **Cache-coherent DMA (e.g. Cortex-M7, RISC-V ESP32-P4)**: Align DMA buffers and strip strides to the hardware cache line size (query dynamically at runtime where supported, e.g. `esp_cache_get_alignment`). Never clean/invalidate partial unaligned cache lines that overlap unrelated heap allocations.
- **End-to-end byte-order alignment**: On big-endian SPI/QSPI RGB565 buses, configure `DisplayCaps::format`, strip `Surface::format`, and baked opaque assets identically to `PixelFormat::kRgb565Swapped` so blits stay pure `memcpy` with zero per-pixel byte swapping. Changing only one side shifts byte-swapping into software blit inner loops and can regress frame time.

## 4. Unlisted Hardware Bring-Up Checklist (Fallback)

When integrating a board not covered by an existing profile in `hardware/boards/`:

1. **Classify the display pipeline**. For command-mode SPI/QSPI, start with dual SRAM strips. For video-mode RGB/DSI, choose strip or full-surface rendering separately from scanout buffering. Check the Linux guide for DRM and GPU paths.
2. **Audit the real pixel path**: Inspect the underlying panel driver to verify there is no hidden intermediate PSRAM framebuffer copy or unconditional blocking DMA wait.
3. **Set exact `DisplayCaps`**: Match `width`/`height`, `format` (`kRgb565` vs `kRgb565Swapped`), hardware window alignment (`align_x`/`align_y`), and circular/bezel `IMaskSpanProvider` if applicable.
4. **Wire `IDisplayBackend` & `IAllocator`**: Follow the matching module under `hardware/` for DMA synchronization, TE/VSYNC handoff, and memory tiering.
5. **Verify before optimizing**: Pass Headless incremental vs full-frame pixel CRCs in the exact target `PixelFormat`, then run deterministic three-bucket HIL profiling (`render_us`, `present_wait_us`, `end_frame_us`) per [simulator-and-hil-testing.md](simulator-and-hil-testing.md) and [performance-and-caching.md](performance-and-caching.md).
