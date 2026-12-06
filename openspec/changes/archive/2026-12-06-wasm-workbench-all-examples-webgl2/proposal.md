# Proposal: Resizable All-Examples WASM Workbench with WebGL 2.0 GPU Acceleration

## Why

The decoupled `examples/platforms/wasm/` host currently supports only 5 of the 8 repository examples (`l1_cover_flow`, `l1_m3_chat`, and `l1_dynamic_island` are missing), uses a fixed `320×240` viewport without `FrameArena` or `Effects`/`Vector` scratch, lacks live viewport/corner-radius resizing from the historical gallery workbench, and runs only software CPU rasterization even though `backends/gles/GlesRenderer` (`GlProfile::kGles300`) is already WebGL 2.0 compatible.

## What Changes

- **Optional state-preserving `Resize()` & multi-app entry macro in `examples/common/example_app.h`**:
  - Add `virtual bool Resize(const ExampleHostContext& host) { Shutdown(); return Init(host); }` to `IExampleApp` and allow building multiple examples into one binary via `MCUI_EXAMPLE_ENTRY_FN` (defaulting to `GetExampleApp` for zero impact on single-app hosts).
  - Implement lightweight state-preserving `Resize()` overrides in `l3_settings`, `l1_m3_chat`, `l1_dynamic_island`, and `l1_cover_flow`, and refine `l3_settings` so small rounded-corner rectangles keep rectangular layout while circular/near-circular masks enter round-watch mode.
- **All-examples default + WebGL 2.0 / CPU dual renderer in `examples/platforms/wasm/`**:
  - Set `MCUI_EXAMPLE_APP=all` as the default (still supporting any single app of the 8 examples).
  - Add `MCUI_WASM_WEBGL` (default `ON`): under Emscripten, initialize WebGL 2.0 (`emscripten_webgl_create_context` + `<GLES3/gl3.h>` → `mcui::backend::GlApi` with `GlProfile::kGles300`) to drive `mcui::backend::GlesRenderer` directly on the GPU, alongside `WasmBackend` + `SoftwareRasterizer` as an automatic fallback and live runtime toggle (with Dirty Rects visualization in CPU mode).
  - Supply `FrameArena`, `VectorScratch`, `EffectsScratch`, and a dynamic `RoundedRectMask` (`IMaskSpanProvider`) supporting live `mcui_resize(width, height, corner_radius)`.
- **Resizable shell & sidebar UI (`examples/platforms/wasm/web/`)**:
  - Port the interactive 8-handle edge/corner resize frame and Figma-style top-left corner-radius drag grip (without grayscale filtering), paired with a clean collapsible left sidebar for instant switching across all 8 examples, GPU/CPU renderer toggling, Dirty Rects overlay, viewport presets, and live stats.
- **Documentation & verification**:
  - Update `examples/platforms/wasm/README.md` and `examples/README.md`.
  - Verify native `mcui_wasm_smoke` across `all` (all 8 apps + dynamic resize + corner radius) and single-app builds, full Emscripten WebGL 2.0 `.wasm` build via `.tools/emsdk`, and `CXXFLAGS=-Werror python3 tools/check_gates.py`.

## Capabilities

### Modified Capabilities
- `gles-backend`: Adds requirement for WebGL 2.0 (`GlProfile::kGles300`) replay and all-examples dynamic-resize workbench in `examples/platforms/wasm/`.

## Impact

- **Library APIs (`include/`, `src/`, `backends/`)**: Zero changes. Reuses `mcui::backend::GlesRenderer` (`GlProfile::kGles300`) and `mcui::backend::WasmBackend` verbatim.
- **Examples**: `examples/common/example_app.h`, `examples/apps/*` (entry macro + optional `Resize()`), `examples/platforms/wasm/`, `examples/README.md`.
