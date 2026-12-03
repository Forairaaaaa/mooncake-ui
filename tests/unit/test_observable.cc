#include <algorithm>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <type_traits>

#include "mooncake_ui/core/behaviors.h"
#include "mooncake_ui/core/id.h"
#include "mooncake_ui/core/observable.h"

namespace {

using namespace mcui::core;

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                             \
    }                                                                           \
  } while (false)

static_assert(HashId("hello") == 0x4f9f2cabu);
static_assert(HashId(nullptr) == kInvalidWidgetId);
static_assert(HashId("") == kInvalidWidgetId);
static_assert(CombineId(kInvalidWidgetId, 0) != kInvalidWidgetId);
static_assert(!std::is_copy_constructible_v<ObserverNode>);
static_assert(!std::is_move_constructible_v<ObserverNode>);

bool ResolvesScopedIds() {
  IdStack stack;
  CHECK(!stack.Pop());
  CHECK(stack.Current() == kInvalidWidgetId && stack.Resolve("field") == HashId("field"));
  CHECK(!stack.Push(nullptr) && !stack.Push(""));
  CHECK(stack.Push("first"));
  const auto first = stack.Resolve("field");
  CHECK(first == CombineId(HashId("first"), HashId("field")));
  CHECK(stack.Resolve("") == kInvalidWidgetId && !stack.Push(nullptr) && stack.Depth() == 1);
  CHECK(stack.Pop() && stack.Push("second") && first != stack.Resolve("field"));

  for (uint32_t i = 1; i < IdStack::kMaxDepth; ++i) {
    const auto resolved = stack.Resolve(i);
    CHECK(stack.Push(i) && stack.Current() == resolved);
  }
  const auto full = stack.Current();
  CHECK(stack.Depth() == IdStack::kMaxDepth && !stack.Push(uint32_t{0}) && !stack.Push("extra"));
  CHECK(stack.Current() == full && stack.Depth() == IdStack::kMaxDepth);
  stack.Clear();
  CHECK(stack.Depth() == 0 && stack.Current() == kInvalidWidgetId);
  CHECK(stack.Push(uint32_t{0}) && stack.Current() != kInvalidWidgetId);
  return true;
}

void Increment(void* ctx) { ++*static_cast<int*>(ctx); }

bool ObserverLifetimesAndMovingSubscriptions() {
  Observable<int> first(3);
  int calls = 0;
  {
    ObserverNode node(Increment, &calls);
    first.Subscribe(node);
    CHECK(node.Attached() && first.ObserverCount() == 1);
    CHECK(!first.Set(3) && first.Set(4) && calls == 1);
    first.Subscribe(node);
    CHECK(first.ObserverCount() == 1 && first.Set(5) && calls == 2);

    Observable<int> second;
    second.Subscribe(node);
    first.Unsubscribe(node);
    CHECK(second.ObserverCount() == 1 && first.ObserverCount() == 0 && node.Attached());
    CHECK(second.Set(1) && calls == 3);
    first.Subscribe(node);
  }
  CHECK(first.ObserverCount() == 0 && first.Set(6) && calls == 3);

  ObserverNode survivor;
  {
    Observable<int> temporary;
    survivor.SetCallback(Increment, &calls);
    temporary.Subscribe(survivor);
    CHECK(temporary.Set(1) && calls == 4);
  }
  CHECK(!survivor.Attached());
  survivor.Detach();
  return true;
}

bool DetachAndNotifyAgain() {
  Observable<int> observable;
  ObserverNode self;
  std::optional<ObserverNode> removed;
  int calls = 0;
  int removed_calls = 0;
  ObserverNode survivor(Increment, &calls);
  removed.emplace(Increment, &removed_calls);
  struct Context {
    Observable<int>& observable;
    ObserverNode& self;
    std::optional<ObserverNode>& removed;
  } ctx{observable, self, removed};
  self.SetCallback(
      [](void* data) {
        auto& context = *static_cast<Context*>(data);
        context.self.Detach();
        context.removed.reset();
        context.observable.Set(2);
      },
      &ctx);
  observable.Subscribe(survivor);
  observable.Subscribe(*removed);
  observable.Subscribe(self);

  CHECK(observable.Set(1) && observable.Get() == 2);
  CHECK(calls == 2 && removed_calls == 0);
  CHECK(!self.Attached() && observable.ObserverCount() == 1 && survivor.Attached());
  CHECK(observable.Set(3) && calls == 3);
  return true;
}

bool BindingsBridgeState() {
  const Binding<int> invalid;
  int number = 4;
  int readback = -1;
  const auto getter = [](const void* ctx) { return *static_cast<const int*>(ctx); };
  const auto setter = [](void* ctx, const int& value) { *static_cast<int*>(ctx) = value * 2; };

  CHECK(!invalid.Valid() && invalid.Get() == 0 && !invalid.Set(1));
  CHECK(!invalid.SetAndRead(1, readback) && readback == -1);
  CHECK(!Binding<int>::FromPointer(nullptr).Valid());
  CHECK(!Binding<int>::FromCallbacks(&number, nullptr, setter).Set(5));

  const auto read_only = Binding<int>::FromCallbacks(&number, getter);
  CHECK(read_only.Valid() && read_only.ReadOnly() && !read_only.Set(3) && number == 4);
  CHECK(!read_only.SetAndRead(3, readback) && readback == -1 && number == 4);
  const auto callbacks = Binding<int>::FromCallbacks(&number, getter, setter);
  CHECK(callbacks.Valid() && !callbacks.ReadOnly() && callbacks.Set(3) && callbacks.Get() == 6);
  const auto pointer = Binding<int>::FromPointer(&number);
  CHECK(pointer.Set(7) && number == 7 && pointer.Get() == 7);

  Observable<int> observed;
  int notifications = 0;
  ObserverNode observer(Increment, &notifications);
  observed.Subscribe(observer);
  const auto binding = Binding<int>::FromObservable(observed);
  CHECK(binding.Set(8) && binding.Get() == 8 && observed.Get() == 8 && notifications == 1);
  CHECK(binding.Set(8) && notifications == 1);
  CHECK(binding.SetAndRead(8, readback) && readback == 8 && notifications == 1);
  return true;
}

bool BindingCopiesInputBeforeOwnerDies() {
  struct Owner {
    Observable<int> observed{1};
    int next = 2;
  };
  auto owner = std::make_unique<Owner>();
  ObserverNode destroy([](void* ctx) { static_cast<decltype(owner)*>(ctx)->reset(); }, &owner);
  owner->observed.Subscribe(destroy);
  const auto binding = Binding<int>::FromObservable(owner->observed);
  int readback = 0;

  CHECK(binding.SetAndRead(owner->next, readback));
  CHECK(!owner && !destroy.Attached() && readback == 2);
  return true;
}

bool ToggleSurvivesPublisherDestruction() {
  auto observed = std::make_unique<Observable<bool>>(false);
  ObserverNode destroy([](void* ctx) { static_cast<decltype(observed)*>(ctx)->reset(); },
                       &observed);
  observed->Subscribe(destroy);
  const auto binding = Binding<bool>::FromObservable(*observed);
  const InputEvent select{.type = InputEventType::kKeyDown, .key = KeyCode::kSelect};

  const auto result = UpdateToggleable({}, nullptr, binding, &select, nullptr, 0, true);
  CHECK(!observed && !destroy.Attached());
  CHECK(result.checked && result.changed && result.visual_position == 1.0f);
  return true;
}

bool RangeSurvivesPublisherDestruction() {
  auto observed = std::make_unique<Observable<float>>(25.0f);
  ObserverNode destroy([](void* ctx) { static_cast<decltype(observed)*>(ctx)->reset(); },
                       &observed);
  observed->Subscribe(destroy);
  const auto binding = Binding<float>::FromObservable(*observed);
  const RangeConfig config{.step = 25.0f};
  const InputEvent advance{.type = InputEventType::kEncoderDelta, .encoder_delta = 1};

  const auto result = UpdateRange(config, nullptr, binding, &advance, nullptr, true);
  CHECK(!observed && !destroy.Attached());
  CHECK(result.changed && result.value == 50.0f && result.normalized == 0.5f);
  return true;
}

bool RangeUsesClampedBindingReadback() {
  const RangeConfig config{.step = 25.0f};
  const InputEvent advance{.type = InputEventType::kEncoderDelta, .encoder_delta = 1};
  Observable<float> observed(25.0f);
  ObserverNode clamp_observed(
      [](void* ctx) {
        auto& observable = *static_cast<Observable<float>*>(ctx);
        observable.Set(std::min(observable.Get(), 40.0f));
      },
      &observed);
  observed.Subscribe(clamp_observed);

  float stored = 25.0f;
  const auto callbacks = Binding<float>::FromCallbacks(
      &stored, [](const void* ctx) { return *static_cast<const float*>(ctx); },
      [](void* ctx, const float& next) { *static_cast<float*>(ctx) = std::min(next, 40.0f); });

  const Binding<float> bindings[] = {Binding<float>::FromObservable(observed), callbacks};
  for (const auto& binding : bindings) {
    const auto changed = UpdateRange(config, nullptr, binding, &advance, nullptr, true);
    CHECK(changed.changed && changed.value == 40.0f && changed.normalized == 0.4f);
    const auto unchanged = UpdateRange(config, nullptr, binding, &advance, nullptr, true);
    CHECK(!unchanged.changed && unchanged.value == 40.0f && unchanged.normalized == 0.4f);
  }
  CHECK(observed.Get() == 40.0f && stored == 40.0f);
  return true;
}

}

bool RunTests() {
  return ResolvesScopedIds() && ObserverLifetimesAndMovingSubscriptions() &&
         DetachAndNotifyAgain() && BindingsBridgeState() && BindingCopiesInputBeforeOwnerDies() &&
         ToggleSurvivesPublisherDestruction() && RangeSurvivesPublisherDestruction() &&
         RangeUsesClampedBindingReadback();
}
