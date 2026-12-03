# Proposal: Add `linux_drm` Example Platform Host

## Why

`mooncake-ui` targets both MCUs and Embedded Linux SBCs, and `docs/ARCHITECTURE.md` explicitly describes connecting `IDisplayBackend` to Linux `DRM/KMS` and `evdev`. Today `examples/platforms/` only provides desktop `sdl`, `headless`, `wasm`, and ESP32 board hosts, leaving Embedded Linux developers and coding agents without a concrete, hardware-verified DRM/KMS + evdev reference host.

## Scope

- Add an independent example platform host under `examples/platforms/linux_drm/` following the `examples/common/example_app.h` (`IExampleApp`) contract.
- Implement a modern Linux `DRM/KMS` display backend (dumb buffers, double buffering with VSync page-flip / safe fallback, clean CRTC restore on exit/signals) and non-blocking `evdev` input forwarding (`/dev/input/event*`).
- Support all five existing example apps (`l1_benchmark`, `l1_confetti`, `l1_thinking_orb`, `l3_settings`, `l3_meters`) selectable via `-DMCUI_EXAMPLE_APP=<name>` (default: `l1_benchmark`).
- Support clean cross-compilation from host environments (e.g., macOS/Linux host or Docker cross-toolchain) with minimal target sysroot friction, documented in `examples/platforms/linux_drm/README.md`.
- Update `examples/README.md` and `docs/ARCHITECTURE.md` to register `linux_drm`.
- Verify end-to-end cross-compilation, deployment, rendering, input, and clean teardown on a real Embedded Linux device (Cardputer Zero).

## Non-Goals

- No legacy `fbdev` (`/dev/fb0`) backend.
- No new reusable library under `backends/` (the DRM/KMS + evdev glue stays self-contained inside `examples/platforms/linux_drm/` as a clean reference that agents and users can copy or adapt).
- No changes to `mcui::render`, `mcui::core`, or `mcui::kit` public C++20 APIs, ABI, memory model, or library sources.
- No GPL/LGPL source files vendored into the repository, and no hardcoded device IPs or credentials in committed files.

## Impact

- **Public API / ABI / Memory**: None. Core libraries (`include/`, `src/`, `backends/`) remain untouched.
- **Capabilities**: Introduces `linux-drm-platform` capability under `openspec/specs/linux-drm-platform/spec.md` upon archive.
