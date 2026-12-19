# WebAssembly browser workbench

Browser host built with Emscripten. By default (`-DMCUI_EXAMPLE_APP=all`), a single WebAssembly
bundle includes all 9 examples with a collapsible sidebar, live edge/corner resolution and
corner-radius dragging, and runtime switching between **WebGL 2.0 GPU** (`mcui::backend::GlesRenderer`,
`GlProfile::kGles300`) and **CPU software** (`WasmBackend` + dirty-rect overlay).

## Build and run

The default bundle needs [Python 3, Pillow and fonts](../../README.md#assets).

```sh
./tools/setup_emsdk.sh
source .tools/emsdk/emsdk_env.sh
emcmake cmake -S examples/platforms/wasm -B build/examples/wasm -DCMAKE_BUILD_TYPE=Release
cmake --build build/examples/wasm -j
python3 -m http.server --bind 127.0.0.1 --directory build/examples/wasm 8000
```

Open `http://127.0.0.1:8000/` in a browser:

- **Switch examples**: Pick any of the 9 examples from the left sidebar (defaults to `l1_cover_flow`, or deep-link via `#l1_dynamic_island`, `?app=l3_settings&w=360&h=480&r=24&renderer=cpu&theme=auto&lock=1`).
- **Resize, round corners & lock viewport**: Hover any edge or corner of the floating screen to drag its resolution, drag the circular grip inside the top-left corner to adjust corner radius (aspect-clamped on rectangular screens, full circle on square watch screens), or toggle **Lock viewport** in the sidebar footer to keep the current resolution fixed across example switches.
- **Theme mode**: The workbench defaults to **Auto** (following system `prefers-color-scheme`) and can be switched to **Light** or **Dark** in the sidebar footer.
- **Toggle WebGL 2.0 / CPU**: Switch renderers live in the sidebar footer; enable **Show dirty rects** in CPU mode to inspect incremental updates.
- **Single-app or CPU-only builds**: Pass `-DMCUI_EXAMPLE_APP=<app>` to bundle a single example, `-DMCUI_WASM_WEBGL=OFF` to disable WebGL 2.0, or `-DMCUI_EXAMPLE_FETCH_ASSETS=OFF` to use offline procedural/fallback assets.

App Opening, Dynamic Island and the Phone preset use the iPhone 17 Pro's
[402 × 874 logical size](https://useyourloaf.com/blog/iphone-17-screen-sizes/) and a
[continuous corner radius of 62](https://github.com/kylebshr/ScreenCorners).
Smaller browser windows scale the preview while the canvas keeps its logical resolution.

## App Opening

[Open the local demo](http://127.0.0.1:8000/?lock=1#l1_app_opening) after starting the server.
Tap an icon, then tap the moving card to reverse it. Tap another visible icon to switch apps
before the first card lands. Try a top-row icon and a dock icon to see which edge moves first.
Enter or Space toggles the card and Escape closes it. The example respects reduced motion.

The [example source](../../apps/l1_app_opening/app.cc) adapts row springs and continuous
corners from [Raphael Salaja's Opening an App](https://www.raphaelsalaja.com/work/apple#opening-an-app)
and [Springboard](https://github.com/raphaelsalaja/web-kits/tree/main/packages/springboard).
The home layer blurs two small masks shared by the icons and dock. Taps follow the same
curved outline used to draw each card.
For an ESP32-P4 implementation, see [M5Stack's Tab5 UserDemo](https://github.com/m5stack/M5Tab5-UserDemo/blob/main/app/graphics/card_warp.cpp).

## Native smoke test (no Emscripten required)

```sh
cmake -S examples/platforms/wasm -B build/examples/wasm-smoke -DMCUI_EXAMPLE_FETCH_ASSETS=OFF
cmake --build build/examples/wasm-smoke -j
./build/examples/wasm-smoke/mcui_wasm_smoke
```
