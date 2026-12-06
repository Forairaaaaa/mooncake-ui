# L3 default theme and widget style specification (`mcui::kit`)

> **Scope**: This specification applies only to the built-in default themes of `mcui::kit` (L3): `DefaultDarkTheme` and `DefaultLightTheme`. L1 (`mcui::render`) and L2 (`mcui::core`) carry no visual styling, and L3 applications can replace the look completely through a custom `Theme` or `StyleHooks`.

## 1. Visual direction: neutral and adaptable

The default `mcui::kit` themes (**Studio Graphite** for dark mode and **Studio Paper** for light mode) use neutral grayscale surfaces so a host application can adopt its own brand accent by changing `Theme::accent` alone:

1. Large containers and tracks (`Card`, `ListItem`, `SegmentedControl`) use subtle tonal elevation across neutral grays rather than high-contrast inverted blocks.
2. Primary actions (`ButtonVariant::kPrimary`) and active indicators (`Switch` on state, filled `Slider` track, `ProgressBar`, `ProgressArc`) use `accent` with `on_accent` foregrounds so state stays crisp and legible in both dark and light modes.
3. Visual hierarchy relies on a **4px grid**, clear type scale contrast, and whitespace instead of heavy borders or extra dividers.

## 2. Color tokens (bit-replicated RGB565 zero-cast calibration)

RGB565 panels allocate 5 bits to red/blue and 6 bits to green, expanding back to 8-bit channels via bit replication (`(v5 << 3) | (v5 >> 2)` vs `(v6 << 2) | (v6 >> 4)`). To eliminate magenta/pink cast in the upper neutral range (`r5 >= 20`, where `g6 = 2 * r5` produces `G = R - 4`), default light neutrals align to `g6 = 2 * r5 + 1` (`#E7E7E7`, `#EFEFEF`, `#F7F7F7`, `#FFFFFF` have exact `G == R`), and dark neutrals align to `g6 = 2 * r5` (`|G - R| <= 2` across all neutral tokens, `0` on primary canvases and surfaces):

| Token | `DefaultDarkTheme` (Studio Graphite) | `DefaultLightTheme` (Studio Paper) | Semantic role |
| :--- | :--- | :--- | :--- |
| `bg` | `#000000` | `#EFEFEF` | Root canvas background |
| `surface` | `#181818` | `#FFFFFF` | Card, list item, button, and input surface |
| `surface_pressed` | `#282828` | `#E7E7E7` | Pressed state and light segmented track |
| `border` | `#282828` | `#E7E7E7` | 1px hairline border and divider |
| `accent_muted` | `#383838` | `#D6D6D6` | Unfilled track and dark segmented active pill |
| `disabled` | `#5A5A5A` | `#ADADAD` | Disabled text, icons, borders, and light slider rest rim |
| `text_secondary` | `#A5A5A5` | `#6B6B6B` | Subtitles, secondary values, units, and chevrons |
| `text_primary` | `#F7F7F7` | `#101010` | Primary titles, body copy, and standard icons |
| `accent` | `#F7F7F7` | `#101010` | Primary button, active switch, slider/progress/arc fill |
| `on_accent` | `#080808` | `#FFFFFF` | Foreground over `accent` and switch thumb |
| `danger` | `#EF4444` | `#DC2626` | Destructive button, danger rows, and danger badge fill |
| `on_danger` | `#FFFFFF` | `#FFFFFF` | Text and icons over `danger` |
| `focus_ring` | `#8C8C8C` | `#525252` | Key and rotary encoder focus ring |

* Reserve the danger tokens for explicit destructive actions and danger status. Apply other status colors through local overrides.
* Contrast floors: `text_primary` against `surface` and `bg` maintains `>= 7:1` (AAA); `text_secondary` against `surface` maintains `>= 4.5:1` (AA).

## 3. Typography and icon references

### Fonts (Google Fonts, SIL OFL 1.1)

Bake fonts into 4-bit anti-aliased `mcui::render::BitmapFont` assets with `tools/asset_baker/bake_font.py`, or enable `MCUI_RENDER_TTF` and assign `title_ttf`, `body_ttf`, and `caption_ttf`.

* Recommended families: **`Inter Tight`** (default primary font for compact displays), `Geist` (instruments and settings), `Instrument Sans` (consumer hardware), and `DM Sans` (friendly interactive UI).
* Three-step type scale: `kTitle` (18px Medium), `kBody` (13-14px Regular), and `kCaption` (11px Regular). The built-in 5x7 bitmap font serves only as a zero-dependency fallback when `font == nullptr`.
* Layout floors: keep at least `3px` between primary and secondary text lines in a two-line `ListItem`, and clip text strictly inside widget padding to prevent overflow or overlap.

### Icons ([Tabler Icons](https://github.com/tabler/tabler-icons), MIT License)

Bake icons into `16x16` or `20x20` 4-bit `mcui::render::AlphaMaskAsset` assets with `tools/asset_baker/bake_icon.py`. Keep visual weight consistent within a screen (`outline` with 2px stroke or `filled`) and inherit color from the matching text token.

## 4. Default widget geometry and proportions

* Grid and touch targets: default `padding = 10` and `gap = 8` on a 4px grid; default height is `>= 34px` for full-row controls (`Button`, `SegmentedControl`, single-line `ListItem`) and `>= 48px` for two-line `ListItem` rows. Compact inline controls keep tighter defaults (`Slider`: `28px` giving 7px vertical touch margin around the `14px` knob; `Switch`: `42x24`), and hosts needing taller touch targets can pass `.height = 34` or place them inside a `>= 34px` row.
* Corner radius scale (full pills for interactive controls, softer radii for containers):
  * Full pill (`height / 2`): `Button` (all variants and focus ring), `SegmentedControl` (outer track and active thumb), `Switch`, `ProgressBar`, and scrollbars.
  * Container radius: `ListItem` (`radius = 8`) and `Card` (`radius = theme.radius + 2`, default `10`).

### Widget specifications

* `Button` uses a full pill. `kSecondary` pairs `surface` with a 1px `border` and `text_primary`. `kPrimary` pairs `accent` with `on_accent` (interpolating `accent` smoothly toward `surface` when pressed), and `kDestructive` pairs `danger` with `on_danger`. A `kGhost` button rests on a transparent surface and uses `surface_pressed` on press. The optional icon leads the label or centers alone. Long-press progress bars inset horizontally to stay clear of the semicircular ends.
* `SegmentedControl`: recessed track with a raised borderless pill thumb. Dark mode pairs a `surface` track with an `accent_muted` pill; light mode pairs a `surface_pressed` track with a pure-white `surface` pill.
* `Switch`: `42x24` pill with a thumb diameter of `height - 6`. The on state uses an `accent` track with an `on_accent` thumb; the off state uses an `accent_muted` track with a borderless `surface` thumb in light mode and `text_secondary` thumb in dark mode.
* `Slider`: `4px` track (`accent_muted` background + `accent` filled portion) with a `14px` circular knob (`surface` fill with a subtle 1px `disabled` rim shifting to `accent` while dragging in light mode; `text_primary` fill with no resting stroke and a 1px `border` stroke while dragging in dark mode).
* `ListItem` uses a rounded row container with a left icon, stacked primary and secondary labels (gap `>= 3px`), right secondary text, and a `1px` anti-aliased chevron (`>`). Enabled info rows (`interactive = false`) retain regular text colors.
* Horizontal `Divider` rules can inset from either side. The rule disappears when the insets exhaust the available width.
* `Checkbox` marks the selected state with a check. `RadioItem` uses a circular selection mark alongside its title and optional subtitle.
* `Stepper` places decrement and increment controls at the ends, with a centered value or host-supplied text.
* `Badge` uses a compact caption pill in neutral, accent, or danger colors. `PageIndicator` pairs inactive `accent_muted` dots with an elongated `accent` pill for the current page.
* `SwitchItem` rests on a transparent row and uses `surface_pressed` on press. The switch sits at the trailing edge, with room for a leading icon, title, and subtitle. Text uses body and caption roles. Rows at least 60px tall use title and body roles when both lines fit.
* `SliderItem` places the label and optional value above the track. The header uses the body role. Rows at least 72px tall use the title role when the inner height can accommodate the taller header.
* `HeaderBar` uses ghost buttons for navigation and optional actions. `AlertDialog` uses a card with a title, optional wrapped message, and action buttons. Its compact layout prioritizes the buttons.
* `Roller` and `NumberFlow`: follow theme text and selection tokens along with `MotionMode` animation settings, and support custom rendering through `StyleHooks`.
