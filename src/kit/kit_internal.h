#pragma once

#include <algorithm>
#include <utility>

#include "mooncake_ui/kit/builder.h"

namespace mcui::kit::internal {

inline bool HasIcon(const render::AlphaMaskAsset* icon) {
  return icon != nullptr && icon->data != nullptr && icon->width > 0 && icon->height > 0;
}

inline int StepperZoneWidth(const render::Rect& rect) {
  return std::min<int>(rect.height, rect.width / 3);
}

void DrawCard(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
              const Theme& theme, void* data);
void DrawLabel(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
               const LabelProps& props, const Theme& theme, void* data);
void DrawDivider(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                 const Theme& theme, void* data);
void DrawProgressBar(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                     float normalized, const Theme& theme, void* data);
void DrawProgressArc(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                     float normalized, int16_t thickness, const Theme& theme, void* data);
void DrawButton(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                const ButtonProps& props, const core::ClickableResult& state, const Theme& theme,
                void* data);
void DrawSwitch(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                const SwitchProps& props, const core::ToggleableResult& state, const Theme& theme,
                void* data);
void DrawSlider(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                const SliderProps& props, const core::RangeResult& state, const Theme& theme,
                void* data);
void DrawIcon(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
              const IconProps& props, const Theme& theme, void* data);
void DrawListItem(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                  const ListItemProps& props, const core::ClickableResult& state,
                  const Theme& theme, void* data);
void DrawScrollbar(render::Canvas& canvas, core::WidgetId id, const render::Rect& viewport,
                   const ScrollbarState& state, const Theme& theme, void* data);
void DrawSegmented(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                   const SegmentedControlProps& props, const SegmentedControlResult& state,
                   const Theme& theme, void* data);
void DrawImage(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
               const ImageProps& props, const Theme& theme, void* data);
void DrawBackdrop(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                  const BackdropProps& props, const Theme& theme, void* data);
void DrawCheckbox(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                  const CheckboxProps& props, const core::ToggleableResult& state,
                  const Theme& theme, void* data);
void DrawRadioItem(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                   const RadioItemProps& props, const RadioResult& state, const Theme& theme,
                   void* data);
void DrawStepper(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                 const StepperProps& props, const core::RangeResult& state, const Theme& theme,
                 void* data);
void DrawBadge(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
               const BadgeProps& props, const Theme& theme, void* data);
void DrawPageIndicator(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                       const PageIndicatorProps& props, const Theme& theme, void* data);
void DrawSwitchItem(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                    const SwitchItemProps& props, const core::ToggleableResult& state,
                    const Theme& theme, void* data);

int TextWidth(const char* text, TextRole role, const Theme& theme);
int TextHeight(TextRole role, const Theme& theme);
render::Size MeasureLabel(const LabelProps& props, const Theme& theme, int16_t width);
render::Rect SourceRect(const render::SurfaceView& surface, const render::Rect& requested);
void DrawCardSkin(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                  const NineSliceSurface& skin, void* data);
bool DrawClippedText(render::Canvas& canvas, uint32_t id, const render::Rect& box,
                     const render::Rect& clip, const char* text, TextRole role, render::Color color,
                     const Theme& theme, render::TextAlign align);
render::Color InterpolateColor(render::Color from, render::Color to, float position);
render::Color ScaleAlpha(render::Color color, float opacity);
bool PaintFocus(render::Canvas& canvas, uint32_t id, const render::Rect& rect, int16_t radius,
                const Theme& theme);
bool IsDarkTheme(const Theme& theme);
void CountDropped(void* data, bool accepted);

template <typename Fn, typename... Args>
void Draw(const PageContext& context, const render::Rect& rect, Fn draw, Args&&... args) {
  auto* canvas = context.canvas;
  if (canvas == nullptr || rect.Empty()) {
    return;
  }
  const render::Rect previous_clip = canvas->Clip();
  const uint8_t previous_layer = canvas->Layer();
  canvas->SetClip(previous_clip.Intersect(rect));
  canvas->SetLayer(context.z_layer);
  draw(*canvas, std::forward<Args>(args)...);
  canvas->SetClip(previous_clip);
  canvas->SetLayer(previous_layer);
}

}
