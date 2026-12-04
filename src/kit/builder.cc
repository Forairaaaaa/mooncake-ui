#include "mooncake_ui/kit/builder.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

#include "kit_internal.h"

namespace mcui::kit {
namespace {

using core::WidgetId;
using internal::Draw;
using render::Rect;

constexpr uint32_t kBackgroundId = 0x7fffffffu;
constexpr uint32_t kFirstAutoId = 0x80000000u;
constexpr uint32_t kLayerSeedTag = 0x5a4c5952u;

int DefaultSize(int requested, int fallback) { return requested == 0 ? fallback : requested; }

int16_t DefaultSpacing(int16_t requested, int16_t fallback) {
  return requested < 0 ? fallback : requested;
}

bool HasText(const char* text) { return text != nullptr && text[0] != '\0'; }

int RowHeight(const char* subtitle, const Theme& theme) {
  if (!HasText(subtitle)) {
    return theme.button_height + 4;
  }
  return std::max({48, theme.button_height + 12,
                   internal::TextHeight(TextRole::kBody, theme) +
                       internal::TextHeight(TextRole::kCaption, theme) + 14});
}

int ButtonWidth(const char* label, const render::AlphaMaskAsset* icon, const Theme& theme) {
  const int padding = std::max<int>(0, theme.padding);
  const int text_width = internal::TextWidth(label, TextRole::kBody, theme);
  const int icon_width = internal::HasIcon(icon) ? icon->width : 0;
  const int gap = text_width > 0 && icon_width > 0 ? padding / 2 : 0;
  return text_width + icon_width + gap + 2 * padding;
}

int AxisPosition(render::Point point, bool horizontal) {
  return horizontal ? point.x : point.y;
}

void UpdateScroll(core::WidgetStateSlot& slot, const ScrollViewProps& props, const Rect& viewport,
                  const core::GestureEvent& gesture) {
  auto& state = slot.scroll;
  const bool horizontal = props.axis == core::Axis::kHorizontal;
  const int delta = AxisPosition(gesture.delta, horizontal);
  const int position = AxisPosition(gesture.pos, horizontal);
  switch (gesture.type) {
    case core::GestureType::kDragStart:
      if (std::abs(delta) >= std::abs(AxisPosition(gesture.delta, !horizontal)) &&
          viewport.Contains({gesture.start_pos.x, gesture.start_pos.y, 1, 1})) {
        state.BeginDrag();
        state.DragBy(-delta, props.scroll_config);
        // The ScrollView's inactive spring retains the threshold-crossing sample between builds.
        slot.spring.SnapTo(position);
        slot.spring_initialized = true;
      }
      break;
    case core::GestureType::kDragMove:
      if (state.dragging) {
        if (!slot.spring_initialized || slot.spring.value != position) {
          state.DragBy(-delta, props.scroll_config);
        }
        slot.spring_initialized = false;
      }
      break;
    case core::GestureType::kDragEnd:
      if (state.dragging) {
        const int displacement = AxisPosition(gesture.start_pos, horizontal) -
                                 AxisPosition(gesture.pos, horizontal);
        state.EndDrag(gesture.elapsed_ms == 0 ? 0.0f : displacement * 1000.0f / gesture.elapsed_ms);
        slot.spring_initialized = false;
      }
      break;
    default:
      break;
  }
}

int64_t PixelOffset(float offset) {
  constexpr double kLimit = static_cast<double>(int64_t{1} << 61);
  return std::isfinite(offset) ? std::llround(std::clamp<double>(offset, -kLimit, kLimit)) : 0;
}

int64_t FocusAdjustment(int64_t start, int64_t end, int64_t child_start, int64_t child_end) {
  if (child_end - child_start > end - start) {
    return child_start > start ? child_start - start : std::min<int64_t>(0, child_end - end);
  }
  return child_start < start ? child_start - start : std::max<int64_t>(0, child_end - end);
}

float NormalizeProgress(float value) {
  return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
}

void ClearPress(core::WidgetStateSlot& slot) {
  slot.pressed = false;
  slot.press_source = core::PressSource::kNone;
  slot.hold_confirmed = false;
  slot.hold_elapsed_ms = 0;
}

float AnimateValue(core::WidgetStateSlot* slot, float target, bool animate) {
  if (slot == nullptr) {
    return target;
  }
  if (!animate || !slot->spring_initialized) {
    slot->spring.SnapTo(target);
    slot->spring_initialized = true;
    return target;
  }
  slot->spring.SetTarget(target);
  return slot->spring.value;
}

int64_t SegmentStep(const core::InputEvent* input) {
  if (input != nullptr) {
    if (input->type == core::InputEventType::kEncoderDelta) {
      return input->encoder_delta;
    }
    if (input->type == core::InputEventType::kKeyDown) {
      return (input->key == core::KeyCode::kRight) - (input->key == core::KeyCode::kLeft);
    }
  }
  return 0;
}

Rect DeviceBounds(const render::Canvas* canvas, const Rect& rect, bool transform_aware) {
  if (transform_aware && canvas != nullptr) {
    const auto transform = canvas->Transform();
    if (!transform.IsIdentity()) {
      return transform.TransformBounds(rect);
    }
  }
  return rect;
}

bool HigherLayerHit(const PageContext& context, const core::GestureEvent& gesture) {
  if (gesture.type != core::GestureType::kDragStart || context.prev_hits == nullptr) {
    return false;
  }
  const WidgetId id = context.prev_hits->HitTest(gesture.start_pos, context.min_z_layer);
  const core::HitEntry* hit =
      id == core::kInvalidWidgetId ? nullptr : context.prev_hits->FindById(id);
  return hit != nullptr && hit->z_layer > context.z_layer;
}

}

bool PageBuilder::LayoutRect::Empty() const { return width <= 0 || height <= 0; }

PageBuilder::LayoutRect PageBuilder::LayoutRect::Intersect(const LayoutRect& other) const {
  const int64_t left = std::max(x, other.x);
  const int64_t top = std::max(y, other.y);
  const int64_t right = std::min(x + width, other.x + other.width);
  const int64_t bottom = std::min(y + height, other.y + other.height);
  if (left >= right || top >= bottom) {
    return {};
  }
  return {left, top, static_cast<int>(right - left), static_cast<int>(bottom - top)};
}

Rect PageBuilder::LayoutRect::ToRect() const {
  constexpr int kMin = std::numeric_limits<int16_t>::min();
  constexpr int kMax = std::numeric_limits<int16_t>::max();
  if (Empty() || x < kMin || x > kMax || y < kMin || y > kMax) {
    return {};
  }
  return {static_cast<int16_t>(x), static_cast<int16_t>(y),
          static_cast<int16_t>(std::min(width, kMax)),
          static_cast<int16_t>(std::min(height, kMax))};
}

PageBuilder::PageBuilder(const PageContext& context)
    : context_(context),
      theme_(context.theme == nullptr ? DefaultDarkTheme() : *context.theme),
      styles_(context.styles == nullptr ? StyleHooks{} : *context.styles) {
  if (context.seen_id_buffer != nullptr && context.seen_id_capacity > 0) {
    seen_ids_ = context.seen_id_buffer;
    seen_id_capacity_ = context.seen_id_capacity;
    std::fill_n(seen_ids_, seen_id_capacity_, core::kInvalidWidgetId);
  }
  if (context_.canvas != nullptr && context_.frame_arena != nullptr) {
    previous_arena_ = context_.canvas->GetFrameArena();
    context_.canvas->SetFrameArena(context_.frame_arena);
    restore_arena_ = true;
  }
  const Rect& view = context.viewport;
  PushLayout(Layout::kVertical, {view.x, view.y, view.width, view.height}, theme_.gap, 0);
}

PageBuilder::~PageBuilder() {
  if (restore_arena_) {
    context_.canvas->SetFrameArena(previous_arena_);
  }
}

const PageDiagnostics& PageBuilder::Diagnostics() const { return diagnostics_; }
const Theme& PageBuilder::CurrentTheme() const { return theme_; }
const StyleHooks& PageBuilder::CurrentStyles() const { return styles_; }

template <typename Fn, typename... Args>
void PageBuilder::DrawStyled(const Rect& rect, Fn custom, Fn fallback, Args&&... args) {
  if (measuring_ || !IsVisible(rect)) {
    return;
  }
  const Fn draw = custom == nullptr ? fallback : custom;
  void* data = custom == nullptr ? &diagnostics_ : styles_.user_data;
  Draw(context_, rect, draw, std::forward<Args>(args)..., theme_, data);
}

bool PageBuilder::IsVisible(const Rect& rect) const {
  return !rect.Empty() && (scroll_ == nullptr || rect.Intersects(scroll_->visible_clip));
}

bool PageBuilder::PushId(const char* name) { return id_stack_.Push(name); }
bool PageBuilder::PushId(uint32_t index) { return id_stack_.Push(index); }
bool PageBuilder::PopId() { return id_stack_.Pop(); }

void PageBuilder::ClearBackground() {
  if (!IsVisible(context_.viewport)) {
    return;
  }
  const WidgetId id = context_.z_layer == 0
                          ? kBackgroundId
                          : core::CombineId(kBackgroundId, kLayerSeedTag ^ context_.z_layer);
  Draw(context_, context_.viewport, [&](render::Canvas& canvas) {
    diagnostics_.dropped_cmds += !canvas.FillRect(id, context_.viewport, theme_.bg);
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
  const LayoutRect rect = AllocateRect(props.width, props.height);
  PushLayout(layout, rect, DefaultSpacing(props.gap, theme_.gap), props.padding);
  return true;
}

bool PageBuilder::BeginCard(const CardProps& props) {
  if (depth_ == kMaxLayoutDepth) {
    return false;
  }
  const LayoutRect rect = AllocateRect(props.width, props.height);
  DrawCardAt(ResolveId(props.id), rect.ToRect(), props.background);
  PushLayout(Layout::kVertical, rect, DefaultSpacing(props.gap, theme_.gap),
             DefaultSpacing(props.padding, theme_.padding));
  return true;
}

void PageBuilder::DrawCardAt(WidgetId id, const Rect& rect, const NineSliceSurface* background) {
  if (measuring_) {
    return;
  }
  if (background != nullptr && background->surface.Valid()) {
    const Rect device_rect = DeviceBounds(context_.canvas, rect, true);
    if (IsVisible(device_rect)) {
      Draw(context_, device_rect, internal::DrawCardSkin, id, rect, *background, &diagnostics_);
    }
    return;
  }
  const bool uses_theme_skin = styles_.draw_card == nullptr && theme_.card_background != nullptr &&
                               theme_.card_background->surface.Valid();
  const Rect device_rect = DeviceBounds(context_.canvas, rect, uses_theme_skin);
  DrawStyled(device_rect, styles_.draw_card, internal::DrawCard, id, rect);
}

void PageBuilder::MeasureScrollView(const ScrollViewProps& props, void* body,
                                   void (*build)(void*)) {
  if (depth_ == kMaxLayoutDepth || context_.state_store == nullptr || context_.focus == nullptr ||
      context_.focus->Focused() == core::kInvalidWidgetId ||
      context_.z_layer < context_.min_z_layer) {
    return;
  }
  const uint32_t saved_seq = auto_seq_;
  auto* slot = context_.state_store->GetOrCreate(ResolveId(props.id, false));
  auto_seq_ = saved_seq;
  if (slot == nullptr || slot->scroll.dragging) {
    return;
  }

  const core::UiStateStore* state_store = context_.state_store;
  const KitStateStore* kit_state = context_.kit_state;
  const ScopedOverride measure_core_state{measurement_state_store_, state_store};
  const ScopedOverride measure_kit_state{measurement_kit_state_, kit_state};
  const struct MeasurementContextGuard {
    PageContext& context;
    render::Canvas* canvas;
    const core::InputEvent* input;
    const core::GestureEvent* gesture;
    core::HitRegistry* next_hits;
    core::UiStateStore* state_store;
    KitStateStore* kit_state;

    ~MeasurementContextGuard() {
      context.canvas = canvas;
      context.input = input;
      context.gesture = gesture;
      context.next_hits = next_hits;
      context.state_store = state_store;
      context.kit_state = kit_state;
    }
  } context_scope{context_,          context_.canvas,     context_.input,   context_.gesture,
                  context_.next_hits, context_.state_store, context_.kit_state};
  context_.canvas = nullptr;
  context_.input = nullptr;
  context_.gesture = nullptr;
  context_.next_hits = nullptr;
  context_.state_store = nullptr;
  context_.kit_state = nullptr;
  const ScopedOverride measure_flag{measuring_, true};
  const ScopedOverride sequence_scope{auto_seq_, saved_seq};
  const ScopedOverride diagnostics_scope{diagnostics_, diagnostics_};
  const ScopedOverride ids_scope{id_stack_, id_stack_};
  const ScopedOverride layout_scope{layouts_[depth_ - 1], layouts_[depth_ - 1]};
  const ScopedOverride depth_scope{depth_, depth_};
  const ScopedOverride scroll_scope{scroll_, static_cast<ScrollFrame*>(nullptr)};

  ScrollFrame scroll;
  if (BeginScrollView(props, scroll)) {
    build(body);
    if (scroll.focused_start < scroll.focused_end && !slot->scroll.dragging) {
      UpdateScrollRange(slot->scroll, scroll, GetScrollMetrics(scroll));
    }
  }
}

bool PageBuilder::BeginScrollView(const ScrollViewProps& props, ScrollFrame& scroll) {
  if (depth_ == kMaxLayoutDepth) {
    return false;
  }

  const LayoutRect placement = AllocateRect(props.width, props.height);
  scroll.parent = scroll_;
  const bool parent_consumes = scroll.parent != nullptr && scroll.parent->consumes_pointer;
  scroll.consumes_pointer = parent_consumes;
  scroll.id = ResolveId(props.id);
  scroll.horizontal = props.axis == core::Axis::kHorizontal;
  scroll.visible_clip = placement.ToRect().Intersect(
      scroll_ == nullptr ? context_.viewport : scroll_->visible_clip);
  if (auto* canvas = context_.canvas) {
    scroll.visible_clip = scroll.visible_clip.Intersect(canvas->Clip());
    scroll.clip_guard = canvas->EnterClipScope(scroll.visible_clip);
    if (!scroll.clip_guard.active) {
      scroll.visible_clip = {};
    } else if (props.content_mask != nullptr && props.content_mask->Valid()) {
      canvas->SetAlphaMask(props.content_mask);
    }
  }

  if (context_.state_store != nullptr) {
    scroll.slot = context_.state_store->GetOrCreate(scroll.id);
    diagnostics_.dropped_slots += scroll.slot == nullptr;
  }
  float offset = 0;
  if (measuring_) {
    const auto* slot = measurement_state_store_->Find(scroll.id);
    if (slot != nullptr) {
      offset = slot->scroll.offset;
    }
  } else if (scroll.slot != nullptr) {
    auto& state = scroll.slot->scroll;
    if (context_.z_layer < context_.min_z_layer || parent_consumes) {
      if (state.dragging) {
        state.EndDrag(0.0f);
        scroll.slot->spring_initialized = false;
      }
    } else {
      scroll.consumes_pointer = state.dragging;
      if (context_.gesture != nullptr && !HigherLayerHit(context_, *context_.gesture)) {
        UpdateScroll(*scroll.slot, props, scroll.visible_clip, *context_.gesture);
        scroll.consumes_pointer |= state.dragging;
      }
    }
    offset = state.offset;
  }

  PushLayout(scroll.horizontal ? Layout::kHorizontal : Layout::kVertical, placement,
             std::max<int16_t>(0, DefaultSpacing(props.gap, theme_.gap)), props.padding);
  auto& layout = layouts_[depth_ - 1];
  scroll.viewport = layout.inner;
  layout.scrollable = true;
  layout.cursor -= PixelOffset(offset);
  scroll.content_origin = layout.cursor;
  scroll_ = &scroll;
  return true;
}

PageBuilder::ScrollMetrics PageBuilder::GetScrollMetrics(const ScrollFrame& scroll) const {
  const auto& layout = layouts_[depth_ - 1];
  const int64_t content_extent =
      layout.has_children ? std::max<int64_t>(0, layout.cursor - scroll.content_origin - layout.gap)
                          : 0;
  const int viewport_extent = scroll.horizontal ? scroll.viewport.width : scroll.viewport.height;
  return {content_extent, viewport_extent,
          static_cast<float>(std::max<int64_t>(0, content_extent - viewport_extent))};
}

void PageBuilder::UpdateScrollRange(core::ScrollState& state, const ScrollFrame& scroll,
                                   const ScrollMetrics& metrics) {
  const bool owns_pointer =
      scroll.consumes_pointer && (scroll.parent == nullptr || !scroll.parent->consumes_pointer);
  const bool released_with_velocity = owns_pointer && state.velocity != 0.0f;
  if (scroll.focused_start < scroll.focused_end && !state.dragging && !released_with_velocity) {
    const int64_t start = scroll.horizontal ? scroll.viewport.x : scroll.viewport.y;
    const int64_t end = start + metrics.viewport_extent;
    const float adjustment =
        FocusAdjustment(start, end, scroll.focused_start, scroll.focused_end);
    if (adjustment != 0.0f || state.velocity == 0.0f) {
      const float current_offset = std::isfinite(state.offset) ? state.offset : 0.0f;
      state.offset = std::clamp(current_offset + adjustment, 0.0f, metrics.max_offset);
    }
    if (adjustment != 0.0f) {
      state.EndDrag(0.0f);
    }
  }
  state.SetRange(0.0f, metrics.max_offset);
}

void PageBuilder::EndScrollView(const ScrollViewProps& props, const ScrollFrame& scroll) {
  const auto metrics = GetScrollMetrics(scroll);
  const auto& [content_extent, viewport_extent, max_offset] = metrics;
  float offset = 0;
  bool dragging = false;
  if (measuring_ && props.immediate_focus_reveal && scroll.focused_start < scroll.focused_end) {
    const auto* slot = measurement_state_store_->Find(scroll.id);
    if (slot == nullptr || !slot->scroll.dragging) {
      auto projected = slot == nullptr ? core::ScrollState{} : slot->scroll;
      const int64_t initial_offset = PixelOffset(projected.offset);
      UpdateScrollRange(projected, scroll, metrics);
      const int64_t shift = initial_offset - PixelOffset(projected.offset);
      for (auto* parent = scroll.parent; parent != nullptr; parent = parent->parent) {
        if (parent->horizontal == scroll.horizontal) {
          parent->focused_start += shift;
          parent->focused_end += shift;
        }
      }
    }
  } else if (scroll.slot != nullptr) {
    auto& state = scroll.slot->scroll;
    UpdateScrollRange(state, scroll, metrics);
    offset = state.offset;
    dragging = state.dragging;
  }
  if (auto* canvas = context_.canvas) {
    canvas->ExitClipScope(scroll.clip_guard);
    if (props.show_scrollbar && max_offset > 0.0f && !scroll.visible_clip.Empty()) {
      const CanvasScope scope{*canvas, canvas->EnterClipScope(scroll.visible_clip)};
      if (scope.guard.active) {
        constexpr int kMaxExtent = std::numeric_limits<int16_t>::max();
        const ScrollbarState state{
            props.axis, offset, max_offset,
            static_cast<int16_t>(std::min(viewport_extent, kMaxExtent)),
            static_cast<int16_t>(std::min<int64_t>(content_extent, kMaxExtent)), dragging};
        DrawStyled(scroll.visible_clip, styles_.draw_scrollbar, internal::DrawScrollbar,
                   scroll.id, scroll.visible_clip, state);
      }
    }
  }
  scroll_ = scroll.parent;
  --depth_;
}

void PageBuilder::TrackFocusedChild(const LayoutRect& rect) {
  if (rect.Empty()) {
    return;
  }
  for (auto* scroll = scroll_; scroll != nullptr; scroll = scroll->parent) {
    scroll->focused_start = scroll->horizontal ? rect.x : rect.y;
    scroll->focused_end = scroll->focused_start + (scroll->horizontal ? rect.width : rect.height);
  }
}

void PageBuilder::PushLayout(Layout layout, const LayoutRect& rect, int16_t gap, int16_t padding) {
  const int inset = std::max(0, static_cast<int>(padding));
  const LayoutRect inner{rect.x + inset, rect.y + inset, std::max(0, rect.width - 2 * inset),
                         std::max(0, rect.height - 2 * inset)};
  layouts_[depth_++] = {.inner = inner,
                        .cursor = layout == Layout::kHorizontal ? inner.x : inner.y,
                        .layout = layout,
                        .gap = gap};
}

PageBuilder::LayoutRect PageBuilder::AllocateRect(int req_w, int req_h, bool intrinsic_width) {
  auto& frame = layouts_[depth_ - 1];
  const auto& inner = frame.inner;
  LayoutRect rect{inner.x, inner.y, req_w > 0 ? req_w : inner.width,
                  req_h > 0 ? req_h : inner.height};
  if (frame.scrollable) {
    if (frame.layout == Layout::kHorizontal) {
      rect.x = frame.cursor;
      rect.width = std::max(0, req_w);
      rect.height = std::min(rect.height, inner.height);
    } else {
      rect.y = frame.cursor;
      rect.width = std::min(rect.width, inner.width);
      rect.height = std::max(0, req_h);
    }
    if (!rect.Empty()) {
      frame.cursor += (frame.layout == Layout::kHorizontal ? rect.width : rect.height) + frame.gap;
      frame.has_children = true;
    }
    return rect;
  }
  switch (frame.layout) {
    case Layout::kVertical:
      rect.y = frame.cursor;
      if (req_h <= 0) {
        rect.height = static_cast<int>(std::clamp<int64_t>(inner.y + inner.height - rect.y, 0,
                                                          inner.height));
      }
      frame.cursor += rect.height + frame.gap;
      break;
    case Layout::kHorizontal:
      rect.x = frame.cursor;
      if (intrinsic_width) {
        rect.width = req_w;
      } else if (req_w <= 0) {
        rect.width = static_cast<int>(std::clamp<int64_t>(inner.x + inner.width - rect.x, 0,
                                                         inner.width));
      }
      frame.cursor += rect.width + frame.gap;
      break;
    case Layout::kOverlay:
      break;
  }
  return inner.Intersect(rect);
}

WidgetId PageBuilder::ResolveId(WidgetId id, bool track) {
  WidgetId resolved = id;
  if (id == core::kInvalidWidgetId) {
    const WidgetId base = core::CombineId(id_stack_.Current(), kFirstAutoId + auto_seq_++);
    resolved =
        context_.z_layer == 0 ? base : core::CombineId(base, kLayerSeedTag ^ context_.z_layer);
  } else if (id_stack_.Depth() != 0) {
    resolved = core::CombineId(id_stack_.Current(), id);
  }
  if (!track || measuring_ || resolved == core::kInvalidWidgetId || seen_ids_ == nullptr ||
      seen_id_capacity_ == 0) {
    return resolved;
  }

  std::size_t index = (resolved ^ (resolved >> 16)) % seen_id_capacity_;
  for (std::size_t probe = 0; probe < seen_id_capacity_; ++probe) {
    auto& seen_id = seen_ids_[index];
    if (seen_id == resolved) {
      ++diagnostics_.duplicate_ids;
      diagnostics_.last_duplicate_id = resolved;
      break;
    }
    if (seen_id == core::kInvalidWidgetId && seen_id_count_ < seen_id_capacity_) {
      seen_id = resolved;
      ++seen_id_count_;
      break;
    }
    index = (index + 1 == seen_id_capacity_) ? 0 : index + 1;
  }
  return resolved;
}

bool PageBuilder::AcceptsPointer(WidgetId id, render::Point pos) const {
  if (context_.prev_hits == nullptr) {
    return true;
  }
  const WidgetId hit = context_.prev_hits->HitTest(pos, context_.min_z_layer);
  return hit == core::kInvalidWidgetId || hit == id;
}

bool PageBuilder::HasFocus(WidgetId id) const {
  return context_.z_layer >= context_.min_z_layer && context_.focus != nullptr &&
         context_.focus->Focused() == id;
}

bool PageBuilder::ResolveMotion(MotionMode motion) const {
  return motion == MotionMode::kEnabled ||
         (motion == MotionMode::kInherit && theme_.animate_widgets);
}

core::WidgetStateSlot* PageBuilder::GetStateSlot(WidgetId id, bool create) {
  auto* store = context_.state_store;
  if (store == nullptr) {
    return nullptr;
  }
  if (!create) {
    return store->Find(id);
  }
  auto* slot = store->GetOrCreate(id);
  diagnostics_.dropped_slots += slot == nullptr;
  return slot;
}

float PageBuilder::AnimateProgress(WidgetId id, float value, MotionMode motion) {
  const bool animate = ResolveMotion(motion);
  const float target = NormalizeProgress(value);
  return std::clamp(AnimateValue(GetStateSlot(id, animate), target, animate), 0.0f, 1.0f);
}

PageBuilder::Interaction PageBuilder::PrepareInteraction(WidgetId id, const LayoutRect& rect,
                                                         bool enabled, bool needs_slot,
                                                         bool focusable) {
  Rect hit_rect = rect.ToRect();
  if (scroll_ != nullptr) {
    const auto& clip = scroll_->visible_clip;
    hit_rect = rect.Intersect({clip.x, clip.y, clip.width, clip.height}).ToRect();
  }
  if (context_.next_hits != nullptr &&
      (scroll_ == nullptr || !hit_rect.Empty() || (!rect.Empty() && enabled && focusable))) {
    diagnostics_.dropped_hits +=
        (scroll_ == nullptr && hit_rect.Empty()) ||
        !context_.next_hits->Register({id, hit_rect, context_.z_layer, focusable, enabled});
  }
  Interaction route{
      .hit_rect = hit_rect,
      .slot = needs_slot ? GetStateSlot(id, true) : nullptr,
      .input = nullptr,
      .gesture = nullptr,
      .focused = false,
  };
  const bool blocked = context_.z_layer < context_.min_z_layer;
  if (blocked) {
    auto* existing = route.slot != nullptr ? route.slot : GetStateSlot(id, false);
    if (existing != nullptr) {
      route.pointer_cancelled = existing->pressed &&
                                existing->press_source == core::PressSource::kPointer;
      ClearPress(*existing);
    }
    return route;
  }
  route.input = context_.input;
  route.gesture = context_.gesture;
  route.focused = enabled && focusable && HasFocus(id);
  if (scroll_ != nullptr && route.focused) {
    TrackFocusedChild(rect);
  }
  if (scroll_ != nullptr && scroll_->consumes_pointer) {
    if (route.slot != nullptr && route.slot->press_source == core::PressSource::kPointer) {
      route.pointer_cancelled = route.slot->pressed;
      ClearPress(*route.slot);
    }
    if (route.input != nullptr &&
        (route.input->type == core::InputEventType::kPointerDown ||
         route.input->type == core::InputEventType::kPointerMove ||
         route.input->type == core::InputEventType::kPointerUp)) {
      route.input = nullptr;
    }
    route.gesture = nullptr;
  }
  if (route.input != nullptr && route.input->type == core::InputEventType::kPointerDown &&
      !AcceptsPointer(id, route.input->pos)) {
    if (route.slot != nullptr && route.slot->pressed &&
        route.slot->press_source == core::PressSource::kPointer) {
      route.pointer_cancelled = true;
      ClearPress(*route.slot);
    }
    route.input = nullptr;
  }
  if (route.gesture != nullptr) {
    const auto type = route.gesture->type;
    if ((type == core::GestureType::kTap && !AcceptsPointer(id, route.gesture->pos)) ||
        ((type == core::GestureType::kDragStart || type == core::GestureType::kDragMove) &&
         !AcceptsPointer(id, route.gesture->start_pos))) {
      route.gesture = nullptr;
    }
  }
  return route;
}

Rect PageBuilder::Label(const LabelProps& props) {
  const auto& frame = layouts_[depth_ - 1];
  const auto& inner = frame.inner;
  const int requested_w = std::max<int>(0, props.width);
  const bool horizontal = frame.layout == Layout::kHorizontal;
  const bool intrinsic_width = horizontal && requested_w == 0 && !props.wrap;
  int alloc_w = requested_w;
  int layout_width;
  if (intrinsic_width) {
    layout_width = internal::MeasureLabel(props, theme_, 0).width;
    alloc_w = layout_width;
  } else if (horizontal && frame.scrollable) {
    layout_width = requested_w > 0 ? requested_w : inner.width;
    alloc_w = layout_width;
  } else {
    const int available = horizontal ? static_cast<int>(std::clamp<int64_t>(
                                           inner.x + inner.width - frame.cursor, 0, inner.width))
                                     : inner.width;
    layout_width = requested_w > 0 ? std::min(requested_w, available) : available;
  }
  int height = props.height;
  if (height == 0) {
    const auto measure_width =
        static_cast<int16_t>(std::clamp<int>(layout_width, 0, std::numeric_limits<int16_t>::max()));
    int text_height = internal::TextHeight(props.role, theme_);
    if ((props.wrap || props.max_lines != 1) &&
        (measure_width > 0 || (!props.wrap && !props.ellipsis))) {
      const auto measured = internal::MeasureLabel(props, theme_, measure_width);
      text_height = std::max<int>(text_height, measured.height);
    }
    height = text_height + 4;
  }
  const Rect rect = AllocateRect(alloc_w, height, intrinsic_width).ToRect();
  DrawStyled(rect, styles_.draw_label, internal::DrawLabel, ResolveId(props.id), rect, props);
  return rect;
}

Rect PageBuilder::Divider(const DividerProps& props) {
  const int16_t thickness = props.thickness > 0 ? props.thickness : theme_.divider_thickness;
  const bool horizontal = layouts_[depth_ - 1].layout == Layout::kHorizontal;
  const Rect rect = (horizontal ? AllocateRect(thickness, 0) : AllocateRect(0, thickness)).ToRect();
  const WidgetId id = ResolveId(props.id);
  const int left = std::max<int>(0, props.inset_left);
  const int right = std::max<int>(0, props.inset_right);
  if (left + right < rect.width) {
    const Rect rule =
        LayoutRect{rect.x + left, rect.y, rect.width - left - right, rect.height}.ToRect();
    DrawStyled(rule, styles_.draw_divider, internal::DrawDivider, id, rule);
  }
  return rect;
}

Rect PageBuilder::ProgressBar(const ProgressBarProps& props) {
  const Rect rect =
      AllocateRect(props.width, DefaultSize(props.height, theme_.progress_height)).ToRect();
  const WidgetId id = ResolveId(props.id);
  DrawStyled(rect, styles_.draw_progress_bar, internal::DrawProgressBar, id, rect,
             AnimateProgress(id, props.value, props.motion));
  return rect;
}

Rect PageBuilder::ProgressArc(const ProgressArcProps& props) {
  const int16_t size = props.size > 0 ? props.size : 64;
  const Rect rect = AllocateRect(size, size).ToRect();
  const WidgetId id = ResolveId(props.id);
  DrawStyled(rect, styles_.draw_progress_arc, internal::DrawProgressArc, id, rect,
             AnimateProgress(id, props.value, props.motion), props.thickness);
  return rect;
}

Rect PageBuilder::Icon(const IconProps& props) {
  const bool intrinsic_width =
      props.width == 0 && layouts_[depth_ - 1].layout == Layout::kHorizontal;
  const int width = DefaultSize(props.width, props.asset == nullptr ? 0 : props.asset->width);
  const int height = DefaultSize(props.height, props.asset == nullptr ? 0 : props.asset->height);
  const WidgetId id = ResolveId(props.id);
  if (width <= 0 || height <= 0) {
    return {};
  }
  const Rect rect = AllocateRect(width, height, intrinsic_width).ToRect();
  if (props.asset != nullptr && props.asset->data != nullptr) {
    DrawStyled(rect, styles_.draw_icon, internal::DrawIcon, id, rect, props);
  }
  return rect;
}

Rect PageBuilder::Image(const ImageProps& props) {
  const WidgetId id = ResolveId(props.id);
  const Rect src = internal::SourceRect(props.surface, props.src_rect);
  const int width = DefaultSize(props.width, src.width);
  const int height = DefaultSize(props.height, src.height);
  if (width <= 0 || height <= 0) {
    return {};
  }
  const bool intrinsic_width =
      props.width == 0 && layouts_[depth_ - 1].layout == Layout::kHorizontal;
  const Rect rect = AllocateRect(width, height, intrinsic_width).ToRect();
  if (!src.Empty() && props.opacity != 0) {
    const Rect device_rect = DeviceBounds(context_.canvas, rect, styles_.draw_image == nullptr);
    DrawStyled(device_rect, styles_.draw_image, internal::DrawImage, id, rect, props);
  }
  return rect;
}

Rect PageBuilder::Backdrop(const BackdropProps& props) {
  const WidgetId id = ResolveId(props.id);
  const Rect rect = AllocateRect(props.width, props.height).ToRect();
  DrawStyled(rect, styles_.draw_backdrop, internal::DrawBackdrop, id, rect, props);
  return rect;
}

core::ClickableResult PageBuilder::Button(const ButtonProps& props) {
  const bool intrinsic_width =
      props.width == 0 && layouts_[depth_ - 1].layout == Layout::kHorizontal;
  const int width = intrinsic_width ? ButtonWidth(props.label, props.icon, theme_) : props.width;
  const LayoutRect placement =
      AllocateRect(width, DefaultSize(props.height, theme_.button_height), intrinsic_width);
  return ButtonAt(ResolveId(props.id), placement, props);
}

core::ClickableResult PageBuilder::ButtonAt(WidgetId id, const LayoutRect& placement,
                                            const ButtonProps& props) {
  if (measuring_) {
    if (props.enabled && HasFocus(id)) {
      TrackFocusedChild(placement);
    }
    return {};
  }
  const Rect rect = placement.ToRect();
  const auto route = PrepareInteraction(id, placement, props.enabled);
  const auto state =
      core::UpdateClickable({id, route.hit_rect, props.enabled, props.hold_confirm_ms}, route.slot,
                            route.input, route.gesture, context_.dt_ms, route.focused);
  DrawStyled(rect, styles_.draw_button, internal::DrawButton, id, rect, props, state);
  return state;
}

SegmentedControlResult PageBuilder::SegmentedControl(const SegmentedControlProps& props) {
  if (props.option_count == 0 || props.options == nullptr) {
    return {};
  }
  const LayoutRect placement =
      AllocateRect(props.width, DefaultSize(props.height, theme_.button_height));
  const Rect rect = placement.ToRect();
  const WidgetId id = ResolveId(props.id);
  const auto route = PrepareInteraction(id, placement, props.enabled, false);
  if (measuring_) {
    return {};
  }
  const auto last = static_cast<int64_t>(
      std::min<std::size_t>(props.option_count - 1, std::numeric_limits<int>::max()));
  const auto clamp_index = [last](int64_t index) {
    return static_cast<int>(std::clamp<int64_t>(index, 0, last));
  };
  SegmentedControlResult state{.selected = clamp_index(props.selected.Get()),
                               .focused = props.enabled && route.focused};
  if (props.enabled) {
    int next = state.selected;
    const auto* gesture = route.gesture;
    if (gesture != nullptr && gesture->type == core::GestureType::kTap && rect.width > 0 &&
        route.hit_rect.Contains({gesture->pos.x, gesture->pos.y, 1, 1})) {
      const auto x = static_cast<std::size_t>(gesture->pos.x - rect.x);
      const auto width = static_cast<std::size_t>(rect.width);
      const auto count = props.option_count;
      const auto index = x * (count / width) + x * (count % width) / width;
      next = static_cast<int>(std::min(index, static_cast<std::size_t>(last)));
    } else if (state.focused) {
      next = clamp_index(state.selected + SegmentStep(route.input));
    }
    if (next != state.selected && props.selected.Set(next)) {
      const int committed = clamp_index(props.selected.Get());
      state.changed = committed != state.selected;
      state.selected = committed;
    }
  }
  const bool animate = ResolveMotion(props.motion);
  const float target = static_cast<float>(state.selected);
  state.visual_position = std::clamp(AnimateValue(GetStateSlot(id, animate), target, animate),
                                     0.0f, static_cast<float>(last));
  DrawStyled(rect, styles_.draw_segmented, internal::DrawSegmented, id, rect, props, state);
  return state;
}

core::ClickableResult PageBuilder::ListItem(const ListItemProps& props) {
  const LayoutRect placement =
      AllocateRect(props.width, DefaultSize(props.height, RowHeight(props.subtitle, theme_)));
  const Rect rect = placement.ToRect();
  const WidgetId id = ResolveId(props.id);
  if (measuring_) {
    if (props.enabled && props.interactive && HasFocus(id)) {
      TrackFocusedChild(placement);
    }
    return {};
  }
  core::ClickableResult state{};
  if (props.interactive) {
    const auto route = PrepareInteraction(id, placement, props.enabled);
    state = core::UpdateClickable({id, route.hit_rect, props.enabled}, route.slot, route.input,
                                  route.gesture, context_.dt_ms, route.focused);
  } else if (auto* slot = GetStateSlot(id, false)) {
    ClearPress(*slot);
  }
  DrawStyled(rect, styles_.draw_list_item, internal::DrawListItem, id, rect, props, state);
  return state;
}

core::ToggleableResult PageBuilder::Switch(const SwitchProps& props) {
  const LayoutRect placement = AllocateRect(DefaultSize(props.width, theme_.switch_width),
                                            DefaultSize(props.height, theme_.switch_height));
  const Rect rect = placement.ToRect();
  const WidgetId id = ResolveId(props.id);
  const auto route = PrepareInteraction(id, placement, props.enabled);
  if (measuring_) {
    return {};
  }
  const auto state = UpdateToggle(id, props.enabled, props.value, props.motion, route);
  DrawStyled(rect, styles_.draw_switch, internal::DrawSwitch, id, rect, props, state);
  return state;
}

core::ToggleableResult PageBuilder::UpdateToggle(WidgetId id, bool enabled,
                                                 const core::Binding<bool>& value,
                                                 MotionMode motion, const Interaction& route) {
  auto state = core::UpdateToggleable({id, route.hit_rect, enabled}, route.slot, value, route.input,
                                      route.gesture, context_.dt_ms, route.focused);
  const auto position = AnimateValue(route.slot, state.visual_position, ResolveMotion(motion));
  state.visual_position = std::clamp(position, 0.0f, 1.0f);
  return state;
}

core::RangeResult PageBuilder::Slider(const SliderProps& props) {
  const bool horizontal = props.axis == core::Axis::kHorizontal;
  const LayoutRect placement =
      AllocateRect(DefaultSize(props.width, horizontal ? 0 : theme_.slider_height),
                   DefaultSize(props.height, horizontal ? theme_.slider_height : 0));
  return SliderAt(ResolveId(props.id), placement, props);
}

core::RangeResult PageBuilder::SliderAt(WidgetId id, const LayoutRect& placement,
                                        const SliderProps& props) {
  if (measuring_) {
    if (props.enabled && HasFocus(id)) {
      TrackFocusedChild(placement);
    }
    return {};
  }
  const Rect rect = placement.ToRect();
  const auto route = PrepareInteraction(id, placement, props.enabled);
  auto state = core::UpdateRange(
      {id, rect, props.min_value, props.max_value, props.step, props.axis, props.enabled,
       &route.hit_rect},
      route.slot, props.value, route.input, route.gesture,
      props.enabled ? route.focused : HasFocus(id));
  if (route.pointer_cancelled && !state.committed) {
    state.cancelled = true;
  }
  auto visual_state = state;
  const bool animate = !state.dragging && ResolveMotion(props.motion);
  visual_state.normalized =
      std::clamp(AnimateValue(route.slot, state.normalized, animate), 0.0f, 1.0f);
  DrawStyled(rect, styles_.draw_slider, internal::DrawSlider, id, rect, props, visual_state);
  return state;
}

void PageBuilder::DrawLabelAt(WidgetId id, const LayoutRect& placement, const LabelProps& props) {
  const Rect rect = placement.ToRect();
  DrawStyled(rect, styles_.draw_label, internal::DrawLabel, id, rect, props);
}

core::ToggleableResult PageBuilder::Checkbox(const CheckboxProps& props) {
  const LayoutRect placement =
      AllocateRect(props.width, DefaultSize(props.height, theme_.button_height));
  const WidgetId id = ResolveId(props.id);
  if (measuring_) {
    if (props.enabled && HasFocus(id)) {
      TrackFocusedChild(placement);
    }
    return {};
  }
  const auto route = PrepareInteraction(id, placement, props.enabled);
  const auto state = UpdateToggle(id, props.enabled, props.value, props.motion, route);
  const Rect rect = placement.ToRect();
  DrawStyled(rect, styles_.draw_checkbox, internal::DrawCheckbox, id, rect, props, state);
  return state;
}

RadioResult PageBuilder::RadioItem(const RadioItemProps& props) {
  const LayoutRect placement =
      AllocateRect(props.width, DefaultSize(props.height, RowHeight(props.subtitle, theme_)));
  const WidgetId id = ResolveId(props.id);
  if (measuring_) {
    if (props.enabled && HasFocus(id)) {
      TrackFocusedChild(placement);
    }
    return {};
  }
  const auto route = PrepareInteraction(id, placement, props.enabled);
  const auto click =
      core::UpdateClickable({id, route.hit_rect, props.enabled}, route.slot, route.input,
                            route.gesture, context_.dt_ms, route.focused);
  const int before = props.selected.Get();
  int selected = before;
  if (click.clicked && before != props.value) {
    props.selected.SetAndRead(props.value, selected);
  }
  const RadioResult result{selected == props.value, selected != before, click.pressed,
                           click.focused};
  const Rect rect = placement.ToRect();
  DrawStyled(rect, styles_.draw_radio_item, internal::DrawRadioItem, id, rect, props, result);
  return result;
}

core::RangeResult PageBuilder::Stepper(const StepperProps& props) {
  const LayoutRect placement =
      AllocateRect(props.width, DefaultSize(props.height, theme_.button_height));
  const WidgetId id = ResolveId(props.id);
  if (measuring_) {
    if (props.enabled && HasFocus(id)) {
      TrackFocusedChild(placement);
    }
    return {};
  }
  const auto route = PrepareInteraction(id, placement, props.enabled);
  const Rect rect = placement.ToRect();
  const auto zone = [&](render::Point pos) {
    const int width = internal::StepperZoneWidth(rect);
    return static_cast<int>(pos.x >= rect.Right() - width) -
           static_cast<int>(pos.x < rect.x + width);
  };
  const auto click =
      core::UpdateClickable({id, route.hit_rect, props.enabled}, route.slot, route.input,
                            route.gesture, context_.dt_ms, route.focused);
  if (click.pressed && route.input != nullptr &&
      route.input->type == core::InputEventType::kPointerDown) {
    route.slot->spring.SnapTo(static_cast<float>(zone(route.input->pos)));
  }
  core::RangeResult state{
      .value = props.value.Get(), .focused = route.focused, .cancelled = route.pointer_cancelled};
  const double span = static_cast<double>(props.max_value) - props.min_value;
  const bool valid_range = std::isfinite(span) && span > 0;
  if (props.enabled && valid_range) {
    int64_t steps = route.focused ? SegmentStep(route.input) : 0;
    if (click.clicked && route.gesture != nullptr &&
        route.gesture->type == core::GestureType::kTap) {
      const int tapped = zone(route.gesture->pos);
      if (tapped == zone(route.gesture->start_pos)) {
        steps = tapped;
      }
    } else if (click.clicked && route.input != nullptr &&
               route.input->type == core::InputEventType::kPointerUp && route.slot != nullptr) {
      const int released = zone(route.input->pos);
      if (released == route.slot->spring.value) {
        steps = released;
      }
    }
    if (steps != 0) {
      const double step = std::isfinite(props.step) && props.step > 0 ? props.step : 1.0;
      const float before = state.value;
      const double base = std::isfinite(before) ? before : props.min_value;
      const float next = static_cast<float>(
          std::clamp(base + steps * step, double{props.min_value}, double{props.max_value}));
      if (next != before) {
        state.changed = props.value.SetAndRead(next, state.value) && state.value != before;
      }
      state.committed = true;
      state.cancelled = false;
    }
  }
  if (valid_range && std::isfinite(state.value)) {
    state.normalized = static_cast<float>(
        std::clamp((static_cast<double>(state.value) - props.min_value) / span, 0.0, 1.0));
  }
  DrawStyled(rect, styles_.draw_stepper, internal::DrawStepper, id, rect, props, state);
  return state;
}

Rect PageBuilder::Badge(const BadgeProps& props) {
  const int padding = std::max(0, theme_.padding / 2);
  const int width =
      std::max(1, internal::TextWidth(props.text, TextRole::kCaption, theme_) + 2 * padding);
  const int height = internal::TextHeight(TextRole::kCaption, theme_) + 2 * padding;
  const Rect rect = AllocateRect(DefaultSize(props.width, width), DefaultSize(props.height, height),
                                 props.width == 0)
                        .ToRect();
  const WidgetId id = ResolveId(props.id);
  DrawStyled(rect, styles_.draw_badge, internal::DrawBadge, id, rect, props);
  return rect;
}

Rect PageBuilder::PageIndicator(const PageIndicatorProps& props) {
  const int dot = std::max<int>(1, props.dot_size);
  const bool active = props.current >= 0 && props.current < props.count;
  const int64_t count = std::max(0, props.count);
  const int64_t width =
      (count + active) * dot + std::max<int64_t>(0, count - 1) * std::max<int>(0, props.gap);
  const WidgetId id = ResolveId(props.id);
  if (count == 0 && props.width == 0 && props.height == 0) {
    return {};
  }
  const int intrinsic_width = static_cast<int>(std::clamp<int64_t>(width, 1, INT16_MAX));
  const Rect rect = AllocateRect(DefaultSize(props.width, intrinsic_width),
                                 DefaultSize(props.height, dot), props.width == 0)
                        .ToRect();
  if (count > 0) {
    DrawStyled(rect, styles_.draw_page_indicator, internal::DrawPageIndicator, id, rect, props);
  }
  return rect;
}

core::ToggleableResult PageBuilder::SwitchItem(const SwitchItemProps& props) {
  const LayoutRect placement =
      AllocateRect(props.width, DefaultSize(props.height, RowHeight(props.subtitle, theme_)));
  const WidgetId id = ResolveId(props.id);
  if (measuring_) {
    if (props.enabled && HasFocus(id)) {
      TrackFocusedChild(placement);
    }
    return {};
  }
  const auto route = PrepareInteraction(id, placement, props.enabled);
  const auto state = UpdateToggle(id, props.enabled, props.value, props.motion, route);
  const Rect rect = placement.ToRect();
  DrawStyled(rect, styles_.draw_switch_item, internal::DrawSwitchItem, id, rect, props, state);
  return state;
}

core::RangeResult PageBuilder::SliderItem(const SliderItemProps& props) {
  const int text_height = internal::TextHeight(TextRole::kBody, theme_) + 4;
  const int pad = std::max(0, theme_.padding / 2);
  const int height = DefaultSize(props.height, text_height + theme_.slider_height + 2 * pad);
  const LayoutRect row = AllocateRect(props.width, height);
  const WidgetId id = ResolveId(props.id);
  if (row.Empty()) {
    return {};
  }
  const int inset = std::min({pad, (row.height - 1) / 2, (row.width - 1) / 2});
  const int inner_height = row.height - 2 * inset;
  constexpr int kTallSliderRow = 72;
  const int title_height = internal::TextHeight(TextRole::kTitle, theme_) + 4;
  const bool tall = row.height >= kTallSliderRow && inner_height >= 2 * title_height;
  const auto role = tall ? TextRole::kTitle : TextRole::kBody;
  const int header_height = std::min(tall ? title_height : text_height, inner_height / 2);
  const int inner_width = row.width - 2 * inset;
  const int value_width =
      std::min(inner_width / 2, internal::TextWidth(props.value_text, role, theme_));
  const int gap = value_width > 0 ? std::min(inset, inner_width - value_width) : 0;
  DrawLabelAt(SubDrawId(id, 4),
              {row.x + inset, row.y + inset, inner_width - value_width - gap, header_height},
              {.text = props.label, .role = role, .ellipsis = true});
  DrawLabelAt(SubDrawId(id, 5),
              {row.x + row.width - inset - value_width, row.y + inset, value_width, header_height},
              {.text = props.value_text,
               .role = role,
               .align = render::TextAlign::kRight,
               .ellipsis = true});
  return SliderAt(
      id, {row.x + inset, row.y + inset + header_height, inner_width, inner_height - header_height},
      {.id = props.id,
       .value = props.value,
       .min_value = props.min_value,
       .max_value = props.max_value,
       .step = props.step,
       .enabled = props.enabled,
       .motion = props.motion});
}

HeaderBarResult PageBuilder::HeaderBar(const HeaderBarProps& props) {
  const int height =
      std::max<int>(theme_.button_height, internal::TextHeight(TextRole::kTitle, theme_) + 4);
  const LayoutRect bar = AllocateRect(props.width, DefaultSize(props.height, height));
  const WidgetId id = ResolveId(props.id);
  const char* back_label = props.back_label;
  if (!HasText(back_label) && !internal::HasIcon(props.back_icon)) {
    back_label = "Back";
  }
  const bool has_action = HasText(props.action_label) || internal::HasIcon(props.action_icon);
  const int available = has_action && props.show_back ? bar.width / 2 : bar.width;
  const auto button_width = [&](const char* label, const render::AlphaMaskAsset* icon) {
    return std::min(available, std::max(34, ButtonWidth(label, icon, theme_)));
  };
  const int back = props.show_back ? button_width(back_label, props.back_icon) : 0;
  const int action = has_action ? button_width(props.action_label, props.action_icon) : 0;
  const int left = props.center_title ? std::max(back, action) : back;
  const int right = props.center_title ? left : action;
  DrawLabelAt(SubDrawId(id, 0), {bar.x + left, bar.y, bar.width - left - right, bar.height},
              {.text = props.title,
               .role = TextRole::kTitle,
               .align = props.center_title ? render::TextAlign::kCenter : render::TextAlign::kLeft,
               .ellipsis = true});
  HeaderBarResult result{};
  if (back > 0) {
    result.back_clicked =
        ButtonAt(SubDrawId(id, 1), {bar.x, bar.y, back, bar.height},
                 {.label = back_label, .variant = ButtonVariant::kGhost, .icon = props.back_icon})
            .clicked;
  }
  if (action > 0) {
    result.action_clicked =
        ButtonAt(SubDrawId(id, 2), {bar.x + bar.width - action, bar.y, action, bar.height},
                 {.label = props.action_label,
                  .variant = ButtonVariant::kGhost,
                  .icon = props.action_icon})
            .clicked;
  }
  return result;
}

AlertDialogResult PageBuilder::AlertDialog(const AlertDialogProps& props) {
  const int title_height = internal::TextHeight(TextRole::kTitle, theme_) + 4;
  const int caption_height = internal::TextHeight(TextRole::kCaption, theme_);
  const int gap = std::max<int>(0, theme_.gap / 2);
  const int button_height = std::max<int>(1, theme_.button_height);
  const int preferred_height = 2 * std::max<int>(0, theme_.padding) + title_height + gap +
                               (HasText(props.message) ? 2 * caption_height + 2 + gap : 0) +
                               button_height;
  const LayoutRect card = AllocateRect(props.width, DefaultSize(props.height, preferred_height));
  const WidgetId id = ResolveId(props.id);
  DrawCardAt(id, card.ToRect());
  if (card.Empty()) {
    return {};
  }
  const bool has_cancel = HasText(props.cancel_label);
  const bool has_confirm = HasText(props.confirm_label);
  const int min_buttons_width = has_cancel && has_confirm ? 2 : 1;
  const int x_pad = std::clamp<int>(theme_.padding, 0,
                                    std::max(0, (card.width - min_buttons_width) / 2));
  const int title_space = HasText(props.title) ? title_height + gap : 0;
  const int y_pad = std::clamp<int>(theme_.padding, 0,
                                    std::max(0, (card.height - button_height - title_space) / 2));
  const int width = card.width - 2 * x_pad;
  const int height = card.height - 2 * y_pad;
  const int buttons = std::min(height, button_height);
  const int title = std::min(title_height, std::max(0, height - buttons - gap));
  const int message = height - buttons - title - 2 * gap;
  const int64_t x = card.x + x_pad;
  const int64_t y = card.y + y_pad;
  DrawLabelAt(SubDrawId(id, 0), {x, y, width, title},
              {.text = props.title,
               .role = TextRole::kTitle,
               .align = render::TextAlign::kCenter,
               .ellipsis = true});
  if (HasText(props.message) && message >= caption_height) {
    DrawLabelAt(SubDrawId(id, 1), {x, y + title + gap, width, message},
                {.text = props.message,
                 .role = TextRole::kCaption,
                 .align = render::TextAlign::kCenter,
                 .max_lines = 2,
                 .line_spacing = 2,
                 .wrap = true,
                 .ellipsis = true});
  }
  const int64_t buttons_y = y + height - buttons;
  const int button_gap = has_cancel && has_confirm ? std::min(gap, std::max(0, width - 2)) : 0;
  const int cancel = has_cancel ? (has_confirm ? (width - button_gap) / 2 : width) : 0;
  const int confirm = has_confirm ? width - cancel - button_gap : 0;
  AlertDialogResult result{};
  if (cancel > 0) {
    result.cancelled =
        ButtonAt(SubDrawId(id, 2), {x, buttons_y, cancel, buttons}, {.label = props.cancel_label})
            .clicked;
  }
  if (confirm > 0) {
    result.confirmed =
        ButtonAt(SubDrawId(id, 3), {x + cancel + button_gap, buttons_y, confirm, buttons},
                 {.label = props.confirm_label, .variant = props.confirm_variant})
            .clicked;
  }
  return result;
}
}
