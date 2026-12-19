## MODIFIED Requirements

### Requirement: WASM workbench bundles all examples with dynamic resize, corner radius, and WebGL 2.0 GPU replay
`examples/platforms/wasm/` SHALL default to `MCUI_EXAMPLE_APP=all` (bundling all 9 examples alongside single-app builds), support live dynamic resolution and corner-radius resizing via `IExampleApp::Resize` and `IMaskSpanProvider`, provide a sidebar UI to switch examples and renderers, and replay `DisplayList` on WebGL 2.0 via `mcui::backend::GlesRenderer` (`GlProfile::kGles300`) with automatic CPU `WasmBackend` fallback.

#### Scenario: Native WASM smoke verifies all 9 bundled examples and dynamic resizing
- **WHEN** `examples/platforms/wasm` is configured with `-DMCUI_EXAMPLE_APP=all -DMCUI_EXAMPLE_FETCH_ASSETS=OFF` on a native host and `mcui_wasm_smoke` runs
- **THEN** all 9 bundled examples initialize, render frames, survive live `mcui_resize` across rectangular, portrait, and rounded-corner dimensions, and exit 0 with zero warnings

#### Scenario: Emscripten WebGL 2.0 build compiles all examples with GPU and CPU renderers
- **WHEN** `examples/platforms/wasm` is built with Emscripten (`emcmake cmake` using `.tools/emsdk`, `-DMCUI_EXAMPLE_APP=all`, `-DMCUI_WASM_WEBGL=ON`)
- **THEN** the build produces `mcui_example.js`, `mcui_example.wasm`, `index.html`, and `workbench.js` with zero warnings in MooncakeUI and example sources, linking `mcui::gles` (`GlProfile::kGles300`) and `mcui_wasm` for runtime WebGL 2.0 GPU and CPU software rendering

#### Scenario: Resizing preserves interactive state in stateful examples
- **WHEN** `l3_settings`, `l1_m3_chat`, `l1_dynamic_island`, or `l1_cover_flow` receives `IExampleApp::Resize` with updated viewport dimensions or corner-radius mask
- **THEN** the app re-allocates size-dependent surfaces and layouts cleanly while preserving key interactive state (active settings page/theme, chat theme/progress, music track/island state/theme, or selected album/flip state)

#### Scenario: Consistent phone defaults
- **WHEN** App Opening or Dynamic Island loads with default settings in the bundled or standalone workbench, or the user selects Phone
- **THEN** the logical canvas is 402 × 874 with radius 62 and a continuous screen outline on CPU and WebGL
- **WHEN** the stage is smaller than the default phone or grows again
- **THEN** the preview fits proportionally with pointer coordinates mapped back to the same logical resolution
- **WHEN** a custom size, radius, different preset or viewport lock is in use
- **THEN** the workbench respects that selection and preserves the other examples' default settings

#### Scenario: Phone preview details
- **WHEN** an App Opening card fills the phone preview at native or reduced scale
- **THEN** the card and frame follow the same four corners without gaps on CPU and WebGL
- **WHEN** the user switches themes in Dynamic Island
- **THEN** the bottom-right sun or moon has no outer circle and keeps its original touch target

## ADDED Requirements

### Requirement: Interactive App Opening example
The WASM workbench and single-app builds SHALL offer `l1_app_opening` with a responsive home grid, a dock and reversible card motion on CPU and WebGL. The demo SHALL keep its own fixed-capacity storage, use public rendering and spring interfaces, and add no tuning controls or non-Web platform registrations.

#### Scenario: Launch and return
- **WHEN** the user taps any of the sixteen grid or four dock icons
- **THEN** a card of the same color expands from that icon and covers the viewport, with direction-dependent deformation and the home layer receding behind it
- **WHEN** the user taps the card again
- **THEN** the card returns to its source, restoring the original home screen and stopping redraws at rest

#### Scenario: Interrupt and resize
- **WHEN** a tap reverses an active transition or the viewport changes
- **THEN** the same source icon stays selected and motion continues from the current spring state with geometry adapted to the viewport

#### Scenario: Reduced motion and invalid input
- **WHEN** the browser requests reduced motion
- **THEN** taps reach the same end states without spatial travel
- **WHEN** a tap misses the grid and dock at rest or a release arrives without a press
- **THEN** no card launches
- **WHEN** dimensions are invalid or the fixed card surface cannot be prepared
- **THEN** the example rejects the invalid layout or stays on the home screen without submitting a partial card

#### Scenario: Switch while the previous app is in motion
- **WHEN** a user presses an exposed icon while another card opens or returns
- **THEN** the tapped icon opens immediately as the previous card returns to its own origin
- **WHEN** a press on a moving card ends after its outline has moved
- **THEN** the original press target retains the release unless cancelled, dragged or resized
- **WHEN** inputs exceed the simultaneous card budget
- **THEN** the latest launch wins and no source icon stays hidden after dismissal
- **WHEN** two taps toggle the same resting card before the next frame
- **THEN** the original endpoint stays unchanged, including the corner radius

#### Scenario: Match the two silhouettes and control focus
- **WHEN** a card moves between its icon and the viewport
- **THEN** its shape follows the source and destination radii at the endpoints and swells on closing, with a centered crop through the warped interior
- **WHEN** the home screen recedes, returns or changes the active app
- **THEN** icons and dock progressively blur and refocus with continuous motion while the foreground stays sharp
