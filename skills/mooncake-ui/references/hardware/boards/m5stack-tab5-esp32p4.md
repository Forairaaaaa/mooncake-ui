# Board Profile: M5Stack Tab5 (ESP32-P4)

> **Underlying Bus & Acceleration Guides**: [../rgb-dsi-video.md](../rgb-dsi-video.md) (primary video-mode DPI path) · [../hw-accel-simd.md](../hw-accel-simd.md) (hardware 2D/PPA patterns)

Host: `examples/platforms/m5stack_tab5_esp32p4/` (ESP-IDF 5.4+, M5GFX).
See its README for P4 revision settings and the Cover Flow partition overlay.

## Rendering and transfer

- `main/main.cc` uses `kPartialStrip`, native RGB565 at 720×1280, and an 85% full-frame threshold.
  The frame arena uses 64 KiB. Vector and Effects add 64 KiB and 128 KiB of scratch respectively.
- `main/tab5_display.h` tries two 128-byte-aligned internal DMA strips at 64, 48, 32 or 16 rows
  with 48 KiB of DMA headroom, then falls back to two 64-row PSRAM strips (90 KiB each).
- `main/tab5_dual_core.h` splits eligible meshes by column and fills and blits by row.
  Rendering stays on the main task if the CPU1 worker fails to start.
- Asynchronous PPA SRM uses 64-byte bursts and 16×1 alignment at rotation 0, 16×16 otherwise.
  The CPU fallback copies or rotates pixels and calls `esp_cache_msync` on affected rows.
- `WaitSurfaceReady` protects each strip until its transfer completes. `EndFrame` drains both.
  Both target one scanout buffer, so tearing is possible. See [double buffering](../rgb-dsi-video.md#2-double-buffered-scanout).

## Diagnostics

- The main loop polls available touch at least 8 ms apart in interactive builds.
- FPS excludes idle frames. `present_us` includes transfer submission and strip waits.

## Historical direct-buffer measurements

These ESP-IDF 5.4 results used a 360 MHz P4, a PSRAM `kDirectBuffer` and one scanout buffer.

- **Landscape (`1280×720`, `rotation = 1`, PPA SRM burst=32)**:
  - `C01_Static`: **`0.09 ms`** p50 (`0.0%` dirty, 40/40 idle, `present_us = 0`).
  - Dirty-rect scaling: `C05_Cov01` (`1.0%`) **`0.94 ms`** vs `C05_Cov100` (`100%`) **`78.91 ms`** (`render 18.75 ms` + `present 60.10 ms`; ~84× speedup).
  - `P05_BlitNineSlice`: **`79.64 ms`** p50 (`render 61.80 ms`).
- **Native Portrait (`720×1280`, `rotation = 0`, direct row `memcpy`)**:
  - Full-frame `C05_Cov100` drops to **`47.50 ms`** (~40% faster than landscape: `present` drops from `60.10 ms` to **`28.61 ms`**, while `render` stays `18.85 ms`).
  - Rasterization hotpaths (p50): `C04_OverlapAlpha` **`55.94 ms`**, `P05_BlitNineSlice` **`73.36 ms`**, `P03_SdfRoundRect` **`104.50 ms`**, `P02_AlphaRect` **`169.44 ms`**.
- **Headroom**: `~27.4 MB` free PSRAM, `stack_hwm = 5,048 B` on the 8 KiB main task stack.
