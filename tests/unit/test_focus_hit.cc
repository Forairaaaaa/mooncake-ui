#include <array>
#include <cstdint>
#include <iostream>
#include <limits>

#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/core/behaviors.h"
#include "mooncake_ui/core/focus.h"
#include "mooncake_ui/core/gesture.h"
#include "mooncake_ui/core/hit_test.h"
#include "mooncake_ui/core/input.h"
#include "mooncake_ui/core/state_store.h"
#include "mooncake_ui/render/types.h"

namespace {

using namespace mcui::core;

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                             \
    }                                                                           \
  } while (false)

constexpr mcui::render::Rect kBounds{2, 3, 30, 40};

bool HitOrderAndBounds() {
  std::array<HitEntry, 4> storage{};
  HitRegistry hits(storage.data(), storage.size());
  CHECK(!hits.Register({.bounds = kBounds}) && !hits.Register({.id = 1}));
  CHECK(hits.Register({1, kBounds, 2}));
  CHECK(hits.Register({2, kBounds, 2}));
  CHECK(hits.Register({3, kBounds, 3, false, false}));
  CHECK(!hits.Register({2, kBounds, 5}));
  CHECK(hits.Register({4, kBounds, 1}) && !hits.Register({5, kBounds, 4}));
  CHECK(hits.Count() == 4 && hits.Data() == storage.data());
  CHECK(hits.HitTest({2, 3}) == 2 && hits.HitTest({31, 42}) == 2);
  CHECK(hits.HitTest({32, 42}) == kInvalidWidgetId && hits.HitTest({31, 43}) == kInvalidWidgetId);
  CHECK(hits.FindById(3) == &storage[2]);
  hits.Clear();
  CHECK(hits.Count() == 0 && hits.FindById(2) == nullptr &&
        hits.HitTest({2, 3}) == kInvalidWidgetId);
  CHECK(!HitRegistry(nullptr, 3).Register({1, kBounds}));
  return true;
}

bool KeyboardAndEncoderNavigateEligibleEntries() {
  std::array<HitEntry, 5> storage{};
  HitRegistry hits(storage.data(), storage.size());
  CHECK(hits.Register({1, kBounds, 1, true, true}));
  CHECK(hits.Register({2, kBounds, 5, true, false}));
  CHECK(hits.Register({3, kBounds, 0, false, true}));
  CHECK(hits.Register({4, kBounds, 0, true, true}));
  CHECK(hits.Register({5, kBounds, 0, true, true}));

  FocusManager focus;
  CHECK(focus.Sync(hits) == kInvalidWidgetId && !focus.SetFocus(2, hits));
  CHECK(focus.MovePrev(hits) == 5 && focus.MoveNext(hits) == 1);
  CHECK(!focus.SetFocus(3, hits) && focus.Focused() == 1);
  const auto key = [&](KeyCode code) {
    return focus.HandleNavigation({.type = InputEventType::kKeyDown, .key = code}, hits);
  };
  const auto encoder = [&](int16_t delta) {
    return focus.HandleNavigation({.type = InputEventType::kEncoderDelta, .encoder_delta = delta},
                                  hits);
  };
  CHECK(key(KeyCode::kDown) == 4 && key(KeyCode::kRight) == 5);
  CHECK(key(KeyCode::kUp) == 4 && key(KeyCode::kLeft) == 1);
  CHECK(encoder(0) == 1 && encoder(2) == 5 && encoder(-4) == 4);
  CHECK(focus.HandleNavigation({.type = InputEventType::kKeyUp, .key = KeyCode::kRight}, hits) ==
        4);

  hits.Clear();
  CHECK(hits.Register({4, kBounds, 0, true, false}));
  CHECK(hits.Register({7, kBounds, 0, true, true}));
  CHECK(focus.Sync(hits) == kInvalidWidgetId && focus.MoveNext(hits) == 7);
  CHECK(encoder(std::numeric_limits<int16_t>::min()) == 7);
  CHECK(focus.SetFocus(7, hits));
  focus.ClearFocus();
  CHECK(focus.Focused() == kInvalidWidgetId && focus.MoveNext(HitRegistry{}) == kInvalidWidgetId);
  return true;
}

bool EmptyFocusableEntriesParticipateOnlyInNavigation() {
  std::array<HitEntry, 4> storage{};
  HitRegistry hits(storage.data(), storage.size());
  CHECK(hits.Register({1, kBounds, 0, true, true}));
  CHECK(hits.Register({2, {2, 3, 0, 10}, 9, true, true}));
  CHECK(hits.Register({3, {}, 9, true, true}));
  CHECK(!hits.Register({4, {}, 9, false, true}));
  CHECK(hits.Count() == 3 && hits.HitTest({2, 3}) == 1);
  CHECK(hits.HitTest({0, 0}) == kInvalidWidgetId);

  FocusManager focus;
  CHECK(focus.SetFocus(1, hits));
  CHECK(focus.HandleNavigation({.type = InputEventType::kKeyDown, .key = KeyCode::kDown},
                               hits) == 2);
  CHECK(focus.HandleNavigation({.type = InputEventType::kEncoderDelta, .encoder_delta = 1},
                               hits) == 3);
  CHECK(focus.Sync(hits) == 3);
  return true;
}

bool ClickableTapRequiresBothEndpointsInside() {
  const ClickableConfig config{.bounds = kBounds};
  GestureEvent tap{.type = GestureType::kTap, .start_pos = {0, 0}, .pos = {3, 4}};
  CHECK(!UpdateClickable(config, nullptr, nullptr, &tap, 0, false).clicked);
  CHECK(UpdateClickable({.bounds = {0, 0, 10, 10}}, nullptr, nullptr, &tap, 0, false).clicked);

  tap.start_pos = {2, 3};
  CHECK(UpdateClickable(config, nullptr, nullptr, &tap, 0, false).clicked);
  tap.pos = {32, 4};
  CHECK(!UpdateClickable(config, nullptr, nullptr, &tap, 0, false).clicked);
  return true;
}

bool DragStartCancelsPointerClick() {
  const ClickableConfig config{.bounds = kBounds};
  WidgetStateSlot slot;
  const InputEvent down{InputEventType::kPointerDown, 0, {3, 4}};
  const InputEvent move{InputEventType::kPointerMove, 1, {11, 4}};
  const InputEvent up{InputEventType::kPointerUp, 2, move.pos};
  const GestureEvent drag_start{.type = GestureType::kDragStart,
                                .start_pos = down.pos,
                                .pos = move.pos};
  const GestureEvent drag_end{.type = GestureType::kDragEnd, .start_pos = down.pos, .pos = up.pos};

  CHECK(UpdateClickable(config, &slot, &down, nullptr, 0, false).pressed);
  const auto cancelled = UpdateClickable(config, &slot, &move, &drag_start, 1, false);
  CHECK(!cancelled.pressed && !cancelled.clicked && slot.press_source == PressSource::kNone);
  const auto released = UpdateClickable(config, &slot, &up, &drag_end, 1, false);
  CHECK(!released.pressed && !released.clicked);
  return true;
}

bool PointerExitCancelsPressAndHold() {
  WidgetStateSlot slot;
  const InputEvent down{InputEventType::kPointerDown, 0, {2, 3}};
  const InputEvent outside{InputEventType::kPointerMove, 50, {1, 3}};
  const InputEvent inside{InputEventType::kPointerMove, 100, down.pos};
  const InputEvent up{InputEventType::kPointerUp, 150, down.pos};
  ClickableConfig config{.bounds = kBounds};

  CHECK(UpdateClickable(config, &slot, &down, nullptr, 0, false).pressed);
  CHECK(!UpdateClickable(config, &slot, &outside, nullptr, 0, false).pressed);
  CHECK(!UpdateClickable(config, &slot, &inside, nullptr, 0, false).pressed);
  CHECK(!UpdateClickable(config, &slot, &up, nullptr, 0, false).clicked);

  config.hold_confirm_ms = 100;
  const auto started = UpdateClickable(config, &slot, &down, nullptr, 50, false);
  CHECK(started.pressed && !started.confirmed && started.hold_progress == 0.5f);
  CHECK(slot.hold_elapsed_ms == 50);
  const auto cancelled = UpdateClickable(config, &slot, &outside, nullptr, 50, false);
  CHECK(!cancelled.pressed && !cancelled.confirmed && cancelled.hold_progress == 0.0f);
  CHECK(slot.press_source == PressSource::kNone && slot.hold_elapsed_ms == 0 &&
        !slot.hold_confirmed);
  CHECK(!UpdateClickable(config, &slot, nullptr, nullptr, 100, false).confirmed);
  CHECK(!UpdateClickable(config, &slot, &inside, nullptr, 100, false).confirmed);

  const InputEvent select{.type = InputEventType::kKeyDown, .key = KeyCode::kSelect};
  CHECK(UpdateClickable(config, &slot, &select, nullptr, 50, true).pressed);
  const auto key_held = UpdateClickable(config, &slot, &outside, nullptr, 50, true);
  CHECK(key_held.pressed && key_held.confirmed && slot.press_source == PressSource::kKey);
  return true;
}

bool QuantizedSpringAndScrollBounceSettle() {
  constexpr float kBase = 100000.0f;
  constexpr float kOvershoot = 100000.0625f;
  SpringState spring;
  spring.SnapTo(kBase);
  spring.SetTarget(kOvershoot);
  CHECK(spring.active && !spring.Step(0));
  CHECK(spring.Step(1) && spring.active && spring.value == kBase && spring.velocity > 0.0f);
  for (int frame = 0; frame < 2000 && spring.active; ++frame) {
    spring.Step(1);
  }
  CHECK(!spring.active && spring.value == kOvershoot && spring.velocity == 0.0f);
  CHECK(!spring.Step(1));

  ScrollState scroll;
  scroll.SetRange(0.0f, kBase);
  scroll.BeginDrag();
  scroll.DragBy(kOvershoot);
  scroll.EndDrag(0.0f);
  CHECK(scroll.active && scroll.offset == kOvershoot && !scroll.Step(0));
  for (int frame = 0; frame < 2000 && scroll.active; ++frame) {
    scroll.Step(1);
  }
  CHECK(!scroll.active && scroll.offset == kBase && scroll.velocity == 0.0f);
  CHECK(!scroll.Step(1));
  return true;
}

}

bool RunTests() {
  return HitOrderAndBounds() && KeyboardAndEncoderNavigateEligibleEntries() &&
         EmptyFocusableEntriesParticipateOnlyInNavigation() &&
         ClickableTapRequiresBothEndpointsInside() && DragStartCancelsPointerClick() &&
         PointerExitCancelsPressAndHold() && QuantizedSpringAndScrollBounceSettle();
}
