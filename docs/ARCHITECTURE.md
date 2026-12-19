# mooncake-ui architecture overview

`mooncake-ui` is an embedded C++20 graphics library (MIT License, `-fno-exceptions -fno-rtti`, zero OS dependencies) centered on a 2D compositing engine (`mcui::render`), with an optional headless interaction core (`mcui::core`) and a lightweight widget kit (`mcui::kit`). It targets color-display MCUs (ESP32, ESP32-S3, ESP32-P4, RP2350, STM32H7), Embedded Linux SBCs (such as Raspberry Pi), and host desktop or browser simulation.

Related documentation:

* Public C++20 API reference: [`docs/api/index.md`](api/index.md)
* L1 rendering engine reference: [`docs/L1_ARCHITECTURE.md`](L1_ARCHITECTURE.md)
* L3 default theme specification (governs `mcui::kit` built-in themes only): [`docs/L3_DEFAULT_THEME.md`](L3_DEFAULT_THEME.md)
* Build, simulation, and flashing guide: [`docs/DEVELOPMENT.md`](DEVELOPMENT.md)
* OpenSpec capability specs & active changes: [`openspec/`](../openspec/)
* Historical specification archive (Specs 01–62): [`docs/specs/archive/`](specs/archive/)

## 1. Core design: 2D engine with optional upper layers

`mooncake-ui` provides a standalone renderer and two optional layers. The host owns the application architecture and event loop.

### What belongs in the engine?

When AI agents handle much of the implementation work, tailoring visuals and interactions to a single product becomes practical instead of relying on fixed, one-size-fits-all widgets. MooncakeUI therefore keeps product-specific look and behavior in the application, and puts only reusable building blocks in the engine.

Take two very different interfaces: a panel that bends as it opens, and a rotary dial with tactile detents. Each application defines its own geometry, hit mapping, and peripheral triggers, while both reuse the same spring physics, dirty-tracked compositor, and drawing primitives. Underneath, the host remains in charge of hardware policy—where pixel buffers live and when a transfer buffer is safe to reuse.

This draws a practical boundary for new capabilities:

* **Application**: Product-specific visual design, motion curves, hit-test rules, and device side effects.
* **Agent skill ([`SKILL.md`](../skills/mooncake-ui/SKILL.md))**: Reusable engineering patterns (such as interruptible motion, double-buffered scanout repair, or specialized strip passes) that adapt across projects without freezing an API.
* **Engine public API**: General primitives with a contract that holds across designs, straightforward verification, and resource costs the host can still control.

### Layer roles

* **L1 (`mcui::render`)**: Standalone 2D compositing renderer and the primary surface for custom visuals and motion — dashboards, live waveforms, gauges, animations, vector paths, filters, transitions, plus opt-in **2.5D perspective-correct textured meshes** (`ProjectQuad3D` / `BlitMesh` / `BlitQuad`) and **declarative rounded frosted glass** (`BackdropBlur`). Because UI frames are recorded into a backend-agnostic `DisplayList`, the same UI code runs on CPU (`SoftwareRasterizer` with dirty-rect diffing and optional 2D DMA/PPA acceleration) or replays directly on GPU (`backends/gles/`).
* **L2 (`mcui::core`)**: Headless interaction and physics core — unified touch, key, and encoder input, gestures, focus navigation, modal layer stacks, zero-copy page transitions, spring/inertial motion, and zero-heap `Observable<T>`/`Binding<T>`. Contains no visual styling and no layout tree.
* **L3 (`mcui::kit`)**: Lightweight, single-pass widget collection for straightforward small-screen settings, lists, and dialogs. It deliberately omits a multi-pass Flexbox/Grid layout engine; when a screen needs complex responsive layout, compute rectangles in the host application and render them through L1/L2.

### Backend integration without driver lock-in

The core library has no OS or bus dependencies and outputs standard pixel formats including little-endian `kArgb8888`, `kRgb565`, `kRgb565Swapped`, and `kAlpha8`.

* The repository ships CPU display adapters for `backends/m5gfx/` (generic [LovyanGFX](https://github.com/lovyan03/LovyanGFX) / M5GFX adapter), `backends/headless/` (CPU capture for the [CLI](../examples/platforms/headless/README.md)), and `backends/wasm/` (CPU rendering for the [browser workbench](../examples/platforms/wasm/README.md)). The opt-in `backends/gles/` GPU renderer (`GlesRenderer`) consumes the same `DisplayList` directly on **OpenGL ES 3.0**, **desktop OpenGL 3.3 Core**, and **WebGL 2.0** (browser WASM) with zero per-frame readback, accelerating 2.5D perspective meshes and Dual-Kawase `BackdropBlur` on GPU shaders.
* On MCUs, `mooncake-ui` sits on top of existing display drivers such as LovyanGFX or M5GFX, or connects to a custom `IDisplayBackend` (for example, internal-SRAM dual-strip async DMA with TE synchronization) and optional 2D hardware acceleration via `IRasterizer::FinishSurface` or `SoftwareRasterizer::SetAccelerator(IBlitFillAccelerator*)`.
* On Embedded Linux and SBCs such as Raspberry Pi, the `linux_drm` example host connects `IDisplayBackend` to DRM/KMS and translates evdev events into `InputEvent`, while `linux_drm_gles` uses GBM + EGL + GLES 3.0 to render directly to the display. On desktop, `sdl_gles` supports interactive windows and offscreen captures; in the browser, `examples/platforms/wasm/` bundles all examples into a resizable viewport/corner-radius workbench that toggles live between WebGL 2.0 GPU (`GlesRenderer`) and CPU (`WasmBackend`). See the [example hosts](../examples/README.md).

### Pragmatic layered memory model

* L1 and L2 hot paths perform zero implicit heap allocation. Per-frame recording, dirty-rect diffing, rasterization, codec playback, gesture recognition, and `Observable<T>` notification chains never call `malloc` or `operator new`, and `libmcui_render.a` and `libmcui_core.a` do not link default heap allocation symbols. Initialization and managed convenience types allocate by memory domain through a caller-supplied `IAllocator`.
* L3 complex widgets keep their own state self-contained. Animated L3 widgets (such as `Roller`, `NumberFlow`, or user-defined custom widgets via `KitStateOps`) store state in the type-erased L3-only `KitStateStore` (using the default heap or an optional `IAllocator`) without pushing L3 fields into L2. `state_store.cc` has zero symbol dependencies on concrete widgets, so constrained targets that do not call those widgets exclude them at link time.

### Permissive licensing and physical module stripping

Library sources (`include/`, `src/`, `backends/`) and bundled third-party code (`third_party/`) use only MIT, Apache-2.0, BSD, Zlib, or Public Domain licenses. All 7 optional L1 extension modules default to `OFF` and are physically excluded from compilation, leaving zero residual symbols when disabled.

## 2. Three-layer architecture and dependency rules

Dependencies are strictly one-way: **`mcui::kit` -> `mcui::core` -> `mcui::render` -> `HAL / Backend`**.

```text
+-----------------------------------------------------------------------+
|  Host Application (state machine / Mooncake / MVP / MVVM)             |
+-------------------+---------------------------+-----------------------+
                    | Visuals & motion          | Custom UI + input     | Simple small-screen pages
                    v                           v                       v
+-----------------------------------------------------------------------+
|  L3  mcui::kit : Lightweight single-pass widget kit                   |
|      - PageBuilder (VStack / HStack / ZStack / Card / ScrollView /    |
|        Spacer), no multi-pass Flex/Grid layout engine                 |
|      - Built-in widgets + StyleHooks + CustomCanvas/CustomInteractive |
|      - L3-only KitStateStore (type-erased, O(log N), zero L2 leakage) |
+-----------------------------------------------------------------------+
                                    | depends on
                                    v
+-----------------------------------------------------------------------+
|  L2  mcui::core : Headless interaction & physics core (no style)      |
|      - WidgetId / IdStack / HitRegistry / FocusManager (modal filter) |
|      - Zero-heap LayerStack (nested modal focus restore / outside tap)|
|      - SnapshotTransition (zero-copy page transitions)                |
|      - Unified touch, physical key & encoder input + GestureRecognizer|
|      - Intrusive zero-heap Observable<T> / Binding<T>                 |
|      - SpringState / ScrollState / UiStateStore / Headless Behaviors  |
+-----------------------------------------------------------------------+
                                    | depends on
                                    v
+-----------------------------------------------------------------------+
|  L1  mcui::render : Core 2D compositing renderer                      |
|      - DisplayList + O(N) deterministic DirtyTracker + Z-order cull   |
|      - Compositor modes: kDirectBuffer and kPartialStrip              |
|      - Offscreen rendering: RenderToSurface                           |
|      - Multi-format Surface / SDF AA / transform stack / Alpha8 mask  |
|      - Optional extensions (Vector / Effects: Mesh & BackdropBlur     |
|        / TTF / QOI, PNG, JPG, GIF)                                    |
+-----------------------------------------------------------------------+
                      | DisplayList replay (CPU Compositor or GPU GlesRenderer)
                      v
+-----------------------------------------------------------------------+
|  HAL / Backends : Pluggable CPU/GPU display & dual-track simulation   |
|      - backends/m5gfx/    : C++20 concepts M5GFX / LovyanGFX adapter  |
|      - backends/headless/ : CPU capture backend (PNG, overlay, JSON)  |
|      - backends/wasm/     : RGBA8888 + ChannelBus + browser workbench |
|      - backends/gles/     : GLES 3.0 / GL 3.3 / WebGL 2.0 GPU replay  |
+-----------------------------------------------------------------------+
```

### Layer selection rules

* Use **L1 (`mcui::render`)** for high-FPS custom visuals, live plots, gauges, animations, splash screens, and bespoke visual surfaces.
* Use **L2 + L1 (`mcui::core` + `mcui::render`)** when a custom-rendered screen needs gestures, focus navigation (touch, key, or encoder), inertial scrolling, modal stacks, or reactive bindings.
* Use **L3 (`mcui::kit`)** for straightforward fixed-size settings, lists, and confirmation dialogs, dropping back to `CustomCanvas` or `CustomInteractive` for custom regions.

## 3. Layer boundaries and modules

### 3.1 L1: `mcui::render`

`mcui::render` contains zero `Widget`, gesture, or application-state concepts. It provides deterministic 2D compositing and rasterization:

* Core rendering pipeline: four-format `Surface`/`SurfaceView` (`kRgb565`, `kRgb565Swapped`, premultiplied `kArgb8888`, `kAlpha8`), fixed-capacity `DisplayList` (with optional zero-heap O(1) open-addressing ID index and `StaticDisplayList<N>`), O(N) steady-frame and per-layer monotonic `DirtyTracker` (clipping automatic damage and order-change intersections to each command's visible `bounds ∩ clip`, plus lossless incremental delta-sector dirty tracking for same-geometry `kArc` sweep updates), and `IMaskSpanProvider` circular-display row masking. `Compositor::RenderFrameSwap` can exchange separate, equal-capacity command buffers in O(1).
* `Compositor` renders to a full surface (`kDirectBuffer`) or one or two reusable strips (`kPartialStrip`). `RenderToSurface` draws offscreen.
* Core drawing and convenience utilities: single-precision SDF anti-aliased primitives (including conservative solid-span and straight-edge fast paths for opaque and translucent RGB565 rounded rectangles, plus scanline radial solid-span and half-plane ray-clipped fast paths for thick and partial arcs), 1/4-bit `BitmapFont` and zero-heap multi-line `TextLayout`, UTF-8 boundary-safe truncation and optional `Canvas` `FrameArena*` text ownership (`Text` / `TextTtf` / `TextTtfN`), 1/4/8-bit `AlphaMaskAsset`, an 8-level `Matrix2D` transform stack (with pure integer translations applied to core primitives and `IgnoredTransformCount()` diagnostics for unsupported affine calls), atomic `BlitNineSlice`, core general-purpose `Alpha8` masking, plus `IAllocator`, `FrameArena`, `OwnedSurface`, `DrawIdGen`, and `ReadStream`.
* 7 default-off optional extensions: `MCUI_RENDER_VECTOR` (bounded 8x sub-scanline vector engine and SVG 1.1), `MCUI_RENDER_EFFECTS` (extended blends, perspective-correct textured meshes, rounded backdrop blur, filters, and `CustomPixelPass`), `MCUI_RENDER_TTF` (runtime TTF with lazy per-glyph outline validation, RGB565 fast blending, LRU glyph cache, `TtfFont::PixelHeightForEm`, `TtfOverflowPolicy` defaulting to `kSkipGlyph`, and `SoftwareRasterizer::LastTtfDiag()` structured failure diagnostics), and four independent image codecs (`QOI`, `PNG`, `JPEG`, `GIF`, where `PNG` and `JPEG` support single-pass `ReadStream` decoding and zero-scratch `Probe*Header`).

See [`docs/L1_ARCHITECTURE.md`](L1_ARCHITECTURE.md) for the rendering pipeline, transform support, build flags and `DrawCmd` sizes.

### 3.2 L2: `mcui::core`

`mcui::core` provides a headless interaction skeleton decoupled from visual appearance:

* Identity and reactivity (`id.h`, `observable.h`): compile-time FNV-1a `WidgetId` with `IdStack`; intrusive doubly-linked `Observable<T>` (safe under nested notifications and callback self-destruction) and generic `Binding<T>`.
* Input, hit testing, focus, and layers (`input.h`, `gesture.h`, `hit_test.h`, `focus.h`, `layer_stack.h`): unified touch, physical key, and rotary encoder events; `GestureRecognizer` with 32-bit timestamp wraparound defense and `Tick()` single-slot long-press completion priority; `HitRegistry`, `FocusManager`, and zero-heap `LayerStack` cooperating on `min_z_layer` modal isolation, nested modal focus restoration chains, and outside-click dismissal checks.
* Motion, transitions, and headless behaviors (`animator.h`, `transition.h`, `state_store.h`, `behaviors.h`): numerically stable `SpringState` and `ScrollState` (with `UiStateStore::HasActiveAnimations()` gating idle sleep); zero-heap, zero-copy `SnapshotTransition` (7 page transitions); `UpdateClickable`, `UpdateToggleable`, and `UpdateRange` (with optional `hit_bounds` separating the visible drag handle area from the full logical track range, plus mutually exclusive single-frame `committed` / `cancelled` pointer-session edges).

### 3.3 L3: `mcui::kit`

`mcui::kit` composes L1 and L2 into a lightweight widget kit for fixed-size small-screen pages without adding a multi-pass layout engine, bypassing lower public APIs, or pushing L3 state into L2:

* Declarative layout and scopes (`builder.h`): single-pass `PageBuilder` (`VStack`, `HStack`, `ZStack`, `Card`, `ScrollView` with opt-in `ScrollViewProps::immediate_focus_reveal` zero-side-effect measurement pre-pass to eliminate 1-frame focus reveal lag, `Spacer`), `min_z_layer` modal isolation, RAII scoped overrides (`WithTheme`, `WithStyles`, `WithAlphaMask`, `WithAccent`, `WithRadius`, `WithMotion`), `PageContext::frame_arena` RAII forwarding to `Canvas`, `PageDiagnostics` (with opt-in duplicate `WidgetId` detection via caller-supplied `PageContext::seen_id_buffer` / `seen_id_capacity`, zero stack overhead when omitted), and `CustomCanvas` / `CustomInteractive` escape hatches.
* Widgets and state (`roller.h`, `number_flow.h`, `state_store.h`). See the [built-in widgets](api/kit.md#3-built-in-widgets). `KitStateStore` uses `KitStateOps` type erasure with a `WidgetId`-sorted array (O(log N) binary search, order-preserving `PruneStale`, failure rollback, and reentrancy guards) for both built-in and custom widget states, while `Roller` and `NumberFlow` live in dedicated translation units with their `KitStateStore` wrappers for link-time stripping.
* Replaceable default themes (`theme.h`, `style.h`): built-in neutral dark and light themes plus per-widget `StyleHooks` draw overrides, optional TTF typography, and nine-slice card backgrounds. See [`docs/L3_DEFAULT_THEME.md`](L3_DEFAULT_THEME.md) for default visual tokens and widget geometry.

## 4. Packaging and repository layout

The repository supports **CMake** (`mcui::render`, `mcui::core`, `mcui::kit`), **ESP-IDF Component** (`idf_component.yml` + `Kconfig`), and **PlatformIO Library** (`library.json` + `tools/pio_build.py`):

```text
mooncake-ui/
├── README.md                     # English repository overview and quick start
├── README.zh-CN.md               # Chinese repository overview and quick start
├── AGENTS.md                     # Coding agent conventions and hard rules
├── CMakeLists.txt                # Dual mode: ESP-IDF component + host/WASM CMake targets
├── CMakePresets.json             # headless, headless-all, and wasm presets
├── idf_component.yml             # ESP-IDF component manifest
├── Kconfig                       # ESP-IDF layer and 7-module feature flags
├── library.json                  # PlatformIO library manifest
├── openspec/                     # OpenSpec config, capability specs, and active changes
├── docs/
│   ├── ARCHITECTURE.md           # This document (three-layer architecture overview)
│   ├── L1_ARCHITECTURE.md        # L1 rendering engine reference
│   ├── L3_DEFAULT_THEME.md       # L3 default theme specification (mcui::kit defaults only)
│   ├── DEVELOPMENT.md            # Host tests, WASM, Docker, and device flashing guide
│   ├── api/                      # Public C++20 API reference (reused by docs & agent skill)
│   └── specs/archive/            # Accepted historical specifications (Specs 01-62 & legacy protocol)
├── include/mooncake_ui/          # Public headers: render/, core/, kit/
├── src/                          # Core implementations: render/, core/, kit/
├── third_party/                  # Permissive third-party kernels (stb/pngdec/jpegdec/animatedgif)
├── backends/                     # Display & simulation backends: m5gfx/, headless/, wasm/, gles/
├── docker/                       # Unified ESP-IDF + PlatformIO Docker environment
├── tools/                        # check_gates / emsdk / dev_shell / flash_host / pio_build / asset_baker
├── examples/                     # Apps, shared contract and platform hosts including the headless CLI
└── tests/unit/                   # Zero-dependency C++ unit tests and Python tool tests
```
