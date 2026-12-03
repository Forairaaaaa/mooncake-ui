# linux-drm-platform Specification

## Purpose

Defines the standalone Embedded Linux DRM/KMS and `evdev` example platform host (`examples/platforms/linux_drm/`), covering C++20 cross-compilation without target `libdrm` runtime lock-in, double-buffered dumb-buffer presentation with dirty-rect consistency and CRTC restoration, non-blocking input forwarding, CLI controls, and repository documentation.

## Requirements

### Requirement: Independent `linux_drm` Example Host Build and App Selection
The repository SHALL provide an independently buildable CMake project at `examples/platforms/linux_drm/` that integrates with `examples/common/example_app.h` (`IExampleApp`) and compiles cleanly under C++20 with `-Wall -Wextra -fno-exceptions -fno-rtti`.

#### Scenario: Select any supported example app via `MCUI_EXAMPLE_APP`
- **WHEN** `examples/platforms/linux_drm` is configured with `-DMCUI_EXAMPLE_APP=<app>` where `<app>` is one of `l1_benchmark`, `l1_confetti`, `l1_thinking_orb`, `l3_settings`, or `l3_meters` (defaulting to `l1_benchmark`)
- **THEN** CMake configures and builds `mcui_example_linux_drm` linked against `mcui_example_<app>` with zero compiler warnings and no exceptions or RTTI enabled.

#### Scenario: Reject unsupported example app names
- **WHEN** `examples/platforms/linux_drm` is configured with an unrecognized `MCUI_EXAMPLE_APP` value
- **THEN** CMake fails configuration with a clear error listing the supported app names.

#### Scenario: Cross-compilation without target `libdrm` sysroot lock-in
- **WHEN** `examples/platforms/linux_drm` is cross-compiled with a standard Linux C++20 cross-toolchain (providing standard Linux kernel UAPI headers `<drm/drm.h>`, `<drm/drm_mode.h>`, and `<linux/input.h>`)
- **THEN** the target binary links cleanly without requiring a target `libdrm` development sysroot or vendored GPL/LGPL code.

### Requirement: DRM/KMS Display Output and Lifecycle Safety
The `linux_drm` host SHALL render frames through `mcui::render::Compositor` to a Linux DRM/KMS display device using dumb buffers and SHALL preserve display cleanliness and CRTC state across normal and signal-interrupted exits.

#### Scenario: Auto-discover active connector, CRTC, and mode
- **WHEN** `mcui_example_linux_drm` starts with the default DRM device (or a caller-specified `--device <path>`)
- **THEN** it opens the DRM node, selects a connected display connector and compatible CRTC/mode, allocates dumb framebuffer(s) matching a supported pixel format (preferring native `RGB565` or `XRGB8888`/`ARGB8888`), and initializes `IExampleApp` with the resolved `DisplayCaps`.

#### Scenario: Double-buffered presentation without dirty-rect ghosting
- **WHEN** `Compositor::RenderFrameSwap` emits partial dirty rectangles across consecutive frames on a double-buffered DRM/KMS swapchain
- **THEN** each presented back buffer reflects the complete up-to-date frame contents (via a persistent render surface blitted/converted into the back dumb buffer or equivalent dirty-rect carry-over) with no stale-buffer flicker or ghosting.

#### Scenario: Clean CRTC restore and teardown on exit or signal
- **WHEN** the host exits after reaching `--frames N`, receives a quit key, or catches `SIGINT` / `SIGTERM`
- **THEN** it calls `app.Shutdown()`, restores the saved CRTC mode/framebuffer state, releases DRM dumb buffers and file descriptors, and exits cleanly with status 0.

#### Scenario: Fail cleanly without exceptions when DRM initialization fails
- **WHEN** the DRM device cannot be opened, has no connected display, lacks DRM master permissions, or fails dumb-buffer allocation
- **THEN** the host prints a diagnostic message to `stderr`, releases any partially acquired resources, and exits with a non-zero status code.

### Requirement: Non-Blocking Linux `evdev` Input Forwarding
The `linux_drm` host SHALL support non-blocking input from Linux `evdev` (`/dev/input/event*`) devices and translate events into `mcui::core::InputEvent` calls on `IExampleApp::OnInput`.

#### Scenario: Forward keyboard, pointer/touch, and rotary encoder events
- **WHEN** an opened `evdev` device emits navigation/select/back keys, pointer/touch press/move/release events, or relative wheel/encoder ticks
- **THEN** the host translates them into corresponding `mcui::core::InputEvent` values (`kKeyDown`/`kKeyUp`, `kPointerDown`/`kPointerMove`/`kPointerUp`, `kEncoderDelta`) with monotonic timestamps and dispatches them to `app.OnInput(...)`.

#### Scenario: Graceful degradation when no input device is available
- **WHEN** no readable `/dev/input/event*` device is present or `--input` is omitted on a display-only setup
- **THEN** the host continues running display rendering normally without crashing or failing startup.

### Requirement: CLI Controls and Documentation
The `linux_drm` host SHALL provide standard CLI options for headless/automated runs and hardware adaptation, and SHALL be documented in the repository guides.

#### Scenario: Bounded frame run and device overrides via CLI
- **WHEN** `mcui_example_linux_drm` is invoked with `--frames N`, `--device <path>`, `--input <path>`, `--round`, `--rotate <0|90|180|270>` (if supported), or `--help`
- **THEN** the host validates arguments without exceptions, applies the requested options (stopping cleanly after `N` frames when `--frames N` is set), and exits non-zero with usage text on invalid arguments.

#### Scenario: Repository documentation reflects `linux_drm`
- **WHEN** `examples/platforms/linux_drm/` is added
- **THEN** `examples/platforms/linux_drm/README.md` documents cross-compilation, deployment, CLI options, and troubleshooting, and `examples/README.md` and `docs/ARCHITECTURE.md` list the `linux_drm` platform host without hardcoding private host IPs or credentials.
