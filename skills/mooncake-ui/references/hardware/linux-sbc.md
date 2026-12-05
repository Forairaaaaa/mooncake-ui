# Embedded Linux & SBC Display Integration

Use this guide when integrating MooncakeUI on Embedded Linux or Single-Board Computers (Raspberry Pi, Allwinner/Rockchip/i.MX ARM Linux boards) via either a CPU `mcui::render::IDisplayBackend` or the direct GPU `mcui::backend::GlesRenderer` (`backends/gles/`).

> See [../hardware-and-acceleration.md](../hardware-and-acceleration.md) for shared ownership rules, [../api/backends.md](../api/backends.md) for `GlesRenderer` / `GlApi`, [hw-accel-simd.md](hw-accel-simd.md) if CPU profiling warrants NEON acceleration, and the repository's reference hosts at `examples/platforms/linux_drm/` (CPU pure-UAPI DRM/KMS + `evdev`, zero `libdrm.so` runtime lock-in) and `examples/platforms/linux_drm_gles/` (DRM/KMS + GBM + EGL + GLES 3.0 GPU direct-to-display).

## 1. Choosing the Linux Display Backend

All Linux display backends typically use `RenderMode::kDirectBuffer`:

| Linux Display Stack | Best For | Integration Strategy |
| :--- | :--- | :--- |
| **DRM / KMS + GBM + EGL + GLES 3.0** (`mcui::backend::GlesRenderer`) | GPU-equipped Linux SBCs (Raspberry Pi VC4/V3D, RK3566/RK3588) needing 60 FPS 2.5D meshes or real-time frosted glass without X11/Wayland (reference: `examples/platforms/linux_drm_gles/`, desktop preview: `examples/platforms/sdl_gles/`) | Load `GlApi` via `eglGetProcAddress` with `dlsym(RTLD_DEFAULT, ...)` core fallback, initialize `GlesRenderer` with `GlProfile::kGles300`, and replay `DisplayList` directly into the EGL framebuffer with zero per-frame `glReadPixels`. Use declarative `Canvas::BackdropBlur` rather than CPU-only `CustomPixelPass`. |
| **DRM / KMS** (`dumb buffer` + atomic damage / page flip) | Tear-free embedded appliances and kiosks without X11/Wayland or 3D GPU (reference: `examples/platforms/linux_drm/`) | Use pure Linux DRM UAPI ioctls (`<drm/drm.h>`, `<drm/drm_mode.h>`) to avoid target `libdrm.so` sysroot lock-in. Allocate two dumb buffers, keep a persistent `OwnedSurface` to catch up previous-frame dirty rects before drawing, and prefer atomic `FB_DAMAGE_CLIPS` page flips (falling back to legacy `PAGE_FLIP` or `SETCRTC` + `DIRTYFB`). Save and restore CRTC state on exit/`SIGINT`/`SIGTERM`. |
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
