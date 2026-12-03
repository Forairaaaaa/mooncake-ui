#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>

#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/core/behaviors.h"
#include "mooncake_ui/core/state_store.h"

namespace {

using namespace mcui::core;

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                             \
    }                                                                           \
  } while (false)

constexpr mcui::render::Rect kBounds{10, 10, 101, 41};
constexpr InputEvent kDown{InputEventType::kPointerDown, 0, {10, 15}};
constexpr InputEvent kUp{InputEventType::kPointerUp, 0, {10, 15}};
constexpr InputEvent kSelect{.type = InputEventType::kKeyDown, .key = KeyCode::kSelect};
constexpr InputEvent kSelectUp{.type = InputEventType::kKeyUp, .key = KeyCode::kSelect};
constexpr InputEvent kEncoderClick{.type = InputEventType::kEncoderClick};
constexpr GestureEvent kTap{.type = GestureType::kTap, .start_pos = {14, 15}, .pos = {14, 15}};

bool SpringSettlesAndReportsFinalChange() {
  SpringState spring;
  spring.SetTarget(100.0f);
  CHECK(spring.active && !spring.Step(0));

  bool changed = false;
  for (uint32_t frame = 0; frame < 500 && spring.active; ++frame) {
    const uint32_t dt = frame % 2 == 0 ? 17 : 49;
    changed = spring.Step(dt);
    CHECK(std::isfinite(spring.value) && std::isfinite(spring.velocity));
  }
  CHECK(changed && !spring.active && spring.value == 100.0f && spring.velocity == 0.0f);
  CHECK(!spring.Step(5000));

  spring.SetTarget(0.0f);
  CHECK(spring.Step(5000) && spring.value == 0.0f && !spring.active);
  spring.SetTarget(9.0f);
  CHECK(spring.Step(0, {.stiffness = 0.0f}) && spring.value == 9.0f && !spring.active);
  spring.SetTarget(-9.0f);
  CHECK(spring.Step(100, {.damping = std::numeric_limits<float>::infinity()}));
  CHECK(spring.value == -9.0f && spring.velocity == 0.0f && !spring.active);
  spring.SetTarget(std::numeric_limits<float>::quiet_NaN());
  CHECK(spring.Step(5000) && spring.target == 0.0f && spring.value == 0.0f && !spring.active);

  spring.SetTarget(1.0f);
  CHECK(spring.Step(5000, {.damping = 1000000.0f}));
  CHECK(spring.active && spring.value > 0.0f && spring.value < 0.01f);
  spring.SnapTo(0.0f);
  spring.SetTarget(1.0f);
  CHECK(spring.Step(5000, {.stiffness = 1000000.0f, .damping = 2000.0f}));
  CHECK(spring.value == 1.0f && spring.velocity == 0.0f && !spring.active);
  return true;
}

bool ScrollCoastsAndBounces() {
  ScrollState scroll;
  scroll.SetRange(0.0f, 200.0f);
  scroll.BeginDrag();
  scroll.DragBy(30.0f);
  CHECK(scroll.offset == 30.0f && scroll.dragging && !scroll.active && !scroll.Step(5000));
  scroll.EndDrag(60.0f);
  CHECK(scroll.active && !scroll.dragging && !scroll.Step(0));
  CHECK(scroll.Step(100));
  CHECK(std::abs(scroll.velocity - 60.0f * std::exp(-0.6f)) < 0.01f && scroll.offset > 30.0f);
  CHECK(scroll.Step(5000) && !scroll.active && scroll.velocity == 0.0f);

  scroll.BeginDrag();
  scroll.DragBy(1000.0f);
  CHECK(scroll.offset == 240.0f && !scroll.Step(17));
  scroll.EndDrag(100.0f);
  bool changed = false;
  for (uint32_t frame = 0; frame < 500 && scroll.active; ++frame) {
    changed = scroll.Step(frame % 2 == 0 ? 13 : 57);
    CHECK(std::isfinite(scroll.offset) && std::isfinite(scroll.velocity));
  }
  CHECK(changed && !scroll.active && scroll.offset == 200.0f && scroll.velocity == 0.0f);

  scroll.BeginDrag();
  scroll.DragBy(-1000.0f);
  CHECK(scroll.offset == -40.0f);
  scroll.EndDrag(0.0f);
  CHECK(scroll.Step(5000) && scroll.offset == 0.0f && !scroll.active);

  scroll.EndDrag(3000.0f);
  CHECK(scroll.Step(5000) && scroll.offset == 200.0f && !scroll.active);
  scroll.EndDrag(-200.0f);
  CHECK(scroll.Step(5000, {.deceleration = -1.0f}) && scroll.offset == 200.0f && !scroll.active);
  scroll.BeginDrag();
  scroll.DragBy(5.0f);
  scroll.EndDrag(0.0f);
  CHECK(scroll.Step(0, {.bounce_spring = {.damping = 0.0f}}) && scroll.offset == 200.0f);
  CHECK(!scroll.active && !scroll.Step(5000));
  return true;
}

bool SlotsRecycleAndBothAnimationsStep() {
  std::array<WidgetStateSlot, 2> storage{};
  UiStateStore slots(storage.data(), storage.size());
  const UiStateStore& view = slots;
  CHECK(UiStateStore(nullptr, 2).GetOrCreate(1) == nullptr);
  CHECK(slots.GetOrCreate(kInvalidWidgetId) == nullptr);
  slots.BeginFrame(std::numeric_limits<uint32_t>::max());
  auto* stale = slots.GetOrCreate(11);
  auto* live = slots.GetOrCreate(12);
  CHECK(stale != nullptr && live != nullptr && slots.GetOrCreate(13) == nullptr);
  stale->pressed = true;
  live->spring.SetTarget(100.0f);
  live->scroll.SetRange(0.0f, 50.0f);
  live->scroll.EndDrag(50.0f);
  CHECK(slots.HasActiveAnimations() && slots.StepAll(5000));
  CHECK(!slots.HasActiveAnimations() && !slots.StepAll(5000));
  CHECK(live->spring.value == 100.0f && live->scroll.offset > 0.0f);

  slots.BeginFrame(0);
  slots.PruneStale();
  CHECK(slots.Count() == 2 && slots.GetOrCreate(12)->last_frame == 0);
  slots.BeginFrame(1);
  slots.PruneStale();
  CHECK(slots.Count() == 1 && view.Find(11) == nullptr && view.Find(12) == live);
  auto* recycled = slots.GetOrCreate(13);
  CHECK(recycled != nullptr && !recycled->pressed && recycled->last_frame == 1);
  slots.Clear();
  CHECK(slots.Count() == 0 && view.Find(13) == nullptr && !slots.HasActiveAnimations());
  return true;
}

bool ClicksAndConfirmsOnlyOnce() {
  WidgetStateSlot slot;
  ClickableConfig config{.bounds = kBounds};
  CHECK(UpdateClickable(config, &slot, &kDown, nullptr, 0, false).pressed);
  const auto release = UpdateClickable(config, &slot, &kUp, nullptr, 0, false);
  CHECK(release.clicked && !release.pressed);
  CHECK(!UpdateClickable(config, &slot, &kUp, nullptr, 0, false).clicked);
  const InputEvent outside{InputEventType::kPointerUp, 0, {9, 15}};
  CHECK(UpdateClickable(config, &slot, &kDown, nullptr, 0, false).pressed);
  CHECK(!UpdateClickable(config, &slot, &outside, nullptr, 0, false).clicked && !slot.pressed);
  CHECK(UpdateClickable(config, nullptr, nullptr, &kTap, 0, false).clicked);
  CHECK(UpdateClickable(config, nullptr, &kSelect, nullptr, 0, true).clicked);
  CHECK(UpdateClickable(config, nullptr, &kEncoderClick, nullptr, 0, true).clicked);

  config.hold_confirm_ms = 600;
  CHECK(!UpdateClickable(config, &slot, &kEncoderClick, &kTap, 1000, true).clicked);
  CHECK(!slot.pressed && !slot.hold_confirmed);
  CHECK(!UpdateClickable(config, nullptr, &kDown, nullptr, 1000, false).confirmed);
  auto result = UpdateClickable(config, &slot, &kDown, nullptr, 300, false);
  CHECK(result.pressed && !result.confirmed && result.hold_progress == 0.5f);
  result = UpdateClickable(config, &slot, nullptr, nullptr, 300, false);
  CHECK(result.hold_progress == 1.0f && result.confirmed && !result.clicked);
  CHECK(!UpdateClickable(config, &slot, nullptr, &kTap, 1, false).confirmed);
  CHECK(!UpdateClickable(config, &slot, &kUp, nullptr, 1000, false).confirmed);
  CHECK(!slot.pressed && !slot.hold_confirmed && slot.hold_elapsed_ms == 0);

  CHECK(!UpdateClickable(config, &slot, &kSelect, nullptr, 500, false).pressed);
  CHECK(UpdateClickable(config, &slot, &kSelect, nullptr, 500, true).pressed);
  CHECK(UpdateClickable(config, &slot, &kSelect, nullptr, 100, true).confirmed);
  CHECK(!UpdateClickable(config, &slot, &kSelectUp, nullptr, 0, true).pressed);
  CHECK(UpdateClickable(config, &slot, &kSelect, nullptr, 0, true).pressed);
  config.enabled = false;
  result = UpdateClickable(config, &slot, nullptr, nullptr, 600, true);
  CHECK(!result.focused && !result.pressed && !result.confirmed && result.hold_progress == 0);
  CHECK(!slot.hold_confirmed && slot.hold_elapsed_ms == 0);
  return true;
}

bool ToggleUsesActualBindingReadback() {
  bool checked = false;
  const ClickableConfig config{.bounds = kBounds};
  const auto direct = Binding<bool>::FromPointer(&checked);
  auto result = UpdateToggleable(config, nullptr, direct, nullptr, &kTap, 0, false);
  CHECK(result.checked && result.changed && checked);

  const auto getter = [](const void* ctx) { return *static_cast<const bool*>(ctx); };
  const auto read_only = Binding<bool>::FromCallbacks(&checked, getter);
  result = UpdateToggleable(config, nullptr, read_only, &kSelect, nullptr, 0, true);
  CHECK(result.checked && !result.changed && checked);
  const auto ignores_set =
      Binding<bool>::FromCallbacks(&checked, getter, [](void*, const bool&) {});
  result = UpdateToggleable(config, nullptr, ignores_set, &kSelect, nullptr, 0, true);
  CHECK(result.checked && !result.changed && checked);
  result = UpdateToggleable(config, nullptr, {}, &kSelect, nullptr, 0, true);
  CHECK(!result.checked && !result.changed);
  return true;
}

bool CancelsSelectHoldWhenFocusLeaves() {
  WidgetStateSlot slot;
  const ClickableConfig config{.bounds = kBounds, .hold_confirm_ms = 600};
  CHECK(UpdateClickable(config, &slot, &kSelect, nullptr, 500, true).pressed);
  CHECK(slot.press_source == PressSource::kKey);
  const auto lost_focus = UpdateClickable(config, &slot, nullptr, nullptr, 100, false);
  CHECK(!lost_focus.pressed && !lost_focus.confirmed && lost_focus.hold_progress == 0.0f);
  CHECK(slot.press_source == PressSource::kNone && slot.hold_elapsed_ms == 0 &&
        !slot.hold_confirmed);
  CHECK(!UpdateClickable(config, &slot, &kSelectUp, nullptr, 600, false).confirmed);
  CHECK(!UpdateClickable(config, &slot, nullptr, nullptr, 600, true).confirmed);

  CHECK(UpdateClickable(config, &slot, &kSelect, nullptr, 599, true).pressed);
  CHECK(!UpdateClickable(config, &slot, &kSelectUp, nullptr, 1, true).confirmed);
  CHECK(!slot.pressed && slot.press_source == PressSource::kNone);
  CHECK(UpdateClickable(config, &slot, &kDown, nullptr, 500, true).pressed);
  CHECK(slot.press_source == PressSource::kPointer);
  CHECK(UpdateClickable(config, &slot, &kSelectUp, nullptr, 100, false).confirmed);
  return true;
}

bool RangeHandlesDragStepsAndReadback() {
  float number = 0.0f;
  const auto direct = Binding<float>::FromPointer(&number);
  RangeConfig config{.bounds = kBounds, .step = 5.0f};
  WidgetStateSlot slot;
  CHECK(UpdateRange(config, &slot, direct, &kDown, nullptr, false).dragging);
  const InputEvent move{InputEventType::kPointerMove, 0, {58, 15}};
  auto result = UpdateRange(config, &slot, direct, &move, nullptr, false);
  CHECK(result.dragging && result.changed && result.value == 50.0f && result.normalized == 0.5f);
  const auto outside = InputEvent{InputEventType::kPointerMove, 0, {111, 15}};
  CHECK(!UpdateRange(config, &slot, direct, &outside, nullptr, false).changed);
  CHECK(!UpdateRange(config, &slot, direct, &kUp, nullptr, false).dragging);

  GestureEvent gesture{.type = GestureType::kDragMove, .start_pos = {9, 15}, .pos = {84, 20}};
  result = UpdateRange(config, &slot, direct, nullptr, &gesture, false);
  CHECK(!result.dragging && !result.changed && number == 50.0f);
  gesture.type = GestureType::kDragStart;
  result = UpdateRange(config, &slot, direct, nullptr, &gesture, false);
  CHECK(!result.dragging && !result.changed && number == 50.0f);
  gesture.start_pos = kDown.pos;
  gesture.pos = move.pos;
  result = UpdateRange(config, &slot, direct, nullptr, &gesture, false);
  CHECK(result.dragging && !result.changed);
  gesture.type = GestureType::kDragMove;
  gesture.pos = {84, 20};
  result = UpdateRange(config, &slot, direct, nullptr, &gesture, false);
  CHECK(result.dragging && result.changed && result.value == 75.0f && number == 75.0f);
  gesture.type = GestureType::kDragEnd;
  CHECK(!UpdateRange(config, &slot, direct, nullptr, &gesture, false).dragging);

  const InputEvent encoder{.type = InputEventType::kEncoderDelta, .encoder_delta = -2};
  result = UpdateRange(config, &slot, direct, &encoder, nullptr, true);
  CHECK(result.focused && result.changed && result.value == 65.0f && !result.dragging &&
        !result.committed && !result.cancelled);
  config.axis = Axis::kVertical;
  config.step = 0.0f;
  const InputEvent up{.type = InputEventType::kKeyDown, .key = KeyCode::kUp};
  result = UpdateRange(config, &slot, direct, &up, nullptr, true);
  CHECK(result.value == 60.0f && result.changed && !result.dragging && !result.committed &&
        !result.cancelled);
  const auto getter = [](const void* ctx) { return *static_cast<const float*>(ctx); };
  const auto read_only = Binding<float>::FromCallbacks(&number, getter);
  result = UpdateRange(config, nullptr, read_only, &up, nullptr, true);
  CHECK(!result.changed && result.value == 60.0f && number == 60.0f);

  const auto limited = Binding<float>::FromCallbacks(
      &number, getter, [](void* ctx, const float&) { *static_cast<float*>(ctx) = 25.0f; });
  result = UpdateRange(config, nullptr, limited, &up, nullptr, true);
  CHECK(result.changed && result.value == 25.0f && result.normalized == 0.25f);

  config.max_value = config.min_value;
  result = UpdateRange(config, &slot, direct, &encoder, nullptr, true);
  CHECK(!result.changed && result.value == 25.0f && result.normalized == 0.0f);
  config.enabled = false;
  config.max_value = 100.0f;
  result = UpdateRange(config, &slot, direct, &encoder, nullptr, true);
  CHECK(!result.changed && result.value == 25.0f);
  return true;
}

bool RangeSeparatesHitBoundsFromValueBounds() {
  float number = 0.0f;
  const auto binding = Binding<float>::FromPointer(&number);
  WidgetStateSlot slot;
  RangeConfig config{.bounds = kBounds};
  const InputEvent down{.type = InputEventType::kPointerDown, .pos = {60, 15}};
  CHECK(config.hit_bounds == nullptr);
  const auto full = UpdateRange(config, &slot, binding, &down, nullptr, false);
  CHECK(full.dragging && full.changed && full.value == 50.0f && full.normalized == 0.5f);
  CHECK(!UpdateRange(config, &slot, binding, &kUp, nullptr, false).dragging);

  constexpr mcui::render::Rect kHit{30, 10, 31, 41};
  config.hit_bounds = &kHit;
  auto result = UpdateRange(config, &slot, binding, &kDown, nullptr, false);
  CHECK(!result.dragging && !result.changed && result.value == full.value);
  GestureEvent gesture{.type = GestureType::kDragStart, .start_pos = kDown.pos, .pos = down.pos};
  result = UpdateRange(config, &slot, binding, nullptr, &gesture, false);
  CHECK(!result.dragging && !result.changed && result.value == full.value);

  number = 0.0f;
  result = UpdateRange(config, &slot, binding, &down, nullptr, false);
  CHECK(result.dragging && result.changed && result.value == full.value &&
        result.normalized == full.normalized);
  const InputEvent move{.type = InputEventType::kPointerMove, .pos = {90, 15}};
  result = UpdateRange(config, &slot, binding, &move, nullptr, false);
  CHECK(result.dragging && result.changed && result.value == 80.0f);
  CHECK(!UpdateRange(config, &slot, binding, &kUp, nullptr, false).dragging);

  gesture.start_pos = down.pos;
  result = UpdateRange(config, &slot, binding, nullptr, &gesture, false);
  CHECK(result.dragging && result.changed && result.value == full.value);
  gesture.type = GestureType::kDragMove;
  struct DragCase {
    int16_t x;
    float value;
  };
  constexpr DragCase kDragCases[]{{110, 100.0f}, {9, 0.0f}, {111, 100.0f}, {10, 0.0f}};
  for (const auto& drag : kDragCases) {
    gesture.pos = {drag.x, 15};
    result = UpdateRange(config, &slot, binding, nullptr, &gesture, false);
    CHECK(result.dragging && result.changed && result.value == drag.value &&
          result.normalized == drag.value / 100.0f);
  }
  CHECK(!UpdateRange(config, &slot, binding, &kUp, nullptr, false).dragging);

  constexpr mcui::render::Rect kEmptyHit{10, 10, 0, 41};
  config.hit_bounds = &kEmptyHit;
  result = UpdateRange(config, &slot, binding, &down, nullptr, false);
  CHECK(!result.dragging && !result.changed && result.value == 0.0f);
  gesture.type = GestureType::kDragStart;
  gesture.pos = down.pos;
  result = UpdateRange(config, &slot, binding, nullptr, &gesture, false);
  CHECK(!result.dragging && !result.changed && result.value == 0.0f);

  const InputEvent right{.type = InputEventType::kKeyDown, .key = KeyCode::kRight};
  const InputEvent encoder{.type = InputEventType::kEncoderDelta, .encoder_delta = 2};
  result = UpdateRange(config, &slot, binding, &right, nullptr, true);
  CHECK(result.focused && !result.dragging && result.changed && result.value == 5.0f);
  result = UpdateRange(config, &slot, binding, &encoder, nullptr, true);
  CHECK(result.focused && !result.dragging && result.changed && result.value == 15.0f);
  return true;
}

bool RangeCommitsPointerSessionsOnce() {
  float number = 0.0f;
  const auto binding = Binding<float>::FromPointer(&number);
  const RangeConfig config{.bounds = kBounds};
  WidgetStateSlot slot;
  const InputEvent down{.type = InputEventType::kPointerDown, .pos = {60, 15}};
  auto result = UpdateRange(config, &slot, binding, &down, nullptr, false);
  CHECK(result.dragging && result.changed && number == 50.0f && !result.committed &&
        !result.cancelled);
  result = UpdateRange(config, &slot, binding, &kUp, nullptr, false);
  CHECK(result.committed && !result.cancelled && !result.dragging && !result.changed &&
        result.value == 50.0f && number == 50.0f && !slot.pressed);
  result = UpdateRange(config, &slot, binding, &kUp, nullptr, false);
  CHECK(!result.committed && !result.cancelled && !result.dragging);

  GestureEvent drag{.type = GestureType::kDragStart, .start_pos = down.pos, .pos = {85, 15}};
  result = UpdateRange(config, &slot, binding, nullptr, &drag, false);
  CHECK(result.dragging && result.changed && number == 75.0f && !result.committed &&
        !result.cancelled);
  drag.type = GestureType::kDragMove;
  drag.pos = {35, 15};
  result = UpdateRange(config, &slot, binding, nullptr, &drag, false);
  CHECK(result.dragging && result.changed && number == 25.0f && !result.committed &&
        !result.cancelled);
  drag.pos = drag.start_pos;
  result = UpdateRange(config, &slot, binding, nullptr, &drag, false);
  CHECK(result.dragging && result.changed && number == 50.0f && !result.committed &&
        !result.cancelled);
  drag.type = GestureType::kDragEnd;
  result = UpdateRange(config, &slot, binding, nullptr, &drag, false);
  CHECK(result.committed && !result.cancelled && !result.dragging && !result.changed &&
        result.value == 50.0f && number == 50.0f && !slot.pressed);
  result = UpdateRange(config, &slot, binding, nullptr, &drag, false);
  CHECK(!result.committed && !result.cancelled && !result.dragging);

  result = UpdateRange(config, nullptr, binding, &down, nullptr, false);
  CHECK(!result.committed && !result.cancelled);
  result = UpdateRange(config, nullptr, binding, &kUp, &drag, false);
  CHECK(!result.committed && !result.cancelled);
  return true;
}

bool RangeCancelsWithoutRestoringValue() {
  constexpr mcui::render::Rect kHit{30, 10, 31, 41};
  const RangeConfig config{.bounds = kBounds, .hit_bounds = &kHit};
  const InputEvent down{.type = InputEventType::kPointerDown, .pos = {60, 15}};
  CHECK(kBounds.Contains({kDown.pos.x, kDown.pos.y, 1, 1}) &&
        !kHit.Contains({kDown.pos.x, kDown.pos.y, 1, 1}));
  const auto check = [&](const RangeConfig& interrupt_config, const InputEvent* interrupt) {
    float number = 10.0f;
    const auto binding = Binding<float>::FromPointer(&number);
    WidgetStateSlot slot;
    const auto started = UpdateRange(config, &slot, binding, &down, nullptr, false);
    CHECK(started.dragging && started.changed && number == 50.0f);
    const auto cancelled = UpdateRange(interrupt_config, &slot, binding, interrupt, nullptr, false);
    CHECK(cancelled.cancelled && !cancelled.committed && !cancelled.dragging &&
          !cancelled.changed && cancelled.value == 50.0f && number == 50.0f &&
          !slot.pressed && slot.press_source == PressSource::kNone);
    const auto quiet = UpdateRange(config, &slot, binding, &kUp, nullptr, false);
    CHECK(!quiet.cancelled && !quiet.committed && !quiet.dragging);
    return true;
  };

  auto interrupted = config;
  interrupted.enabled = false;
  CHECK(check(interrupted, &kUp));
  interrupted.enabled = true;
  interrupted.max_value = interrupted.min_value;
  CHECK(check(interrupted, nullptr));
  interrupted.max_value = std::numeric_limits<float>::infinity();
  CHECK(check(interrupted, nullptr));
  CHECK(check(config, &kDown));
  return true;
}

}

bool RunTests() {
  return SpringSettlesAndReportsFinalChange() && ScrollCoastsAndBounces() &&
         SlotsRecycleAndBothAnimationsStep() && ClicksAndConfirmsOnlyOnce() &&
         CancelsSelectHoldWhenFocusLeaves() && ToggleUsesActualBindingReadback() &&
         RangeHandlesDragStepsAndReadback() && RangeSeparatesHitBoundsFromValueBounds() &&
         RangeCommitsPointerSessionsOnce() && RangeCancelsWithoutRestoringValue();
}
