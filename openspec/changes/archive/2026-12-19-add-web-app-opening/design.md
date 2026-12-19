## Context

The Web workbench already supports CPU and GPU mesh replay. The visual reference is the final
interactive example under Raphael Salaja's Opening an App. Keep the Web prototype self-contained.

## Goals / Non-Goals

Show the changing silhouette and reversible motion with only taps. Keep Cover Flow as the
default. No new controls, public signatures, engine code, board integrations or dependencies.

## Decisions

- Add `examples/apps/l1_app_opening/app.cc` and `examples/apps/l1_app_opening/CMakeLists.txt`.
  Credit the reference and link the Tab5 hardware example at the top of the source.
  The existing `IExampleApp& MCUI_EXAMPLE_ENTRY_FN()` returns one static example instance.
  Own up to four independent card textures and meshes through frame consumption. A new
  launch can retire the least expanded outgoing card when all slots are occupied.
  Route each press front to back using the drawn contour, then retain the pressed identity.
  Cancel on drag, lost capture or resize. Reuse a returning card when reselected.
- Keep layout, three row and corner springs in app-local code. Advance the critical
  springs analytically and split the corner step at 10 ms on opening and 120 ms on closing.
  Interpolate the grid with a cubic B-spline, sample a centered crop and converge to the
  viewport mask. Keep motion values through reversals and resize. Use the measurements in
  [Web Kits](https://github.com/raphaelsalaja/web-kits/tree/main/packages/springboard)
  for calibration. Preserve the MIT notice in `examples/apps/l1_app_opening/NOTICE`.
- Keep home scale and focus independent of the current card. Generate continuous blur from
  shared alpha masks for icons and dock, with bounded storage and no per-frame heap use.
  Keep the foreground sharp and avoid capturing or blurring a full frame.
- Register in `examples/platforms/wasm/CMakeLists.txt` and `examples/platforms/wasm/main.cc`
  with a 402 by 874 default viewport, radius 62. Pass the browser motion preference using
  an example-specific user key in `examples/platforms/wasm/web/workbench.js`.
- Document in `examples/README.md` and `examples/platforms/wasm/README.md`. In
  `.github/workflows/pages.yml`, ship the MIT notice and update the expected app count to nine.
- Use the iPhone 17 Pro grid already used to size Dynamic Island. Share a 402 × 874,
  radius 62 entry in `examples/platforms/wasm/main.cc` across both apps and build modes.
  Update the Phone preset in `examples/platforms/wasm/web/index.html`. In
  `examples/platforms/wasm/web/workbench.js`, fit the visual preview to the stage
  independently of the phone framebuffer and map input through the displayed bounds.
  Use a continuous clip for both canvases at the phone preset, matching the existing
  Springboard corner geometry in `examples/apps/l1_app_opening/app.cc`. Keep the standard
  rounded mask for other sizes. This uses the normal viewport storage for 402 × 874
  even in small windows, with no additional render buffers.
- Reuse the phone clip path for the frame and keyboard focus outline in the workbench HTML.
  Keep the logical mask for app layout in the WASM host, with the browser handling the final
  phone crop for both renderers. Keep the existing hit target in
  `examples/apps/l1_dynamic_island/app.cc` when removing the theme button's outer circle.

## Risks / Trade-offs

A compact texture trades resolution for bounded storage. Check bilinear sampling and edge
coverage in motion, compare incremental output with full redraws and inspect resize behavior.
Keep temporary headless capture tooling outside the shipped platform lists.
