# Linux DRM/KMS host

Run an example full-screen from a Linux console, such as Raspberry Pi OS Lite.
The host uses a single connected DRM output and an optional evdev device. It
selects the connector's preferred mode when available. The root library build
has no Linux-specific dependencies.

## Build

On Raspberry Pi OS or Debian, install the C++ build tools and DRM headers.

```sh
sudo apt install build-essential cmake pkg-config libdrm-dev
cmake -S examples/platforms/linux_drm -B build/examples/linux_drm
cmake --build build/examples/linux_drm
ctest --test-dir build/examples/linux_drm --output-on-failure
```

`MCUI_EXAMPLE_APP` defaults to `l1_benchmark`. To build the interactive settings
app with the bundled fallback assets, use the following commands with Python 3
installed.

```sh
cmake -S examples/platforms/linux_drm -B build/examples/linux_drm_settings \
  -DMCUI_EXAMPLE_APP=l3_settings -DMCUI_EXAMPLE_FETCH_ASSETS=OFF
cmake --build build/examples/linux_drm_settings
```

## Run

Use a local console with access to the DRM primary device and the selected
input device. The example needs DRM master, so stop the desktop compositor
before running it. For running in a desktop session, use the [SDL host](../sdl/).
On Raspberry Pi OS, `kmsprint` can help identify the display connector.

```sh
./build/examples/linux_drm/mcui_example_linux_drm --frames 670
./build/examples/linux_drm_settings/mcui_example_linux_drm \
  --device /dev/dri/card1 --input /dev/input/event0
```

Replace the example device paths with the actual paths on your system.

- Omit `--device` to look for a usable primary DRM device. Use `--connector ID`
  with a DRM connector object ID to choose one explicitly.
- `--input` accepts one evdev node. It handles a mouse or a touchscreen that
  reports `ABS_X`, `ABS_Y`, and `BTN_TOUCH`. Touch coordinates map directly to
  the selected mode. Use a touch device with matching orientation. Navigation
  keys are forwarded to the app. Use the console's Ctrl+C to quit.
- Omit `--frames` to run until Ctrl+C or SIGTERM. On exit, the host attempts to
  restore the original CRTC mode or disable the previously unused CRTC.

The host renders to an RGB565 shadow surface and updates the inactive XRGB8888
scanout buffer before a page flip. It waits for flip completion before reusing
the previous front buffer. The host assumes one output for the selected CRTC,
an XRGB8888-compatible scanout plane, and a stable display connection during
the run.
