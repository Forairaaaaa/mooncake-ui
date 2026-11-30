# WebAssembly browser host

Browser host built with Emscripten. Run the commands below from the repository root with Emscripten (`emcmake`) activated in your shell.

## Build and run

```sh
emcmake cmake -S examples/platforms/wasm -B build/examples/wasm -DMCUI_EXAMPLE_APP=l1_benchmark
cmake --build build/examples/wasm
python3 -m http.server --directory build/examples/wasm 8000
```

Open `http://localhost:8000/` in a browser to view the simulated display.
Configure with `-DMCUI_EXAMPLE_APP=l3_settings` to try the touch settings demo
with a mouse or touch input.
Configure with `-DMCUI_EXAMPLE_APP=l1_thinking_orb` for the nine-state thinking orb.
Use `-DMCUI_EXAMPLE_APP=l3_meters` for five auto-cycling gauges with animated readings.

## Notes

- If you do not have Emscripten installed globally, you can set up a repo-local copy with `./tools/setup_emsdk.sh` and activate it via `source .tools/emsdk/emsdk_env.sh`.
