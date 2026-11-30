# M5Stack StopWatch (C152) host

ESP-IDF 5.4 host for M5Stack StopWatch C152 (ESP32-S3, CO5300 `468×466` round QSPI AMOLED, dual-strip DMA with TE sync).

## Build and flash

Run the commands below from the repository root in an activated ESP-IDF 5.4 environment, replacing `<PORT>` with your device's serial port:

```sh
idf.py -C examples/platforms/m5stack_stopwatch_c152 \
  -B "$PWD/build/examples/m5stack_stopwatch_c152" \
  -DSDKCONFIG="$PWD/build/examples/m5stack_stopwatch_c152/sdkconfig" \
  -DMCUI_EXAMPLE_APP=l1_benchmark build
idf.py -C examples/platforms/m5stack_stopwatch_c152 \
  -B "$PWD/build/examples/m5stack_stopwatch_c152" \
  -p <PORT> flash monitor
```

Pass `-DMCUI_EXAMPLE_APP=l3_settings` to build the touch settings demo (with CST820B touch input), or `-DMCUI_EXAMPLE_APP=l1_confetti` for the confetti demo.
Pass `-DMCUI_EXAMPLE_APP=l1_thinking_orb` for the nine-state thinking orb.
Use `-DMCUI_EXAMPLE_APP=l3_meters` for five auto-cycling gauges with animated readings.

## Serial output

Open the serial monitor at `115200` baud to view board initialization logs and periodic frame-rate and rendering telemetry.

## Notes

- To build with the repository's Docker toolchain instead of a local ESP-IDF install, run `idf.py` through `./tools/dev_shell.sh` (using `/workspace/build/examples/m5stack_stopwatch_c152` for `-B` and `-DSDKCONFIG`) and flash from the host with `./tools/flash_host.sh --idf build/examples/m5stack_stopwatch_c152 --port <PORT> --chip esp32s3`.
