# WASM browser host

Run the commands below from the repository root.

## Browser build (Emscripten)

With the repository's Emscripten SDK installed under `.tools/emsdk/`, activate it in your shell and build the standalone host:

```sh
source .tools/emsdk/emsdk_env.sh
emcmake cmake -S examples/platforms/wasm -B build/examples/wasm -DMCUI_EXAMPLE_APP=l1_hello_world
cmake --build build/examples/wasm
python3 -m http.server --directory build/examples/wasm 8000
```

Open `http://localhost:8000/` to view the simulated screen.

## Native smoke build

To verify the host loop without Emscripten, use a separate native build directory:

```sh
cmake -S examples/platforms/wasm -B build/examples/wasm-smoke -DMCUI_EXAMPLE_APP=l1_hello_world
cmake --build build/examples/wasm-smoke
./build/examples/wasm-smoke/mcui_wasm_smoke
```
