# Development, simulation, and flashing guide

This guide covers native host unit tests, the interactive WASM workbench, Docker cross-compilation for ESP-IDF and PlatformIO, and flashing or monitoring physical hardware.

## 1. Build and run native headless unit tests

Run these commands from the repository root with no external dependencies:

```sh
cmake --preset headless
cmake --build --preset headless --clean-first
ctest --preset headless --output-on-failure
```

Headless example binaries (such as `l1_basic_dial`, `l1_nineslice_demo`, `l1_showcase`, `l2_headless_panel`, `l3_settings_demo`, and `l3_widgets_showcase`) are built into `build/headless/`. Pass an output directory to any headless binary to export rendered PNG frames, dirty-rect overlay PNGs, and JSON diagnostic reports.

## 2. Run the interactive WASM web workbench

The setup script installs Emscripten inside the repository at `.tools/emsdk/` without modifying the global environment:

```sh
./tools/setup_emsdk.sh
source .tools/emsdk/emsdk_env.sh
cmake --preset wasm
cmake --build --preset wasm
python3 -m http.server 8080 -d build/wasm
```

Open `http://localhost:8080` in a browser to run `l1_wasm_dial`. The workbench provides a circular-display bezel, physical side-button simulation, an output slider, a dirty-rect overlay toggle, and the `window.__mcui` automation interface.

## 3. Cross-compile with the unified ESP-IDF and PlatformIO Docker image

Start OrbStack on macOS, then build and run the unified container image from the repository root. The image bundles ESP-IDF v5.4 alongside PlatformIO in `/opt/pio-venv`. On Linux, use the default Docker context instead of `orbstack`.

```sh
export DOCKER_CONTEXT=orbstack
docker compose -f docker/compose.yml build dev

# ESP-IDF build (esp32 for Core2; esp32s3 for CoreS3/Dial/StopWatch)
./tools/dev_shell.sh idf.py -C examples/esp_idf_m5unified set-target esp32
./tools/dev_shell.sh idf.py -C examples/esp_idf_m5unified build

# PlatformIO build (m5stack-core2 for Core2; esp32-s3 for S3 boards)
./tools/dev_shell.sh pio run -d examples/pio_m5unified -e m5stack-core2
```

Run `./tools/dev_shell.sh` without arguments to open an interactive shell inside the container. If you already have ESP-IDF 5.2+ exported on the host, you can run `idf.py set-target esp32 && idf.py build flash monitor` directly inside `examples/esp_idf_m5unified/`.

## 4. Flash hardware and monitor serial output

### Path A: direct host flashing on macOS (recommended)

Install `esptool` in the host Python environment:

```sh
python3 -m pip install 'esptool>=4.8,<5'
```

Connect the board, find its serial port with `ls /dev/cu.*`, and export `SERIAL_PORT`. Both ESP-IDF and PlatformIO builds generate the `flash_args` file required for a full flash:

```sh
./tools/flash_host.sh --idf examples/esp_idf_m5unified/build --port "$SERIAL_PORT"
./tools/flash_host.sh --pio examples/pio_m5unified/.pio/build/m5stack-core2 --port "$SERIAL_PORT"
```

When flashing an ESP32-S3 target, point to the S3 build directory and append `--chip esp32s3`.

### Path B: container flashing and monitoring over RFC2217 (optional)

Start the RFC2217 bridge on the host and leave it running (see the [ESP-IDF Docker serial documentation](https://docs.espressif.com/projects/esp-idf/en/v5.4/esp32/api-guides/tools/idf-docker-image.html)):

```sh
esp_rfc2217_server.py -p 4000 "$SERIAL_PORT"
```

In a second terminal, flash and monitor from inside the container. Pass `--dtr 0 --rts 0` when running the PlatformIO monitor on Core2 so opening the port does not reset the board into download mode:

```sh
export DOCKER_CONTEXT=orbstack
PORT_URL='rfc2217://host.docker.internal:4000?ign_set_control'

./tools/dev_shell.sh idf.py -C examples/esp_idf_m5unified -p "$PORT_URL" flash monitor
./tools/dev_shell.sh pio run -d examples/pio_m5unified -e m5stack-core2 -t upload --upload-port "$PORT_URL"
./tools/dev_shell.sh pio device monitor -d examples/pio_m5unified -e m5stack-core2 \
  --dtr 0 --rts 0 --port "$PORT_URL"
```

## 5. On-device example controls

Both `examples/esp_idf_m5unified` and `examples/pio_m5unified` detect the board model and display resolution automatically via `M5.begin()`. They render using 32-line internal-SRAM strips by default and print `fps`, `render_us`, `dirty_rects`, `dirty_ratio`, and free internal SRAM once per second on both the screen and serial console:

* Touch devices: drag the output slider, tap switches, and hold the Confirm button for 600 ms to confirm.
* Physical buttons: press `BtnA` or `BtnC` to move focus; press `BtnB` to toggle switches, enter or exit slider adjustment mode, or hold to confirm (while adjusting a slider, `BtnA` and `BtnC` decrement or increment the value).
