# Design: `examples/platforms/linux_drm/`

## 1. Architecture & File Layout

All implementation lives under `examples/platforms/linux_drm/` so core libraries (`include/`, `src/`, `backends/`) remain untouched and OS-agnostic.

### Planned Files
- **Add** `examples/platforms/linux_drm/CMakeLists.txt` — Independent top-level CMake project mirroring `examples/platforms/sdl/CMakeLists.txt` (supports `l1_confetti`, `l1_benchmark`, `l1_thinking_orb`, `l3_settings`, `l3_meters`; default `l1_benchmark`).
- **Add** `examples/platforms/linux_drm/drm_display.h` / `drm_display.cc` (or cohesive modular units alongside `main.cc`) — Direct Linux DRM/KMS UAPI wrapper (`<drm/drm.h>`, `<drm/drm_mode.h>` via `ioctl`) implementing `mcui::render::IDisplayBackend`.
- **Add** `examples/platforms/linux_drm/evdev_input.h` / `evdev_input.cc` — Non-blocking `/dev/input/event*` discovery and `InputEvent` translation (`<linux/input.h>`).
- **Add** `examples/platforms/linux_drm/main.cc` — CLI parsing, signal handling (`SIGINT`/`SIGTERM`), main frame loop, timing/frame report forwarding (`OnFrameComplete`), and graceful teardown.
- **Add** `examples/platforms/linux_drm/README.md` — Cross-compilation instructions (toolchain / Docker), target deployment & run steps, CLI options, and DRM master / permissions notes.
- **Modify** `examples/README.md` — Add `linux_drm` row to the Platforms table.
- **Modify** `docs/ARCHITECTURE.md` — Update the Embedded Linux paragraph to reference `examples/platforms/linux_drm/`.

> Note for implementer: Before finalizing DRM pixel format, connector/mode selection, panel rotation, and `evdev` key mapping, probe the target Cardputer Zero hardware over SSH to verify exact kernel DRM driver capabilities, native resolution/orientation, and `/dev/input/event*` device descriptors.

## 2. DRM/KMS Backend Design (Pure Linux UAPI)

Using Linux kernel UAPI ioctls (`DRM_IOCTL_MODE_GETRESOURCES`, `GETCONNECTOR`, `GETENCODER`, `GETCRTC`, `SETCRTC`, `CREATE_DUMB`, `MAP_DUMB`, `ADDFB`/`ADDFB2`, `RMFB`, `DESTROY_DUMB`, `PAGE_FLIP`, `DIRTYFB`) directly:
- **Zero external shared-library dependency**: Cross-compilation only needs a Linux C++20 cross-compiler (`aarch64-linux-gnu-g++` / `arm-linux-gnueabihf-g++`) with standard kernel headers—no target `libdrm` sysroot required.
- **Format negotiation**:
  - Prefer `DRM_FORMAT_RGB565` (16-bit) when the driver accepts `ADDFB2` with `RGB565` (or 16-bpp `ADDFB`), matching `mcui::render::PixelFormat::kRgb565` directly.
  - Otherwise fall back to 32-bit `XRGB8888` (`ADDFB` depth=24 bpp=32 or `ADDFB2` `DRM_FORMAT_XRGB8888`) and convert dirty spans from `kRgb565` or render natively in `kArgb8888` (whichever is faster and cleanest on the probed hardware; note `kArgb8888` in `mooncake-ui` is little-endian `0xAARRGGBB`, i.e., `B, G, R, A` in memory, which matches `DRM_FORMAT_XRGB8888` byte layout directly!).
- **Double buffering & `Compositor::RenderFrameSwap` invariant**:
  - `Compositor` in `kDirectBuffer` mode relies on `primary_surface` preserving the **immediately preceding frame's** pixels.
  - On a double-buffered swapchain (front/back dumb buffers), the back buffer is two frames old. Therefore, render into a persistent `OwnedSurface` (`primary_surface`) and copy/blit only the presented dirty rectangles (plus any prior-frame dirty rectangles since the last flip, or full-rect copy on first frame / rotation) into the back dumb buffer before flipping—eliminating both flicker and stale-region ghosting.
  - Support `DRM_IOCTL_MODE_PAGE_FLIP` with `poll()` on the DRM fd for VSync pacing; if the driver rejects `PAGE_FLIP` (e.g., some SPI/tinydrm drivers), cleanly fall back to `DRM_IOCTL_MODE_SETCRTC` + `DRM_IOCTL_MODE_DIRTYFB` (damage notification for SPI/MIPI DBI panels!).
  - Note: SPI/tinyDRM panels (such as ST7789 / ILI9341 / GC9A01 on Embedded Linux) often require `DRM_IOCTL_MODE_DIRTYFB` after writing to a dumb buffer if `SETCRTC` is not re-issued every frame. Probe the real Cardputer Zero DRM driver to confirm whether `PAGE_FLIP` or `DIRTYFB` is optimal.
- **Panel rotation**:
  - If the physical panel is mounted rotated relative to its natural landscape/portrait orientation, support `--rotate 0|90|180|270` (software-blitting from logical `OwnedSurface` into rotated dumb buffer coordinates, or DRM rotation property if supported).
- **CRTC state save & restore**:
  - Save the original `drm_mode_crtc` (fb_id, x, y, mode, mode_valid) before taking over, and restore it on teardown (including `SIGINT`/`SIGTERM` handled via a `volatile sig_atomic_t` flag checked in the main loop).

## 3. `evdev` Input Design

- Scan `/dev/input/event*` (or open explicit `--input <path>`), opening readable devices with `O_RDONLY | O_NONBLOCK | O_CLOEXEC`.
- Filter to devices advertising `EV_KEY`, `EV_ABS`, or `EV_REL` capabilities via `EVIOCGBIT`.
- Map Linux keycodes (`KEY_UP`, `KEY_DOWN`, `KEY_LEFT`, `KEY_RIGHT`, `KEY_ENTER`, `KEY_KPENTER`, `KEY_SPACE`, `KEY_ESC`, `KEY_BACKSPACE`, etc.) to `mcui::core::KeyCode` (`kUp`, `kDown`, `kLeft`, `kRight`, `kSelect`, `kBack`).
- Provide a clean keyboard quit chord (e.g. `Ctrl+C` / `Ctrl+Q` or `ESC` when not consumed, tuned to Cardputer Zero's actual keyboard layout) in addition to `SIGINT`/`SIGTERM`.
- Support single-touch/multi-touch `EV_ABS` (`ABS_X`/`ABS_Y` or `ABS_MT_POSITION_X`/`ABS_MT_POSITION_Y` scaled to logical display coordinates with rotation awareness) and rotary encoder `EV_REL` (`REL_WHEEL`/`REL_DIAL`).

## 4. Constraints & Verification

- Compile with `-Wall -Wextra -fno-exceptions -fno-rtti` (C++20).
- No dynamic allocations inside the per-frame render/present hot loop (dumb buffers, `OwnedSurface`, and `StaticDisplayList<256>` allocated once at init).
- Verify all existing repository gates (`headless`, `headless-all`, `ctest`, `sync_skill_refs.py --check`, `check_gates.py`) remain green alongside real-device cross-compiled verification on Cardputer Zero.
