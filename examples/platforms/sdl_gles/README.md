# SDL OpenGL example host

Build with CMake 3.21+, a C++20 compiler, and SDL2. On macOS, install SDL2 with
`brew install sdl2`. On Debian or Ubuntu, install `libsdl2-dev`.

```sh
cmake -S examples/platforms/sdl_gles -B build/examples/sdl-gles \
  -DCMAKE_BUILD_TYPE=Release -DMCUI_EXAMPLE_APP=l1_cover_flow
cmake --build build/examples/sdl-gles --parallel
./build/examples/sdl-gles/mcui_example_sdl_gles --width 480 --height 320
```

Set `MCUI_EXAMPLE_APP` to `l1_cover_flow`, `l1_m3_chat`, `l1_benchmark` (default),
`l1_confetti`, `l1_thinking_orb`, `l3_settings`, or `l3_meters`.
Set `MCUI_SDL_GLES_PROFILE=gles3` for an SDL2 setup providing OpenGL ES 3.0.
The default `gl330` uses a desktop core context. Arrow keys, Enter, Backspace,
mouse drag, and wheel events are forwarded to the app. Escape closes the window
for most apps. In Cover Flow, Escape maps to Back. Close the window to quit.

```sh
./build/examples/sdl-gles/mcui_example_sdl_gles --offscreen --width 480 --height 320 \
  --frames 180 --save-png /tmp/cover-flow.png --json /tmp/cover-flow.json
```

`--round` applies elliptical clipping. Offscreen mode requires a platform video
driver capable of creating a GL context, even though the SDL window is hidden.
It advances the app by 16 ms per frame and reads back the final image only when
`--save-png` is supplied. JSON draw and cache counters are totals unless prefixed
with `last_frame_`. The average frame time measures CPU recording and GL
submission, excluding buffer swap and PNG capture.

Run `./build/examples/sdl-gles/mcui_example_sdl_gles --self-test` in an Effects-enabled
build such as Cover Flow. The hidden-window test compares real GPU pixels with software
replay and returns nonzero if any case fails. It exercises GPU blur independently of the app.

### Music capsule

Configure with `-DMCUI_EXAMPLE_APP=l1_dynamic_island`. Set
`-DMCUI_EXAMPLE_FETCH_ASSETS=OFF` to bake procedural album art and use local fonts.
Press and hold the capsule to expand; drag up or click outside to collapse; swipe horizontally on the compact capsule to toggle Idle; click the bottom-right button to toggle Light/Dark mode. Up/Down change state, Left/Right skip tracks, and Space/Enter toggles playback. The music capsule uses the base renderer.
