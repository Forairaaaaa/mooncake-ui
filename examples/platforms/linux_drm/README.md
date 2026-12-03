# Linux DRM/KMS host

Embedded Linux host using pure Linux DRM/KMS UAPI ioctls (double-buffered dumb
buffers with atomic `FB_DAMAGE_CLIPS` partial updates when available, falling
back to legacy page flips or `SETCRTC` + `DIRTYFB`) and non-blocking `evdev`
input. No `libdrm.so` runtime dependency is required.

## Build on Linux

Requires CMake 3.21+, a C++20 compiler, and Linux DRM/input UAPI headers (e.g.,
`libdrm-dev` on Debian/Ubuntu; override header path with
`-DMCUI_DRM_UAPI_INCLUDE_DIR=/path/to/drm`). Run from the repository root:

```sh
cmake -S examples/platforms/linux_drm -B build/examples/linux-drm \
  -DCMAKE_BUILD_TYPE=Release -DMCUI_EXAMPLE_APP=l1_benchmark
cmake --build build/examples/linux-drm --parallel
./build/examples/linux-drm/mcui_example_linux_drm --frames 700
```

Supported apps: `l1_benchmark` (default), `l1_confetti`, `l1_thinking_orb`,
`l3_settings`, `l3_meters`. Pass `-DMCUI_EXAMPLE_FETCH_ASSETS=OFF` to skip
downloading fonts/icons for `l1_thinking_orb`, `l3_settings`, and `l3_meters`.

## Cross-build and deploy

Use a CMake cross-toolchain (`-DCMAKE_TOOLCHAIN_FILE=...`) or build in a target
Linux container (use `--platform linux/arm/v7` for 32-bit ARMhf):

```sh
docker run --rm --platform linux/arm64 \
  --mount "type=bind,source=${PWD},target=/work" -w /work ubuntu:24.04 \
  sh -eu -c '
    apt-get update && apt-get install -y --no-install-recommends build-essential cmake libdrm-dev
    cmake -S examples/platforms/linux_drm -B build/examples/linux-drm-arm64 \
      -DCMAKE_BUILD_TYPE=Release -DMCUI_EXAMPLE_APP=l1_benchmark
    cmake --build build/examples/linux-drm-arm64 --parallel
  '
```

Deploy and run on the target device:

```sh
TARGET_SSH=user@your-device
scp build/examples/linux-drm-arm64/mcui_example_linux_drm "${TARGET_SSH}:~/"
ssh "${TARGET_SSH}" '~/mcui_example_linux_drm --frames 700'
```

## Options

| Option | Behavior |
| :--- | :--- |
| `--device PATH` | DRM card node (default: auto-scan `/dev/dri/card*`). |
| `--input PATH` | `evdev` node (default: auto-scan `/dev/input/event*`). |
| `--frames N` | Exit after `N` frames (positive integer). |
| `--round` | Apply an elliptical display mask. |
| `--rotate 0\|90\|180\|270` | Clockwise logical rotation relative to the panel mode (default: `0`). |
| `--help` | Print usage and exit. |

Press `Ctrl+Q` / `Ctrl+C` or send `SIGINT`/`SIGTERM` to exit and restore the
original CRTC state.

## Notes

- Modesetting requires DRM master (`video` / `input` groups or root). Stop any
  compositor holding `/dev/dri/card*` first (`fuser -v /dev/dri/card*`).
- On multi-card systems, check `/sys/class/drm/card*-*/status` and pass `--device`.
