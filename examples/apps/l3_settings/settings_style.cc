#include "settings_style.h"

#include <algorithm>

namespace mcui::examples::l3_settings {
namespace {

using core::WidgetId;
using kit::SubDrawId;
using render::Canvas;
using render::Color;
using render::Point;
using render::Rect;
using render::TextAlign;

int16_t Coord(int value) { return static_cast<int16_t>(value); }

void DrawLabel(Canvas& canvas, WidgetId id, Rect box, const char* text, kit::TextRole role,
               Color color, const kit::Theme& theme, TextAlign align = TextAlign::kLeft) {
  if (box.Empty() || text == nullptr || text[0] == '\0') {
    return;
  }
  kit::PageBuilder builder({.canvas = &canvas, .viewport = box, .z_layer = canvas.Layer(),
                            .theme = &theme});
  builder.Label({.id = id, .text = text, .role = role, .color_override = color,
                 .use_color_override = true, .height = box.height, .align = align,
                 .ellipsis = true});
}

void DrawPanel(Canvas& canvas, WidgetId id, const Rect& rect, const kit::Theme& theme, void*) {
  canvas.RoundRect(SubDrawId(id, 0), rect, theme.radius + 2, theme.surface);
}

void StrokeChevron(Canvas& canvas, WidgetId id, Point center, int direction, Color color) {
  const auto tail = Coord(center.x - direction * 2);
  const auto point = Coord(center.x + direction * 2);
  canvas.Line(SubDrawId(id, 0), {tail, Coord(center.y - 4)}, {point, center.y}, 2, color);
  canvas.Line(SubDrawId(id, 1), {point, center.y}, {tail, Coord(center.y + 4)}, 2, color);
}

void DrawListRow(Canvas& canvas, WidgetId id, const Rect& rect, const kit::ListItemProps& props,
                 const core::ClickableResult& state, const kit::Theme& theme, void*) {
  if (state.pressed) {
    canvas.RoundRect(SubDrawId(id, 0), rect, 9, theme.surface_pressed);
  }

  int right = rect.Right() - kRowInset;
  if (props.show_chevron && rect.width >= 32) {
    StrokeChevron(canvas, SubDrawId(id, 1),
                  {Coord(right - 3), Coord(rect.y + rect.height / 2)}, 1, theme.text_secondary);
    right -= 14;
  }
  if (props.trailing_text != nullptr && props.trailing_text[0] != '\0' && rect.width >= 94) {
    constexpr int kValueWidth = 38;
    DrawLabel(canvas, SubDrawId(id, 2),
              {Coord(right - kValueWidth), rect.y, kValueWidth, rect.height},
              props.trailing_text, kit::TextRole::kBody, theme.text_secondary, theme,
              TextAlign::kRight);
    right -= kValueWidth + 4;
  }
  DrawSettingLabels(canvas, SubDrawId(id, 3), rect, props, theme, right);
}

void DrawBackButton(Canvas& canvas, WidgetId id, const Rect& rect, const kit::ButtonProps&,
                    const core::ClickableResult& state, const kit::Theme& theme, void*) {
  if (rect.width < 12 || rect.height < 12) {
    return;
  }
  const Point center{Coord(rect.x + rect.width / 2), Coord(rect.y + rect.height / 2)};
  if (state.pressed) {
    const auto size = Coord(std::min<int>({32, rect.width, rect.height}));
    canvas.RoundRect(SubDrawId(id, 0),
                     {Coord(center.x - size / 2), Coord(center.y - size / 2), size, size},
                     size / 2, theme.surface_pressed);
  }
  StrokeChevron(canvas, SubDrawId(id, 1), center, -1, theme.text_primary);
}

constexpr kit::StyleHooks kSettingsStyles{.draw_card = DrawPanel, .draw_list_item = DrawListRow};
constexpr kit::StyleHooks kBackStyles{.draw_button = DrawBackButton};

}  // namespace

const kit::StyleHooks& SettingsStyles() { return kSettingsStyles; }

const kit::StyleHooks& BackStyles() { return kBackStyles; }

void DrawSettingLabels(Canvas& canvas, WidgetId id, const Rect& rect,
                       const kit::ListItemProps& props, const kit::Theme& theme, int right) {
  int x = rect.x + kRowInset;
  if (props.icon != nullptr && right - x >= props.icon->width + 34) {
    canvas.AlphaMask(SubDrawId(id, 0),
                     {Coord(x), Coord(rect.y + (rect.height - props.icon->height) / 2)},
                     *props.icon, theme.text_primary);
    x += props.icon->width + 8;
  }
  const auto width = Coord(std::max(0, right - x));
  if (props.subtitle == nullptr) {
    const auto role = rect.height >= 56 ? kit::TextRole::kTitle : kit::TextRole::kBody;
    DrawLabel(canvas, SubDrawId(id, 1), {Coord(x), rect.y, width, rect.height}, props.title,
              role, theme.text_primary, theme);
    return;
  }
  const bool spacious = rect.height >= 60;
  const int16_t title_height = spacious ? 22 : 19;
  const int16_t caption_height = spacious ? 18 : 15;
  constexpr int kTextGap = 3;
  const auto y =
      Coord(rect.y + std::max(0, (rect.height - title_height - caption_height - kTextGap) / 2));
  DrawLabel(canvas, SubDrawId(id, 1), {Coord(x), y, width, title_height}, props.title,
            spacious ? kit::TextRole::kTitle : kit::TextRole::kBody, theme.text_primary, theme);
  DrawLabel(canvas, SubDrawId(id, 2),
            {Coord(x), Coord(y + title_height + kTextGap), width, caption_height},
            props.subtitle, spacious ? kit::TextRole::kBody : kit::TextRole::kCaption,
            theme.text_secondary, theme);
}

render::Color DestructiveColor(const kit::Theme& theme) {
  return theme.bg.r < theme.text_primary.r ? Color::FromHex(0xffa49d) : Color::FromHex(0xa3221a);
}

}  // namespace mcui::examples::l3_settings
