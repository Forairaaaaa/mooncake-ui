# Design: Refine L3 Default Monochrome Theme (`DefaultDarkTheme` & `DefaultLightTheme`)

## 1. Bit-Replicated RGB565 Neutral Calibration

On 16-bit RGB565 displays, 5-bit red/blue channels expand to 8-bit via `(v5 << 3) | (v5 >> 2)` while 6-bit green expands via `(v6 << 2) | (v6 >> 4)`.
- For dark neutrals (`r5 <= 19`), `g6 = 2 * r5` minimizes `|G - R|` (`0` for `r5 <= 3`, `-1` for `4..11`, `-2` for `12..19`).
- For light neutrals (`r5 >= 20`), `g6 = 2 * r5 + 1` minimizes `|G - R|` (`+1` for `20..27`, exact `0` for `28..31`: `#E7E7E7`, `#EFEFEF`, `#F7F7F7`, `#FFFFFF`).

Using multiples of 8 in the light range (`#F0F0F0`, `#F8F8F8`, `#E8E8E8`, `#E0E0E0`) previously landed on `g6 = 2 * r5`, producing a `-4` green deficit (`#F7F3F7` / `#FFFBFF` magenta cast).

## 2. Calibrated Token Table (Pure Monochrome Ink)

| Token | `DefaultDarkTheme` | Dark RGB565 RT | `DefaultLightTheme` | Light RGB565 RT | Role |
| :--- | :---: | :---: | :---: | :---: | :--- |
| `bg` | `#000000` | `#000000` | `#EFEFEF` | `#EFEFEF` | Root canvas |
| `surface` | `#181818` | `#181818` | `#FFFFFF` | `#FFFFFF` | Elevated cards, rows, buttons |
| `surface_pressed` | `#282828` | `#292829` | `#E7E7E7` | `#E7E7E7` | Pressed fill & light segmented track |
| `border` | `#282828` | `#292829` | `#E7E7E7` | `#E7E7E7` | 1px subtle hairlines & dividers |
| `accent_muted` | `#383838` | `#393839` | `#D6D6D6` | `#D6D7D6` | Unfilled tracks & dark active segment |
| `disabled` | `#5A5A5A` | `#5A595A` | `#ADADAD` | `#ADAEAD` | Disabled labels, borders, light slider rest rim |
| `text_secondary` | `#A5A5A5` | `#A5A6A5` | `#6B6B6B` | `#6B696B` | Subtitles, values, chevrons (AA/AAA) |
| `text_primary` | `#F7F7F7` | `#F7F7F7` | `#101010` | `#101010` | Primary titles, body copy, icons (AAA) |
| `accent` | `#F7F7F7` | `#F7F7F7` | `#101010` | `#101010` | Primary actions, active tracks & arcs |
| `on_accent` | `#080808` | `#080808` | `#FFFFFF` | `#FFFFFF` | Foreground on `accent` & active switch thumb |
| `danger` | `#EF4444` | `#EF4542` | `#DC2626` | `#DE2421` | Destructive actions & alerts |
| `on_danger` | `#FFFFFF` | `#FFFFFF` | `#FFFFFF` | `#FFFFFF` | Text & icons over `danger` |
| `focus_ring` | `#8C8C8C` | `#8C8E8C` | `#525252` | `#525152` | Key / encoder focus outline |

### Contrast Floors (in RGB565 Round-Trip)
- Dark: `text_primary/surface = 16.57:1`, `text_secondary/surface = 7.45:1`, `on_accent/accent = 18.69:1`, `danger/surface = 4.74:1`, `surface/bg = 1.18:1` (3 RGB565 steps).
- Light: `text_primary/surface = 19.03:1`, `text_secondary/surface = 5.44:1`, `on_accent/accent = 19.03:1`, `danger/surface = 4.79:1`, `on_danger/danger = 4.79:1`, `surface/bg = 1.15:1` (2 RGB565 steps).

## 3. Widget Style Refinements (`src/kit/default_styles.cc`)

1. **`DrawButton` (`kPrimary` pressed)**: Replace `theme.text_secondary` with `InterpolateColor(theme.accent, theme.surface, 0.22f)` so pressed primary buttons subtly step in luminance (and stay hue-consistent when a host app overrides `theme.accent` with a brand color).
2. **`DrawProgressArc`**: Draw the active sweep in `theme.accent` instead of `theme.text_secondary`.
3. **`PaintSwitch`**: Draw the light-mode off-state thumb (`#FFFFFF`) borderless (`0px`) over the `#D6D6D6` track so it reads as a crisp floating disc without muddy outlines.
4. **`DrawSlider`**: Outline the light-mode resting `#FFFFFF` thumb with `theme.disabled` (`#ADADAD`, subtle silver rim) instead of heavy `theme.text_secondary`, shifting to `theme.accent` (`#101010`) while dragging.
5. **`DrawSegmented`**: Draw the light-mode active `#FFFFFF` pill borderless (`0px`) inside the `#E7E7E7` recessed track (matching dark mode's borderless active pill).
