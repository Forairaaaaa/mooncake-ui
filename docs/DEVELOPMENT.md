# Development guide

## Build and test

Run from the repository root with CMake 3.21+, Make and a C++20 compiler.
Use `headless-all` for all extensions (requires a C compiler).

```sh
cmake --preset headless
cmake --build --preset headless --parallel
ctest --preset headless --output-on-failure
```

Run `python3 tools/check_gates.py` for all release checks. See the [headless CLI](../examples/platforms/headless/README.md) for captures.

## Build for WebAssembly

```sh
./tools/setup_emsdk.sh
source .tools/emsdk/emsdk_env.sh
cmake --preset wasm
cmake --build --preset wasm
```

Build the [browser workbench](../examples/platforms/wasm/README.md) separately.

## Docker and host flashing

```sh
docker compose -f docker/compose.yml build dev
./tools/dev_shell.sh
```

Docker mounts the checkout at `/workspace`. Keep its build directory separate.
For host flashing with `esptool`, see `./tools/flash_host.sh --help`.
