#include <array>
#include <cstdint>
#include <iostream>
#include <limits>

#include "mooncake_ui/core/focus.h"
#include "mooncake_ui/core/hit_test.h"
#include "mooncake_ui/core/input.h"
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

}

bool RunTests() {
  return HitOrderAndBounds() && KeyboardAndEncoderNavigateEligibleEntries() &&
         EmptyFocusableEntriesParticipateOnlyInNavigation();
}
