# Embedded Linux & SBC Display Integration

Use this guide when integrating MooncakeUI on Embedded Linux or Single-Board Computers (Raspberry Pi, Allwinner/Rockchip/i.MX ARM Linux boards) via a host `mcui::render::IDisplayBackend`.

> See [../hardware-and-acceleration.md](../hardware-and-acceleration.md) for shared `IDisplayBackend` ownership rules and [hw-accel-simd.md](hw-accel-simd.md) if profiling warrants NEON acceleration.

## 1. Choosing the Linux Display Backend

All Linux display backends typically use `RenderMode::kDirectBuffer`:

| Linux Display Stack | Best For | Integration Strategy |
| :--- | :--- | :--- |
| **DRM / KMS** (`dumb buffer` + page flip / atomic commit) | Tear-free embedded appliances and kiosks without X11/Wayland | Allocate two dumb buffers, render dirty rects into the back buffer, and flip on VSYNC. Replay `prev_frame_dirty ∪ curr_frame_dirty` across alternating buffers (same rule as [rgb-dsi-video.md](rgb-dsi-video.md)). |
| **Linux fbdev** (`/dev/fb0` `mmap`) | Quick bring-up on legacy kernels or simple SPI/TFT framebuffer drivers | Prefer a shadow framebuffer (or double-buffered `FBIOPAN_DISPLAY`) over writing mid-scanout directly into `/dev/fb0`. |
| **SDL2** (`SDL_Texture` streaming) | Desktop/Wayland/X11 bring-up, prototyping, and windowed appliances | Maintain an RGB565 (or converted RGBA/XRGB) buffer, call `SDL_UpdateTexture` on dirty rects in `Present()`, and `SDL_RenderPresent()` in `EndFrame()`. |

## 2. Pixel Format, Memory & Timing Notes

- **Native endianness (`PixelFormat::kRgb565`)**: ARM and x86 Linux systems are little-endian and do not need SPI byte-swapping. If the display plane is 32-bit (`XRGB8888`/`ARGB8888`), either keep the compositor target in `kRgb565` and expand dirty rects during `Present()` (using NEON when available) or match the host conversion path cleanly.
- **Allocator & heap**: Standard heap (`StdHeapAllocator`) is fine for initialization and `OwnedSurface` caches on Linux; keeping L1/L2 hot paths allocation-free still avoids allocator jitter on low-power SBCs.
- **Frame pacing**: Pace the UI loop against DRM page-flip events or a monotonic clock (`CLOCK_MONOTONIC`), gating sleep with `HasActiveAnimations()` so idle screens consume near-zero CPU.

## 3. Input Bridging

Map Linux input sources into `mcui::core::InputEvent` (see [../api/core.md](../api/core.md)):

- **Touch / Mouse / Keys / Encoders**: Read `/dev/input/event*` via `evdev` or `libinput` (for DRM/fbdev) or translate `SDL_Event` (for SDL2) into pointer, key, and encoder detent events before stepping `GestureRecognizer` / `FocusManager`.
- **Decouple blocking I/O**: Poll input non-blockingly (`poll`/`epoll` with timeout aligned to the next animation tick) rather than blocking the render loop.
