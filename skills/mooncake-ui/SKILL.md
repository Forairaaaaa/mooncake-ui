---
name: mooncake-ui
description: Design, architect, build, simulate, and optimize embedded C++20 graphics and UI applications with MooncakeUI (mcui::render, mcui::core, mcui::kit). Use when building interfaces for embedded color displays (smart home panels, industrial HMIs, instruments, audio gear, handhelds, desktop robots, wearables) on MCUs (ESP32, STM32, RP2350) or Embedded Linux / SBCs (such as Raspberry Pi); integrating LovyanGFX/M5GFX/esp_lcd or Linux fbdev/DRM/SDL backends; migrating from LVGL; optimizing SRAM/PSRAM/DMA performance; setting up Headless/WASM simulation; or designing intentional, non-slop embedded UI and motion.
license: MIT
---

# MooncakeUI Embedded UI Engineering

Build fast, expressive, hardware-grade embedded C++20 interfaces on `mooncake-ui` (`mcui::render` -> `mcui::core` -> `mcui::kit`) without framework lock-in, blind micro-optimization, or generic "slop UI".

## Core Mental Model

MooncakeUI is a **progressive 3-layer library**, not a monolithic GUI framework:

- **L1 (`mcui::render`)**: Standalone 2D compositing renderer with zero UI concepts. Use alone for instruments, waveforms, dials, vector/GIF animations, camera overlays, and high-FPS bespoke visuals.
- **L2 (`mcui::core`)**: Zero-style interaction and reactive core (`WidgetId`, `Observable<T>`, `Binding<T>`, `GestureRecognizer`, `HitRegistry`, `FocusManager`, `LayerStack`, `SpringState`, `ScrollState`, `SnapshotTransition`, headless behaviors). Combine L2 + L1 when interaction is structured but visual identity is completely custom.
- **L3 (`mcui::kit`)**: Single-pass declarative `PageBuilder` (`VStack`/`HStack`/`ZStack`/`Card`/`ScrollView`), 14 widgets, `StyleHooks`, replaceable `Theme`, and `CustomCanvas`/`CustomInteractive` escape hatches back to L1/L2.

Dependencies are strictly one-way (`L3 -> L2 -> L1 -> IDisplayBackend`). Targets C++20 with `-fno-exceptions -fno-rtti`. L1 and L2 hot paths perform zero implicit heap allocation.

## End-to-End Engineering Workflow

Follow these five phases in order. Treat hardware, architecture, craft, implementation, and profiling as one connected loop.

### Phase 1: Establish Hardware, Bus & Memory Budget

Before designing layouts, map the real target hardware:

1. **Display & Bus**: Resolution, aspect ratio or circular mask (`IMaskSpanProvider`), bus type (command-mode SPI/QSPI vs video-mode RGB/MIPI-DSI), hardware window alignment (`DisplayCaps::align_x/align_y`), and whether a tear-effect (TE) signal exists.
2. **Input Modalities**: Touch, rotary encoder, physical keys, or mixed navigation (which determines focus-ring design and key/encoder bindings).
3. **Memory & Acceleration**: Internal SRAM vs external PSRAM/SDRAM bandwidth, and whether a 2D accelerator (PPA, DMA2D, PXP) or CPU SIMD is available.

Read [references/hardware-and-acceleration.md](references/hardware-and-acceleration.md) for backend architecture, memory domain partitioning, and zero-fork `IRasterizer::FinishSurface` acceleration.

### Phase 2: Decompose by Layer & Host Architecture

Choose the lightest layer per screen or sub-region instead of forcing one layer everywhere:

- Bespoke high-FPS visuals, live plots, gauges, animated characters -> **L1**.
- Custom-skinned interactive screens needing gestures, focus rings, or modal stacks -> **L2 + L1**.
- Standard lists, settings, forms, dialogs, pickers -> **L3** (dropping to `CustomCanvas` / `CustomInteractive` for specialized sub-regions).
- Keep application architecture (state machine, MVP, MVVM, event-driven controller) outside MooncakeUI; decouple slow peripheral polling (I2C/SPI sensors, network, storage) into background tasks publishing snapshots.

Read [references/architecture-and-layering.md](references/architecture-and-layering.md).

### Phase 3: Visual Direction & Motion Craft (Anti-Slop Gate)

Before writing UI layout code, establish product-specific craft:

1. Match visual language to the actual device class (industrial instrument, smart-home wall panel, portable synth, desktop companion, wearable) instead of shipping raw default styling.
2. Prepare real typography and iconography (baked 4-bit `BitmapFont` / `AlphaMaskAsset` or `MCUI_RENDER_TTF`), calibrated for the target display's color depth (e.g. RGB565 tint-free neutrals) and viewing distance.
3. Plan interaction feedback (touch, encoder detents, key focus, long-press confirmation) and spring/inertial motion physics, gating MCU sleep with `HasActiveAnimations()`.
4. Chain external visual/motion review skills (such as `$impeccable` when available) on exported Headless PNG screenshots before finalizing.

Read [references/craft-and-anti-slop.md](references/craft-and-anti-slop.md).

### Phase 4: Implement Against Exact API References

Before writing any C++ includes, type names, enum values, or method signatures, open the relevant file(s) under `references/api/` and copy exact symbols rather than guessing from memory:

- [references/api/index.md](references/api/index.md): Module map and 7 independent L1 compile flags (`MCUI_RENDER_VECTOR`, `EFFECTS`, `TTF`, `CODEC_QOI`, `PNG`, `JPEG`, `GIF`).
- [references/api/render-core.md](references/api/render-core.md): Types, matrices, surfaces, `Canvas`, `DisplayList`, `DirtyTracker`, `Compositor`, `IRasterizer`, `TextLayout`.
- [references/api/render-memory.md](references/api/render-memory.md): `IAllocator`, `FrameArena`, `OwnedSurface`, `DrawIdGen`, `ReadStream`.
- [references/api/render-extensions.md](references/api/render-extensions.md): Vector engine, blends/filters/`CustomPixelPass`, TTF, and QOI/PNG/JPEG/GIF codecs.
- [references/api/core.md](references/api/core.md): `WidgetId`, `Observable`/`Binding`, input/gestures, `HitRegistry`/`FocusManager`/`LayerStack`, animators, transitions, behaviors.
- [references/api/kit.md](references/api/kit.md): `Theme`, `PageBuilder`, 14 widgets, `KitStateStore`, `StyleHooks`.
- [references/api/backends.md](references/api/backends.md): `M5GfxBackend`, `HeadlessBackend`, `WasmBackend`/`ChannelBus`.

### Phase 5: Simulate, Profile & Apply Targeted Optimizations

1. **Host simulation first**: Verify pixel-exact incremental vs full-frame CRCs, zero-commit idle frames, dirty-rect overlays, and multi-state screenshots in `HeadlessBackend`; iterate interactively in `WasmBackend`. Read [references/simulator-and-hil-testing.md](references/simulator-and-hil-testing.md).
2. **Profile the three bottlenecks on hardware**: Split frame time into CPU rasterization (`render_us`), bus/wait (`present_wait_us`), and trailing flush (`end_frame_us`) using deterministic scripted inputs before optimizing. Read [references/performance-and-caching.md](references/performance-and-caching.md).
3. **Apply controlled rendering techniques when budgets require**: Use static/dynamic separation, offscreen snapshot transitions, viewport virtualization, and reversible motion-phase proxies where justified by measurements. Read [references/rendering-tricks.md](references/rendering-tricks.md).

## Reference Loading Guide

| When your task involves... | Read |
| :--- | :--- |
| Display bring-up, SPI/QSPI/RGB/DSI backends, SRAM vs PSRAM, PPA/DMA2D/SIMD | [references/hardware-and-acceleration.md](references/hardware-and-acceleration.md) |
| Layer selection, MVP/MVVM/state-machine wiring, sensor decoupling, 3rd-party libs | [references/architecture-and-layering.md](references/architecture-and-layering.md) |
| Profiling low FPS, memory bandwidth, byte-order alignment, offscreen cache ROI | [references/performance-and-caching.md](references/performance-and-caching.md) |
| Motion-phase LOD/proxies, snapshot transitions, list virtualization, fast plots/gauges | [references/rendering-tricks.md](references/rendering-tricks.md) |
| Headless PNG/CRC tests, WASM workbench, automated on-device HIL benchmarks | [references/simulator-and-hil-testing.md](references/simulator-and-hil-testing.md) |
| Visual direction across device classes, motion physics, avoiding AI slop, `$impeccable` | [references/craft-and-anti-slop.md](references/craft-and-anti-slop.md) |
| Exact C++20 types, signatures, and build flags | [references/api/index.md](references/api/index.md) |

## Non-Negotiable API & Runtime Gotchas

- **Exact header & symbol hygiene**: Public headers live under `#include "mooncake_ui/<render|core|kit>/<name>.h"` (never `mcui/...hpp`). Verify exact names in `references/api/` before coding: `IDisplayBackend::Present(const Rect&, const Surface&)` (not `PresentStrip`), `Color::FromHex` / `Color::FromRgb` (not `FromRgb888`), `mcui::core::HashId("name")` (not `WidgetId::FromLiteral`), `CodecStatus::kScratchExhausted` (not `kOutOfMemory`), and spring-driven `TransitionConfig::spring` (no `duration_ms` field).
- **Verify the real display pipeline**: `RenderMode::kPartialStrip` alone does not guarantee async DMA or zero intermediate framebuffer copies. Inspect the underlying panel driver first.
- **`Canvas::PushTransform` scope**: Transforms affect `BlitSurface`, `BlitSubSurface`, `BlitTransform`, `BlitNineSlice`, `AlphaMaskTransform`, `FillPath`/`StrokePath`, and `CustomPixelPass` bounds. Core primitives (`FillRect`, `RoundRect`, `Line`, `Arc`, `Text`, `Blit`, `AlphaMask`, clip rects, `AlphaMaskDesc::origin`) stay in screen space.
- **`Canvas::Text` 24-byte inline cap**: Use `DrawBitmapTextLayout` or L3 `Label` for longer, aligned, wrapped, or ellipsized strings.
- **`FrameArena` lifetime**: Reset `FrameArena` only after the frame's final `RenderFrame` / `RenderToSurface` returns.
- **In-place surface mutations**: Increment `content_version` (or call `OwnedSurface::MarkDirty()`) whenever mutating pixels inside an existing `SurfaceView`.
- **Gesture output slots**: Supply at least 2 slots to `GestureRecognizer::ProcessPointer` (`DragStart` + `DragMove` or `DragEnd` + `Swipe` can emit together).
- **Streaming image sizing**: Call zero-scratch `ProbePngHeader` / `ProbeJpegHeader` to read dimensions before allocating decode scratch, then reopen or `seek(0)` before decoding.
- **Multi-`Compositor` screen handoff**: Call `InvalidateAll()` on the foreground `Compositor` and clear stale input state whenever another `Compositor` or overlay releases the display.
