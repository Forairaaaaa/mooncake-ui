# gles-backend Delta Specification

## ADDED Requirements

### Requirement: WASM workbench bundles all examples with dynamic resize, corner radius, and WebGL 2.0 GPU replay
`examples/platforms/wasm/` SHALL default to `MCUI_EXAMPLE_APP=all` (bundling all 8 examples alongside single-app builds), support live dynamic resolution and corner-radius resizing via `IExampleApp::Resize` and `IMaskSpanProvider`, provide a sidebar UI to switch examples and renderers, and replay `DisplayList` on WebGL 2.0 via `mcui::backend::GlesRenderer` (`GlProfile::kGles300`) with automatic CPU `WasmBackend` fallback.

#### Scenario: Native WASM smoke verifies all 8 bundled examples and dynamic resizing
- **WHEN** `examples/platforms/wasm` is configured with `-DMCUI_EXAMPLE_APP=all -DMCUI_EXAMPLE_FETCH_ASSETS=OFF` on a native host and `mcui_wasm_smoke` runs
- **THEN** all 8 bundled examples initialize, render frames, survive live `mcui_resize` across rectangular, portrait, and rounded-corner dimensions, and exit 0 with zero warnings

#### Scenario: Emscripten WebGL 2.0 build compiles all examples with GPU and CPU renderers
- **WHEN** `examples/platforms/wasm` is built with Emscripten (`emcmake cmake` using `.tools/emsdk`, `-DMCUI_EXAMPLE_APP=all`, `-DMCUI_WASM_WEBGL=ON`)
- **THEN** the build produces `mcui_example.js`, `mcui_example.wasm`, `index.html`, and `workbench.js` with zero warnings in MooncakeUI and example sources, linking `mcui::gles` (`GlProfile::kGles300`) and `mcui_wasm` for runtime WebGL 2.0 GPU and CPU software rendering

#### Scenario: Resizing preserves interactive state in stateful examples
- **WHEN** `l3_settings`, `l1_m3_chat`, `l1_dynamic_island`, or `l1_cover_flow` receives `IExampleApp::Resize` with updated viewport dimensions or corner-radius mask
- **THEN** the app re-allocates size-dependent surfaces and layouts cleanly while preserving key interactive state (active settings page/theme, chat theme/progress, music track/island state/theme, or selected album/flip state)
