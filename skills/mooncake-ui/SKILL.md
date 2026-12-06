---
name: mooncake-ui
description: Design, architect, build, simulate, and optimize embedded C++20 graphics and UI applications with MooncakeUI (mcui::render, mcui::core, mcui::kit). Use when building interfaces for embedded color displays (wearables, control panels, portable instruments, handhelds, audio gear, smart devices) on MCUs (ESP32, STM32, RP2350) or Embedded Linux / SBCs (such as Raspberry Pi); integrating LovyanGFX/M5GFX/esp_lcd, Linux fbdev/DRM/SDL, or GPU backends (OpenGL ES 3.0 / OpenGL 3.3 Core / WebGL 2.0 GlesRenderer); using opt-in 2.5D perspective meshes (BlitMesh/BlitQuad) or declarative frosted glass (BackdropBlur); optimizing SRAM/PSRAM/DMA performance; setting up Headless/WASM simulation; or crafting intentional embedded visuals and motion.
license: MIT
---

# MooncakeUI Embedded UI Engineering

Build fast, expressive, hardware-grade embedded C++20 interfaces on `mooncake-ui` (`mcui::render` -> `mcui::core` -> `mcui::kit`) without framework lock-in, blind micro-optimization, or generic "slop UI".

## Core Mental Model

MooncakeUI is centered on a 2D compositing engine with two optional upper layers:

- **L1 (`mcui::render`)**: Standalone 2D compositing renderer with zero UI concepts. Primary surface for custom visuals and motion — dashboards, instruments, waveforms, vector/GIF animations, camera overlays, plus opt-in **2.5D perspective-correct textured meshes** (`ProjectQuad3D` / `BlitMesh` / `BlitQuad`) and **declarative rounded frosted glass** (`BackdropBlur`). The same recorded `DisplayList` runs on CPU (`SoftwareRasterizer` with dirty-rect diffing and optional 2D DMA/PPA acceleration) or replays directly on GPU via `GlesRenderer` (OpenGL ES 3.0 / OpenGL 3.3 Core / WebGL 2.0, zero per-frame readback).
- **L2 (`mcui::core`)**: Zero-style, zero-layout-tree interaction and physics core (`WidgetId`, `Observable<T>`, `Binding<T>`, `GestureRecognizer`, `HitRegistry`, `FocusManager`, `LayerStack`, `SpringState`, `ScrollState`, `SnapshotTransition`, headless behaviors). Pair L2 + L1 when interaction is structured and visuals are custom.
- **L3 (`mcui::kit`)**: Single-pass `PageBuilder` (`VStack`/`HStack`/`ZStack`/`Card`/`ScrollView`), built-in widgets, `StyleHooks`, `KitStateStore`, and `CustomCanvas`/`CustomInteractive` escape hatches. Use for routine fixed-size settings, lists, and dialogs; compute complex multi-pass layouts in the host app and render through L1/L2.

Dependencies are strictly one-way (`L3 -> L2 -> L1 -> IDisplayBackend`). Targets C++20 with `-fno-exceptions -fno-rtti`. L1 and L2 hot paths perform zero implicit heap allocation.

## End-to-End Engineering Workflow

Follow these five phases in order. Treat hardware, architecture, craft, implementation, and profiling as one connected loop.

### Phase 1: Establish Hardware, Bus & Memory Budget

Before designing layouts, map the real target hardware:

1. **Display & Bus**: Resolution, aspect ratio or circular mask (`IMaskSpanProvider`), bus type (command-mode SPI/QSPI vs video-mode RGB/MIPI-DSI), hardware window alignment (`DisplayCaps::align_x/align_y`), and whether a tear-effect (TE) signal exists.
2. **Input Modalities**: Touch, rotary encoder, physical keys, or mixed navigation (which determines focus-ring design and key/encoder bindings).
3. **Memory & Acceleration**: Internal SRAM vs external PSRAM/SDRAM bandwidth, and whether a 2D MCU accelerator (PPA, DMA2D, PXP), CPU SIMD, or a 3D GPU (`GlesRenderer` on OpenGL ES 3.0 Linux SBCs, OpenGL 3.3 desktop, or WebGL 2.0 browser) is available.

Read [references/hardware-and-acceleration.md](references/hardware-and-acceleration.md) first: it routes directly to verified typical board profiles (`references/hardware/boards/`) when your target matches a known or similar board, or to the matching bus/platform/acceleration module (`references/hardware/*.md`) alongside shared memory-domain rules.

### Phase 2: Decompose by Layer & Host Architecture

Choose the lightest layer per screen or sub-region, starting from **L1** or **L2 + L1** for custom visual screens:

- Custom visuals, live plots, gauges, animations, and bespoke surfaces -> **L1**.
- Custom-skinned interactive screens needing gestures, focus navigation, inertial scroll, or modal stacks -> **L2 + L1**.
- Routine fixed-size settings, lists, and confirmation dialogs -> **L3** (drop to `CustomCanvas` / `CustomInteractive` for custom sub-regions).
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
- [references/api/render-extensions.md](references/api/render-extensions.md): Vector engine, blends/filters/`CustomPixelPass`, declarative `BackdropBlur`, 2.5D `BlitMesh`/`BlitQuad`, TTF, and QOI/PNG/JPEG/GIF codecs.
- [references/api/core.md](references/api/core.md): `WidgetId`, `Observable`/`Binding`, input/gestures, `HitRegistry`/`FocusManager`/`LayerStack`, animators, transitions, behaviors.
- [references/api/kit.md](references/api/kit.md): `Theme`, `PageBuilder`, 14 widgets, `KitStateStore`, `StyleHooks`.
- [references/api/backends.md](references/api/backends.md): `M5GfxBackend`, `GlesRenderer`/`GlApi` (GLES 3.0 / GL 3.3 Core / WebGL 2.0), `HeadlessBackend`, `WasmBackend`/`ChannelBus`.

### Phase 5: Simulate, Profile & Apply Targeted Optimizations

1. **Host simulation first**: Verify pixel-exact incremental vs full-frame CRCs, zero-commit idle frames, dirty-rect overlays, and multi-state screenshots in `HeadlessBackend`; iterate interactively in the browser WASM workbench (resizable viewport/corner radius, live WebGL 2.0 GPU / CPU `WasmBackend` toggle). Read [references/simulator-and-hil-testing.md](references/simulator-and-hil-testing.md).
2. **Profile the three bottlenecks on hardware**: Split frame time into CPU rasterization (`render_us`), bus/wait (`present_wait_us`), and trailing flush (`end_frame_us`) using deterministic scripted inputs before optimizing. Read [references/performance-and-caching.md](references/performance-and-caching.md).
3. **Apply controlled rendering techniques when budgets require**: Use static/dynamic separation, offscreen snapshot transitions, viewport virtualization, and reversible motion-phase proxies where justified by measurements. Read [references/rendering-tricks.md](references/rendering-tricks.md).

## Reference Loading Guide

| When your task involves... | Read |
| :--- | :--- |
| Board bring-up, typical board profiles, SPI/QSPI/RGB/DSI/Linux backends, SRAM vs PSRAM, PPA/DMA2D/SIMD | [references/hardware-and-acceleration.md](references/hardware-and-acceleration.md) (routes to `hardware/` & `hardware/boards/`) |
| Layer selection, MVP/MVVM/state-machine wiring, sensor decoupling, 3rd-party libs | [references/architecture-and-layering.md](references/architecture-and-layering.md) |
| Profiling low FPS, memory bandwidth, byte-order alignment, offscreen cache ROI | [references/performance-and-caching.md](references/performance-and-caching.md) |
| Motion-phase LOD/proxies, continuous corners (squircle) & zero-bake morphing, snapshot transitions, list virtualization, fast plots/gauges | [references/rendering-tricks.md](references/rendering-tricks.md) |
| Headless PNG/CRC tests, WASM workbench, automated on-device HIL benchmarks | [references/simulator-and-hil-testing.md](references/simulator-and-hil-testing.md) |
| Visual direction across device classes, motion physics, avoiding AI slop, `$impeccable` | [references/craft-and-anti-slop.md](references/craft-and-anti-slop.md) |
| Exact C++20 types, signatures, and build flags | [references/api/index.md](references/api/index.md) |

## Non-Negotiable API & Runtime Gotchas

- **Exact header & symbol hygiene**: Public headers live under `#include "mooncake_ui/<render|core|kit>/<name>.h"` (never `mcui/...hpp`). Verify exact names in `references/api/` before coding: `IDisplayBackend::Present(const Rect&, const Surface&)` (not `PresentStrip`), `Color::FromHex` / `Color::FromRgb` (not `FromRgb888`), `mcui::core::HashId("name")` (not `WidgetId::FromLiteral`), `CodecStatus::kScratchExhausted` (not `kOutOfMemory`), and spring-driven `TransitionConfig::spring` (no `duration_ms` field).
- **Verify the real display pipeline**: `RenderMode::kPartialStrip` alone does not guarantee async DMA or zero intermediate framebuffer copies. Inspect the underlying panel driver first; in `kDirectBuffer` on `M5GfxBackend`, supply `dma_staging_pixels` (and optional `dma_staging_pixels_alt`) to burst strided narrow dirty rects over async DMA.
- **`Canvas::PushTransform` scope**: Full affine transforms apply to `BlitSurface`, `BlitSubSurface`, `BlitTransform`, `BlitNineSlice`, `AlphaMaskTransform`, `FillPath`/`StrokePath`, `BlitMesh`/`BlitQuad` (which require a bound `FrameArena` under non-identity transforms to store transformed vertices), and `CustomPixelPass`/`BackdropBlur` bounds. Pure integer translations also apply automatically to the 8 core primitives (`FillRect`, `RoundRect`, `Line`, `Arc`, `Text`, `TextTtf`/`TextTtfN`, `Blit`, `AlphaMask` and non-empty `dirty_hint`). Calling those 8 primitives under a non-translation affine transform leaves them untransformed and increments `Canvas::IgnoredTransformCount()` (surfaced in `ExportStatsJson` as `ignored_transform_cmds`). Clip rects and `AlphaMaskDesc::origin` stay in screen space.
- **`Canvas::Text` & `FrameArena` ownership**: Bind an optional `FrameArena*` (`Canvas(..., arena)` / `PageContext::frame_arena`) to store `Text` strings longer than 24 bytes and deep-copy `TextTtf`/`TextTtfN` strings safely without dangling stack pointers. Without an arena, `Canvas::Text` truncates at a UTF-8 codepoint boundary and increments `Canvas::TruncatedTextCount()`. Use `DrawBitmapTextLayout` or L3 `Label` for wrapped, aligned, or ellipsized text.
- **`FrameArena` lifetime**: Reset `FrameArena` only after the frame's final `RenderFrame` / `RenderFrameSwap` / `RenderToSurface` returns.
- **TTF overflow policy, diagnostics & `em` sizing**: `SoftwareRasterizer` defaults to `TtfOverflowPolicy::kSkipGlyph` (skipping individual overflow glyphs and recording `LastTtfDroppedGlyphs()` instead of failing the whole frame); opt into `kStrictFail` when strict all-or-nothing preflight is required. Inspect `SoftwareRasterizer::LastTtfDiag()` (`TtfFailureReason`, glyph/cell sizes) to distinguish oversized glyphs (`kGlyphExceedsCell`) from slot saturation (`kCacheSlotsExhausted`) or scratch exhaustion (`kScratchExhausted`). `size_px` measures full `ascent - descent` height; use `TtfFont::PixelHeightForEm(em_px)` when converting `em`-based specs (LVGL/CSS).
- **O(N) display lists & Ping-Pong swap**: Use `StaticDisplayList<N>` (or supply an index table sized via `DisplayList::RecommendedIndexCapacity(N)`) and `Compositor::RenderFrameSwap(curr)` for O(1) ID lookup and zero per-frame history `memmove`.
- **In-place surface mutations**: Increment `content_version` (or call `OwnedSurface::MarkDirty()`) whenever mutating pixels inside an existing `SurfaceView`.
- **Gesture output slots**: Supply at least 2 slots to `GestureRecognizer::ProcessPointer` (`DragStart` + `DragMove` or `DragEnd` + `Swipe` can emit together).
- **Streaming image sizing**: Call zero-scratch `ProbePngHeader` / `ProbeJpegHeader` to read dimensions before allocating decode scratch, then reopen or `seek(0)` before decoding.
- **Multi-`Compositor` screen handoff**: Call `InvalidateAll()` on the foreground `Compositor` and clear stale input state whenever another `Compositor` or overlay releases the display.
