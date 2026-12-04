#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#if MCUI_RENDER_TTF
#include "fixtures/media_ttf.h"
#endif
#include "kit_test_support.h"
#include "mooncake_ui/core/layer_stack.h"
#include "mooncake_ui/core/observable.h"
#include "mooncake_ui/kit/builder.h"
#include "mooncake_ui/kit/state_store.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/display_list.h"
#include "mooncake_ui/render/draw_id.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"

namespace {

using namespace mcui::core;
using namespace mcui::kit;
using namespace mcui::kit::test_support;
using namespace mcui::render;

class KitCountingAllocator final : public IAllocator {
 public:
  void* Allocate(const AllocRequest& request) override {
    if (budget == 0) {
      return nullptr;
    }
    if (budget > 0) {
      --budget;
    }
    for (auto& record : live_) {
      if (record.ptr == nullptr) {
        record = {heap_.Allocate(request), request};
        allocations += record.ptr != nullptr;
        return record.ptr;
      }
    }
    return nullptr;
  }

  void Deallocate(void* ptr, const AllocRequest& request) override {
    for (auto& record : live_) {
      if (record.ptr == ptr) {
        valid &= request.bytes == record.request.bytes &&
                 request.alignment == record.request.alignment &&
                 request.domain == MemoryDomain::kDefault &&
                 request.domain == record.request.domain;
        heap_.Deallocate(ptr, record.request);
        record = {};
        ++releases;
        return;
      }
    }
    valid = false;
  }

  int budget = -1;
  int allocations = 0;
  int releases = 0;
  bool valid = true;

 private:
  struct Record {
    void* ptr = nullptr;
    AllocRequest request{};
  };
  std::array<Record, 32> live_{};
  StdHeapAllocator heap_;
};

bool KitStateStoreLifetimeAndFailure() {
  KitCountingAllocator first, second;
  {
    KitStateStore source(&first), target(&second);
    CHECK(source.GetOrCreateRoller(kInvalidWidgetId) == nullptr &&
          source.GetOrCreateNumberFlow(kInvalidWidgetId) == nullptr);
    source.BeginFrame(UINT32_MAX);
    auto* roller = source.GetOrCreateRoller(5);
    CHECK(roller != nullptr && source.Count() == 1 && source.FindRoller(5) == roller &&
          !source.HasActiveAnimations());
    roller->dragging = true;
    CHECK(source.HasActiveAnimations());
    first.budget = 0;
    CHECK(source.GetOrCreateNumberFlow(5) == nullptr && source.Count() == 1 &&
          source.FindRoller(5) == roller && roller->dragging);
    first.budget = -1;
    auto* flow = source.GetOrCreateNumberFlow(5);
    CHECK(flow != nullptr && source.Count() == 1 && source.FindRoller(5) == nullptr &&
          std::as_const(source).FindNumberFlow(5) == flow && !source.HasActiveAnimations());
    flow->int_slots[0].present = true;
    flow->int_slots[0].has_pending = true;
    CHECK(source.HasActiveAnimations());
    source.BeginFrame(0);
    CHECK(source.FindRoller(5) == nullptr && source.FindNumberFlow(5) == flow);
    source.PruneStale(1);
    CHECK(source.Count() == 1);
    CHECK(source.GetOrCreateRoller(8) != nullptr);
    source.BeginFrame(1);
    source.PruneStale(UINT32_MAX);
    CHECK(source.Count() == 2);
    source.PruneStale(1);
    CHECK(source.Count() == 1 && source.FindNumberFlow(5) == nullptr &&
          source.FindRoller(8) != nullptr);
    for (WidgetId id = 20; id < 26; ++id) {
      CHECK(source.GetOrCreateNumberFlow(id) != nullptr);
    }
    CHECK(source.Count() == 7);
    auto* retained = source.FindRoller(8);
    CHECK(target.GetOrCreateRoller(99) != nullptr);
    target = std::move(source);
    CHECK(target.Count() == 7 && target.FindRoller(8) == retained && source.Count() == 0 &&
          second.valid && second.allocations == second.releases);
    auto& alias = target;
    target = std::move(alias);
    CHECK(target.Count() == 7 && target.FindRoller(8) == retained);
    KitStateStore moved(std::move(target));
    CHECK(moved.FindRoller(8) == retained && target.Count() == 0);
    moved.Clear();
    CHECK(moved.Count() == 0);
  }
  CHECK(first.valid && first.allocations == first.releases && second.valid &&
        second.allocations == second.releases);
  KitCountingAllocator fails_on_table;
  fails_on_table.budget = 1;
  KitStateStore store(&fails_on_table);
  CHECK(store.GetOrCreateRoller(4) == nullptr && store.Count() == 0 &&
        fails_on_table.allocations == 1 && fails_on_table.releases == 1);
  return true;
}

struct CustomKitState {
  WidgetId id = kInvalidWidgetId;
  bool active = false;
  std::vector<WidgetId>* destroyed = nullptr;

  ~CustomKitState() {
    if (destroyed != nullptr) {
      destroyed->push_back(id);
    }
  }
};

bool KitStateStoreErasesCustomTypesAndPrunesInOrder() {
  constexpr KitStateOps kActiveOps{
      .type_tag = HashId("test::ActiveKitState"),
      .size = sizeof(CustomKitState),
      .alignment = alignof(CustomKitState),
      .construct = [](void* mem) { new (mem) CustomKitState{}; },
      .destroy = [](void* mem) { static_cast<CustomKitState*>(mem)->~CustomKitState(); },
      .is_active = [](const void* mem) { return static_cast<const CustomKitState*>(mem)->active; },
  };
  auto passive_ops = kActiveOps;
  passive_ops.type_tag = HashId("test::PassiveKitState");
  passive_ops.is_active = nullptr;
  passive_ops.alignment = alignof(std::max_align_t) * 2;

  std::vector<WidgetId> destroyed;
  KitCountingAllocator allocator;
  KitStateStore store(&allocator);
  CHECK(store.GetOrCreateRaw(kInvalidWidgetId, kActiveOps) == nullptr);
  store.BeginFrame(UINT32_MAX - 1);
  for (const auto id : {90u, 10u, 25u, 70u, 50u}) {
    auto* state = store.GetOrCreate<CustomKitState>(id, kActiveOps);
    CHECK(state != nullptr && state->id == kInvalidWidgetId);
    state->id = id;
    state->destroyed = &destroyed;
  }
  CHECK(store.Count() == 5 && !store.HasActiveAnimations());
  for (const auto id : {10u, 25u, 50u, 70u, 90u}) {
    const auto* state = std::as_const(store).Find<CustomKitState>(id, kActiveOps.type_tag);
    CHECK(state != nullptr && state->id == id);
  }
  CHECK(store.FindRaw(5, kActiveOps.type_tag) == nullptr &&
        store.FindRaw(100, kActiveOps.type_tag) == nullptr && store.FindRaw(25, 0) == nullptr &&
        store.FindRaw(25, passive_ops.type_tag) == nullptr);
  auto* active = store.Find<CustomKitState>(25, kActiveOps.type_tag);
  active->active = true;
  CHECK(store.HasActiveAnimations());
  const auto rejects = [&](auto invalidate) {
    auto ops = kActiveOps;
    invalidate(ops);
    return store.GetOrCreateRaw(25, ops) == nullptr &&
           store.FindRaw(25, kActiveOps.type_tag) == active && destroyed.empty();
  };
  CHECK(rejects([](KitStateOps& ops) { ops.type_tag = 0; }));
  CHECK(rejects([](KitStateOps& ops) { ops.size = 0; }));
  CHECK(rejects([](KitStateOps& ops) { ops.alignment = 0; }));
  CHECK(rejects([](KitStateOps& ops) { ops.alignment = 3; }));
  CHECK(rejects([](KitStateOps& ops) { ops.construct = nullptr; }));
  CHECK(rejects([](KitStateOps& ops) { ops.destroy = nullptr; }));
  KitStateStore heap_store;
  CHECK(heap_store.GetOrCreateRaw(25, passive_ops) == nullptr && heap_store.Count() == 0);

  store.BeginFrame(UINT32_MAX);
  allocator.budget = 0;
  CHECK(store.GetOrCreateRaw(25, passive_ops) == nullptr &&
        store.FindRaw(25, kActiveOps.type_tag) == active && store.HasActiveAnimations() &&
        destroyed.empty());
  allocator.budget = 1;
  auto* passive = store.GetOrCreate<CustomKitState>(25, passive_ops);
  CHECK(passive != nullptr && reinterpret_cast<uintptr_t>(passive) % passive_ops.alignment == 0 &&
        destroyed == std::vector<WidgetId>{25} &&
        store.FindRaw(25, kActiveOps.type_tag) == nullptr);
  passive->id = 25;
  passive->active = true;
  passive->destroyed = &destroyed;
  CHECK(!store.HasActiveAnimations());
  CHECK(store.GetOrCreate<CustomKitState>(70, kActiveOps) != nullptr);

  KitStateStore moved(std::move(store));
  CHECK(store.Count() == 0 && moved.Count() == 5);
  moved.BeginFrame(0);
  moved.PruneStale(1);
  CHECK((destroyed == std::vector<WidgetId>{25, 10, 50, 90}));
  CHECK(moved.Count() == 2 && moved.FindRaw(25, passive_ops.type_tag) == passive &&
        moved.FindRaw(70, kActiveOps.type_tag) != nullptr);
  CHECK(moved.FindRaw(50, kActiveOps.type_tag) == nullptr);

  store = std::move(moved);
  CHECK(moved.Count() == 0 && store.FindRaw(25, passive_ops.type_tag) == passive);
  store.Clear();
  CHECK((destroyed == std::vector<WidgetId>{25, 10, 50, 90, 25, 70}));
  CHECK(allocator.valid && allocator.allocations == allocator.releases);
  return true;
}

bool KitStateStoreRejectsReentrantMutationDuringCallbacks() {
  struct Probe {
    KitStateStore* store = nullptr;
    KitStateOps ops{};
    const void* retained = nullptr;
    int constructs = 0;
    int activity_checks = 0;
    std::vector<WidgetId> destroyed;
    bool valid = true;

    void TryMutation() {
      const auto count = store->Count();
      valid &= store->GetOrCreateRaw(999, ops) == nullptr;
      store->Clear();
      store->PruneStale(0);
      store->BeginFrame(100);
      valid &= store->Count() == count;
      if (retained != nullptr) {
        valid &= store->FindRaw(70, ops.type_tag) == retained;
      }
    }
  };
  struct State {
    Probe* probe;
    WidgetId id = kInvalidWidgetId;
    uint32_t tag = 0;
    bool active = false;
  };
  struct ProbeAllocator final : IAllocator {
    explicit ProbeAllocator(Probe& probe) : probe_(&probe) {}

    void* Allocate(const AllocRequest& request) override {
      auto* mem = backing.Allocate(request);
      if (mem != nullptr && request.bytes == sizeof(State) &&
          request.alignment == alignof(State)) {
        std::memcpy(mem, &probe_, sizeof(probe_));
      }
      return mem;
    }

    void Deallocate(void* ptr, const AllocRequest& request) override {
      backing.Deallocate(ptr, request);
    }

    KitCountingAllocator backing;
    Probe* probe_;
  };
  Probe probe;
  ProbeAllocator allocator(probe);
  KitStateStore store(&allocator);
  probe.store = &store;
  probe.ops = {
      .type_tag = HashId("test::ReentrantState"),
      .size = sizeof(State),
      .alignment = alignof(State),
      .construct = [](void* mem) {
        Probe* owner = nullptr;
        std::memcpy(&owner, mem, sizeof(owner));
        new (mem) State{owner};
        ++owner->constructs;
        owner->TryMutation();
      },
      .destroy = [](void* mem) {
        auto& state = *static_cast<State*>(mem);
        auto& owner = *state.probe;
        owner.destroyed.push_back(state.id);
        owner.valid &= owner.store->FindRaw(state.id, state.tag) == nullptr;
        owner.TryMutation();
        state.~State();
      },
      .is_active = [](const void* mem) {
        const auto& state = *static_cast<const State*>(mem);
        ++state.probe->activity_checks;
        state.probe->TryMutation();
        return state.active;
      },
  };
  const auto create = [&](WidgetId id, const KitStateOps& ops) {
    auto* state = store.GetOrCreate<State>(id, ops);
    if (state != nullptr) {
      state->id = id;
      state->tag = ops.type_tag;
    }
    return state;
  };

  store.BeginFrame(1);
  CHECK(create(70, probe.ops) != nullptr);
  probe.retained = store.FindRaw(70, probe.ops.type_tag);
  CHECK(create(10, probe.ops) != nullptr && create(30, probe.ops) != nullptr &&
        create(50, probe.ops) != nullptr);
  auto replacement_ops = probe.ops;
  replacement_ops.type_tag = HashId("test::ReentrantReplacement");
  CHECK(create(50, replacement_ops) != nullptr && store.Count() == 4);
  CHECK(probe.valid && probe.constructs == 5 && probe.destroyed == std::vector<WidgetId>{50});

  store.BeginFrame(2);
  auto* active = store.GetOrCreate<State>(30, probe.ops);
  CHECK(active != nullptr && store.GetOrCreateRaw(70, probe.ops) == probe.retained);
  active->active = true;
  CHECK(store.HasActiveAnimations() && probe.activity_checks == 2 && probe.valid);
  store.PruneStale(0);
  CHECK(probe.valid && probe.destroyed == std::vector<WidgetId>{50, 10, 50});
  CHECK(store.Count() == 2 && store.FindRaw(30, probe.ops.type_tag) == active &&
        store.FindRaw(70, probe.ops.type_tag) == probe.retained &&
        store.FindRaw(50, replacement_ops.type_tag) == nullptr);
  probe.retained = nullptr;
  store.Clear();
  CHECK(probe.valid && probe.destroyed == std::vector<WidgetId>{50, 10, 50, 30, 70});
  CHECK(store.Count() == 0 && allocator.backing.valid &&
        allocator.backing.allocations == allocator.backing.releases);
  return true;
}

struct CountedSelection {
  int value = 0;
  int writes = 0;

  Binding<int> Bind(bool writable = true) {
    const auto get = [](const void* data) {
      return static_cast<const CountedSelection*>(data)->value;
    };
    const auto set = [](void* data, const int& value) {
      auto& self = *static_cast<CountedSelection*>(data);
      self.value = value;
      ++self.writes;
    };
    return Binding<int>::FromCallbacks(this, get, writable ? +set : nullptr);
  }
};

struct ExpandedKitFixture {
  FrameStorage frame;
  FocusManager focus;

  auto Build(auto draw, const InputEvent* input = nullptr, const GestureEvent* gesture = nullptr,
             Rect viewport = kScreen, const StyleHooks* styles = nullptr, uint8_t layer = 0,
             uint8_t modal = 0) {
    frame.hits.Clear();
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = viewport,
                      .state_store = &frame.state,
                      .next_hits = &frame.hits,
                      .focus = &focus,
                      .input = input,
                      .gesture = gesture,
                      .z_layer = layer,
                      .styles = styles,
                      .min_z_layer = modal});
    return draw(page);
  }

  auto Tap(auto draw, Point point) {
    const GestureEvent tap{.type = GestureType::kTap, .start_pos = point, .pos = point};
    return Build(draw, nullptr, &tap);
  }
};

bool ExpandedButtonsDividersAndInfoRows() {
  ExpandedKitFixture fixture;
  const auto& frame = fixture.frame;
  const Theme dark = DefaultDarkTheme();
  CHECK(SameColor(dark.danger, Color::FromHex(0xd84040)));
  CHECK(SameColor(DefaultLightTheme().danger, Color::FromHex(0xc83030)));
  CHECK(SameColor(dark.on_danger, DefaultLightTheme().on_danger));

  const auto destructive = [](PageBuilder& page) {
    return page.Button(
        {.id = 21, .label = "Erase", .variant = ButtonVariant::kDestructive, .icon = &kIcon});
  };
  fixture.Build(destructive);
  bool danger_fill = false;
  bool danger_text = false;
  bool danger_icon = false;
  for (std::size_t i = 0; i < frame.list.Count(); ++i) {
    const auto& cmd = frame.commands[i];
    danger_fill |= cmd.type == CmdType::kRoundRect && SameColor(cmd.color, dark.danger);
    danger_text |= cmd.type == CmdType::kText && SameColor(cmd.color, dark.on_danger);
    danger_icon |= cmd.type == CmdType::kAlphaMask && SameColor(cmd.color, dark.on_danger);
  }
  CHECK(danger_fill && danger_text && danger_icon);

  const auto ghost = [](PageBuilder& page) {
    return page.Button({.id = 22, .variant = ButtonVariant::kGhost, .icon = &kIcon});
  };
  fixture.Build(ghost);
  CHECK(frame.list.Count() == 1 && frame.commands[0].type == CmdType::kAlphaMask);
  const auto* hit = frame.hits.FindById(22);
  CHECK(hit != nullptr);
  CHECK(std::abs((2 * frame.commands[0].bounds.x + frame.commands[0].bounds.width) -
                 (2 * hit->bounds.x + hit->bounds.width)) <= 1);
  const InputEvent press{.type = InputEventType::kPointerDown, .pos = {80, 12}};
  CHECK(fixture.Build(ghost, &press).pressed);
  CHECK(std::any_of(frame.commands.begin(), frame.commands.begin() + frame.list.Count(),
                    [&](const auto& cmd) { return SameColor(cmd.color, dark.surface_pressed); }));

  fixture.Build([](PageBuilder& page) {
    page.Divider({.id = 23, .inset_left = 7, .inset_right = 11});
    page.Divider({.id = 24, .inset_left = 32767, .inset_right = 32767});
  });
  CHECK(frame.list.Count() == 1);
  CHECK(frame.commands[0].bounds.x == 7 && frame.commands[0].bounds.Right() == 149);

  const auto info = fixture.Tap(
      [](PageBuilder& page) {
        return page.ListItem(
            {.id = 25, .title = "Model", .trailing_text = "V2", .interactive = false});
      },
      {10, 15});
  CHECK(!info.clicked && !info.focused && !info.pressed && !info.confirmed);
  CHECK(frame.hits.Count() == 0 && !fixture.focus.SetFocus(25, frame.hits));
  int text_count = 0;
  for (std::size_t i = 0; i < frame.list.Count(); ++i) {
    const auto& cmd = frame.commands[i];
    if (cmd.type == CmdType::kText) {
      ++text_count;
      CHECK(SameColor(cmd.color, dark.text_primary) || SameColor(cmd.color, dark.text_secondary));
    }
  }
  CHECK(text_count == 2);
  return true;
}

bool SelectionRowsHonorBindingsAndWholeRowActivation() {
  ExpandedKitFixture fixture;
  FocusManager& focus = fixture.focus;
  const auto& hits = fixture.frame.hits;
  const InputEvent select{.type = InputEventType::kKeyDown, .key = KeyCode::kSelect};
  const InputEvent encoder{.type = InputEventType::kEncoderClick};
  bool checked = false;
  CheckboxProps checkbox{
      .id = 31, .label = "Enabled", .value = Binding<bool>::FromPointer(&checked)};
  const auto draw_check = [&](PageBuilder& page) { return page.Checkbox(checkbox); };
  auto toggle = fixture.Tap(draw_check, {12, 12});
  CHECK(toggle.checked && toggle.changed && checked);
  CHECK(focus.SetFocus(checkbox.id, hits));
  toggle = fixture.Build(draw_check, &encoder);
  CHECK(!toggle.checked && toggle.changed && toggle.focused && !checked);
  checkbox.value = Binding<bool>::FromCallbacks(
      &checked, [](const void* data) { return *static_cast<const bool*>(data); });
  toggle = fixture.Build(draw_check, &select);
  CHECK(!toggle.checked && !toggle.changed && !checked);

  CountedSelection model;
  RadioItemProps radio{
      .id = 32, .title = "Option", .subtitle = "Detail", .selected = model.Bind(), .value = 2};
  const auto draw_radio = [&](PageBuilder& page) { return page.RadioItem(radio); };
  auto choice = fixture.Tap(draw_radio, {12, 12});
  CHECK(choice.selected && choice.changed && model.value == 2 && model.writes == 1);
  CHECK(focus.SetFocus(radio.id, hits));
  choice = fixture.Build(draw_radio, &select);
  CHECK(choice.selected && choice.focused && !choice.changed);
  model.value = 0;
  radio.selected = model.Bind(false);
  choice = fixture.Build(draw_radio, &encoder);
  CHECK(!choice.selected && !choice.changed && model.value == 0);
  radio.selected = Binding<int>::FromCallbacks(
      &model, [](const void* data) { return static_cast<const CountedSelection*>(data)->value; },
      [](void* data, const int& next) {
        static_cast<CountedSelection*>(data)->value = std::min(next, 1);
      });
  choice = fixture.Build(draw_radio, &select);
  CHECK(!choice.selected && choice.changed && model.value == 1);

  MotionMode motion = MotionMode::kInherit;
  const auto draw_switch = [&](PageBuilder& page) {
    return page.SwitchItem({.id = 33,
                            .title = "Switch",
                            .subtitle = "Full row",
                            .icon = &kIcon,
                            .value = Binding<bool>::FromPointer(&checked),
                            .motion = motion});
  };
  CHECK(fixture.Tap(draw_switch, {1, 12}).changed && checked);
  CHECK(hits.Count() == 1 && hits.HitTest({158, 12}) == 33 && focus.SetFocus(33, hits));
  CHECK(fixture.Build(draw_switch, &select).changed && !checked);
  toggle = fixture.Build(draw_switch, &select, nullptr, kScreen, nullptr, 0, 1);
  CHECK(!toggle.changed && !toggle.focused && !checked);
  motion = MotionMode::kEnabled;
  toggle = fixture.Build(draw_switch, &select);
  CHECK(toggle.changed && toggle.checked && toggle.visual_position == 0.0f);
  CHECK(fixture.frame.state.StepAll(16, DefaultDarkTheme().motion_spring));
  toggle = fixture.Build(draw_switch);
  CHECK(!toggle.changed && toggle.checked && toggle.visual_position > 0.0f &&
        toggle.visual_position < 1.0f);
  return true;
}

bool ExpandedRangeControlsReportStoredValue() {
  ExpandedKitFixture fixture;
  float model = 2.0f;
  StepperProps props{.id = 41,
                     .value = Binding<float>::FromPointer(&model),
                     .min_value = 0,
                     .max_value = 5,
                     .step = 2};
  const auto draw = [&](PageBuilder& page) { return page.Stepper(props); };
  auto result = fixture.Tap(draw, {80, 14});
  CHECK(!result.changed && result.value == 2.0f);
  result = fixture.Tap(draw, {158, 14});
  CHECK(result.changed && result.value == 4.0f && model == 4.0f);
  result = fixture.Tap(draw, {158, 14});
  CHECK(result.changed && result.value == 5.0f && result.normalized == 1.0f);
  CHECK(!fixture.Tap(draw, {158, 14}).changed && model == 5.0f);
  CHECK(fixture.Tap(draw, {1, 14}).changed && model == 3.0f);
  CHECK(fixture.focus.SetFocus(props.id, fixture.frame.hits));
  const InputEvent left{.type = InputEventType::kKeyDown, .key = KeyCode::kLeft};
  const InputEvent right{.type = InputEventType::kKeyDown, .key = KeyCode::kRight};
  const InputEvent encoder{.type = InputEventType::kEncoderDelta, .encoder_delta = 2};
  CHECK(fixture.Build(draw, &left).value == 1.0f);
  CHECK(fixture.Build(draw, &right).value == 3.0f);
  CHECK(fixture.Build(draw, &encoder).value == 5.0f);
  props.step = 0;
  CHECK(fixture.Build(draw, &left).value == 4.0f);
  props.min_value = props.max_value;
  CHECK(!fixture.Build(draw, &left).changed && model == 4.0f);

  props.min_value = 0;
  props.value = Binding<float>::FromCallbacks(
      &model, [](const void* data) { return *static_cast<const float*>(data); },
      [](void* data, const float& next) { *static_cast<float*>(data) = std::min(next, 4.0f); });
  result = fixture.Build(draw, &encoder);
  CHECK(!result.changed && result.value == 4.0f && model == 4.0f);
  result = fixture.Build(draw, &left);
  CHECK(result.changed && result.value == 3.0f && model == 3.0f);

  const auto slider = [&](PageBuilder& page) {
    return page.SliderItem({.id = 42,
                            .label = "Level",
                            .value_text = "3",
                            .value = props.value,
                            .max_value = 5,
                            .step = 1});
  };
  fixture.Build(slider);
  const auto* hit = fixture.frame.hits.FindById(42);
  CHECK(hit != nullptr && hit->bounds.y > 0 && fixture.frame.hits.Count() == 1);
  CHECK(fixture.focus.SetFocus(42, fixture.frame.hits));
  const InputEvent slider_press{
      .type = InputEventType::kPointerDown,
      .pos = {static_cast<int16_t>(hit->bounds.Right() - 1), hit->bounds.y}};
  result = fixture.Build(slider, &slider_press);
  CHECK(result.dragging && result.changed && result.value == 4.0f && model == 4.0f);
  auto slider_release = slider_press;
  slider_release.type = InputEventType::kPointerUp;
  result = fixture.Build(slider, &slider_release);
  CHECK(!result.dragging && result.committed && !result.changed && result.value == 4.0f);

  props.value = Binding<float>::FromCallbacks(
      &model, [](const void* data) { return *static_cast<const float*>(data); });
  CHECK(!fixture.Tap(draw, {1, 14}).changed && model == 4.0f);

  props.value = Binding<float>::FromPointer(&model);
  const auto clipped = [&](PageBuilder& page) {
    RangeResult result;
    page.ScrollView({.id = 43, .gap = 0, .height = 20}, [&] { result = page.Stepper(props); });
    return result;
  };
  CHECK(!fixture.Tap(clipped, {1, 25}).changed && model == 4.0f);
  CHECK(fixture.frame.hits.HitTest({1, 25}) == kInvalidWidgetId);
  CHECK(fixture.Tap(clipped, {1, 14}).changed && model == 3.0f);
  return true;
}

bool StepperFormatsValuesWithoutTrailingZeros() {
  constexpr WidgetId kId = HashId("stepper-format-cases");
  constexpr auto kCases = std::to_array<std::pair<float, std::string_view>>({
      {0.0f, "0"},
      {-0.0f, "0"},
      {4.0f, "4"},
      {-120.0f, "-120"},
      {-2.5f, "-2.5"},
      {3.125f, "3.125"},
      {0.00025f, "0.00025"},
      {0.0009765625f, "0.000976562"},
      {123456.5f, "123456"},
      {123457.5f, "123458"},
      {1234565.0f, "1.23456e+06"},
      {1234575.0f, "1.23458e+06"},
      {999999.0f, "999999"},
      {999999.5f, "1e+06"},
      {1.25e-05f, "1.25e-05"},
      {9.999994e-05f, "9.99999e-05"},
      {9.999996e-05f, "0.0001"},
      {std::numeric_limits<float>::max(), "3.40282e+38"},
      {-std::numeric_limits<float>::max(), "-3.40282e+38"},
      {std::numeric_limits<float>::min(), "1.17549e-38"},
      {std::numeric_limits<float>::denorm_min(), "1.4013e-45"},
      {std::numeric_limits<float>::quiet_NaN(), "--"},
      {std::numeric_limits<float>::infinity(), "--"},
      {-std::numeric_limits<float>::infinity(), "--"},
  });
  FrameStorage frame;
  for (auto [value, expected] : kCases) {
    frame.list.Clear();
    {
      PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen});
      page.Stepper({.id = kId, .value = Binding<float>::FromPointer(&value)});
      CHECK(page.Diagnostics().dropped_cmds == 0);
    }
    const auto* cmd = frame.list.FindById(SubDrawId(kId, 2));
    CHECK(cmd != nullptr && cmd->type == CmdType::kText && !cmd->payload.text.is_external);
    CHECK(std::string_view(cmd->payload.text.text, cmd->payload.text.text_len) == expected);
  }
  return true;
}

bool BadgeAndPageIndicatorHaveStableVisuals() {
  ExpandedKitFixture fixture;
  const Theme theme = DefaultDarkTheme();
  const auto draw = [&](PageBuilder& page) {
    return std::array{page.Badge({.id = 51, .text = "A", .variant = BadgeVariant::kDanger}),
                      page.Badge({.id = 52, .text = "AAAA", .variant = BadgeVariant::kAccent}),
                      page.PageIndicator({.id = 53, .count = 3, .current = 1}),
                      page.PageIndicator({.id = 54})};
  };
  const auto rects = fixture.Build(draw);
  const auto& frame = fixture.frame;
  CHECK(rects[0].width > 0 && rects[0].width < rects[1].width && rects[1].width < kScreen.width &&
        frame.hits.Count() == 0);
  CHECK(frame.list.Count() == 7);
  std::array<uint32_t, 7> draw_ids{};
  int active = 0;
  int dots = 0;
  int active_width = 0;
  int dot_width = 0;
  for (std::size_t i = 0; i < draw_ids.size(); ++i) {
    const auto& cmd = frame.commands[i];
    CHECK(cmd.id != 0 &&
          std::find(draw_ids.begin(), draw_ids.begin() + i, cmd.id) == draw_ids.begin() + i);
    draw_ids[i] = cmd.id;
    if (!cmd.bounds.Intersect(rects[2]).Empty()) {
      if (SameColor(cmd.color, theme.accent)) {
        ++active;
        active_width = cmd.bounds.width;
      }
      if (SameColor(cmd.color, theme.accent_muted)) {
        ++dots;
        dot_width = cmd.bounds.width;
      }
    }
  }
  CHECK(active == 1 && dots == 2 && active_width > dot_width);
  fixture.Build(draw);
  for (std::size_t i = 0; i < draw_ids.size(); ++i) {
    CHECK(frame.commands[i].id == draw_ids[i]);
  }
  return true;
}

bool ExpandedHooksSkipFocusRevealMeasurement() {
  ExpandedKitFixture fixture;
  struct Data {
    std::array<int, 6> draws{};
    bool value = false;
    int reads = 0;
    int writes = 0;
  } data;
  const StyleHooks styles{
      .user_data = &data,
      .draw_checkbox = [](Canvas&, WidgetId, const Rect&, const CheckboxProps&,
                          const ToggleableResult&, const Theme&,
                          void* ctx) { ++static_cast<Data*>(ctx)->draws[0]; },
      .draw_radio_item = [](Canvas&, WidgetId, const Rect&, const RadioItemProps&,
                            const RadioResult&, const Theme&,
                            void* ctx) { ++static_cast<Data*>(ctx)->draws[1]; },
      .draw_stepper = [](Canvas&, WidgetId, const Rect&, const StepperProps&, const RangeResult&,
                         const Theme&, void* ctx) { ++static_cast<Data*>(ctx)->draws[2]; },
      .draw_badge = [](Canvas&, WidgetId, const Rect&, const BadgeProps&, const Theme&,
                       void* ctx) { ++static_cast<Data*>(ctx)->draws[3]; },
      .draw_page_indicator = [](Canvas&, WidgetId, const Rect&, const PageIndicatorProps&,
                                const Theme&, void* ctx) { ++static_cast<Data*>(ctx)->draws[4]; },
      .draw_switch_item = [](Canvas&, WidgetId, const Rect&, const SwitchItemProps&,
                             const ToggleableResult&, const Theme&,
                             void* ctx) { ++static_cast<Data*>(ctx)->draws[5]; }};
  const auto binding = Binding<bool>::FromCallbacks(
      &data,
      [](const void* ctx) {
        auto& state = *const_cast<Data*>(static_cast<const Data*>(ctx));
        ++state.reads;
        return state.value;
      },
      [](void* ctx, const bool& value) {
        auto& state = *static_cast<Data*>(ctx);
        state.value = value;
        ++state.writes;
      });
  int passes = 0;
  bool immediate = false;
  const auto draw = [&](PageBuilder& page) {
    page.ScrollView({.id = 61, .gap = 0, .height = 100, .immediate_focus_reveal = immediate}, [&] {
      ++passes;
      page.Spacer(60);
      page.RadioItem({.id = 63, .height = 15});
      page.Stepper({.id = 64, .height = 15});
      page.Badge({.id = 65, .text = "Tag", .height = 15});
      page.PageIndicator({.id = 66, .count = 2, .height = 15});
      page.SwitchItem({.id = 67, .height = 15});
      page.Checkbox({.id = 62, .value = binding, .height = 15});
    });
    return page.Diagnostics().dropped_hits;
  };
  CHECK(fixture.Build(draw, nullptr, nullptr, kScreen, &styles) == 0);
  CHECK(fixture.frame.hits.Count() == 4 && fixture.focus.SetFocus(62, fixture.frame.hits));
  CHECK(passes == 1 && data.reads == 1 && data.writes == 0);
  data.draws = {};
  data.reads = 0;
  passes = 0;
  immediate = true;
  const InputEvent select{.type = InputEventType::kKeyDown, .key = KeyCode::kSelect};
  CHECK(fixture.Build(draw, &select, nullptr, kScreen, &styles) == 0);
  CHECK(passes == 2 && data.reads == 2 && data.writes == 1 && data.value);
  CHECK(fixture.frame.hits.Count() == 4);
  const auto* checkbox_hit = fixture.frame.hits.FindById(62);
  CHECK(checkbox_hit != nullptr && !checkbox_hit->bounds.Empty());
  CHECK((data.draws == std::array<int, 6>{1, 1, 1, 1, 1, 1}));
  return true;
}

bool HeaderAndCompactDialogRouteDistinctActions() {
  ExpandedKitFixture fixture;
  const auto center = [](const Rect& rect) {
    return Point{static_cast<int16_t>(rect.x + rect.width / 2),
                 static_cast<int16_t>(rect.y + rect.height / 2)};
  };
  const auto header = [](PageBuilder& page) {
    return page.HeaderBar({.id = 71,
                           .title = "Title",
                           .back_label = "Back",
                           .center_title = true,
                           .action_label = "Save"});
  };
  fixture.Build(header);
  auto& frame = fixture.frame;
  CHECK(frame.hits.Count() == 2);
  const Point back = center(frame.hits.Data()[0].bounds);
  const Point action = center(frame.hits.Data()[1].bounds);
  CHECK(back.x < action.x && frame.hits.Data()[0].id != frame.hits.Data()[1].id);
  const auto title = std::find_if(
      frame.commands.begin(), frame.commands.begin() + frame.list.Count(), [](const DrawCmd& cmd) {
        return cmd.type == CmdType::kText && !cmd.payload.text.is_external &&
               std::string_view(cmd.payload.text.text, cmd.payload.text.text_len) == "Title";
      });
  CHECK(title != frame.commands.begin() + frame.list.Count());
  CHECK(std::abs(2 * title->bounds.x + title->bounds.width - kScreen.width) <= 2);
  const auto back_click = fixture.Tap(header, back);
  CHECK(back_click.back_clicked && !back_click.action_clicked);
  const auto action_click = fixture.Tap(header, action);
  CHECK(!action_click.back_clicked && action_click.action_clicked);

  const auto dialog = [](PageBuilder& page) {
    return page.AlertDialog({.id = 72,
                             .title = "Reset",
                             .message = "Message That Should Be Omitted",
                             .confirm_variant = ButtonVariant::kDestructive,
                             .height = 78});
  };
  const Rect viewport{0, 0, 120, 84};
  fixture.Build(dialog, nullptr, nullptr, viewport, nullptr, 2, 2);
  CHECK(frame.hits.Count() == 2);
  const auto cancel_hit = frame.hits.Data()[0];
  const auto confirm_hit = frame.hits.Data()[1];
  CHECK(!cancel_hit.bounds.Empty() && !confirm_hit.bounds.Empty() && cancel_hit.z_layer == 2 &&
        confirm_hit.z_layer == 2 && cancel_hit.id != confirm_hit.id);
  int text_count = 0;
  for (std::size_t i = 0; i < frame.list.Count(); ++i) {
    CHECK(frame.commands[i].z_layer == 2);
    text_count += frame.commands[i].type == CmdType::kText;
  }
  CHECK(text_count == 3);
  const GestureEvent cancel{.type = GestureType::kTap,
                            .start_pos = center(cancel_hit.bounds),
                            .pos = center(cancel_hit.bounds)};
  const auto cancelled = fixture.Build(dialog, nullptr, &cancel, viewport, nullptr, 2, 2);
  CHECK(cancelled.cancelled && !cancelled.confirmed);
  CHECK(fixture.focus.SetFocus(confirm_hit.id, frame.hits, 2));
  const InputEvent select{.type = InputEventType::kKeyDown, .key = KeyCode::kSelect};
  const auto confirmed = fixture.Build(dialog, &select, nullptr, viewport, nullptr, 2, 2);
  CHECK(!confirmed.cancelled && confirmed.confirmed);
  const auto blocked = fixture.Build(dialog, &select, &cancel, viewport, nullptr, 2, 3);
  CHECK(!blocked.cancelled && !blocked.confirmed);

  const auto narrow = [](PageBuilder& page) {
    page.Button({.id = 73,
                 .label = "Long caption",
                 .width = 14,
                 .height = 20,
                 .variant = ButtonVariant::kGhost,
                 .icon = &kIcon});
    page.SwitchItem({.id = 74,
                     .title = "Long title",
                     .subtitle = "Long subtitle",
                     .icon = &kIcon,
                     .width = 14,
                     .height = 24});
  };
  fixture.Build(narrow);
  CHECK(frame.hits.Count() == 2);
  for (std::size_t i = 0; i < frame.list.Count(); ++i) {
    const auto& cmd = frame.commands[i];
    CHECK(cmd.bounds.Intersect(cmd.clip).Right() <= 14);
  }
  return true;
}

constexpr WidgetId kRollerTestId = HashId("roller-test");
constexpr WidgetId kFlowTestId = HashId("flow-test");
constexpr const char* kTestOptions[]{"One", "Two", "Three", "Four", "Five", "Six", "Seven"};

struct KitWidgetFixture {
  FrameStorage frame;
  FocusManager focus;

  RollerResult Roller(const RollerProps& props, const GestureEvent* gesture = nullptr,
                      const InputEvent* input = nullptr, uint32_t dt_ms = 0, uint8_t modal = 0,
                      const StyleHooks* styles = nullptr) {
    frame.list.Clear();
    frame.hits.Clear();
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = kScreen,
                      .next_hits = &frame.hits,
                      .focus = &focus,
                      .input = input,
                      .gesture = gesture,
                      .dt_ms = dt_ms,
                      .styles = styles,
                      .min_z_layer = modal});
    return page.Roller(props);
  }
};

bool RollerSetterCanReplaceManagedState() {
  for (const bool replace_with_roller : {false, true}) {
    for (const bool use_coast : {false, true}) {
      FrameStorage frame;
      KitStateStore store;
      struct Model {
        KitStateStore* store;
        bool replace_with_roller;
        int selected = 2;
        int writes = 0;
      } model{&store, replace_with_roller};
      const auto getter = [](const void* data) {
        return static_cast<const Model*>(data)->selected;
      };
      const auto setter = [](void* data, const int& next) {
        auto& value = *static_cast<Model*>(data);
        value.selected = next;
        ++value.writes;
        value.store->Clear();
        if (value.replace_with_roller) {
          value.store->GetOrCreateRoller(kRollerTestId);
        }
      };
      const RollerProps props{
          .id = kRollerTestId, .options = kTestOptions, .option_count = std::size(kTestOptions),
          .selected = Binding<int>::FromCallbacks(&model, getter, setter),
          .item_height = 20, .motion = MotionMode::kEnabled};
      const auto build = [&](const GestureEvent* gesture, uint32_t dt_ms) {
        frame.list.Clear();
        PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .gesture = gesture,
                          .dt_ms = dt_ms, .kit_state = &store});
        return page.Roller(props);
      };
      CHECK(build(nullptr, 0).selected == 2);
      if (use_coast) {
        auto* state = store.FindRoller(props.id);
        CHECK(state != nullptr);
        state->active = true;
        state->visual_offset = 60.0;
      }
      const GestureEvent lower{.type = GestureType::kTap, .pos = {80, 49}};
      const auto result = build(use_coast ? nullptr : &lower, 16);
      CHECK(result.changed && result.selected == 3 && result.visual_index == 3.0 &&
            !result.dragging && model.selected == 3 && model.writes == 1);
      CHECK(store.Count() == (replace_with_roller ? 1u : 0u));
      if (replace_with_roller) {
        const auto* state = store.FindRoller(props.id);
        CHECK(state != nullptr && state->last_selected == result.selected);
      }
    }
  }
  return true;
}

bool RollerAdoptsExternalSelectionBeforeInput() {
  KitWidgetFixture fixture;
  CountedSelection binding{2};
  RollerState state;
  const RollerProps props{
      .id = kRollerTestId, .options = kTestOptions, .option_count = std::size(kTestOptions),
      .selected = binding.Bind(), .state = &state, .item_height = 20,
      .motion = MotionMode::kDisabled};
  CHECK(fixture.Roller(props).selected == 2 &&
        fixture.focus.SetFocus(props.id, fixture.frame.hits));
  const InputEvent encoder{.type = InputEventType::kEncoderDelta, .encoder_delta = 1};
  const GestureEvent lower{.type = GestureType::kTap, .pos = {80, 49}};
  binding.value = 4;
  const auto adopted = fixture.Roller(props, &lower, &encoder);
  CHECK(adopted.selected == 4 && adopted.visual_index == 4.0 && !adopted.changed &&
        binding.value == 4 && binding.writes == 0);
  CHECK(fixture.Roller(props, nullptr, &encoder).changed && binding.value == 5 &&
        binding.writes == 1);
  return true;
}

bool RollerTapCoastAndDiscreteTargets() {
  KitWidgetFixture fixture;
  CountedSelection binding{2};
  RollerState state;
  RollerProps props{.id = kRollerTestId,
                    .options = kTestOptions,
                    .option_count = std::size(kTestOptions),
                    .selected = binding.Bind(),
                    .state = &state,
                    .item_height = 20,
                    .motion = MotionMode::kEnabled};
  const GestureEvent tap_center{.type = GestureType::kTap, .pos = {80, 30}};
  const GestureEvent tap_lower{.type = GestureType::kTap, .pos = {80, 49}};
  CHECK(fixture.Roller(props, &tap_center).selected == 2 && binding.writes == 0 &&
        !state.IsActive() && fixture.focus.SetFocus(props.id, fixture.frame.hits));
  for (int i = 0; i < 10; ++i) {
    CHECK(!fixture.Roller(props, nullptr, nullptr, 16).changed && !state.IsActive());
  }
  CHECK(binding.writes == 0);
  const auto coast = [&] {
    binding.value = 2;
    state.SnapTo(2, 20);
    state.visual_offset = 83.0;
    state.velocity = 200.0f;
    state.active = true;
  };
  coast();
  const auto tapped = fixture.Roller(props, &tap_lower);
  CHECK(tapped.changed && tapped.selected == 5 && binding.writes == 1 && state.target_row == 5 &&
        state.has_target && state.velocity == 0.0f);
  coast();
  const InputEvent down{.type = InputEventType::kKeyDown, .key = KeyCode::kDown};
  const InputEvent up{.type = InputEventType::kKeyDown, .key = KeyCode::kUp};
  const InputEvent encoder{.type = InputEventType::kEncoderDelta, .encoder_delta = 2};
  CHECK(fixture.Roller(props, nullptr, &down).selected == 3 && state.target_row == 3 &&
        state.velocity == 0.0f);
  CHECK(fixture.Roller(props, nullptr, &encoder).selected == 5 && state.target_row == 5);
  coast();
  CHECK(fixture.Roller(props, nullptr, &encoder).selected == 4 && state.target_row == 4);
  CHECK(fixture.Roller(props, nullptr, &up).selected == 3);
  coast();
  state.visual_offset = 42.0;
  const auto same = fixture.Roller(props, &tap_center);
  CHECK(!same.changed && state.has_target && state.target_row == 2 && state.velocity == 0.0f);

  const int writes = binding.writes;
  binding.value = 20;
  CHECK(fixture.Roller(props).selected == 6 && state.target_row == 6);
  CHECK(!fixture.Roller(props, nullptr, &down).changed && binding.writes == writes);
  binding.value = -8;
  CHECK(fixture.Roller(props).selected == 0 && binding.writes == writes);
  props.selected = binding.Bind(false);
  CHECK(!fixture.Roller(props, &tap_lower).changed && state.target_row == 0);
  props.selected = {};
  CHECK(!fixture.Roller(props, nullptr, &down).changed && state.target_row == 0);
  return true;
}

bool RollerDragPrecisionAndCancellation() {
  KitWidgetFixture fixture;
  CountedSelection binding{90000};
  RollerState state;
  std::vector<const char*> options(100001, "Row");
  options[90001] = nullptr;
  struct Seen {
    double index = 0;
    int calls = 0;
  } seen;
  StyleHooks hooks{.user_data = &seen,
                   .draw_roller = [](Canvas&, WidgetId, const Rect&, const RollerProps&,
                                     const RollerResult& result, const Theme&, void* data) {
                     auto& seen = *static_cast<Seen*>(data);
                     seen.index = result.visual_index;
                     ++seen.calls;
                   }};
  RollerProps props{.id = kRollerTestId,
                    .options = options.data(),
                    .option_count = options.size(),
                    .selected = binding.Bind(),
                    .state = &state,
                    .item_height = 256,
                    .motion = MotionMode::kEnabled};
  const GestureEvent drag{
      .type = GestureType::kDragStart, .start_pos = {60, 100}, .pos = {60, 99}, .delta = {0, -1}};
  auto move = drag;
  move.type = GestureType::kDragMove;
  const auto initial = fixture.Roller(props, nullptr, nullptr, 0, 0, &hooks);
  CHECK(initial.visual_index == 90000.0 && state.last_option_count == 100000 && seen.calls == 1);
  const auto started = fixture.Roller(props, &drag, nullptr, 0, 0, &hooks);
  CHECK(started.dragging && seen.index - initial.visual_index == 1.0 / 256.0);
  CHECK(fixture.Roller(props, &move).visual_index == started.visual_index);
  CHECK(!fixture.Roller(props, nullptr, nullptr, 1, 1).dragging && !state.IsActive() &&
        state.visual_offset == 90000.0 * 256.0);
  auto release = move;
  release.type = GestureType::kDragEnd;
  CHECK(!fixture.Roller(props, &release, nullptr, 20).changed && binding.writes == 0);
  fixture.Roller(props, &drag);
  binding.value = 90002;
  CHECK(!fixture.Roller(props, &move).dragging && state.target_row == 90002 && binding.writes == 0);
  props.item_height = 30;
  CHECK(fixture.Roller(props).visual_index == 90002 && !state.IsActive());
  props.loop = true;
  props.option_count = 6;
  CHECK(fixture.Roller(props).visual_index == 2 && !state.IsActive() && state.last_loop);
  props.enabled = false;
  CHECK(!fixture.Roller(props, &drag).dragging && binding.writes == 0);
  props.enabled = true;
  props.options = nullptr;
  CHECK(fixture.Roller(props).visual_index == 0 && fixture.frame.list.Count() == 0);
  props.options = options.data();
  props.option_count = 0;
  CHECK(fixture.Roller(props).selected == 0 && fixture.frame.list.Count() == 0);
  props.option_count = 1;
  props.visible_rows = 1;
  props.item_height = 8;
  CHECK(fixture.Roller(props).selected == 0 &&
        fixture.frame.hits.FindById(props.id)->bounds.height == 34);
  props.visible_rows = 5;
  props.item_height = 20;
  fixture.Roller(props);
  CHECK(fixture.frame.list.Count() >= 7);
  return true;
}

bool RollerWrapsAndRebases() {
  KitWidgetFixture fixture;
  CountedSelection binding{6};
  RollerState state;
  std::vector<const char*> many(100000, "R");
  RollerProps props{.id = kRollerTestId,
                    .options = kTestOptions,
                    .option_count = std::size(kTestOptions),
                    .selected = binding.Bind(),
                    .state = &state,
                    .item_height = 20,
                    .loop = true,
                    .motion = MotionMode::kEnabled};
  fixture.Roller(props);
  CHECK(fixture.focus.SetFocus(props.id, fixture.frame.hits));
  binding.value = 0;
  CHECK(fixture.Roller(props).visual_index == 6 && state.target_row == 7 && binding.writes == 0);
  const auto at_seam = fixture.Roller(props, nullptr, nullptr, 16);
  CHECK(at_seam.visual_index > 6 && at_seam.visual_index < 7 && !at_seam.changed);
  for (int i = 0; i < 200; ++i) {
    fixture.Roller(props, nullptr, nullptr, 16);
  }
  CHECK(!state.IsActive() && state.visual_offset == 0 && state.target_row == 0);
  props.options = many.data();
  props.option_count = many.size();
  fixture.Roller(props);
  const InputEvent rotation{.type = InputEventType::kEncoderDelta, .encoder_delta = 32767};
  for (int i = 1; i <= 65540; ++i) {
    const auto result = fixture.Roller(props, nullptr, &rotation);
    const int expected = static_cast<int>((i * int64_t{32767}) % 100000);
    CHECK(result.selected == expected && state.target_row % 100000 == expected &&
          state.visual_offset == state.drag_start_offset);
  }
  CHECK(state.target_row >= 0 && state.target_row <= 100000 && state.IsActive());
  return true;
}

bool RollerScrollOwnershipAndClipping() {
  constexpr auto kScrollId = HashId("roller-parent");
  const GestureEvent move{
      .type = GestureType::kDragStart, .start_pos = {20, 10}, .pos = {20, 3}, .delta = {0, -7}};
  for (const auto axis : {Axis::kVertical, Axis::kHorizontal}) {
    for (const bool parent_state : {false, true}) {
      for (const bool clipped : {false, true}) {
        FrameStorage frame;
        RollerState state;
        PageBuilder page({.canvas = &frame.canvas,
                          .viewport = kScreen,
                          .state_store = parent_state ? &frame.state : nullptr,
                          .next_hits = &frame.hits,
                          .gesture = &move});
        RollerResult result;
        page.ScrollView({.id = kScrollId, .axis = axis, .gap = 0, .width = 60, .height = 40}, [&] {
          if (clipped) {
            page.Spacer(80);
          }
          result = page.Roller({.id = kRollerTestId,
                                .options = kTestOptions,
                                .option_count = std::size(kTestOptions),
                                .state = &state,
                                .width = 50});
        });
        CHECK(result.dragging == (!clipped && (!parent_state || axis == Axis::kHorizontal)));
      }
    }
  }
  FrameStorage frame;
  WidgetStateSlot slot{};
  UiStateStore full(&slot, 1);
  CHECK(full.GetOrCreate(HashId("occupied")) != nullptr);
  KitStateStore kit;
  PageBuilder page({.canvas = &frame.canvas,
                    .viewport = kScreen,
                    .state_store = &full,
                    .gesture = &move,
                    .kit_state = &kit});
  page.ScrollView({.id = kScrollId, .width = 60, .height = 40}, [&] {
    page.Roller({.id = kRollerTestId,
                 .options = kTestOptions,
                 .option_count = std::size(kTestOptions),
                 .width = 50});
  });
  CHECK(kit.FindRoller(kRollerTestId) != nullptr && kit.FindRoller(kRollerTestId)->dragging &&
        page.Diagnostics().dropped_slots == 1);
  return true;
}

bool KitWidgetStatePriorityAndStyles() {
  FrameStorage frame;
  KitCountingAllocator allocator;
  KitStateStore store(&allocator);
  RollerState external_roller;
  NumberFlowState external_flow;
  struct Seen {
    const NumberFlowState* flow = nullptr;
    int number_calls = 0;
    int roller_calls = 0;
  } seen;
  const StyleHooks hooks{
      .user_data = &seen,
      .draw_roller = [](Canvas&, WidgetId, const Rect&, const RollerProps&, const RollerResult&,
                        const Theme&, void* data) { ++static_cast<Seen*>(data)->roller_calls; },
      .draw_number_flow =
          [](Canvas&, WidgetId, const Rect&, const NumberFlowProps&, const NumberFlowState* state,
             const Theme&, void* data) {
            auto& seen = *static_cast<Seen*>(data);
            seen.flow = state;
            ++seen.number_calls;
          }};
  RollerProps roller{
      .id = kRollerTestId, .options = kTestOptions, .option_count = std::size(kTestOptions)};
  NumberFlowProps flow{.id = kFlowTestId, .value = 10};
  const auto draw = [&](KitStateStore* kit, RollerState* r, NumberFlowState* n) {
    PageBuilder page(
        {.canvas = &frame.canvas, .viewport = kScreen, .styles = &hooks, .kit_state = kit});
    roller.state = r;
    flow.state = n;
    page.Roller(roller);
    page.NumberFlow(flow);
    return page.Diagnostics().dropped_slots;
  };
  allocator.budget = 0;
  CHECK(draw(&store, &external_roller, &external_flow) == 0 && seen.flow == &external_flow &&
        store.Count() == 0 && external_roller.initialized && external_flow.initialized);
  CHECK(draw(&store, nullptr, nullptr) == 2 && seen.flow == nullptr && store.Count() == 0);
  CHECK(draw(nullptr, nullptr, nullptr) == 0 && seen.flow == nullptr && seen.number_calls == 3 &&
        seen.roller_calls == 3);
  allocator.budget = -1;
  CHECK(draw(&store, nullptr, nullptr) == 0 && seen.flow == store.FindNumberFlow(flow.id) &&
        store.FindRoller(roller.id) != nullptr && store.Count() == 2);
  return true;
}

NumberFlowResult DrawFlow(FrameStorage& frame, const NumberFlowProps& props, uint32_t dt_ms = 0) {
  frame.list.Clear();
  PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .dt_ms = dt_ms});
  return page.NumberFlow(props);
}

bool NumberFlowFormattingAndNonFinite() {
  const auto text_is = [](const DisplayList& list, uint32_t slot, std::string_view expected) {
    const auto* cmd = list.FindById(SubDrawId(kFlowTestId, slot));
    return cmd != nullptr && cmd->type == CmdType::kText && cmd->payload.text.text == expected;
  };
  FrameStorage frame;
  NumberFlowState state;
  NumberFlowProps props{.id = kFlowTestId,
                        .value = -1234.56,
                        .precision = 2,
                        .min_integer_digits = 6,
                        .show_plus_sign = true,
                        .thousands_separator = true,
                        .prefix = "P",
                        .suffix = "S",
                        .role = TextRole::kBody,
                        .state = &state};
  CHECK(!DrawFlow(frame, props).animating && text_is(frame.list, 0, "P") &&
        text_is(frame.list, 1, "-") && text_is(frame.list, 2, ".") && text_is(frame.list, 3, "S") &&
        text_is(frame.list, 10, ",") && text_is(frame.list, 110, "0") &&
        text_is(frame.list, 106, "1") && text_is(frame.list, 100, "4") &&
        text_is(frame.list, 200, "5") && text_is(frame.list, 202, "6"));
  props.value = 9.1;
  DrawFlow(frame, props);
  CHECK(text_is(frame.list, 1, "+"));
  props.value = -0.0;
  DrawFlow(frame, props);
  CHECK(frame.list.FindById(SubDrawId(kFlowTestId, 1)) == nullptr && !state.last_negative);
  props.precision = 0;
  props.min_integer_digits = 1;
  props.value = 4503599627370497.0;
  DrawFlow(frame, props);
  CHECK(state.active_int_digits == 16 && text_is(frame.list, 100, "7"));
  props.motion = MotionMode::kEnabled;
  props.value = 95;
  CHECK(DrawFlow(frame, props, 4).animating);
  for (const double value :
       {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity()}) {
    props.value = value;
    CHECK(!DrawFlow(frame, props, 4).animating && !state.IsActive() && !state.last_valid &&
          text_is(frame.list, 0, "P") && text_is(frame.list, 4, "--") &&
          text_is(frame.list, 3, "S"));
  }
  props.value = 20;
  CHECK(!DrawFlow(frame, props, 4).animating && state.last_valid);
  props.precision = 9;
  props.min_integer_digits = 255;
  DrawFlow(frame, props);
  CHECK(state.active_frac_digits == 6 && state.active_int_digits == 20);
  return true;
}

bool NumberFlowImmediateRevealMatchesBaseline() {
  constexpr Rect kViewport{0, 0, 60, 32};
  constexpr WidgetId kScroll = 100;
  constexpr WidgetId kFlow = 101;
  constexpr WidgetId kButton = 102;
  struct ExpectedFrame {
    double value;
    int width;
    int offset;
    uint8_t precision = 0;
    bool animating = true;
  };
  constexpr ExpectedFrame kFrames[] = {
      {1, 10, 0, 0, false}, {123456789, 44, 16}, {123456789, 75, 47}, {1, 79, 51},
      {1, 74, 46}, {1, 72, 44}, {1, 66, 38}, {1, 41, 13}, {1, 21, 0}, {1, 13, 0},
      {1, 10, 0}, {std::numeric_limits<double>::infinity(), 22, 0, 0, false},
      {1, 80, 52, 6, false},
  };
  for (const bool use_store : {false, true}) {
    FrameStorage frame;
    FocusManager focus;
    NumberFlowState flow;
    KitStateStore store;
    int last_offset = 0;
    for (const auto& expected : kFrames) {
      frame.hits.Clear();
      frame.list.Clear();
      const auto* scroll = frame.state.Find(kScroll);
      const float offset_before = scroll == nullptr ? 0 : scroll->scroll.offset;
      PageBuilder page({.canvas = &frame.canvas, .viewport = kViewport, .state_store = &frame.state,
                        .next_hits = &frame.hits, .focus = &focus, .dt_ms = 80,
                        .kit_state = use_store ? &store : nullptr});
      std::array<NumberFlowResult, 2> passes{};
      int count = 0;
      page.ScrollView({.id = kScroll, .axis = Axis::kHorizontal, .gap = 0,
                       .show_scrollbar = false, .immediate_focus_reveal = true}, [&] {
        const auto result = page.NumberFlow({.id = kFlow, .value = expected.value,
                                             .precision = expected.precision,
                                             .state = use_store ? nullptr : &flow,
                                             .motion = MotionMode::kEnabled});
        if (count < static_cast<int>(passes.size())) {
          passes[count] = result;
        }
        ++count;
        page.Button({.id = kButton, .label = "OK", .width = 32, .height = 26});
      });
      const float offset_after = frame.state.Find(kScroll)->scroll.offset;
      CHECK(offset_before == last_offset && offset_after == expected.offset);
      const auto* hit = frame.hits.FindById(kButton);
      CHECK(hit != nullptr && SameRect(hit->bounds, {
          static_cast<int16_t>(expected.width - expected.offset), 0, 32, 26}));
      CHECK(kViewport.Contains(hit->bounds));
      if (&expected == kFrames) {
        CHECK(count == 1 && focus.SetFocus(kButton, frame.hits));
      } else {
        CHECK(count == 2);
        CHECK(passes[0].rect.width == passes[1].rect.width &&
              passes[0].rect.height == passes[1].rect.height);
        CHECK(passes[0].rect.x - passes[1].rect.x == offset_after - offset_before &&
              passes[0].rect.y == passes[1].rect.y);
      }
      for (int i = 0; i < count; ++i) {
        const auto offset = i == 0 ? last_offset : expected.offset;
        CHECK(SameRect(passes[i].rect, {static_cast<int16_t>(-offset), 0,
                                       static_cast<int16_t>(expected.width), 18}));
        CHECK(passes[i].animating == expected.animating);
      }
      last_offset = expected.offset;
    }
  }
  return true;
}

struct ValueRewritingState {
  NumberFlowProps* props = nullptr;
  ~ValueRewritingState() {
    if (props != nullptr) {
      props->value = 12345;
    }
  }
};

bool NumberFlowReadsPropsAfterReplacingState() {
  constexpr KitStateOps kRewriteOps{
      .type_tag = HashId("test::ValueRewritingState"),
      .size = sizeof(ValueRewritingState),
      .alignment = alignof(ValueRewritingState),
      .construct = [](void* mem) { new (mem) ValueRewritingState{}; },
      .destroy = [](void* mem) { static_cast<ValueRewritingState*>(mem)->~ValueRewritingState(); },
  };
  FrameStorage frame;
  KitStateStore store;
  NumberFlowProps props{.id = kFlowTestId, .value = 1};
  auto* previous = store.GetOrCreate<ValueRewritingState>(props.id, kRewriteOps);
  CHECK(previous != nullptr);
  previous->props = &props;
  PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .kit_state = &store});
  NumberFlowResult result{};
  page.HStack({}, [&] { result = page.NumberFlow(props); });
  const auto* state = store.FindNumberFlow(props.id);
  CHECK(state != nullptr && state->last_value == 12345 && state->active_int_digits == 5);
  CHECK(frame.list.Count() == 5);
  for (std::size_t i = 0; i < frame.list.Count(); ++i) {
    const auto& text = frame.list.Data()[i].payload.text;
    CHECK(text.text_len == 1 && text.text[0] == "12345"[i]);
  }
  const auto& last = frame.list.Data()[4].bounds;
  CHECK(last.x + last.width <= result.rect.x + result.rect.width);
  return true;
}

bool NumberFlowDrawHookCanClearManagedState() {
  FrameStorage frame;
  KitStateStore store;
  struct HookData {
    KitStateStore* store;
    bool was_animating = false;
  } hook{&store};
  const StyleHooks styles{
      .user_data = &hook,
      .draw_number_flow =
          [](Canvas&, WidgetId, const Rect&, const NumberFlowProps&, const NumberFlowState* state,
             const Theme&, void* data) {
            auto& value = *static_cast<HookData*>(data);
            value.was_animating = state != nullptr && state->active;
            value.store->Clear();
          },
  };
  NumberFlowProps props{.id = kFlowTestId, .value = 1, .motion = MotionMode::kEnabled};
  PageBuilder initial({.viewport = kScreen, .kit_state = &store});
  CHECK(!initial.NumberFlow(props).animating && store.Count() == 1);
  props.value = 2;
  PageBuilder animated({.canvas = &frame.canvas, .viewport = kScreen,
                        .dt_ms = 16, .styles = &styles, .kit_state = &store});
  const auto result = animated.NumberFlow(props);
  CHECK(result.animating && hook.was_animating && store.Count() == 0);
  return true;
}

bool NumberFlowSnapshotMatchesMotionDisabledStore() {
  FrameStorage snapshot;
  FrameStorage retained;
  KitStateStore store;
  NumberFlowProps props{.id = kFlowTestId,
                        .precision = 2,
                        .min_integer_digits = 5,
                        .show_plus_sign = true,
                        .thousands_separator = true,
                        .prefix = "P",
                        .suffix = "S",
                        .role = TextRole::kBody,
                        .color_override = {88, 155, 215, 171},
                        .use_color_override = true,
                        .width = 105};
  for (const auto align : {TextAlign::kLeft, TextAlign::kCenter, TextAlign::kRight}) {
    props.align = align;
    for (const auto value : {-1234.56, 9.1, -0.0, std::numeric_limits<double>::infinity()}) {
      props.value = value;
      props.motion = MotionMode::kEnabled;
      const auto actual = DrawFlow(snapshot, props, 16);
      retained.list.Clear();
      PageBuilder page({.canvas = &retained.canvas, .viewport = kScreen, .dt_ms = 16,
                        .kit_state = &store});
      props.motion = MotionMode::kDisabled;
      const auto expected = page.NumberFlow(props);
      CHECK(!actual.animating && !expected.animating && SameRect(actual.rect, expected.rect));
      CHECK(snapshot.list.Count() == retained.list.Count() && snapshot.list.Count() > 0);
      for (std::size_t i = 0; i < snapshot.list.Count(); ++i) {
        const auto& cmd = snapshot.commands[i];
        const auto& other = retained.commands[i];
        CHECK(cmd.id == other.id && DrawCmdContentEquals(cmd, other));
      }

      std::vector<uint32_t> pixels(kScreen.Area()), reference(kScreen.Area());
      const auto target = Surface::FromArgb8888(pixels.data(), kScreen.width, kScreen.height,
                                                kScreen.width);
      const auto other = Surface::FromArgb8888(reference.data(), kScreen.width, kScreen.height,
                                               kScreen.width);
      SoftwareRasterizer rasterizer;
      CHECK(RenderToSurface(rasterizer, target, snapshot.list) == RenderStatus::kOk);
      CHECK(RenderToSurface(rasterizer, other, retained.list) == RenderStatus::kOk);
      CHECK(pixels == reference);
    }
  }
  return true;
}

bool NumberFlowStaggerAndDigitTransitions() {
  FrameStorage frame;
  NumberFlowState state;
  NumberFlowProps props{.id = kFlowTestId,
                        .value = 100,
                        .prefix = "P",
                        .role = TextRole::kBody,
                        .state = &state,
                        .motion = MotionMode::kEnabled};
  DrawFlow(frame, props);
  props.value = 200;
  CHECK(DrawFlow(frame, props, 16).animating && !state.int_slots[2].has_pending &&
        state.int_slots[2].roll.value > 1.0f && !state.int_slots[0].IsActive());
  props.stagger_ms = 0;
  props.value = 311;
  CHECK(DrawFlow(frame, props, 16).animating && state.int_slots[0].roll.value > 0 &&
        state.int_slots[1].roll.value > 0 && !state.int_slots[1].has_pending);
  props.stagger_ms = 25;
  props.value = 9;
  state.SnapTo(9);
  DrawFlow(frame, props);
  props.value = 10;
  CHECK(DrawFlow(frame, props, 12).animating && state.int_slots[1].present &&
        state.int_slots[1].has_pending && state.int_slots[1].delay_remaining_ms == 13 &&
        state.int_slots[0].roll.value > 9);
  DrawFlow(frame, props, 250);
  props.value = 9;
  const auto retreat = DrawFlow(frame, props, 16);
  CHECK(retreat.animating && state.int_slots[1].exiting && state.int_slots[1].present);
  const auto* prefix = frame.list.FindById(SubDrawId(kFlowTestId, 0));
  const auto* leaving = frame.list.FindById(SubDrawId(kFlowTestId, 102));
  CHECK(prefix != nullptr && leaving != nullptr && prefix->bounds.x >= retreat.rect.x &&
        prefix->clip.Right() <= leaving->clip.x);
  const float opacity = state.int_slots[1].opacity.value;
  props.value = 10;
  CHECK(DrawFlow(frame, props).animating && !state.int_slots[1].exiting &&
        state.int_slots[1].present && state.int_slots[1].opacity.value == opacity &&
        state.int_slots[1].opacity.target == 1.0f);

  props.value = 7;
  state.SnapTo(7);
  DrawFlow(frame, props);
  props.min_integer_digits = 3;
  CHECK(DrawFlow(frame, props, 16).animating && state.active_int_digits == 3 &&
        state.int_slots[1].present && state.int_slots[2].present &&
        state.content_width.target > state.content_width.value);
  for (int i = 0; i < 100; ++i) {
    DrawFlow(frame, props, 16);
  }
  props.min_integer_digits = 1;
  CHECK(DrawFlow(frame, props, 16).animating && state.int_slots[1].exiting &&
        state.int_slots[2].exiting);
  for (int i = 0; i < 100; ++i) {
    DrawFlow(frame, props, 16);
  }
  CHECK(!state.IsActive() && !state.int_slots[1].present && !state.int_slots[2].present);
  return true;
}

bool NumberFlowRollCrossfadeCanBeDisabled() {
  FrameStorage frame;
  NumberFlowState state;
  constexpr Color kInk = Color::FromHex(0x38a47a, 176);
  NumberFlowProps props{.id = kFlowTestId,
                        .value = 8,
                        .role = TextRole::kBody,
                        .color_override = kInk,
                        .use_color_override = true,
                        .stagger_ms = 0,
                        .state = &state,
                        .motion = MotionMode::kEnabled};
  const auto command = [&](uint32_t slot) {
    return frame.list.FindById(SubDrawId(props.id, slot));
  };
  CHECK(props.roll_crossfade && !DrawFlow(frame, props).animating);
  CHECK(command(100) != nullptr && SameColor(command(100)->color, kInk) && command(101) == nullptr);
  auto& roll = state.int_slots[0].roll;
  roll.value = 8.5f;
  roll.SetTarget(9.0f);
  CHECK(DrawFlow(frame, props).animating && command(100) && command(101));
  const DrawCmd outgoing = *command(100);
  const DrawCmd incoming = *command(101);
  CHECK(outgoing.color.a == 119 && incoming.color.a == 119);
  props.roll_crossfade = false;
  CHECK(DrawFlow(frame, props).animating && command(100) && command(101));
  CHECK(SameColor(command(100)->color, kInk) && SameColor(command(101)->color, kInk));
  CHECK(SameRect(command(100)->bounds, outgoing.bounds) &&
        SameRect(command(101)->bounds, incoming.bounds));

  props.value = 9;
  state.SnapTo(props.value);
  CHECK(!DrawFlow(frame, props).animating);
  props.value = 10;
  CHECK(DrawFlow(frame, props, 48).animating);
  const auto& tens = state.int_slots[1];
  const auto check_fade = [&] {
    CHECK(tens.opacity.value > 0.0f && tens.opacity.value < 1.0f);
    const auto expected = static_cast<uint8_t>(std::lround(kInk.a * tens.opacity.value));
    CHECK(expected > 0 && expected < kInk.a);
    CHECK(command(102) != nullptr && command(102)->color.a == expected);
    CHECK(command(103) == nullptr || command(103)->color.a == expected);
    return true;
  };
  CHECK(tens.present && !tens.exiting && check_fade());
  for (int i = 0; i < 100 && state.IsActive(); ++i) {
    DrawFlow(frame, props, 16);
  }
  CHECK(!state.IsActive() && tens.opacity.value == 1.0f);
  props.value = 9;
  CHECK(DrawFlow(frame, props, 48).animating && tens.exiting && check_fade());
  return true;
}

bool NumberFlowRetargetKeepsSuffixAndFadeContinuous() {
  FrameStorage frame;
  NumberFlowState state;
  NumberFlowProps props{.id = kFlowTestId,
                        .value = 9,
                        .suffix = " dB",
                        .role = TextRole::kBody,
                        .align = TextAlign::kRight,
                        .state = &state,
                        .width = 120,
                        .motion = MotionMode::kEnabled};
  const auto suffix = [&] { return frame.list.FindById(SubDrawId(kFlowTestId, 3)); };
  DrawFlow(frame, props);
  CHECK(suffix() != nullptr);
  const auto suffix_bounds = suffix()->bounds;
  const auto suffix_clip = suffix()->clip;
  const auto anchored = [&] {
    return suffix() != nullptr && SameRect(suffix()->bounds, suffix_bounds) &&
           SameRect(suffix()->clip, suffix_clip);
  };

  auto& tens = state.int_slots[1];
  props.value = 10;
  CHECK(DrawFlow(frame, props, 16).animating && anchored());
  CHECK(tens.has_pending && tens.opacity.value == 0.0f &&
        frame.list.FindById(SubDrawId(kFlowTestId, 102)) == nullptr);
  DrawFlow(frame, props, 9);
  CHECK(!tens.has_pending && tens.opacity.value == 0.0f && anchored());
  DrawFlow(frame, props, 45);
  CHECK(tens.opacity.value > 0.0f && tens.opacity.velocity > 0.0f && anchored());

  float previous = tens.opacity.value;
  props.value = 9;
  DrawFlow(frame, props, 16);
  CHECK(tens.exiting && tens.opacity.value < previous && anchored());
  previous = tens.opacity.value;
  props.value = 10;
  DrawFlow(frame, props, 16);
  CHECK(!tens.exiting && tens.opacity.value > previous && anchored());
  props.spring.damping = 1.0f;
  props.value = 9;
  for (int i = 0; i < 80; ++i) {
    previous = tens.opacity.value;
    DrawFlow(frame, props, 16);
    CHECK(tens.opacity.value <= previous && anchored());
  }
  CHECK(!tens.present);
  return true;
}

bool NumberFlowShrinkingKeepsTrailingTextAndMovesSignSmoothly() {
  FrameStorage frame;
  NumberFlowState state;
  NumberFlowProps props{.id = kFlowTestId,
                        .value = 10.0,
                        .precision = 1,
                        .show_plus_sign = true,
                        .prefix = "G",
                        .suffix = " dB",
                        .align = TextAlign::kRight,
                        .state = &state,
                        .width = 120,
                        .motion = MotionMode::kEnabled};
  const auto command = [&](uint32_t slot) { return frame.list.FindById(SubDrawId(props.id, slot)); };
  DrawFlow(frame, props);
  CHECK(command(0) && command(1) && command(2) && command(3));
  const int start_sign = command(1)->payload.text.origin.x;
  const int prefix_to_sign = start_sign - command(0)->payload.text.origin.x;
  const auto decimal = command(2)->bounds;
  const auto suffix = command(3)->bounds;
  int previous_sign = start_sign;
  props.value = 9.9;
  for (int i = 0; i < 180; ++i) {
    DrawFlow(frame, props, 16);
    CHECK(command(0) && command(1) && command(2) && command(3));
    const int sign = command(1)->payload.text.origin.x;
    CHECK(sign >= previous_sign && sign - previous_sign <= 2);
    CHECK(sign - command(0)->payload.text.origin.x == prefix_to_sign);
    CHECK(SameRect(command(2)->bounds, decimal) && SameRect(command(3)->bounds, suffix));
    previous_sign = sign;
  }
  CHECK(previous_sign > start_sign && !state.IsActive());
  return true;
}

bool NumberFlowMonotonicAndQuiescent() {
  FrameStorage frame;
  NumberFlowState state;
  NumberFlowProps props{.id = kFlowTestId,
                        .value = 8,
                        .direction = NumberFlowDirection::kUp,
                        .stagger_ms = 0,
                        .state = &state,
                        .motion = MotionMode::kEnabled};
  DrawFlow(frame, props);
  auto& roll = state.int_slots[0].roll;
  roll.value = 9.4f;
  roll.velocity = -3.0f;
  props.value = 9;
  CHECK(DrawFlow(frame, props, 1).animating && roll.target == 19 && roll.value >= 9.4f &&
        roll.velocity >= 0);
  for (int i = 0; i < 200 && state.IsActive(); ++i) {
    const float previous = roll.value;
    DrawFlow(frame, props, 16);
    CHECK(!roll.active || (roll.value >= previous && roll.value <= 19));
  }
  CHECK(!state.IsActive() && roll.value == 9 && roll.target == 9);
  props.spring.damping = 1;
  props.value = 8;
  props.direction = NumberFlowDirection::kDown;
  DrawFlow(frame, props, 80);
  const float previous = roll.value;
  DrawFlow(frame, props, 261);
  CHECK(roll.value <= previous && roll.value >= 8);
  props.direction = NumberFlowDirection::kUp;
  props.value = 9;
  DrawFlow(frame, props, 80);
  const float upward = roll.value;
  DrawFlow(frame, props, 261);
  CHECK(roll.value >= upward && roll.value <= 9);

  props.spring.damping = 24;
  props.role = TextRole::kBody;
  std::string long_prefix(2728, 'A');
  props.prefix = long_prefix.c_str();
  props.value = 7;
  props.show_plus_sign = true;
  state.SnapTo(7);
  DrawFlow(frame, props);
  CHECK(state.content_width.target == 16377);
  state.content_width.SnapTo(16367);
  for (int i = 0; i < 5000 && (i == 0 || state.IsActive()); ++i) {
    DrawFlow(frame, props, 1);
  }
  CHECK(!state.IsActive() && state.content_width.value == 16377);
  props.prefix = nullptr;

  class Backend final : public IDisplayBackend {
   public:
    DisplayCaps Caps() const override { return {.width = kScreen.width, .height = kScreen.height}; }
    void Present(const Rect&, const Surface&) override {}
  } backend;
  SoftwareRasterizer rasterizer;
  std::array<uint16_t, kScreen.Area()> pixels{};
  std::array<DrawCmd, 96> history{};
  Compositor compositor(
      backend, rasterizer,
      {.primary_surface = {pixels.data(), kScreen.width, kScreen.height, kScreen.width},
       .prev_cmd_storage = history.data(),
       .prev_cmd_capacity = history.size()});
  state.SnapTo(7);
  DrawFlow(frame, props);
  CHECK(compositor.RenderFrame(frame.list).status == RenderStatus::kOk);
  for (int i = 0; i < 4; ++i) {
    CHECK(!DrawFlow(frame, props, 16).animating && !state.IsActive());
    const auto stats = compositor.RenderFrame(frame.list);
    CHECK(stats.status == RenderStatus::kIdle && stats.dirty_pixels == 0);
  }
  return true;
}

#if MCUI_RENDER_TTF
bool StepperAutoFormattedTextLivesThroughReplay() {
  const auto& bytes = mcui::examples::kMediaFont;
  TtfFont font;
  CHECK(font.Init(bytes, sizeof(bytes), 1));
  const Theme theme{.body_ttf = &font};
  constexpr WidgetId kId = HashId("stepper-formatted-text");
  constexpr std::string_view kExpected = "12.5";
  FrameStorage frame;
  float value = 12.5f;
  const auto build = [&](FrameArena* arena) {
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = kScreen,
                      .theme = &theme,
                      .frame_arena = arena});
    page.Stepper({.id = kId, .value = Binding<float>::FromPointer(&value)});
    return page.Diagnostics().dropped_cmds;
  };
  std::array<TtfGlyphSlot, 8> glyphs{};
  std::array<uint8_t, 8 * 32 * 32> atlas{};
  std::array<uint8_t, 24 * 1024> scratch{};
  TtfGlyphCache cache(glyphs.data(), glyphs.size(), atlas.data(), atlas.size(), 32, 32);
  SoftwareRasterizer rasterizer;
  rasterizer.SetTtfCache(&cache, {scratch.data(), scratch.size()});
  std::array<uint16_t, kScreen.Area()> pixels{};
  const Surface target{pixels.data(), kScreen.width, kScreen.height, kScreen.width};
  const auto replay_value = [&](const DrawCmd& cmd) {
    DrawCmd storage{};
    DisplayList readout(&storage, 1);
    return readout.Push(cmd) && RenderToSurface(rasterizer, target, readout) == RenderStatus::kOk &&
           std::any_of(pixels.begin(), pixels.end(), [](uint16_t pixel) { return pixel != 0; });
  };

  CHECK(build(nullptr) == 0);
  const auto* cmd = frame.list.FindById(SubDrawId(kId, 2));
  CHECK(cmd != nullptr && cmd->type == CmdType::kText && !cmd->payload.text.is_external);
  CHECK(std::string_view(cmd->payload.text.text, cmd->payload.text.text_len) == kExpected);
  CHECK(replay_value(*cmd));

  std::array<char, 32> storage{};
  FrameArena arena(storage.data(), storage.size());
  CHECK(build(&arena) == 0 && frame.canvas.GetFrameArena() == nullptr);
  cmd = frame.list.FindById(SubDrawId(kId, 2));
  CHECK(cmd != nullptr && cmd->type == CmdType::kTtfText);
  const auto& text = cmd->payload.ttf_text;
  const auto used = storage.begin() + arena.UsedBytes();
  const auto stored = std::find_if(storage.begin(), used,
                                   [&](const char& byte) { return &byte == text.utf8; });
  CHECK(stored != used && text.text_len <= static_cast<std::size_t>(used - stored));
  CHECK(std::string_view(text.utf8, text.text_len) == kExpected);
  CHECK(replay_value(*cmd));
  return true;
}

bool KitWidgetsTtfReplayAfterBuild() {
  TtfFont font;
  const auto& bytes = mcui::examples::kMediaFont;
  CHECK(font.Init(bytes, sizeof(bytes), 1));
  static constexpr char kOption[] = "A";
  static constexpr char kPrefix[] = "A";
  static constexpr char kSuffix[] = "B";
  static constexpr const char* kOptions[]{kOption};
  FrameStorage frame;
  const auto build = [&] {
    Theme theme = DefaultDarkTheme();
    theme.body_ttf = &font;
    theme.title_ttf = &font;
    NumberFlowState state;
    PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .theme = &theme});
    page.Roller({.id = kRollerTestId, .options = kOptions, .option_count = 1, .visible_rows = 1});
    page.NumberFlow({.id = kFlowTestId,
                     .value = 1234.5,
                     .precision = 1,
                     .show_plus_sign = true,
                     .thousands_separator = true,
                     .prefix = kPrefix,
                     .suffix = kSuffix,
                     .state = &state});
    return page.Diagnostics().dropped_cmds;
  };
  CHECK(build() == 0);
  const auto* roller = frame.list.FindById(SubDrawId(kRollerTestId, 4));
  CHECK(roller != nullptr && roller->type == CmdType::kTtfText &&
        roller->payload.ttf_text.utf8 == kOption);
  const auto* prefix = frame.list.FindById(SubDrawId(kFlowTestId, 0));
  const auto* suffix = frame.list.FindById(SubDrawId(kFlowTestId, 3));
  CHECK(prefix != nullptr && suffix != nullptr && prefix->payload.ttf_text.utf8 == kPrefix &&
        suffix->payload.ttf_text.utf8 == kSuffix);
  const std::array<uint32_t, 8> slots{1, 2, 10, 100, 102, 104, 106, 200};
  const std::array<std::string_view, 8> values{"+", ".", ",", "4", "3", "2", "1", "5"};
  for (std::size_t i = 0; i < slots.size(); ++i) {
    const auto* cmd = frame.list.FindById(SubDrawId(kFlowTestId, slots[i]));
    CHECK(cmd != nullptr && cmd->type == CmdType::kTtfText &&
          std::string_view(cmd->payload.ttf_text.utf8, cmd->payload.ttf_text.text_len) ==
              values[i]);
  }

  std::array<TtfGlyphSlot, 64> glyphs{};
  std::array<uint8_t, 64 * 32 * 32> atlas{};
  std::array<uint8_t, 24 * 1024> scratch{};
  TtfGlyphCache cache(glyphs.data(), glyphs.size(), atlas.data(), atlas.size(), 32, 32);
  SoftwareRasterizer rasterizer;
  rasterizer.SetTtfCache(&cache, {scratch.data(), scratch.size()});
  std::array<uint16_t, kScreen.Area()> image{}, backgrounds{};
  const Surface target{image.data(), kScreen.width, kScreen.height, kScreen.width};
  const Surface base{backgrounds.data(), kScreen.width, kScreen.height, kScreen.width};
  DrawCmd backing_commands[8]{};
  DisplayList backing(backing_commands, std::size(backing_commands));
  for (std::size_t i = 0; i < frame.list.Count(); ++i) {
    const auto& cmd = frame.commands[i];
    if (cmd.type != CmdType::kTtfText) {
      CHECK(backing.Push(cmd));
    }
  }
  CHECK(RenderToSurface(rasterizer, base, backing) == RenderStatus::kOk);
  CHECK(RenderToSurface(rasterizer, target, frame.list) == RenderStatus::kOk);
  for (const auto* cmd :
       {roller, prefix, suffix, frame.list.FindById(SubDrawId(kFlowTestId, 100))}) {
    const auto rect = cmd->bounds.Intersect(cmd->clip).Intersect(kScreen);
    int changed = 0;
    for (int y = rect.y; y < rect.Bottom(); ++y) {
      for (int x = rect.x; x < rect.Right(); ++x) {
        const int index = y * kScreen.width + x;
        changed += image[index] != backgrounds[index];
      }
    }
    CHECK(changed > 0);
  }
  return true;
}
#endif

}

bool RunTests() {
#if MCUI_RENDER_TTF
  if (!KitWidgetsTtfReplayAfterBuild() || !StepperAutoFormattedTextLivesThroughReplay()) {
    return false;
  }
#endif
  return ExpandedButtonsDividersAndInfoRows() &&
         SelectionRowsHonorBindingsAndWholeRowActivation() &&
         ExpandedRangeControlsReportStoredValue() && StepperFormatsValuesWithoutTrailingZeros() &&
         BadgeAndPageIndicatorHaveStableVisuals() && ExpandedHooksSkipFocusRevealMeasurement() &&
         HeaderAndCompactDialogRouteDistinctActions() && KitStateStoreLifetimeAndFailure() &&
         KitStateStoreErasesCustomTypesAndPrunesInOrder() &&
         KitStateStoreRejectsReentrantMutationDuringCallbacks() &&
         RollerSetterCanReplaceManagedState() && RollerAdoptsExternalSelectionBeforeInput() &&
         RollerTapCoastAndDiscreteTargets() && RollerDragPrecisionAndCancellation() &&
         RollerWrapsAndRebases() && RollerScrollOwnershipAndClipping() &&
         KitWidgetStatePriorityAndStyles() && NumberFlowFormattingAndNonFinite() &&
         NumberFlowImmediateRevealMatchesBaseline() &&
         NumberFlowSnapshotMatchesMotionDisabledStore() &&
         NumberFlowReadsPropsAfterReplacingState() && NumberFlowDrawHookCanClearManagedState() &&
         NumberFlowStaggerAndDigitTransitions() && NumberFlowRollCrossfadeCanBeDisabled() &&
         NumberFlowRetargetKeepsSuffixAndFadeContinuous() &&
         NumberFlowShrinkingKeepsTrailingTextAndMovesSignSmoothly() &&
         NumberFlowMonotonicAndQuiescent();
}
