# Embedded UI Craft, Motion Feel & Anti-Slop Workflow

Embedded screens span everything from compact 240x240 wearables and rotary-knob bench instruments to 800x480 smart-home panels and 1280x720 handhelds. Generic web-style "AI slop" looks broken on real glass. Treat visual direction, hardware ergonomics, and motion feel as first-class engineering requirements.

## 1. Match Visual Language to the Device Class

Do not blindly apply one visual style to every product. Choose an intentional aesthetic before laying out widgets:

- **Industrial instruments / bench gear / power supplies**: High-legibility tabular numbers, crisp grid alignment, restrained status color coding (green/amber/red only for real states), unambiguous rotary-encoder / key focus states.
- **Smart-home panels / appliances**: Calm tonal surfaces, generous touch targets, clear primary value focal point (temperature, timer, mode), restrained ambient feedback.
- **Audio gear / handhelds / creative tools**: Expressive custom L1/L2 canvases (waveforms, rotary arcs, live meters), dark low-glare palettes, tactile micro-interactions.
- **Desktop companions / interactive toys**: Expressive vector or GIF character states, playful spring physics, uncluttered full-bleed framing.
- **Wearables / circular displays**: Centered focal hierarchy, safe-area insets respecting rapid horizontal chord narrowing near top/bottom, high contrast for glanceable outdoor reading.

## 2. Universal Embedded Anti-Slop Checklist

Eliminate these recurring failure modes before shipping:

- **Never ship the 5x7 fallback bitmap font**: Bake real 4-bit antialiased fonts using `tools/asset_baker/bake_font.py` (in the `mooncake-ui` repository, e.g. `Inter Tight`, `Geist`, `Instrument Sans`, `DM Sans` under SIL OFL 1.1) or enable `MCUI_RENDER_TTF`.
- **Never draw crude jagged pixel icons**: Bake uniform-stroke 4-bit `AlphaMaskAsset` icons (e.g. Tabler Icons or Lucide, MIT/ISC) using `tools/asset_baker/bake_icon.py` (in the `mooncake-ui` repository).
- **Calibrate grays for RGB565 glass**: On 16-bit RGB565 panels (5-6-5 bits expanded via bit replication), align dark neutrals to `G6 == 2 * R5` (e.g. `#000000`, `#181818`, `#282828`) and light neutrals (`R5 >= 20`) to `G6 == 2 * R5 + 1` (e.g. `#E7E7E7`, `#EFEFEF`, `#F7F7F7`, `#FFFFFF`) so light surfaces avoid the `-4` green magenta/pink cast and dark surfaces avoid green cast.
- **Avoid high-contrast slab clash**: Do not stack giant pure-white and pure-black blocks. Use clean tonal elevation for large containers (e.g. `#FFFFFF` over `#EFEFEF` in light mode, `#181818` over `#000000` in dark mode) and reserve `accent` for primary actions and active state indicators.
- **Eliminate decorative noise**: Remove unnecessary heavy borders, gratuitous gradients, and redundant dividers. For grouped settings or lists, prefer borderless tonal panels (`surface` raised clearly above `bg` by at least 2 RGB565 steps, e.g. `#181818` over `#000000` or `#FFFFFF` over `#EFEFEF`) with inset 1px hairlines between rows and press highlights only on interaction, rather than putting a 1px box around every row.
- **Continuous corners & dark-mode keylines**: On hero cards, media sleeves, and floating capsules where Apple-style fluidity fits, prefer continuous superellipse corners (`n ≈ 2.05` on compact pills up to `n = 2.50` on large cards; see [rendering-tricks.md](rendering-tricks.md)) over abrupt circular arcs. When placing a pure-black `#000000` capsule on a pure-black dark canvas, separate it with a crisp, subtle `1–1.25 pt` continuous-corner keyline (e.g. `#3A3A3E`) rather than muddy drop shadows.
- **Keep secondary chrome quiet & semantics clear**: Use borderless icon/chevron buttons for header navigation (`WithStyles`), and apply semantic destructive colors locally (e.g. muted red in dark mode, deep red in light mode) on reset/delete actions and confirmations.
- **Design for real input hardware**:
  - Touch: keep interactive targets >= 34 px tall (44-48 px on finger-primary screens); disambiguate vertical scrolling from horizontal `Slider` drags when sliders sit inside a `ScrollView`.
  - Circular displays: compute top/bottom safe padding from `IMaskSpanProvider::RowSpan()` rather than hardcoded margins, let home headers scroll with the list, and draw a curved rim scrollbar (`Canvas::Arc`) when scrollable.
  - Keys / rotary encoders: ensure every interactive element has a clear, restrained `focus_ring` and predictable focus order inside `FocusManager` and `ScrollView`.

## 3. Motion Physics & Feel Guidelines

Use `SpringState`, `ScrollState`, and `SnapshotTransition` for physically grounded motion rather than abrupt jumps or lifeless linear ramps:

| Interaction Type | Motion Character | Practical Starting Parameters |
| :--- | :--- | :--- |
| Toggles, tabs, value indicators | Crisp, critically damped (minimal overshoot) | `stiffness = 220-280`, `damping = 24-28`, `rest_epsilon = 0.01f` |
| Screen transitions (`SnapshotTransition`) | Smooth, decisive settle | `stiffness = 180-220`, `damping = 22-26`, `scale_from = 0.92f` |
| Detent pickers (`Roller`) | Tactile snap to slot | `stiffness = 220`, `damping = 24`, `rest_epsilon = 0.01f` |
| Rolling numeric metrics (`NumberFlow`) | Subtle staggered roll (`stagger_ms = 20-35`) | `stiffness = 220`, `damping = 24`, `rest_epsilon = 0.005f` |
| Fluid capsule / card morphs (`l1_dynamic_island`, `l1_m3_chat`) | Perceptual `(duration, bounce)` underdamped springs with asymmetric expand vs droplet collapse | `ω = 2π / duration`, `stiffness = ω²`, `damping = 2(1 - bounce)ω` (fixed substeps `<= 4 ms`; e.g. expand `0.44–0.48 s / bounce 0.22–0.26`, collapse pinch-in `0.56 s / bounce 0.50`) |
| List scrolling (`ScrollState`) | Natural inertial coast + soft edge bounce | `deceleration = 5.5-7.0`, `max_overscroll = 32-48` |

For direct-manipulation capsules and sheets (`l1_dynamic_island`), pair springs with frame-0 touch anticipation swell, logarithmic rubber-band drag (`L * (1 - 1 / (|d| * k / L + 1))`), velocity inheritance on interrupt, and a drag guard during long-press expand so finger micro-jitter never hijacks an active expand spring into stiff tracking.

Gate MCU sleep with `UiStateStore::HasActiveAnimations()`, `KitStateStore::HasActiveAnimations()`, and `SnapshotTransition::Active()` so power consumption drops immediately when motion settles.

## 4. Chaining External Design & Motion Skills

When your agent environment includes a dedicated visual design or critique skill (such as `$impeccable`), pair it directly with MooncakeUI's Headless renderer:

1. **Specify before coding**: Write down the screen's single primary focal point, information hierarchy, palette, and all interaction states (default, pressed, focused, disabled, empty, error).
2. **Render multi-state screenshots**: Export dark/light or custom brand themes across key states using `HeadlessBackend::SavePng()`.
3. **Critique and polish**:
   - Invoke the external design review skill on the exported PNGs to audit hierarchy, contrast, spacing, alignment, and visual balance.
   - If no external design skill is installed, audit directly against Sections 1 and 2 above.
4. **Iterate cleanly**: Apply visual changes through `Theme` tokens, `StyleHooks` (or `WithTheme`/`WithStyles`), and layout spacing rather than ad-hoc magic numbers, then re-verify PNGs and dirty-rect overlays.
