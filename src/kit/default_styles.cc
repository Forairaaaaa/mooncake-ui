#include "mooncake_ui/kit/builder.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "mooncake_ui/kit/style.h"
#include "mooncake_ui/render/draw_cmd.h"

namespace mcui::kit::internal {

int TextWidth(const char* text, TextRole role, const Theme& theme);
int TextHeight(TextRole role, const Theme& theme);

namespace {

using core::WidgetId;
using render::Canvas;
using render::Color;
using render::Point;
using render::Rect;

constexpr auto kTransparent = Color::FromHex(0, 0);
constexpr int kBuiltInGlyphHeight = 7;
constexpr int kBuiltInGlyphAdvance = 6;

struct TextFace {
  const render::BitmapFont* font;
  uint8_t scale;
};

TextFace FaceFor(TextRole role, const Theme& theme) {
  switch (role) {
    case TextRole::kTitle:
      return {theme.title_font, theme.title_scale};
    case TextRole::kCaption:
      return theme.caption_font == nullptr ? TextFace{theme.body_font, theme.caption_scale}
                                           : TextFace{theme.caption_font, 1};
    case TextRole::kBody:
      return {theme.body_font, theme.body_scale};
  }
  return {theme.body_font, theme.body_scale};
}

std::size_t TextLength(const char* text) {
  constexpr std::size_t kMaxBytes = sizeof(render::DrawCmd{}.payload.text.text);
  std::size_t length = 0;
  if (text != nullptr) {
    while (length < kMaxBytes && text[length] != '\0') {
      ++length;
    }
  }
  return length;
}

int16_t Coordinate(int value) {
  return static_cast<int16_t>(std::clamp<int>(value, std::numeric_limits<int16_t>::min(),
                                              std::numeric_limits<int16_t>::max()));
}

Rect OffsetRect(const Rect& rect, int x, int y, int width, int height) {
  return {Coordinate(rect.x + x), Coordinate(rect.y + y), static_cast<int16_t>(width),
          static_cast<int16_t>(height)};
}

int ProportionalLength(int extent, float normalized) {
  return static_cast<int>(std::lround(extent * normalized));
}

Color InterpolateColor(Color from, Color to, float position) {
  if (position == 0.0f) {
    return from;
  }
  if (position == 1.0f) {
    return to;
  }
  const auto channel = [position](uint8_t start, uint8_t end) {
    return static_cast<uint8_t>(
        std::lround(std::lerp(static_cast<float>(start), static_cast<float>(end), position)));
  };
  return {channel(from.r, to.r), channel(from.g, to.g), channel(from.b, to.b),
          channel(from.a, to.a)};
}

void CountDropped(void* data, bool accepted) {
  if (!accepted && data != nullptr) {
    ++static_cast<PageDiagnostics*>(data)->dropped_cmds;
  }
}

bool PaintText(Canvas& canvas, uint32_t id, const Rect& rect, const char* text, TextRole role,
               Color color, const Theme& theme, bool centered) {
  const Rect previous_clip = canvas.Clip();
  const Rect clip = previous_clip.Intersect(rect);
  if (clip.Empty() || TextLength(text) == 0) {
    return true;
  }
  const TextFace face = FaceFor(role, theme);
  const int x_offset = centered ? std::max(0, (rect.width - TextWidth(text, role, theme)) / 2) : 0;
  const int y_offset = std::max(0, (rect.height - TextHeight(role, theme)) / 2);
  const Point origin{Coordinate(rect.x + x_offset), Coordinate(rect.y + y_offset)};
  canvas.SetClip(clip);
  const bool accepted = face.font != nullptr ? canvas.Text(id, origin, text, *face.font, color)
                                             : canvas.Text(id, origin, text, face.scale, color);
  canvas.SetClip(previous_clip);
  return accepted;
}

bool PaintFocus(Canvas& canvas, uint32_t id, const Rect& rect, int16_t radius, const Theme& theme) {
  return canvas.RoundRect(id, rect, radius, kTransparent, 1, theme.focus_ring);
}

int16_t PillRadius(const Rect& rect) { return std::min(rect.width, rect.height) / 2; }

bool IsDarkTheme(const Theme& theme) { return theme.bg.r < theme.text_primary.r; }

void DrawCard(Canvas& canvas, WidgetId id, const Rect& rect, const Theme& theme, void* data) {
  const auto radius = Coordinate(theme.radius + 2);
  CountDropped(data,
               canvas.RoundRect(SubDrawId(id, 0), rect, radius, theme.surface, 1, theme.border));
}

void DrawLabel(Canvas& canvas, WidgetId id, const Rect& rect, const LabelProps& props,
               const Theme& theme, void* data) {
  const Color role_color =
      props.role == TextRole::kCaption ? theme.text_secondary : theme.text_primary;
  const Color color = props.use_color_override ? props.color_override : role_color;
  CountDropped(
      data, PaintText(canvas, SubDrawId(id, 0), rect, props.text, props.role, color, theme, false));
}

void DrawDivider(Canvas& canvas, WidgetId id, const Rect& rect, const Theme& theme, void* data) {
  CountDropped(data, canvas.FillRect(SubDrawId(id, 0), rect, theme.border));
}

void DrawProgressBar(Canvas& canvas, WidgetId id, const Rect& rect, float normalized,
                     const Theme& theme, void* data) {
  const int16_t radius = rect.height / 2;
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), rect, radius, theme.accent_muted));
  const Rect fill = OffsetRect(rect, 0, 0, ProportionalLength(rect.width, normalized), rect.height);
  if (!fill.Empty()) {
    CountDropped(data, canvas.RoundRect(SubDrawId(id, 1), fill, radius, theme.accent));
  }
}

void DrawProgressArc(Canvas& canvas, WidgetId id, const Rect& rect, float normalized,
                     int16_t thickness, const Theme& theme, void* data) {
  if (thickness <= 0) {
    return;
  }
  const int diameter = std::min(rect.width, rect.height);
  const Point center{Coordinate(rect.x + (rect.width - 1) / 2),
                     Coordinate(rect.y + (rect.height - 1) / 2)};
  const auto stroke = std::min<int16_t>(thickness, diameter);
  const auto radius = static_cast<int16_t>(std::max(0, (diameter - 1) / 2 - stroke / 2));
  constexpr int16_t kTop = -900;
  constexpr int16_t kFullTurn = 3600;
  CountDropped(data, canvas.Arc(SubDrawId(id, 0), center, radius, stroke, kTop, kTop + kFullTurn,
                                theme.accent_muted));
  const int sweep = ProportionalLength(kFullTurn, normalized);
  if (sweep > 0) {
    CountDropped(data, canvas.Arc(SubDrawId(id, 1), center, radius, stroke, kTop, kTop + sweep,
                                  theme.text_secondary));
  }
}

void DrawButton(Canvas& canvas, WidgetId id, const Rect& rect, const ButtonProps& props,
                const core::ClickableResult& state, const Theme& theme, void* data) {
  const bool primary = props.variant == ButtonVariant::kPrimary;
  const int16_t radius = PillRadius(rect);
  const int focus_gap = primary && state.focused && std::min(rect.width, rect.height) > 4 ? 2 : 0;
  if (primary) {
    const Color fill = !props.enabled  ? theme.disabled
                       : state.pressed ? theme.text_secondary
                                       : theme.accent;
    const Rect face = OffsetRect(rect, focus_gap, focus_gap, rect.width - 2 * focus_gap,
                                 rect.height - 2 * focus_gap);
    CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), face, PillRadius(face), fill));
  } else {
    const Color fill = state.pressed ? theme.surface_pressed : theme.surface;
    CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), rect, radius, fill, 1,
                                        props.enabled ? theme.border : theme.disabled));
  }

  const int inset = std::min<int>(radius, (rect.width - 1) / 2);
  const int progress = ProportionalLength(rect.width - 2 * inset, state.hold_progress);
  if (progress > 0) {
    const int height = std::min<int>(2, rect.height);
    const int y = std::max(0, rect.height - height - focus_gap - 2);
    CountDropped(data,
                 canvas.FillRect(SubDrawId(id, 1), OffsetRect(rect, inset, y, progress, height),
                                 primary ? theme.on_accent : theme.text_secondary));
  }
  const Color text_color =
      primary ? theme.on_accent : (props.enabled ? theme.text_primary : theme.disabled);
  const int padding = std::clamp<int>(theme.padding, 0, (rect.width - 1) / 2);
  const Rect text_rect = OffsetRect(rect, padding, 0, rect.width - 2 * padding, rect.height);
  CountDropped(data, PaintText(canvas, SubDrawId(id, 2), text_rect, props.label, TextRole::kBody,
                               text_color, theme, true));
  if (state.focused) {
    CountDropped(data, PaintFocus(canvas, SubDrawId(id, 3), rect, radius, theme));
  }
}

int SegmentEdge(uint64_t index, int width, std::size_t count) {
  const uint64_t scaled = index * width;
  return scaled == 0 ? 0 : static_cast<int>(1 + (scaled - 1) / count);
}

Rect SegmentRect(const Rect& rect, uint64_t index, std::size_t count) {
  const int start = SegmentEdge(index, rect.width, count);
  const int end = SegmentEdge(index + 1, rect.width, count);
  const int gap = std::clamp((end - start - 1) / 2, 0, 2);
  const int left = start + std::min(gap, start == 0 ? 2 : 1);
  const int right = end - std::min(gap, end == rect.width ? 2 : 1);
  const int inset = std::min(2, (rect.height - 1) / 2);
  return OffsetRect(rect, left, inset, right - left, rect.height - 2 * inset);
}

Rect SegmentSelectionRect(const Rect& rect, std::size_t count, std::size_t selected,
                          float visual_position) {
  if (visual_position == static_cast<float>(selected)) {
    return SegmentRect(rect, selected, count);
  }
  const auto last = std::min<std::size_t>(count - 1, std::numeric_limits<int>::max());
  const double position =
      std::isnan(visual_position) ? 0.0 : std::clamp<double>(visual_position, 0, last);
  const auto index = static_cast<std::size_t>(position);
  const double fraction = position - index;
  const Rect start = SegmentRect(rect, index, count);
  if (fraction == 0.0) {
    return start;
  }
  const Rect end = SegmentRect(rect, index + 1, count);
  const auto left = static_cast<int16_t>(std::lround(std::lerp(start.x, end.x, fraction)));
  const auto right =
      static_cast<int16_t>(std::lround(std::lerp(start.Right(), end.Right(), fraction)));
  return {left, start.y, static_cast<int16_t>(right - left), start.height};
}

void DrawSegmented(Canvas& canvas, WidgetId id, const Rect& rect,
                   const SegmentedControlProps& props, const SegmentedControlResult& state,
                   const Theme& theme, void* data) {
  if (props.option_count == 0 || props.options == nullptr) {
    return;
  }
  const int16_t radius = PillRadius(rect);
  const bool dark = IsDarkTheme(theme);
  const Color track = dark ? theme.surface : theme.surface_pressed;
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), rect, radius, track, 1, theme.border));
  const auto selected =
      std::min(static_cast<std::size_t>(std::max(0, state.selected)), props.option_count - 1);
  const Rect active = SegmentSelectionRect(rect, props.option_count, selected,
                                           state.visual_position);
  if (!active.Empty()) {
    const Color fill = dark ? theme.accent_muted : theme.surface;
    CountDropped(data, canvas.RoundRect(SubDrawId(id, 1), active, PillRadius(active), fill,
                                        dark ? 0 : 1, theme.border));
  }
  if (props.option_count <= static_cast<std::size_t>(rect.width)) {
    for (std::size_t i = 0; i < props.option_count; ++i) {
      const Rect segment = SegmentRect(rect, i, props.option_count);
      const int padding = std::min(2, segment.width / 2);
      const Rect text =
          OffsetRect(segment, padding, 0, segment.width - 2 * padding, segment.height);
      const Color enabled_color = i == selected ? theme.text_primary : theme.text_secondary;
      const Color color = props.enabled ? enabled_color : theme.disabled;
      CountDropped(data, PaintText(canvas, SubDrawId(id, static_cast<uint32_t>(i + 3)), text,
                                   props.options[i], TextRole::kBody, color, theme, true));
    }
  }
  if (state.focused) {
    CountDropped(data, PaintFocus(canvas, SubDrawId(id, 2), rect, radius, theme));
  }
}

void DrawSwitch(Canvas& canvas, WidgetId id, const Rect& rect, const SwitchProps& props,
                const core::ToggleableResult& state, const Theme& theme, void* data) {
  const int16_t radius = PillRadius(rect);
  const bool dark = IsDarkTheme(theme);
  const float t = std::isnan(state.visual_position)
                      ? 0.0f
                      : std::clamp(state.visual_position, 0.0f, 1.0f);
  Color track_color = theme.disabled;
  Color thumb_color = dark ? theme.surface_pressed : theme.surface;
  if (props.enabled) {
    const Color off_track = state.pressed ? theme.surface_pressed : theme.accent_muted;
    const Color off_thumb = dark ? theme.text_secondary : theme.surface;
    track_color = InterpolateColor(off_track, theme.accent, t);
    thumb_color = InterpolateColor(off_thumb, theme.on_accent, t);
  }
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), rect, radius, track_color));
  const int inset = std::min<int>(3, std::max(0, (std::min(rect.width, rect.height) - 1) / 2));
  const int diameter = std::min(rect.width, rect.height) - 2 * inset;
  const int x = inset + ProportionalLength(rect.width - 2 * inset - diameter, t);
  const Rect thumb = OffsetRect(rect, x, (rect.height - diameter) / 2, diameter, diameter);
  const bool outlined = props.enabled && !dark && t < 1.0f;
  const Color outline = outlined ? InterpolateColor(theme.border, thumb_color, t) : theme.border;
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 1), thumb, diameter / 2, thumb_color,
                                      outlined ? 1 : 0, outline));
  if (state.focused) {
    CountDropped(data, PaintFocus(canvas, SubDrawId(id, 2), rect, radius, theme));
  }
}

Rect SliderRect(const Rect& rect, bool horizontal, int along, int across, int length, int width) {
  return horizontal ? OffsetRect(rect, along, across, length, width)
                    : OffsetRect(rect, across, along, width, length);
}

void DrawSlider(Canvas& canvas, WidgetId id, const Rect& rect, const SliderProps& props,
                const core::RangeResult& state, const Theme& theme, void* data) {
  const bool horizontal = props.axis == core::Axis::kHorizontal;
  const int main_size = horizontal ? rect.width : rect.height;
  const int cross_size = horizontal ? rect.height : rect.width;
  const int diameter = std::min({14, main_size, cross_size});
  const int track_thickness = std::min(4, cross_size);
  const int track_start = diameter / 2;
  const int travel = main_size - diameter;
  const int track_cross = (cross_size - track_thickness) / 2;
  const int offset = ProportionalLength(travel, state.normalized);
  const Rect track =
      SliderRect(rect, horizontal, track_start, track_cross, travel + 1, track_thickness);
  const Rect fill =
      SliderRect(rect, horizontal, track_start, track_cross, offset + 1, track_thickness);
  const Rect thumb =
      SliderRect(rect, horizontal, offset, (cross_size - diameter) / 2, diameter, diameter);
  CountDropped(data,
               canvas.RoundRect(SubDrawId(id, 0), track, track_thickness / 2, theme.accent_muted));
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 1), fill, track_thickness / 2,
                                      props.enabled ? theme.accent : theme.disabled));
  const bool dark = IsDarkTheme(theme);
  const Color enabled_thumb = dark ? theme.text_primary : theme.surface;
  const Color thumb_color = props.enabled ? enabled_thumb : theme.disabled;
  const bool outlined = props.enabled && (!dark || state.dragging);
  const Color light_outline = state.dragging ? theme.accent : theme.text_secondary;
  const Color outline = dark ? theme.border : light_outline;
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 2), thumb, diameter / 2, thumb_color,
                                      outlined ? 1 : 0, outline));
  if (state.focused) {
    CountDropped(data, PaintFocus(canvas, SubDrawId(id, 3), rect, theme.radius, theme));
  }
}

void DrawIcon(Canvas& canvas, WidgetId id, const Rect& rect, const IconProps& props,
              const Theme& theme, void* data) {
  const auto& asset = *props.asset;
  const Point origin{Coordinate(rect.x + (rect.width - asset.width) / 2),
                     Coordinate(rect.y + (rect.height - asset.height) / 2)};
  const Color color = props.use_color_override ? props.color_override : theme.text_primary;
  CountDropped(data, canvas.AlphaMask(SubDrawId(id, 0), origin, asset, color));
}

void DrawListItem(Canvas& canvas, WidgetId id, const Rect& rect, const ListItemProps& props,
                  const core::ClickableResult& state, const Theme& theme, void* data) {
  const Color primary = props.enabled ? theme.text_primary : theme.disabled;
  const Color secondary = props.enabled ? theme.text_secondary : theme.disabled;
  const Color fill = state.pressed ? theme.surface_pressed : theme.surface;
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), rect, theme.radius, fill, 1,
                                      props.enabled ? theme.border : theme.disabled));

  const int padding = std::clamp<int>(theme.padding, 0, (rect.width - 1) / 2);
  int left = padding;
  int right = rect.width - padding;
  if (props.icon != nullptr && props.icon->data != nullptr) {
    const Point origin{Coordinate(rect.x + left),
                       Coordinate(rect.y + (rect.height - props.icon->height) / 2)};
    CountDropped(data, canvas.AlphaMask(SubDrawId(id, 1), origin, *props.icon, primary));
    left += props.icon->width + padding;
  }
  if (props.show_chevron) {
    constexpr int kChevronWidth = 5;
    constexpr int kChevronHalfHeight = 4;
    const int16_t x = Coordinate(rect.x + right - kChevronWidth);
    const int16_t y = Coordinate(rect.y + rect.height / 2);
    const Point top{x, Coordinate(y - kChevronHalfHeight)};
    const Point middle{Coordinate(x + kChevronWidth - 1), y};
    const Point bottom{x, Coordinate(y + kChevronHalfHeight)};
    CountDropped(data, canvas.Line(SubDrawId(id, 5), top, middle, 1, secondary));
    CountDropped(data, canvas.Line(SubDrawId(id, 6), middle, bottom, 1, secondary));
    right -= kChevronWidth + padding;
  }
  if (TextLength(props.trailing_text) != 0) {
    const int width = std::min(TextWidth(props.trailing_text, TextRole::kCaption, theme),
                               std::max(0, right - left - padding));
    const Rect trailing = OffsetRect(rect, right - width, 0, width, rect.height);
    CountDropped(data, PaintText(canvas, SubDrawId(id, 4), trailing, props.trailing_text,
                                 TextRole::kCaption, secondary, theme, false));
    right -= width + padding;
  }
  const int text_width = std::max(0, right - left);
  const bool has_subtitle = TextLength(props.subtitle) != 0;
  const int line_gap = has_subtitle ? 3 : 0;
  const int title_height = has_subtitle ? TextHeight(TextRole::kBody, theme) : rect.height;
  const int subtitle_height = has_subtitle ? TextHeight(TextRole::kCaption, theme) : 0;
  const int top = std::max(0, (rect.height - title_height - line_gap - subtitle_height) / 2);
  const Rect title = OffsetRect(rect, left, top, text_width, title_height);
  CountDropped(data, PaintText(canvas, SubDrawId(id, 2), title, props.title, TextRole::kBody,
                               primary, theme, false));
  if (has_subtitle) {
    const Rect subtitle =
        OffsetRect(rect, left, top + title_height + line_gap, text_width, subtitle_height);
    CountDropped(data, PaintText(canvas, SubDrawId(id, 3), subtitle, props.subtitle,
                                 TextRole::kCaption, secondary, theme, false));
  }
  if (state.focused) {
    CountDropped(data, PaintFocus(canvas, SubDrawId(id, 7), rect, theme.radius, theme));
  }
}

void DrawScrollbar(Canvas& canvas, WidgetId id, const Rect& viewport, const ScrollbarState& state,
                   const Theme& theme, void* data) {
  constexpr int kThickness = 3;
  constexpr int kMinimumLength = 12;
  const bool horizontal = state.axis == core::Axis::kHorizontal;
  const int extent = horizontal ? viewport.width : viewport.height;
  const int across = horizontal ? viewport.height : viewport.width;
  const float fraction = state.viewport_extent / (state.viewport_extent + state.max_offset);
  const int length =
      std::clamp(ProportionalLength(extent, fraction), std::min(kMinimumLength, extent), extent);
  const float normalized =
      std::isfinite(state.offset) ? std::clamp(state.offset / state.max_offset, 0.0f, 1.0f) : 0.0f;
  const int along = ProportionalLength(extent - length, normalized);
  const int thickness = std::min(kThickness, across);
  const Rect thumb = SliderRect(viewport, horizontal, along, across - thickness, length, thickness);
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), thumb, thickness / 2,
                                      state.dragging ? theme.focus_ring : theme.text_secondary));
}
}

int TextWidth(const char* text, TextRole role, const Theme& theme) {
  const TextFace face = FaceFor(role, theme);
  const auto length = TextLength(text);
  if (face.font != nullptr) {
    return face.font->MeasureText(text, length).width;
  }
  return length == 0 ? 0 : (static_cast<int>(length) * kBuiltInGlyphAdvance - 1) * face.scale;
}

int TextHeight(TextRole role, const Theme& theme) {
  const TextFace face = FaceFor(role, theme);
  return face.font == nullptr ? kBuiltInGlyphHeight * face.scale : face.font->line_height;
}

const StyleHooks& DefaultStyles() {
  static constexpr StyleHooks kStyles{
      .draw_card = DrawCard,
      .draw_label = DrawLabel,
      .draw_divider = DrawDivider,
      .draw_progress_bar = DrawProgressBar,
      .draw_progress_arc = DrawProgressArc,
      .draw_button = DrawButton,
      .draw_switch = DrawSwitch,
      .draw_slider = DrawSlider,
      .draw_icon = DrawIcon,
      .draw_list_item = DrawListItem,
      .draw_scrollbar = DrawScrollbar,
      .draw_segmented = DrawSegmented,
  };
  return kStyles;
}

}
