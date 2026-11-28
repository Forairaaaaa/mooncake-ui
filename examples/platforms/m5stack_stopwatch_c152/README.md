# M5Stack StopWatch (C152) host

ESP-IDF 5.4 host for M5Stack StopWatch C152 (ESP32-S3, 80 MHz Octal PSRAM, CO5300 `468×466` round QSPI AMOLED, dual 32-row internal DMA SRAM strips, GPIO 38 TE sync).

Run the commands below from the repository root.

## Build with Docker and flash from host

Replace `/dev/cu.usbmodem101` with the serial port assigned to your StopWatch:

```sh
DOCKER_CONTEXT=orbstack ./tools/dev_shell.sh idf.py -C examples/platforms/m5stack_stopwatch_c152 \
  -B /workspace/build/examples/m5stack_stopwatch_c152 \
  -DSDKCONFIG=/workspace/build/examples/m5stack_stopwatch_c152/sdkconfig build
./tools/flash_host.sh --idf build/examples/m5stack_stopwatch_c152 --port /dev/cu.usbmodem101 --chip esp32s3
```

## Build with local ESP-IDF 5.4

From an activated ESP-IDF 5.4 shell:

```sh
idf.py -C examples/platforms/m5stack_stopwatch_c152 -B "$PWD/build/examples/m5stack_stopwatch_c152" \
  -DSDKCONFIG="$PWD/build/examples/m5stack_stopwatch_c152/sdkconfig" build
```

## Serial output and generated files

Open the host serial port at `115200` baud to view board initialization (PM1, IOE1, CO5300, DMA strips, TE) and one telemetry line per second.

ESP-IDF downloads `M5GFX` into `examples/platforms/m5stack_stopwatch_c152/managed_components/` during configuration. This generated directory can be removed after building and should stay out of version control.
