## 1. Implementation

- [x] 1.1 Add the credited Web example, responsive layout, nonlinear mesh, reversible input and reduced motion.
- [x] 1.2 Register bundled and standalone builds, relay the motion preference, document the demo and update the Pages app count and license packaging.

## 2. Verification

- [x] 2.1 Validate the change, check layering and comments, build headless and headless-all with zero warnings, run unit tests and python3 tools/check_gates.py, verify PNG, dirty PNG, JSON and pixel parity, and test native smoke, WASM builds and browser interaction.

## 3. Interaction and motion refinement

- [x] 3.1 Match the measured launch, crop, row timing and two-stage corner response. Add independent home defocus.
- [x] 3.2 Route taps through the displayed geometry, preserve motion on rapid switches and cancel aborted presses.
- [x] 3.3 Verify rapid switching locally, compare reference frames and verify normal and reduced motion, browser rendering, headless pixel parity, builds, tests and gates.

## 4. Phone viewport

- [x] 4.1 Align both phone defaults, the Phone preset and the continuous screen outline, preserving logical resolution on smaller stages and testing the registered dimensions.
- [x] 4.2 Check both standalone builds and the bundle, browser preview sizing, input, CPU and GPU corners, headless pixels and diagnostics, zero-warning tests and gates.

## 5. Phone preview details

- [x] 5.1 Align the phone frame with the full-screen card and remove the Dynamic Island theme button outline while retaining its hit target.
- [x] 5.2 Verify the corners and both themes in the browser, rebuild the bundle and single apps, check headless pixels and diagnostics, and run tests and gates.
