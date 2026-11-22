# Mooncake UI on M5Unified

With ESP-IDF 5.2 or newer exported in your shell, run one of these blocks from the repository root.

## M5Stack Core2

```sh
cd examples/esp_idf_m5unified
idf.py set-target esp32
idf.py build flash monitor
```

## ESP32-S3 (CoreS3, Dial, StopWatch)

```sh
cd examples/esp_idf_m5unified
idf.py set-target esp32s3
idf.py build flash monitor
```

Touch or drag the output slider, tap the signal switch, and hold Confirm for 600 ms. Buttons A and C
move focus. Use B to toggle the focused switch, enter or leave slider adjustment, or hold to
confirm. In slider adjustment, A and C change the output level.

M5Unified detects the board and supplies the display dimensions. The compositor reuses one strip
of up to 32 rows in internal SRAM and sends it synchronously. The screen displays the last completed
frame's render time and dirty-region statistics, and the serial monitor logs a summary each second,
including measured FPS and free internal SRAM.
