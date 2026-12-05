# Linux DRM/KMS OpenGL ES host

This host runs from a Linux console with DRM/KMS, GBM, EGL, and OpenGL ES 3.0.
It uses evdev for input and presents GBM buffers with DRM page flips. On
Raspberry Pi, enable the full KMS driver and use a Mesa driver that provides
GLES 3.0. On Debian, Ubuntu, or Raspberry Pi OS, install `build-essential`,
`cmake`, `pkg-config`, `libdrm-dev`, `libgbm-dev`, `libegl-dev`, and `libgles-dev`.

```sh
cmake -S examples/platforms/linux_drm_gles -B build/examples/linux-drm-gles \
  -DCMAKE_BUILD_TYPE=Release -DMCUI_EXAMPLE_APP=l1_cover_flow
cmake --build build/examples/linux-drm-gles --parallel
./build/examples/linux-drm-gles/mcui_example_linux_drm_gles --frames 600
```

Supported apps are `l1_cover_flow`, `l1_benchmark` (default), `l1_confetti`,
`l1_thinking_orb`, `l3_settings`, and `l3_meters`. For cross-compilation use a
Linux CMake toolchain and point pkg-config at the target sysroot. Copy the
executable to the target, with the matching runtime libraries installed.

| Option | Behavior |
| --- | --- |
| `--device PATH` | Select a DRM card. The default scans `/dev/dri/card0` through `card63`. |
| `--input PATH` | Select a single evdev device. The default scans available input devices. |
| `--frames N` | Exit after N page flips or initial presentations. |
| `--round` | Enable elliptical screen clipping and round-screen app layout. |
| `--help` | Print usage and exit. |

Use a free virtual terminal with permission to acquire DRM master and read
the selected evdev device. If modesetting is denied, switch away from or
stop the session currently controlling that card. Ctrl+C, SIGTERM, and the
evdev quit shortcut (Ctrl+Q) exit through the CRTC restoration path.
