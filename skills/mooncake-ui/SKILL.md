---
name: mooncake-ui
description: Design, integrate, debug, and profile embedded C++20 UIs with MooncakeUI (mooncake-ui, mcui::render, mcui::core, mcui::kit). Use for MooncakeUI adoption decisions, custom graphics and controls, interruptible motion, display backends, headless or WASM simulation, and rendering or input issues on MCUs and embedded Linux.
license: MIT
---

# MooncakeUI

Start with the requested outcome and the project's existing build, input loop, and display path.
For a focused question or fix, go directly to the matching reference. For a new screen, identify
the viewport, input method, and most important value or action before choosing a layer.

## Choose a starting point

| Task | What to inspect |
| --- | --- |
| Assess adoption or migrate an existing UI | [Architecture and layering](references/architecture-and-layering.md). Identify a representative screen, integration work, and a measurable trial on the target. Preserve the host's routing and state model. |
| Draw a gauge, waveform, or custom animation | Use L1 `mcui::render`. Check [drawing and composition](references/api/render-core.md), [memory and streams](references/api/render-memory.md), or [extensions](references/api/render-extensions.md) for vectors, 2.5D meshes, backdrop blur, TTF and codecs. |
| Add touch, key or encoder navigation to custom visuals | Combine L1 with [L2 interaction](references/api/core.md) for gestures, focus, scrolling, bindings and transitions. |
| Reverse a transition or tap a moving control | Use [interruptible motion](references/interruptible-motion.md) for spring retargeting, hit testing through deformation, preview lifetimes and input replay. |
| Build settings, lists or dialogs on a fixed screen | Use [L3 controls](references/api/kit.md). Keep specialized regions in `CustomCanvas` or `CustomInteractive`. Compute complex responsive layouts in the host. |
| Design or polish a screen | Use [visual and motion guidance](references/craft-and-anti-slop.md). Check the actual display shape, typography, focus and pressed states at target size. |
| Configure a build or bring up a display | Check [build flags](references/api/index.md), [backend APIs](references/api/backends.md) and the matching [board or bus guide](references/hardware-and-acceleration.md). |
| Reproduce a rendering issue or capture a frame | Follow [simulation and hardware testing](references/simulator-and-hil-testing.md). Distinguish the application's host from the library's example runner. |
| Investigate slow frames or excess redraws | Measure [render, transfer and wait times](references/performance-and-caching.md) before selecting [rendering techniques](references/rendering-tricks.md). |

## Implement against the project's version

Use the linked references to locate declarations. Check the consuming project's pinned
`include/mooncake_ui/`, backend headers and build flags when available. Resolve differences
against that version. Repository paths such as `examples/` and `tools/` require a MooncakeUI
checkout. The installed skill contains the references.

- Keep dependencies one-way, `kit → core → render → backend`. Keep board drivers in the host.
  CPU compositing uses `IDisplayBackend`. The GPU path replays the same `DisplayList` directly
  with `GlesRenderer`. GPU preflight rejects `CustomPixelPass`. Both paths support
  `BackdropBlur` with `MCUI_RENDER_EFFECTS` enabled.
- Target C++20 with exceptions and RTTI disabled. Size fixed buffers for peak simultaneous
  content, including overlays. Keep implicit heap allocation out of L1/L2 hot paths.
  L3 stateful controls can own state in `KitStateStore`.
- For native CMake, `MCUI_ENABLE_CORE=OFF` removes both upper layers.
  To keep interaction alone above L1, disable only `MCUI_ENABLE_KIT`. L1 extensions default off.
  Match feature flags across library and consumer builds.

## Diagnose by symptom

| Symptom | First check |
| --- | --- |
| Missing draws, stale pixels, excessive damage | Check recording results, capacity and unique, stable command IDs. After in-place pixel edits, update `content_version` or call `OwnedSurface::MarkDirty()` and pass the updated version. Invalidate the resuming compositor after a display handoff. |
| Text cut short or missing glyphs | `Canvas::Text` stores 24 bytes inline. Check `TruncatedTextCount()` and supply a `FrameArena` for longer strings. Without an arena, TTF runs borrow text through replay. Inspect `LastTtfDiag()` after preflight. Idle frames retain old diagnostics. |
| Rotation or scaling has no effect | Check `IgnoredTransformCount()` and the transform scope in the rendering reference. Core primitives accept integer translations. Use transform-aware blits or paths for rotation. Position L3 through `PageContext::viewport` with an identity canvas transform. |
| Missing taps or scrolling glitches | Preserve ordered pointer samples and allow two output events per `ProcessPointer` call. Check hit bounds, focus, and `PageBuilder::Diagnostics()` for dropped hits or slots. Supply `seen_id_buffer` and capacity to detect duplicate widget IDs. |
| Stream decoding fails after probing | `ProbePngHeader` and `ProbeJpegHeader` consume input. Rewind or reopen the stream before decoding. Check [codec scratch requirements](references/api/render-extensions.md). |
| Flicker, slow flush or unexpected copies | Trace `Present`, `WaitSurfaceReady` and `EndFrame` through the driver. Strip mode alone does not establish asynchronous DMA. Check buffer reuse and byte order. |

Keep borrowed resources alive through the final replay. Reset the frame arena only after that
replay returns. For `RenderFrameSwap`, use separate, equal-capacity current and history storage
for the fast swap path. A successful call clears the recording list, so capture any reference
render before submission.

## Verify the change

Build the affected configuration. For rendering changes, compare incremental and full redraws,
inspect the PNG and dirty overlay, and check diagnostics. For input changes, replay the relevant
gesture or navigation sequence through release and idle. For performance claims, compare the
same workload on the intended device. Report what ran, what changed and what remains unverified.
