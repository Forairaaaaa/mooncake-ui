# M5Stack StopWatch (C152) host

ESP-IDF 5.4 host for M5Stack StopWatch C152 (ESP32-S3, CO5300 `468×466` round QSPI AMOLED, dual-strip DMA with TE sync).

## Build and flash

Run the commands below from the repository root in an activated ESP-IDF 5.4 environment, with `PORT` set to your device's serial port.

```sh
idf.py -C examples/platforms/m5stack_stopwatch_c152 \
  -B "$PWD/build/examples/m5stack_stopwatch_c152" \
  -DSDKCONFIG="$PWD/build/examples/m5stack_stopwatch_c152/sdkconfig" \
  -DMCUI_EXAMPLE_APP=l1_benchmark build
idf.py -C examples/platforms/m5stack_stopwatch_c152 \
  -B "$PWD/build/examples/m5stack_stopwatch_c152" \
  -DSDKCONFIG="$PWD/build/examples/m5stack_stopwatch_c152/sdkconfig" \
  -p "${PORT:?Set PORT first}" flash monitor
```

Pass `-DMCUI_EXAMPLE_APP=l3_settings` to build the touch settings demo (with CST820B touch input), or `-DMCUI_EXAMPLE_APP=l1_confetti` for the confetti demo.
Pass `-DMCUI_EXAMPLE_APP=l1_thinking_orb` for the nine-state thinking orb.
Use `-DMCUI_EXAMPLE_APP=l3_meters` for five auto-cycling gauges with animated readings.

For [Docker builds and host flashing](../../../docs/DEVELOPMENT.md#docker-and-host-flashing),
use `--chip esp32s3` with `flash_host.sh`.

## Serial output

Open the serial monitor at `115200` baud to view board initialization logs and periodic frame-rate and rendering telemetry.
