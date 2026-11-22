#include "mooncake_ui/kit/builder.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mcui::kit {
namespace internal {

const StyleHooks& DefaultStyles();
int TextWidth(const char* text, TextRole role, const Theme& theme);
int TextHeight(TextRole role, const Theme& theme);

}

namespace {

using core::WidgetId;
using render::Rect;

constexpr uint32_t kBackgroundId = 0x7fffffffu;
constexpr uint32_t kFirstAutoId = 0x80000000u;

template <typename Fn>
Fn WithFallback(Fn selected, Fn fallback) {
  return selected == nullptr ? fallback : selected;
}

StyleHooks ResolveStyles(const StyleHooks* styles) {
  const StyleHooks& defaults = internal::DefaultStyles();
  if (styles == nullptr) {
    return defaults;
  }
  return {
      .draw_card = WithFallback(styles->draw_card, defaults.draw_card),
      .draw_label = WithFallback(styles->draw_label, defaults.draw_label),
      .draw_divider = WithFallback(styles->draw_divider, defaults.draw_divider),
      .draw_progress_bar = WithFallback(styles->draw_progress_bar, defaults.draw_progress_bar),
      .draw_progress_arc = WithFallback(styles->draw_progress_arc, defaults.draw_progress_arc),
      .draw_button = WithFallback(styles->draw_button, defaults.draw_button),
      .draw_switch = WithFallback(styles->draw_switch, defaults.draw_switch),
      .draw_slider = WithFallback(styles->draw_slider, defaults.draw_slider),
      .user_data = styles->user_data,
  };
}

int DefaultSize(int requested, int fallback) { return requested == 0 ? fallback : requested; }

int16_t DefaultSpacing(int16_t requested, int16_t fallback) {
  return requested < 0 ? fallback : requested;
}

Rect ClipRect(const Rect& inner, int64_t x, int64_t y, int64_t width, int64_t height) {
  const int64_t left = std::max<int64_t>(inner.x, x);
  const int64_t top = std::max<int64_t>(inner.y, y);
  const int64_t right = std::min<int64_t>(inner.x + inner.width, x + width);
  const int64_t bottom = std::min<int64_t>(inner.y + inner.height, y + height);
  if (left >= right || top >= bottom || left > std::numeric_limits<int16_t>::max() ||
      top > std::numeric_limits<int16_t>::max()) {
    return {};
  }
  return {static_cast<int16_t>(left), static_cast<int16_t>(top), static_cast<int16_t>(right - left),
          static_cast<int16_t>(bottom - top)};
}

float NormalizeProgress(float value) {
  return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
}

template <typename Fn, typename... Args>
void Draw(const PageContext& context, const Rect& rect, Fn draw, Args&&... args) {
  auto* canvas = context.canvas;
  if (canvas == nullptr || rect.Empty()) {
    return;
  }
  const Rect previous_clip = canvas->Clip();
  const uint8_t previous_layer = canvas->Layer();
  canvas->SetClip(previous_clip.Intersect(rect));
  canvas->SetLayer(context.z_layer);
  draw(*canvas, std::forward<Args>(args)...);
  canvas->SetClip(previous_clip);
  canvas->SetLayer(previous_layer);
}

}

PageBuilder::PageBuilder(const PageContext& context)
    : context_(context),
      theme_(context.theme == nullptr ? DefaultDarkTheme() : *context.theme),
      styles_(ResolveStyles(context.styles)) {
  PushLayout(Layout::kVertical, context.viewport, theme_.gap, 0);
}

bool PageBuilder::PushId(const char* name) { return id_stack_.Push(name); }
bool PageBuilder::PushId(uint32_t index) { return id_stack_.Push(index); }
bool PageBuilder::PopId() { return id_stack_.Pop(); }

void PageBuilder::ClearBackground() {
  Draw(context_, context_.viewport, [&](render::Canvas& canvas) {
    canvas.FillRect(kBackgroundId, context_.viewport, theme_.bg);
  });
}

void PageBuilder::Spacer(int16_t size) {
  if (size <= 0) {
    return;
  }
  switch (layouts_[depth_ - 1].layout) {
    case Layout::kVertical:
      AllocateRect(0, size);
      break;
    case Layout::kHorizontal:
      AllocateRect(size, 0);
      break;
    case Layout::kOverlay:
      break;
  }
}

bool PageBuilder::BeginStack(Layout layout, const StackProps& props) {
  if (depth_ == kMaxLayoutDepth) {
    return false;
  }
  const Rect rect = AllocateRect(props.width, props.height);
  PushLayout(layout, rect, DefaultSpacing(props.gap, theme_.gap), props.padding);
  return true;
}

bool PageBuilder::BeginCard(const CardProps& props) {
  if (depth_ == kMaxLayoutDepth) {
    return false;
  }
  const Rect rect = AllocateRect(props.width, props.height);
  const WidgetId id = ResolveId(props.id);
  Draw(context_, rect, styles_.draw_card, id, rect, theme_, styles_.user_data);
  PushLayout(Layout::kVertical, rect, DefaultSpacing(props.gap, theme_.gap),
             DefaultSpacing(props.padding, theme_.padding));
  return true;
}

void PageBuilder::PushLayout(Layout layout, const Rect& rect, int16_t gap, int16_t padding) {
  const int inset = std::max(0, static_cast<int>(padding));
  const Rect inner = ClipRect(rect, rect.x + inset, rect.y + inset, rect.width - 2 * inset,
                              rect.height - 2 * inset);
  layouts_[depth_++] = {layout, inner, layout == Layout::kHorizontal ? inner.x : inner.y, gap};
}

Rect PageBuilder::AllocateRect(int req_w, int req_h, bool intrinsic_width) {
  auto& frame = layouts_[depth_ - 1];
  const Rect& inner = frame.inner;
  int64_t x = inner.x;
  int64_t y = inner.y;
  int64_t width = req_w > 0 ? req_w : inner.width;
  int64_t height = req_h > 0 ? req_h : inner.height;
  switch (frame.layout) {
    case Layout::kVertical:
      y = frame.cursor;
      if (req_h <= 0) {
        height = std::max<int64_t>(0, inner.Bottom() - y);
      }
      frame.cursor += height + frame.gap;
      break;
    case Layout::kHorizontal:
      x = frame.cursor;
      if (intrinsic_width) {
        width = req_w;
      } else if (req_w <= 0) {
        width = std::max<int64_t>(0, inner.Right() - x);
      }
      frame.cursor += width + frame.gap;
      break;
    case Layout::kOverlay:
      break;
  }
  return ClipRect(inner, x, y, width, height);
}

WidgetId PageBuilder::ResolveId(WidgetId id) {
  if (id == core::kInvalidWidgetId) {
    return core::CombineId(id_stack_.Current(), kFirstAutoId + auto_seq_++);
  }
  return id_stack_.Depth() == 0 ? id : core::CombineId(id_stack_.Current(), id);
}

bool PageBuilder::AcceptsPointer(WidgetId id, render::Point pos) const {
  if (context_.prev_hits == nullptr) {
    return true;
  }
  const WidgetId hit = context_.prev_hits->HitTest(pos);
  return hit == core::kInvalidWidgetId || hit == id;
}

PageBuilder::Interaction PageBuilder::PrepareInteraction(WidgetId id, const Rect& rect,
                                                         bool enabled) {
  if (context_.next_hits != nullptr) {
    context_.next_hits->Register({id, rect, context_.z_layer, true, enabled});
  }
  Interaction route{
      .slot = context_.state_store == nullptr ? nullptr : context_.state_store->GetOrCreate(id),
      .input = context_.input,
      .gesture = context_.gesture,
      .focused = context_.focus != nullptr && context_.focus->Focused() == id,
  };
  if (route.input != nullptr && route.input->type == core::InputEventType::kPointerDown &&
      !AcceptsPointer(id, route.input->pos)) {
    route.input = nullptr;
  }
  if (route.gesture != nullptr && route.gesture->type == core::GestureType::kTap &&
      !AcceptsPointer(id, route.gesture->pos)) {
    route.gesture = nullptr;
  }
  return route;
}

Rect PageBuilder::Label(const LabelProps& props) {
  const bool intrinsic_width =
      props.width == 0 && layouts_[depth_ - 1].layout == Layout::kHorizontal;
  const int width =
      intrinsic_width ? internal::TextWidth(props.text, props.role, theme_) : props.width;
  const int height = DefaultSize(props.height, internal::TextHeight(props.role, theme_) + 4);
  const Rect rect = AllocateRect(width, height, intrinsic_width);
  Draw(context_, rect, styles_.draw_label, ResolveId(props.id), rect, props, theme_,
       styles_.user_data);
  return rect;
}

Rect PageBuilder::Divider(const DividerProps& props) {
  const int16_t thickness = props.thickness > 0 ? props.thickness : theme_.divider_thickness;
  const bool horizontal = layouts_[depth_ - 1].layout == Layout::kHorizontal;
  const Rect rect = horizontal ? AllocateRect(thickness, 0) : AllocateRect(0, thickness);
  Draw(context_, rect, styles_.draw_divider, ResolveId(props.id), rect, theme_, styles_.user_data);
  return rect;
}

Rect PageBuilder::ProgressBar(const ProgressBarProps& props) {
  const Rect rect = AllocateRect(props.width, DefaultSize(props.height, theme_.progress_height));
  Draw(context_, rect, styles_.draw_progress_bar, ResolveId(props.id), rect,
       NormalizeProgress(props.value), theme_, styles_.user_data);
  return rect;
}

Rect PageBuilder::ProgressArc(const ProgressArcProps& props) {
  const int16_t size = props.size > 0 ? props.size : 64;
  const Rect rect = AllocateRect(size, size);
  Draw(context_, rect, styles_.draw_progress_arc, ResolveId(props.id), rect,
       NormalizeProgress(props.value), props.thickness, theme_, styles_.user_data);
  return rect;
}

core::ClickableResult PageBuilder::Button(const ButtonProps& props) {
  const bool intrinsic_width =
      props.width == 0 && layouts_[depth_ - 1].layout == Layout::kHorizontal;
  const int width = intrinsic_width ? internal::TextWidth(props.label, TextRole::kBody, theme_) +
                                          2 * std::max(0, static_cast<int>(theme_.padding))
                                    : props.width;
  const Rect rect =
      AllocateRect(width, DefaultSize(props.height, theme_.button_height), intrinsic_width);
  const WidgetId id = ResolveId(props.id);
  const auto route = PrepareInteraction(id, rect, props.enabled);
  const auto state =
      core::UpdateClickable({id, rect, props.enabled, props.hold_confirm_ms}, route.slot,
                            route.input, route.gesture, context_.dt_ms, route.focused);
  Draw(context_, rect, styles_.draw_button, id, rect, props, state, theme_, styles_.user_data);
  return state;
}

core::ToggleableResult PageBuilder::Switch(const SwitchProps& props) {
  const Rect rect = AllocateRect(DefaultSize(props.width, theme_.switch_width),
                                 DefaultSize(props.height, theme_.switch_height));
  const WidgetId id = ResolveId(props.id);
  const auto route = PrepareInteraction(id, rect, props.enabled);
  const auto state =
      core::UpdateToggleable({id, rect, props.enabled}, route.slot, props.value, route.input,
                             route.gesture, context_.dt_ms, route.focused);
  Draw(context_, rect, styles_.draw_switch, id, rect, props, state, theme_, styles_.user_data);
  return state;
}

core::RangeResult PageBuilder::Slider(const SliderProps& props) {
  const bool horizontal = props.axis == core::Axis::kHorizontal;
  const Rect rect = AllocateRect(DefaultSize(props.width, horizontal ? 0 : theme_.slider_height),
                                 DefaultSize(props.height, horizontal ? theme_.slider_height : 0));
  const WidgetId id = ResolveId(props.id);
  const auto route = PrepareInteraction(id, rect, props.enabled);
  const auto state = core::UpdateRange(
      {id, rect, props.min_value, props.max_value, props.step, props.axis, props.enabled},
      route.slot, props.value, route.input, route.gesture, route.focused);
  Draw(context_, rect, styles_.draw_slider, id, rect, props, state, theme_, styles_.user_data);
  return state;
}

}
