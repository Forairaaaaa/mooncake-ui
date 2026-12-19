# Proposal

## Why

Show how an embedded UI can open a full-screen card from any icon with visible directional
deformation. The interaction follows the final demo in Raphael Salaja's
[Opening an App](https://www.raphaelsalaja.com/work/apple#opening-an-app).

## What Changes

### Scope

Add `l1_app_opening` to the WebAssembly workbench and single-app Web build. Tap to open or
return, including during motion. Allow launching another visible icon during either transition.
Match the card to the icon and viewport corners and defocus the receding home layer. Credit
the reference and point readers to M5Tab5-UserDemo for an ESP32-P4 implementation.
Align App Opening, Dynamic Island and the Phone preset with the same iPhone 17 Pro
logical viewport. Fit the preview to the browser without reducing its render resolution.
Align the preview border with the opened card and show only the theme icon on Dynamic Island.

### Non-Goals

No playback controls, debug overlays inside the example, platform-specific drivers, native
example ports, new engine primitives, README GIF production or new website.

## Capabilities

### Modified Capabilities

- `gles-backend` — extend the workbench to nine examples with an interactive launch transition.

## Impact

Only example code, example documentation and the Pages smoke check change. The app uses public
L1 meshes and L2 springs with fixed storage. No library API, ABI, layer or dependency change.
