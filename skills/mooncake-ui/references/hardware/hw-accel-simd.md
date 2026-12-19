# Zero-Fork Hardware 2D & SIMD Acceleration

Use this guide when profiling under `-O2` proves CPU rasterization (`render_us`) is your primary bottleneck and the target offers a 2D accelerator (PPA, DMA2D, PXP) or CPU SIMD (NEON, Helium, Xtensa PIE).

> **Profile first**: If `render_us` is already shorter than DMA/bus transfer time under `-O2`, CPU rasterization is already hidden behind the bus and hardware acceleration will not raise FPS. See [../performance-and-caching.md](../performance-and-caching.md).

## 1. Two Zero-Fork Extension Hooks

MooncakeUI supports hardware 2D engines and CPU SIMD without modifying library source:

1. **Fine-grained delegation (`IBlitFillAccelerator` + `SoftwareRasterizer::SetAccelerator`)** — **preferred** for PPA / DMA2D / PXP / SIMD fills and blits:
   - Implement `TryFillRect`, `TryBlitSurface`, and `FinishSurface` (defaulting to `false` / no-op).
   - `SoftwareRasterizer` automatically handles clipping, row/alpha mask guards, rounded-rect interior splitting (CPU corners/borders first, then HW middle fill), and calling `FinishSurface(target)` before any CPU fallback write.
2. **Full `IRasterizer` decorator (`IRasterizer::FinishSurface`)**:
   - Wrap `SoftwareRasterizer` when you need full command-stream interception.

```cpp
virtual void FinishSurface(const Surface& target) {}
```

`Compositor` and `RenderToSurface` call `FinishSurface(target)` at every write-then-read or present boundary:
- Before `IDisplayBackend::Present`
- Before `Effects` input snapshots
- Before borrowing `CustomPixelPass` output
- At `RenderToSurface` completion

## 2. Implementing a Host Accelerator or Decorator Safely

1. **Copy command data by value**: Enqueue into a fixed-capacity command ring; never store `&cmd` pointers (clear paths pass stack temporaries).
2. **Forward `PrepareFrame`**: Delegate `PrepareFrame(list, viewport)` to the wrapped `SoftwareRasterizer`.
3. **Preserve strict ordering**: Whenever falling back to `SoftwareRasterizer::Draw()` on a target that has pending async HW operations, call `FinishSurface(target)` first.
4. **Manage cache & ownership safely**:
   - Track parent allocations and ensure every cache-aligned HW transfer window lies strictly inside its allocation (query cache-line size dynamically where supported, e.g. `esp_cache_get_alignment`).
   - Distinguish read-only sources from read-write targets so read-only textures do not incur redundant cache invalidations.
   - Use non-blocking HW submission with bounded timeouts—never infinite waits that trigger watchdogs.
5. **Separate exact vs approximate verification**:
   - Verify solid fills, 1:1 blits, and orthogonal rotations as **bit-exact** (`0` mismatched pixels against `SoftwareRasterizer`).
   - Verify alpha blends, A8 tinting, and bilinear scaling with explicit per-channel LSB error bounds.

## 3. Specializing a measured bottleneck

When an animated element (such as a moving panel) repeatedly reads the same background and writes the same pixels several times, a host rasterizer can combine the background, shadow, and foreground in one strip pass. Keep the ordinary path available for comparison and fallback.

- In `PrepareFrame`, check the complete composition you intend to replace. Validate source versions, ordering, clips, masks, and blend modes. A notification or cursor above the element invalidates a shortcut that assumes it is topmost—recheck on each prepared frame.
- Skip underlying pixels only inside proven opaque coverage. Keep rounded edges, shadows, and gaps between adjacent or separating elements; remember that a strip can start halfway through an element.
- Replay the same opening, reversal, and overlay sequence with the optimization on and off. Check output and fallback first. On hardware, compare frame times and bytes actually read or copied—identical dirty areas can have very different memory traffic.
