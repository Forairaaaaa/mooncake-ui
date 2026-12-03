# Tasks: Add `linux_drm` Example Platform Host

## 1. Hardware & Environment Discovery (Cardputer Zero)
- [x] Probe target Embedded Linux hardware over SSH (`uname -m`, glibc/kernel version, `/dev/dri/*` connectors/modes/formats/driver, `/dev/input/event*` keyboard/pointer devices, DRM master ownership).
- [x] Verify cross-compilation toolchain availability (local cross-compiler or Docker Linux cross-toolchain) and confirm a minimal C++20 binary runs on the target.

## 2. Implement `examples/platforms/linux_drm/`
- [x] Create `examples/platforms/linux_drm/CMakeLists.txt` supporting `l1_confetti`, `l1_benchmark`, `l1_thinking_orb`, `l3_settings`, and `l3_meters` (default: `l1_benchmark`), compiling with C++20 `-Wall -Wextra -fno-exceptions -fno-rtti`.
- [x] Implement the pure Linux UAPI DRM/KMS display backend (`IDisplayBackend`) with connector/CRTC/mode discovery, pixel format negotiation, double-buffered dumb buffers with dirty-rect consistency (no stale-buffer ghosting), VSync page-flip / `DIRTYFB` handling, optional `--rotate`, and CRTC save/restore on exit & `SIGINT`/`SIGTERM`.
- [x] Implement non-blocking `evdev` input discovery and `mcui::core::InputEvent` translation (keyboard, pointer/touch, rotary encoder) with graceful fallback when no input device is present.
- [x] Implement `examples/platforms/linux_drm/main.cc` driving `IExampleApp` lifecycle, CLI options (`--device`, `--input`, `--frames`, `--round`, `--rotate`, `--help`), frame timing reports, and clean shutdown.

## 3. Documentation
- [x] Write `examples/platforms/linux_drm/README.md` covering cross-compilation, deployment, CLI options, and DRM/input permissions (no hardcoded private IPs or credentials).
- [x] Update `examples/README.md` and `docs/ARCHITECTURE.md` to list `examples/platforms/linux_drm/`.

## 4. Verification
- [x] Cross-compile `mcui_example_linux_drm` with zero warnings for `l1_benchmark`, `l1_thinking_orb`, and `l3_settings` (and verify remaining supported apps configure/build cleanly).
- [x] Deploy and run `l1_benchmark` (bounded `--frames`) and at least one interactive/animated app (`l3_settings` and/or `l1_thinking_orb`) on the real Cardputer Zero DRM display; verify visual output, input forwarding, frame timing output, and clean CRTC restore on exit.
- [x] Run repository host verification gates: `headless` and `headless-all` builds + `ctest`, `python3 tools/sync_skill_refs.py --check`, `python3 tools/check_gates.py`, and `git diff --check`.
