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

constexpr WidgetId kScrollId = 80;
constexpr WidgetId kFirstRowId = 81;

bool CustomInteractiveScrollFollowsKeyboardAndEncoder() {
  FrameStorage frame;
  FocusManager focus;
  constexpr Rect kViewport{0, 0, 100, 35};
  std::array<CustomInteraction, 5> rows{};
  std::array<bool, 5> drawn{};
  std::array<bool, 5> clicked{};
  const auto build = [&](const InputEvent* input = nullptr) {
    frame.hits.Clear();
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = kViewport,
                      .state_store = &frame.state,
                      .next_hits = &frame.hits,
                      .focus = &focus,
                      .input = input});
    page.ScrollView({.id = kScrollId, .gap = 6, .show_scrollbar = false}, [&] {
      for (std::size_t i = 0; i < rows.size(); ++i) {
        const bool enabled = i != 3;
        page.CustomInteractive(
            {.id = kFirstRowId + static_cast<WidgetId>(i),
             .enabled = enabled,
             .focusable = i != 1,
             .height = 30},
            [&](Canvas* canvas, const CustomInteraction& info) {
              rows[i] = info;
              clicked[i] = UpdateCustomClick(info, enabled).clicked;
              drawn[i] =
                  canvas != nullptr && canvas->FillRect(SubDrawId(info.id, 0), info.rect, Color{});
            });
      }
    });
    return page.Diagnostics().dropped_hits == 0;
  };
  CHECK(build() && frame.hits.Count() == 3 && frame.list.Count() == 1 && drawn[0]);
  CHECK(frame.hits.FindById(kFirstRowId + 1) == nullptr &&
        frame.hits.FindById(kFirstRowId + 3) == nullptr);
  CHECK(rows[1].id == kFirstRowId + 1 && rows[1].hit_rect.Empty() && !rows[1].visible);
  CHECK(rows[2].id == kFirstRowId + 2 && !rows[2].visible && !drawn[2]);
  CHECK(frame.hits.FindById(kFirstRowId + 2) != nullptr &&
        frame.hits.FindById(kFirstRowId + 2)->bounds.Empty());
  CHECK(focus.SetFocus(kFirstRowId, frame.hits));
  CHECK(focus.HandleNavigation({.type = InputEventType::kKeyDown, .key = KeyCode::kDown},
                               frame.hits) == kFirstRowId + 2);
  const InputEvent select{.type = InputEventType::kKeyDown, .key = KeyCode::kSelect};
  CHECK(build(&select) && rows[2].focused && !rows[2].visible && !drawn[2] && clicked[2]);
  const auto& scroll = frame.state.Find(kScrollId)->scroll;
  CHECK(scroll.max_offset == 139.0f && scroll.offset == 67.0f);
  CHECK(build() && rows[2].visible && drawn[2] && SameRect(rows[2].hit_rect, {0, 5, 100, 30}));
  CHECK(focus.HandleNavigation({.type = InputEventType::kEncoderDelta, .encoder_delta = 1},
                               frame.hits) == kFirstRowId + 4);
  const InputEvent click{.type = InputEventType::kEncoderClick};
  CHECK(build(&click) && rows[4].focused && !rows[4].visible && !drawn[4] && clicked[4]);
  CHECK(scroll.offset == 139.0f);
  CHECK(build() && rows[4].visible && drawn[4] && SameRect(rows[4].hit_rect, {0, 5, 100, 30}));
  return true;
}

bool CustomInteractiveScrollCancelsPointerPress() {
  FrameStorage frame;
  constexpr Rect kViewport{0, 0, 100, 40};
  CustomInteraction observed;
  ClickableResult result;
  const auto build = [&](const InputEvent* input, const GestureEvent* gesture = nullptr) {
    PageBuilder page({.viewport = kViewport,
                      .state_store = &frame.state,
                      .input = input,
                      .gesture = gesture,
                      .dt_ms = 40});
    page.ScrollView({.id = kScrollId, .gap = 0}, [&] {
      page.CustomInteractive({.id = kFirstRowId, .height = 30},
                             [&](Canvas*, const CustomInteraction& info) {
                               observed = info;
                               result = UpdateCustomClick(info, true, 30);
                             });
      page.Spacer(80);
    });
  };
  const InputEvent down{.type = InputEventType::kPointerDown, .pos = {8, 20}};
  build(&down);
  CHECK(result.pressed && result.confirmed && observed.slot != nullptr);
  const auto& slot = *observed.slot;
  CHECK(slot.press_source == PressSource::kPointer && slot.hold_confirmed &&
        slot.hold_elapsed_ms == 40);
  const InputEvent move{.type = InputEventType::kPointerMove, .pos = {8, 8}};
  const GestureEvent start{
      .type = GestureType::kDragStart, .start_pos = down.pos, .pos = move.pos, .delta = {0, -12}};
  build(&move, &start);
  const auto& scroll = frame.state.Find(kScrollId)->scroll;
  CHECK(scroll.dragging && scroll.offset == 12.0f);
  CHECK(observed.input == nullptr && observed.gesture == nullptr && observed.slot == &slot);
  CHECK(!result.clicked && !result.pressed && !result.confirmed && !slot.pressed &&
        slot.press_source == PressSource::kNone && !slot.hold_confirmed &&
        slot.hold_elapsed_ms == 0);

  const InputEvent up{.type = InputEventType::kPointerUp, .pos = move.pos};
  const GestureEvent end{.type = GestureType::kDragEnd, .start_pos = down.pos, .pos = up.pos};
  build(&up, &end);
  CHECK(!scroll.dragging && observed.input == nullptr && observed.gesture == nullptr &&
        !result.clicked && !result.pressed);
  return true;
}

bool ScrollViewCancelsSliderDragOnTakeover() {
  FrameStorage frame;
  float value = 0.0f;
  const SliderProps slider{.id = kFirstRowId, .value = Binding<float>::FromPointer(&value),
                           .height = 30};
  const auto build = [&](const InputEvent& input, const GestureEvent* gesture = nullptr) {
    PageBuilder page({.viewport = {0, 0, 101, 40},
                      .state_store = &frame.state, .input = &input, .gesture = gesture});
    RangeResult result;
    page.ScrollView({.id = kScrollId, .gap = 0}, [&] {
      result = page.Slider(slider);
      page.Spacer(80);
    });
    return result;
  };

  const InputEvent down{.type = InputEventType::kPointerDown, .pos = {40, 20}};
  const auto started = build(down);
  CHECK(started.dragging && started.changed && value == 40.0f);
  const InputEvent move{.type = InputEventType::kPointerMove, .pos = {40, 8}};
  const GestureEvent start{
      .type = GestureType::kDragStart, .start_pos = down.pos, .pos = move.pos, .delta = {0, -12}};
  const auto cancelled = build(move, &start);
  const auto* scroll = frame.state.Find(kScrollId);
  CHECK(scroll != nullptr && scroll->scroll.dragging && scroll->scroll.offset == 12.0f);
  CHECK(cancelled.cancelled && !cancelled.committed && !cancelled.dragging && !cancelled.changed &&
        cancelled.value == started.value && value == started.value);
  const InputEvent up{.type = InputEventType::kPointerUp, .pos = move.pos};
  const GestureEvent end{.type = GestureType::kDragEnd, .start_pos = down.pos, .pos = up.pos};
  const auto released = build(up, &end);
  CHECK(!released.cancelled && !released.committed && !released.dragging);
  return true;
}

bool SliderCancelsPressWhenAnotherWidgetReceivesPointerDown() {
  FrameStorage frame;
  constexpr WidgetId kSlider = 1;
  constexpr WidgetId kButton = 2;
  float value = 0;
  const auto build = [&](const InputEvent* input) {
    PageBuilder page({.viewport = {0, 0, 101, 80},
                      .state_store = &frame.state,
                      .prev_hits = input == nullptr ? nullptr : &frame.hits,
                      .next_hits = input == nullptr ? &frame.hits : nullptr,
                      .input = input});
    const auto slider = page.Slider(
        {.id = kSlider, .value = Binding<float>::FromPointer(&value), .height = 30});
    const auto button = page.Button({.id = kButton, .height = 30});
    return std::pair{slider, button};
  };
  build(nullptr);
  InputEvent input{.type = InputEventType::kPointerDown, .pos = {40, 20}};
  CHECK(frame.hits.HitTest(input.pos) == kSlider);
  CHECK(build(&input).first.dragging);
  const float started_value = value;
  input.pos.y = 50;
  CHECK(frame.hits.HitTest(input.pos) == kButton);
  const auto [cancelled, pressed] = build(&input);
  CHECK(pressed.pressed && cancelled.cancelled && !cancelled.dragging && !cancelled.committed &&
        !cancelled.changed && value == started_value);
  input.type = InputEventType::kPointerUp;
  const auto [released, clicked] = build(&input);
  CHECK(clicked.clicked && !released.committed && !released.cancelled && !released.dragging);
  return true;
}

bool ScrollViewClipsDrawingAndTouch() {
  FrameStorage frame;
  constexpr Rect kViewport{8, 12, 70, 45};
  constexpr Rect kOuterClip{11, 14, 100, 100};
  frame.canvas.SetClip(kOuterClip);
  frame.canvas.SetLayer(9);
  auto& scroll = frame.state.GetOrCreate(kScrollId)->scroll;
  scroll.offset = 10.0f;
  const GestureEvent tap{.type = GestureType::kTap, .pos = {24, 60}};
  PageBuilder page({.canvas = &frame.canvas,
                    .viewport = kViewport,
                    .state_store = &frame.state,
                    .next_hits = &frame.hits,
                    .gesture = &tap});
  bool clicked = false;
  bool drew_custom = false;
  page.ScrollView({.id = kScrollId, .gap = 2}, [&] {
    for (WidgetId i = 0; i < 4; ++i) {
      clicked |= page.ListItem({.id = kFirstRowId + i, .title = "ROW", .enabled = i != 3,
                               .height = 20}).clicked;
    }
    page.CustomCanvas({.height = 7}, [&](Canvas&, const Rect&, WidgetId) { drew_custom = true; });
  });
  CHECK(!clicked && !drew_custom);
  CHECK(frame.hits.Count() == 3 && frame.hits.FindById(kFirstRowId + 3) == nullptr);
  CHECK(SameRect(frame.hits.FindById(kFirstRowId)->bounds, {11, 14, 67, 8}));
  CHECK(SameRect(frame.hits.FindById(kFirstRowId + 2)->bounds, {11, 46, 67, 11}));
  CHECK(frame.hits.HitTest({24, 55}) == kFirstRowId + 2 &&
        frame.hits.HitTest(tap.pos) == kInvalidWidgetId);
  CHECK(frame.state.Find(kFirstRowId + 3) != nullptr && scroll.max_offset == 50.0f);
  CHECK(frame.list.FindById(SubDrawId(kFirstRowId + 3, 0)) == nullptr);
  CHECK(frame.list.Count() == 7 && page.Diagnostics().dropped_cmds == 0 &&
        page.Diagnostics().dropped_hits == 0);
  for (std::size_t i = 0; i < frame.list.Count(); ++i) {
    CHECK(Rect({11, 14, 67, 43}).Contains(frame.list.Data()[i].clip));
  }
  CHECK(SameRect(frame.canvas.Clip(), kOuterClip) && frame.canvas.Layer() == 9);
  return true;
}

bool ScrollViewSliderUsesFullTrack(Axis axis) {
  FrameStorage frame;
  FocusManager focus;
  constexpr WidgetId kSliderId = kFirstRowId;
  constexpr int16_t kTrackLength = 100;
  constexpr int16_t kThickness = 20;
  constexpr int16_t kHalfLength = kTrackLength / 2;
  const bool horizontal = axis == Axis::kHorizontal;
  const auto point_at = [horizontal](int16_t along) {
    return horizontal ? Point{along, kThickness / 2} : Point{kThickness / 2, along};
  };
  float value = 0.0f;
  int16_t viewport_extent = kTrackLength;
  int16_t leading_space = 0;
  const SliderProps slider{.id = kSliderId,
                           .value = Binding<float>::FromPointer(&value),
                           .axis = axis,
                           .width = horizontal ? kTrackLength : kThickness,
                           .height = horizontal ? kThickness : kTrackLength};
  const auto build = [&](const InputEvent* input) {
    frame.hits.Clear();
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = kScreen,
                      .state_store = &frame.state,
                      .next_hits = &frame.hits,
                      .focus = &focus,
                      .input = input});
    RangeResult result;
    page.ScrollView({.id = kScrollId,
                     .axis = axis,
                     .gap = 0,
                     .width = horizontal ? viewport_extent : kThickness,
                     .height = horizontal ? kThickness : viewport_extent},
                    [&] {
                      page.Spacer(leading_space);
                      result = page.Slider(slider);
                    });
    return result;
  };

  const InputEvent down{.type = InputEventType::kPointerDown, .pos = point_at(kHalfLength - 1)};
  const InputEvent up{.type = InputEventType::kPointerUp, .pos = down.pos};
  const auto full = build(&down);
  CHECK(full.dragging && full.changed && full.value == 49.0f * 100.0f / 99.0f &&
        full.normalized == full.value / 100.0f);
  CHECK(!build(&up).dragging);
  value = 0.0f;

  viewport_extent = kHalfLength;
  const InputEvent outside{.type = InputEventType::kPointerDown, .pos = point_at(kHalfLength)};
  auto result = build(&outside);
  CHECK(!result.dragging && !result.changed && result.value == 0.0f);
  CHECK(frame.hits.HitTest(outside.pos) == kInvalidWidgetId);
  result = build(&down);
  CHECK(frame.hits.HitTest(down.pos) == kSliderId);
  CHECK(result.dragging && result.changed && result.value == full.value &&
        result.normalized == full.normalized);

  InputEvent move{.type = InputEventType::kPointerMove, .pos = point_at(kTrackLength - 1)};
  result = build(&move);
  CHECK(result.dragging && result.changed && result.value == 100.0f && result.normalized == 1.0f);
  move.pos = point_at(0);
  result = build(&move);
  CHECK(result.dragging && result.changed && result.value == 0.0f && result.normalized == 0.0f);
  CHECK(!build(&up).dragging);

  CHECK(focus.SetFocus(kSliderId, frame.hits));
  const InputEvent key{.type = InputEventType::kKeyDown,
                       .key = horizontal ? KeyCode::kRight : KeyCode::kDown};
  const InputEvent encoder{.type = InputEventType::kEncoderDelta, .encoder_delta = 2};
  result = build(&key);
  CHECK(result.focused && result.changed && result.value == 5.0f);
  result = build(&encoder);
  CHECK(result.focused && result.changed && result.value == 15.0f);

  focus.ClearFocus();
  leading_space = kHalfLength;
  result = build(&outside);
  const auto* hit = frame.hits.FindById(kSliderId);
  CHECK(hit != nullptr && hit->bounds.Empty());
  CHECK(!result.dragging && !result.changed && result.value == 15.0f);
  return true;
}

bool ScrollViewTracksRealDragThroughDirectionChanges() {
  FrameStorage frame;
  constexpr Rect kViewport{0, 0, 100, 50};
  GestureRecognizer recognizer({100, 100});
  const auto build = [&](const GestureEvent* gesture = nullptr) {
    PageBuilder page({.viewport = kViewport, .state_store = &frame.state, .gesture = gesture});
    page.ScrollView({.id = kScrollId, .gap = 0}, [&] { page.Spacer(140); });
  };
  const auto dispatch = [&](InputEvent input) {
    GestureEvent gesture;
    const auto count = recognizer.ProcessPointer(input, &gesture, 1);
    build(count == 0 ? nullptr : &gesture);
  };
  build();
  auto& scroll = frame.state.GetOrCreate(kScrollId)->scroll;
  CHECK(scroll.max_offset == 90.0f);
  dispatch({InputEventType::kPointerDown, 0, {20, 40}});
  dispatch({InputEventType::kPointerMove, 20, {35, 39}});
  dispatch({InputEventType::kPointerUp, 40, {35, 39}});
  CHECK(!scroll.dragging && scroll.offset == 0);

  dispatch({InputEventType::kPointerDown, 200, {20, 40}});
  dispatch({InputEventType::kPointerMove, 220, {20, 25}});
  CHECK(scroll.dragging && scroll.offset == 15.0f);
  dispatch({InputEventType::kPointerMove, 250, {40, 23}});
  CHECK(scroll.dragging && scroll.offset == 17.0f);
  dispatch({InputEventType::kPointerUp, 300, {60, 23}});
  CHECK(!scroll.dragging && scroll.offset == 17.0f && scroll.velocity == 170.0f);
  CHECK(frame.state.StepAll(16) && scroll.offset > 17.0f && scroll.velocity < 170.0f);

  scroll.offset = scroll.max_offset;
  dispatch({InputEventType::kPointerDown, 400, {20, 35}});
  dispatch({InputEventType::kPointerMove, 420, {20, 0}});
  CHECK(scroll.dragging && scroll.offset > scroll.max_offset);
  dispatch({InputEventType::kPointerUp, 420, {40, 0}});
  CHECK(!scroll.dragging && scroll.active);
  CHECK(frame.state.StepAll(3000));
  CHECK(scroll.offset == scroll.max_offset && !scroll.active);
  return true;
}

bool ScrollViewAppliesThresholdDisplacementOnce() {
  for (const std::size_t capacity : {1, 2}) {
    for (const bool subthreshold_move : {false, true}) {
      FrameStorage frame;
      GestureRecognizer recognizer({100, 100});
      const auto build = [&](const GestureEvent* gesture = nullptr) {
        PageBuilder page({.viewport = {0, 0, 100, 50},
                          .state_store = &frame.state, .gesture = gesture});
        page.ScrollView({.id = kScrollId, .gap = 0}, [&] { page.Spacer(140); });
      };
      const auto dispatch = [&](const InputEvent& input) {
        std::array<GestureEvent, 2> gestures;
        const auto count = recognizer.ProcessPointer(input, gestures.data(), capacity);
        for (std::size_t i = 0; i < count; ++i) {
          build(&gestures[i]);
        }
        return count;
      };
      build();
      const auto* slot = frame.state.Find(kScrollId);
      CHECK(slot != nullptr);
      CHECK(dispatch({InputEventType::kPointerDown, 0, {20, 40}}) == 0);
      if (subthreshold_move) {
        CHECK(dispatch({InputEventType::kPointerMove, 10, {20, 35}}) == 0);
      }
      CHECK(dispatch({InputEventType::kPointerMove, 20, {20, 30}}) == capacity);
      CHECK(slot->scroll.dragging && slot->scroll.offset == 10.0f);
      CHECK(dispatch({InputEventType::kPointerMove, 30, {20, 28}}) == 1);
      CHECK(slot->scroll.offset == 12.0f);
      CHECK(dispatch({InputEventType::kPointerMove, 40, {20, 30}}) == 1);
      CHECK(slot->scroll.offset == 10.0f);
    }
  }
  return true;
}

bool ScrollViewPreservesFlingWithFocusedChild() {
  for (const bool immediate : {false, true}) {
    for (const bool reveal_needed : {false, true}) {
      FrameStorage frame;
      FocusManager focus;
      const auto build = [&](const GestureEvent* gesture = nullptr) {
        frame.hits.Clear();
        PageBuilder page({.viewport = {0, 0, 100, 50}, .state_store = &frame.state,
                          .next_hits = &frame.hits, .focus = &focus, .gesture = gesture});
        page.ScrollView({.id = kScrollId, .gap = 0, .immediate_focus_reveal = immediate}, [&] {
          page.Spacer(reveal_needed ? 0 : 20);
          page.Button({.id = kFirstRowId, .height = 16});
          page.Spacer(90);
        });
      };
      build();
      CHECK(focus.SetFocus(kFirstRowId, frame.hits));
      const GestureEvent start{.type = GestureType::kDragStart, .start_pos = {5, 40},
                               .pos = {5, 30}, .delta = {0, -10}};
      build(&start);
      auto release = start;
      release.type = GestureType::kDragEnd;
      release.elapsed_ms = 100;
      build(&release);
      const auto* slot = frame.state.Find(kScrollId);
      CHECK(slot != nullptr && slot->scroll.offset == 10.0f && slot->scroll.velocity == 100.0f &&
            !slot->scroll.dragging && slot->scroll.active);
      CHECK(frame.state.StepAll(16) && slot->scroll.offset > 10.0f);
      if (!reveal_needed) {
        build();
        CHECK(slot->scroll.offset > 10.0f && slot->scroll.velocity > 0.0f);
      }
    }
  }
  return true;
}

bool NestedScrollViewsAssignDragToOwningAncestor() {
  FrameStorage frame;
  constexpr WidgetId kInner = 13;
  const auto build = [&](const GestureEvent* gesture = nullptr) {
    PageBuilder page({.viewport = {0, 0, 100, 50},
                      .state_store = &frame.state, .gesture = gesture});
    page.ScrollView({.id = kScrollId, .gap = 0}, [&] {
      page.ScrollView({.id = kInner, .gap = 0, .height = 40}, [&] { page.Spacer(90); });
      page.Spacer(90);
    });
  };
  build();
  const auto* outer = frame.state.Find(kScrollId);
  const auto* inner = frame.state.Find(kInner);
  CHECK(outer != nullptr && inner != nullptr);
  GestureEvent drag{.type = GestureType::kDragStart, .start_pos = {5, 30},
                    .pos = {5, 20}, .delta = {0, -10}};
  build(&drag);
  CHECK(outer->scroll.dragging && outer->scroll.offset == 10.0f);
  CHECK(!inner->scroll.dragging && inner->scroll.offset == 0.0f);
  drag.type = GestureType::kDragMove;
  drag.pos.y = 15;
  drag.delta.y = -5;
  build(&drag);
  CHECK(outer->scroll.dragging && outer->scroll.offset == 15.0f);
  CHECK(!inner->scroll.dragging && inner->scroll.offset == 0.0f);
  drag.type = GestureType::kDragEnd;
  drag.elapsed_ms = 100;
  build(&drag);
  CHECK(!outer->scroll.dragging && outer->scroll.velocity == 150.0f);
  CHECK(!inner->scroll.dragging && inner->scroll.velocity == 0.0f);
  return true;
}

bool ScrolledListAndModalMatchFullRedraw() {
  constexpr int16_t kStripRows = 16;
  constexpr WidgetId kBase = HashId("lifecycle.list");
  constexpr WidgetId kModal = HashId("lifecycle.modal");
  constexpr WidgetId kConfirm = HashId("lifecycle.confirm");
  constexpr Rect kDialog{20, 28, 120, 100};
  constexpr std::array kTitles{"Network", "Display", "Sound", "Storage", "Power", "Clock",
                               "Input", "About"};
  const auto theme = DefaultDarkTheme();

  class FramebufferBackend final : public IDisplayBackend {
   public:
    explicit FramebufferBackend(PixelFormat format) : format_(format), pixels_(kScreen.Area()) {}

    DisplayCaps Caps() const override {
      return {.width = kScreen.width, .height = kScreen.height, .format = format_};
    }

    void Present(const Rect& area, const Surface& src) override {
      ++present_calls_;
      for (int16_t y = 0; y < area.height; ++y) {
        std::copy_n(src.RowPtr(y), area.width,
                    pixels_.data() + (area.y + y) * kScreen.width + area.x);
      }
    }

    const std::vector<uint16_t>& Framebuffer() const { return pixels_; }
    uint32_t PresentCallCount() const { return present_calls_; }

   private:
    PixelFormat format_;
    std::vector<uint16_t> pixels_;
    uint32_t present_calls_ = 0;
  };

  for (const auto format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped}) {
    FrameStorage frame;
    FramebufferBackend backend(format);
    SoftwareRasterizer rasterizer, reference_rasterizer;
    std::vector<DrawCmd> history(frame.commands.size());
    std::vector<uint16_t> primary(kScreen.width * kStripRows);
    std::vector<uint16_t> secondary(primary.size());
    std::vector<uint16_t> pixels(kScreen.Area());
    const Surface reference{pixels.data(), kScreen.width, kScreen.height, kScreen.width, format};
    Compositor compositor(
        backend, rasterizer,
        {.mode = RenderMode::kPartialStrip,
         .primary_surface = {primary.data(), kScreen.width, kStripRows, kScreen.width, format},
         .secondary_surface = {secondary.data(), kScreen.width, kStripRows, kScreen.width, format},
         .prev_cmd_storage = history.data(),
         .prev_cmd_capacity = history.size(),
         .clear_color = theme.bg});

    std::array<LayerEntry, 2> layer_entries{};
    LayerStack layers(layer_entries.data(), layer_entries.size());
    CHECK(layers.Push({.id = kBase, .z_layer = 1}));
    bool confirmed = false;
    const auto render = [&](std::optional<RenderStatus> expected,
                            const GestureEvent* gesture = nullptr) {
      frame.list.Clear();
      frame.hits.Clear();
      PageContext context{.canvas = &frame.canvas,
                          .viewport = kScreen,
                          .state_store = &frame.state,
                          .next_hits = &frame.hits,
                          .gesture = gesture,
                          .z_layer = layers.FindById(kBase)->z_layer,
                          .theme = &theme,
                          .min_z_layer = layers.MinInteractiveZLayer()};
      PageBuilder page(context);
      page.ClearBackground();
      page.ScrollView({.id = kScrollId}, [&] {
        for (std::size_t i = 0; i < kTitles.size(); ++i) {
          page.ListItem({.id = kFirstRowId + static_cast<WidgetId>(i), .title = kTitles[i],
                         .show_chevron = true});
        }
      });
      CHECK(page.Diagnostics().dropped_cmds == 0);
      if (const LayerEntry* modal = layers.TopModal()) {
        context.z_layer = modal->z_layer;
        PageBuilder backdrop(context);
        backdrop.Backdrop({.id = kModal});
        CHECK(backdrop.Diagnostics().dropped_cmds == 0);
        context.viewport = modal->content_bounds;
        PageBuilder dialog(context);
        dialog.Card({.height = kDialog.height}, [&] {
          dialog.Label({.text = "Apply changes?", .role = TextRole::kTitle});
          confirmed = dialog.Button({.id = kConfirm, .label = "Confirm",
                                     .variant = ButtonVariant::kPrimary}).clicked;
        });
        CHECK(dialog.Diagnostics().dropped_cmds == 0);
      }
      const auto presents = backend.PresentCallCount();
      const FrameStats stats = compositor.RenderFrame(frame.list);
      CHECK(stats.status == RenderStatus::kOk || stats.status == RenderStatus::kIdle);
      CHECK(!expected || stats.status == *expected);
      if (stats.status == RenderStatus::kIdle) {
        CHECK(stats.dirty_pixels == 0 && backend.PresentCallCount() == presents);
      } else {
        CHECK(stats.dirty_pixels > 0 && backend.PresentCallCount() > presents);
      }
      CHECK(RenderToSurface(reference_rasterizer, reference, frame.list, theme.bg, true,
                            backend.Caps().mask) == RenderStatus::kOk);
      CHECK(std::memcmp(backend.Framebuffer().data(), pixels.data(),
                        pixels.size() * sizeof(uint16_t)) == 0);
      return true;
    };

    CHECK(render(RenderStatus::kOk));
    const auto* slot = frame.state.Find(kScrollId);
    CHECK(slot != nullptr && slot->scroll.offset == 0.0f && slot->scroll.max_offset > 48.0f);
    constexpr Point kStart{80, 120};
    constexpr GestureEvent kDrag{
        .type = GestureType::kDragStart, .start_pos = kStart, .pos = {80, 104},
        .delta = {0, -16}};
    CHECK(render(RenderStatus::kOk, &kDrag) && slot->scroll.offset == 16.0f);
    for (int16_t y : {88, 72}) {
      const GestureEvent move{.type = GestureType::kDragMove, .start_pos = kStart, .pos = {80, y},
                              .delta = {0, -16}};
      CHECK(render(RenderStatus::kOk, &move));
    }
    CHECK(slot->scroll.offset == 48.0f);
    constexpr GestureEvent kRelease{.type = GestureType::kDragEnd, .start_pos = kStart,
                                    .pos = {80, 72}, .elapsed_ms = 240};
    CHECK(render(std::nullopt, &kRelease) && !slot->scroll.dragging && slot->scroll.active);
    for (int frame_index = 0; frame_index < 96 && slot->scroll.active; ++frame_index) {
      frame.state.StepAll(16);
      CHECK(render(std::nullopt));
    }
    CHECK(!slot->scroll.active && slot->scroll.offset > 48.0f);
    const float settled_offset = slot->scroll.offset;
    for (int i = 0; i < 3; ++i) {
      CHECK(render(RenderStatus::kIdle));
    }
    const auto settled_pixels = backend.Framebuffer();

    CHECK(layers.Push({.id = kModal, .z_layer = 3, .modal = true, .content_bounds = kDialog}));
    CHECK(render(RenderStatus::kOk) && backend.Framebuffer() != settled_pixels && !confirmed);
    CHECK(render(RenderStatus::kIdle));
    const auto* hit = frame.hits.FindById(kConfirm);
    CHECK(hit != nullptr && !hit->bounds.Empty());
    const Point tap_pos{hit->bounds.x, hit->bounds.y};
    const GestureEvent tap{.type = GestureType::kTap, .start_pos = tap_pos, .pos = tap_pos};
    CHECK(render(RenderStatus::kIdle, &tap) && confirmed);
    CHECK(layers.Pop() && !layers.HasModal());
    CHECK(render(RenderStatus::kOk) && backend.Framebuffer() == settled_pixels &&
          slot->scroll.offset == settled_offset);
    CHECK(render(RenderStatus::kIdle));
  }
  return true;
}

bool ScrollViewFollowsKeyboardAndEncoder() {
  FrameStorage frame;
  FocusManager focus;
  constexpr Rect kViewport{0, 0, 100, 40};
  const auto build = [&] {
    frame.hits.Clear();
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = kViewport,
                      .state_store = &frame.state,
                      .next_hits = &frame.hits,
                      .focus = &focus});
    page.ScrollView({.id = kScrollId, .gap = 6}, [&] {
      for (WidgetId id = kFirstRowId; id < kFirstRowId + 3; ++id) {
        page.ListItem({.id = id, .title = "Row", .height = 36});
      }
    });
  };
  build();
  auto& scroll = frame.state.GetOrCreate(kScrollId)->scroll;
  CHECK(scroll.max_offset == 80.0f && scroll.offset == 0.0f);
  CHECK(frame.hits.FindById(kFirstRowId + 1)->bounds.Empty());
  CHECK(focus.SetFocus(kFirstRowId, frame.hits));
  CHECK(focus.HandleNavigation({.type = InputEventType::kKeyDown, .key = KeyCode::kDown},
                               frame.hits) == kFirstRowId + 1);
  build();
  CHECK(scroll.offset == 38.0f);
  build();
  CHECK(SameRect(frame.hits.FindById(kFirstRowId + 1)->bounds, {0, 4, 100, 36}));
  CHECK(frame.list.FindById(SubDrawId(kFirstRowId + 1, 7)) != nullptr);
  CHECK(frame.hits.FindById(kFirstRowId + 2)->bounds.Empty());

  CHECK(focus.HandleNavigation({.type = InputEventType::kEncoderDelta, .encoder_delta = 1},
                               frame.hits) == kFirstRowId + 2);
  build();
  CHECK(scroll.offset == 80.0f);
  build();
  CHECK(SameRect(frame.hits.FindById(kFirstRowId + 2)->bounds, {0, 4, 100, 36}));
  return true;
}

bool ImmediateScrollRevealPreservesIdsAndHandlesInputOnce() {
  FrameStorage frame;
  FocusManager focus;
  constexpr Rect kViewport{0, 0, 100, 70};
  int body_calls = 0;
  int draws = 0;
  int interactions = 0;
  int clicks = 0;
  WidgetId canvas_id = kInvalidWidgetId;
  WidgetId interaction_id = kInvalidWidgetId;
  const auto build = [&](bool immediate, const InputEvent* input = nullptr) {
    frame.hits.Clear();
    frame.list.Clear();
    body_calls = draws = interactions = clicks = 0;
    canvas_id = kInvalidWidgetId;
    std::array<WidgetId, 8> seen_ids;
    bool measured_without_id_writes = true;
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = kViewport,
                      .state_store = &frame.state,
                      .next_hits = &frame.hits,
                      .focus = &focus,
                      .input = input,
                      .seen_id_buffer = seen_ids.data(),
                      .seen_id_capacity = seen_ids.size()});
    page.PushId("scope");
    page.ScrollView({.gap = 0, .height = 40, .show_scrollbar = false,
                     .immediate_focus_reveal = immediate}, [&] {
      ++body_calls;
      page.PushId(15);
      page.Button({.id = kFirstRowId, .label = "First", .height = 16});
      page.Spacer(24);
      page.CustomCanvas({.height = 10}, [&](Canvas&, const Rect&, WidgetId id) {
        ++draws;
        canvas_id = id;
      });
      clicks += page.Button({.label = "Target", .height = 24}).clicked;
      page.CustomInteractive({.focusable = false, .height = 8},
                             [&](Canvas*, const CustomInteraction& info) {
        ++interactions;
        interaction_id = info.id;
        ++info.slot->hold_elapsed_ms;
      });
      page.PopId();
      if (immediate && body_calls == 1) {
        measured_without_id_writes = seen_ids == std::array<WidgetId, 8>{};
      }
    });
    page.PopId();
    page.Button({.label = "After", .height = 14});
    const auto& diagnostics = page.Diagnostics();
    return measured_without_id_writes && diagnostics.dropped_hits == 0 &&
           diagnostics.dropped_slots == 0 &&
           diagnostics.duplicate_ids == 0 && diagnostics.last_duplicate_id == kInvalidWidgetId;
  };

  CHECK(build(false) && body_calls == 1 && frame.hits.Count() == 3);
  const WidgetId first = frame.hits.Data()[0].id;
  const WidgetId target = frame.hits.Data()[1].id;
  const WidgetId after = frame.hits.Data()[2].id;
  CHECK(frame.hits.FindById(target)->bounds.Empty());
  CHECK(focus.SetFocus(first, frame.hits));
  const InputEvent down{.type = InputEventType::kKeyDown, .key = KeyCode::kDown};
  CHECK(focus.HandleNavigation(down, frame.hits) == target);
  const InputEvent select{.type = InputEventType::kKeyDown, .key = KeyCode::kSelect};
  CHECK(build(false, &select) && body_calls == 1 && clicks == 1);
  CHECK(frame.hits.FindById(target)->bounds.Empty());

  const WidgetId scope = HashId("scope");
  auto* slot = frame.state.Find(CombineId(scope, 0x80000000u));
  CHECK(slot != nullptr && slot->scroll.offset == 34.0f);
  CHECK(frame.state.Find(interaction_id)->hold_elapsed_ms == 2);
  slot->scroll.offset = 0.0f;
  CHECK(build(true, &select) && body_calls == 2 && draws == 1 && interactions == 1 && clicks == 1);
  CHECK(slot->scroll.offset == 34.0f && frame.hits.FindById(target) != nullptr &&
        SameRect(frame.hits.FindById(target)->bounds, {0, 16, 100, 24}));
  CHECK(frame.hits.FindById(first) != nullptr && frame.hits.FindById(after) != nullptr &&
        canvas_id != kInvalidWidgetId && frame.state.Count() == 5 &&
        frame.state.Find(interaction_id)->hold_elapsed_ms == 3);

  CHECK(focus.HandleNavigation({.type = InputEventType::kEncoderDelta, .encoder_delta = -1},
                               frame.hits) == first);
  CHECK(build(true) && !frame.hits.FindById(first)->bounds.Empty() && slot->scroll.offset == 0.0f);
  return true;
}

bool ImmediateScrollRevealPreservesExternalFocusAndDrag() {
  for (const bool start_drag : {false, true}) {
    Rect single_rect{};
    for (const bool immediate : {false, true}) {
      FrameStorage frame;
      FocusManager focus;
      constexpr WidgetId kExternal = 12;
      constexpr WidgetId kCustom = 19;
      CHECK(frame.hits.Register({kExternal, {0, 45, 100, 20}, 0, true}));
      CHECK(focus.SetFocus(kExternal, frame.hits));
      frame.hits.Clear();
      auto& scroll = frame.state.GetOrCreate(kScrollId)->scroll;
      scroll.SetRange(0.0f, 100.0f);
      scroll.offset = start_drag ? 20.0f : 50.0f;
      scroll.velocity = 42.0f;
      const GestureEvent drag{.type = GestureType::kDragStart,
                              .start_pos = {8, 35}, .pos = {8, 5}, .delta = {0, -30}};
      int body_calls = 0;
      int draws = 0;
      int interactions = 0;
      Rect rect{};
      PageBuilder page({.canvas = &frame.canvas, .viewport = {0, 0, 100, 80},
                        .state_store = &frame.state, .next_hits = &frame.hits, .focus = &focus,
                        .gesture = start_drag ? &drag : nullptr});
      page.ScrollView({.id = kScrollId, .gap = 0, .height = 40,
                       .scroll_config = {.max_overscroll = 0},
                       .immediate_focus_reveal = immediate}, [&] {
        ++body_calls;
        page.Spacer(50);
        page.CustomCanvas({.height = 10}, [&](Canvas&, const Rect&, WidgetId) { ++draws; });
        page.CustomInteractive({.id = kCustom, .height = 10},
                               [&](Canvas*, const CustomInteraction& info) {
          ++interactions;
          rect = info.rect;
        });
      });
      CHECK(body_calls == (immediate ? 2 : 1) && draws == 1 && interactions == 1);
      CHECK(scroll.offset == 50.0f && scroll.max_offset == 30.0f &&
            scroll.dragging == start_drag && scroll.active == !start_drag &&
            scroll.velocity == (start_drag ? 0.0f : 42.0f));
      if (immediate) {
        CHECK(SameRect(rect, single_rect));
      } else {
        single_rect = rect;
      }
      CHECK(SameRect(rect, {0, 10, 100, 10}));
    }
  }
  return true;
}

bool ImmediateScrollRevealSkipsDraggingAndModalLayers() {
  for (const bool blocked : {false, true}) {
    FrameStorage frame;
    FocusManager focus;
    CHECK(frame.hits.Register({kFirstRowId, {0, 0, 100, 10}, 0, true}));
    CHECK(focus.SetFocus(kFirstRowId, frame.hits));
    auto& scroll = frame.state.GetOrCreate(kScrollId)->scroll;
    scroll.dragging = !blocked;
    int body_calls = 0;
    PageBuilder page({.viewport = {0, 0, 100, 40}, .state_store = &frame.state,
                      .focus = &focus, .min_z_layer = static_cast<uint8_t>(blocked)});
    page.ScrollView({.id = kScrollId, .gap = 0, .immediate_focus_reveal = true}, [&] {
      ++body_calls;
      page.Spacer(60);
      page.Button({.id = kFirstRowId, .height = 20});
    });
    CHECK(body_calls == 1 && scroll.offset == 0.0f && scroll.max_offset == 40.0f);
  }
  return true;
}

bool ImmediateScrollRevealMeasuresNestedViewsOncePerPass() {
  FrameStorage frame;
  FocusManager focus;
  constexpr WidgetId kInner = 82;
  int outer_calls = 0;
  int inner_calls = 0;
  int interactions = 0;
  const auto build = [&] {
    frame.hits.Clear();
    outer_calls = inner_calls = interactions = 0;
    PageBuilder page({.viewport = {0, 0, 100, 40}, .state_store = &frame.state,
                      .next_hits = &frame.hits, .focus = &focus});
    page.ScrollView({.id = kScrollId, .gap = 0, .immediate_focus_reveal = true}, [&] {
      ++outer_calls;
      page.Spacer(60);
      page.ScrollView({.id = kInner, .gap = 0, .height = 30, .immediate_focus_reveal = true},
                      [&] {
        ++inner_calls;
        page.Spacer(90);
        page.CustomInteractive({.id = kFirstRowId, .height = 30},
                               [&](Canvas*, const CustomInteraction&) { ++interactions; });
      });
    });
  };
  build();
  CHECK(outer_calls == 1 && inner_calls == 1 && focus.SetFocus(kFirstRowId, frame.hits));
  build();
  CHECK(outer_calls == 2 && inner_calls == 3 && interactions == 1);
  CHECK(frame.state.Find(kScrollId)->scroll.offset == 50.0f &&
        frame.state.Find(kInner)->scroll.offset == 90.0f);
  CHECK(SameRect(frame.hits.FindById(kFirstRowId)->bounds, {0, 10, 100, 30}));
  return true;
}

bool ImmediateScrollRevealProjectsNewNestedScrollState() {
  FrameStorage frame;
  FocusManager focus;
  constexpr WidgetId kInner = 82;
  constexpr Rect kOuterViewport{0, 0, 100, 40};
  const auto build = [&](bool moved) {
    frame.hits.Clear();
    PageBuilder page({.viewport = kOuterViewport, .state_store = &frame.state,
                      .next_hits = &frame.hits, .focus = &focus});
    page.ScrollView({.id = kScrollId, .gap = 0, .immediate_focus_reveal = true}, [&] {
      if (moved) {
        page.Spacer(60);
        page.ScrollView({.id = kInner, .gap = 0, .height = 30, .immediate_focus_reveal = true},
                        [&] {
          page.Spacer(90);
          page.Button({.id = kFirstRowId, .height = 30});
        });
        page.Spacer(130);
      } else {
        page.Button({.id = kFirstRowId, .height = 30});
      }
    });
    return page.Diagnostics().dropped_slots == 0;
  };

  CHECK(build(false) && frame.state.Find(kInner) == nullptr &&
        focus.SetFocus(kFirstRowId, frame.hits));
  CHECK(build(true) && focus.Focused() == kFirstRowId);
  const auto* hit = frame.hits.FindById(kFirstRowId);
  CHECK(hit != nullptr && SameRect(hit->bounds, {0, 10, 100, 30}));
  CHECK(kOuterViewport.Contains(hit->bounds) &&
        frame.state.Find(kScrollId)->scroll.offset == 50.0f &&
        frame.state.Find(kInner)->scroll.offset == 90.0f);
  return true;
}

template <typename T>
struct CountedReadBinding {
  T value{};
  mutable int reads = 0;

  Binding<T> Bind() {
    return Binding<T>::FromCallbacks(this, [](const void* data) {
      const auto& self = *static_cast<const CountedReadBinding*>(data);
      ++self.reads;
      return self.value;
    });
  }
};

bool ImmediateScrollRevealReadsBindingsOnlyInFormalPass() {
  FrameStorage frame;
  FocusManager focus;
  CHECK(frame.hits.Register({kFirstRowId, {0, 0, 100, 20}, 0, true}));
  CHECK(focus.SetFocus(kFirstRowId, frame.hits));
  CountedReadBinding<int> roller{1};
  CountedReadBinding<int> segmented{1};
  CountedReadBinding<bool> toggle{true};
  CountedReadBinding<float> slider{50.0f};
  const char* options[]{"One", "Two"};
  int passes = 0;
  std::array<int, 4> measurement_reads{};
  PageBuilder page({.viewport = {0, 0, 100, 40}, .state_store = &frame.state,
                    .focus = &focus});
  page.ScrollView({.id = kScrollId, .gap = 0, .immediate_focus_reveal = true}, [&] {
    page.Roller({.options = options, .option_count = 2, .selected = roller.Bind(), .height = 24});
    page.SegmentedControl({.options = options, .option_count = 2, .selected = segmented.Bind()});
    page.Switch({.value = toggle.Bind()});
    page.Slider({.value = slider.Bind()});
    page.Button({.id = kFirstRowId, .height = 20});
    if (++passes == 1) {
      measurement_reads = {roller.reads, segmented.reads, toggle.reads, slider.reads};
    }
  });
  CHECK(passes == 2 && measurement_reads == std::array<int, 4>{});
  CHECK(roller.reads == 1 && segmented.reads == 1 && toggle.reads == 1 && slider.reads == 1);
  return true;
}

bool ImmediateScrollRevealRestoresCombinedBuilderState() {
  struct Snapshot {
    WidgetId id = kInvalidWidgetId;
    Rect rect{};
    int16_t gap = 0;
    const void* style_data = nullptr;
    PageDiagnostics diagnostics{};
  };
  auto base_theme = DefaultDarkTheme();
  base_theme.gap = 3;
  auto local_theme = DefaultLightTheme();
  local_theme.gap = 9;
  StyleHooks base_styles{.user_data = &base_theme};
  StyleHooks local_styles{.user_data = &local_theme};
  std::array<Snapshot, 3> single_pass{};
  for (const bool immediate : {false, true}) {
    FrameStorage frame;
    FocusManager focus;
    HitRegistry rejected_hits;
    CHECK(frame.hits.Register({kFirstRowId, {0, 0, 100, 20}, 0, true}));
    CHECK(focus.SetFocus(kFirstRowId, frame.hits));
    std::array<Snapshot, 3> rendered{};
    PageDiagnostics entry_diagnostics{};
    int passes = 0;
    PageBuilder page({.viewport = kScreen, .state_store = &frame.state,
                      .next_hits = &rejected_hits, .focus = &focus,
                      .theme = &base_theme, .styles = &base_styles});
    const auto capture = [&](Snapshot& output) {
      page.CustomInteractive({.height = 12}, [&](Canvas*, const CustomInteraction& info) {
        output = {info.id, info.rect, page.CurrentTheme().gap, page.CurrentStyles().user_data,
                  page.Diagnostics()};
      });
    };
    page.PushId("outer");
    page.Button({.height = 14});
    CHECK(page.Diagnostics().dropped_hits == 1);
    page.ScrollView({.height = 50, .immediate_focus_reveal = immediate}, [&] {
      ++passes;
      entry_diagnostics = page.Diagnostics();
      capture(rendered[0]);
      page.PopId();
      page.PushId("replacement");
      page.WithTheme(local_theme, [&] {
        page.WithStyles(local_styles, [&] {
          capture(rendered[1]);
          if (page.CurrentStyles().user_data == &local_theme) {
            return;
          }
          page.Spacer(100);
        });
      });
    });
    capture(rendered[2]);
    CHECK(passes == (immediate ? 2 : 1) && page.Diagnostics().dropped_hits == 4);
    CHECK(entry_diagnostics.dropped_hits == 1 && entry_diagnostics.dropped_cmds == 0 &&
          entry_diagnostics.dropped_slots == 0);
    CHECK(rendered[0].gap == base_theme.gap && rendered[0].style_data == &base_theme &&
          rendered[0].diagnostics.dropped_hits == 2);
    CHECK(rendered[1].gap == local_theme.gap && rendered[1].style_data == &local_theme);
    CHECK(rendered[2].gap == base_theme.gap && rendered[2].style_data == &base_theme);
    if (!immediate) {
      single_pass = rendered;
      continue;
    }
    for (std::size_t i = 0; i < rendered.size(); ++i) {
      const auto& actual = rendered[i];
      const auto& expected = single_pass[i];
      CHECK(actual.id == expected.id && SameRect(actual.rect, expected.rect));
      CHECK(actual.gap == expected.gap && actual.style_data == expected.style_data);
      CHECK(actual.diagnostics.dropped_cmds == expected.diagnostics.dropped_cmds &&
            actual.diagnostics.dropped_hits == expected.diagnostics.dropped_hits &&
            actual.diagnostics.dropped_slots == expected.diagnostics.dropped_slots);
    }
  }
  return true;
}

bool ImmediateScrollRevealLeavesExplicitWidgetStatesUntouchedDuringMeasurement() {
  FrameStorage frame;
  FocusManager focus;
  CHECK(frame.hits.Register({kFirstRowId, {0, 0, 100, 20}, 0, true}));
  CHECK(focus.SetFocus(kFirstRowId, frame.hits));

  const char* options[]{"First", "Second"};
  int selected = 0;
  RollerState roller;
  roller.SnapTo(0, 20);
  roller.last_option_count = 2;
  roller.active = true;
  roller.visual_offset = 18.0;
  roller.velocity = 15.0f;
  NumberFlowState flow;
  flow.SnapTo(1);
  int body_calls = 0;
  bool measured_without_writes = false;
  PageBuilder page({.viewport = {0, 0, 100, 40}, .state_store = &frame.state,
                    .focus = &focus, .dt_ms = 16});
  page.ScrollView({.id = kScrollId, .gap = 0, .immediate_focus_reveal = true}, [&] {
    ++body_calls;
    page.Roller({.options = options, .option_count = 2,
                 .selected = Binding<int>::FromPointer(&selected), .state = &roller,
                 .item_height = 20, .height = 30, .motion = MotionMode::kEnabled});
    page.NumberFlow({.value = 8, .state = &flow, .height = 30, .motion = MotionMode::kEnabled});
    page.Button({.id = kFirstRowId, .height = 20});
    if (body_calls == 1) {
      measured_without_writes = selected == 0 && roller.visual_offset == 18.0 &&
                                roller.velocity == 15.0f && !roller.has_target &&
                                flow.last_value == 1 && !flow.width_initialized &&
                                frame.state.Count() == 1;
    }
  });
  CHECK(body_calls == 2 && measured_without_writes && selected == 1 && roller.has_target &&
        flow.last_value == 8 && flow.width_initialized);
  return true;
}

bool HorizontalScrollAndWideLogicalPlacement() {
  FrameStorage frame;
  FocusManager focus;
  constexpr Rect kViewport{10, 10, 42, 20};
  struct ScrollbarCapture {
    Rect viewport;
    ScrollbarState state;
    int draws;
  } bar{};
  const StyleHooks styles{
      .user_data = &bar,
      .draw_scrollbar = [](Canvas&, WidgetId, const Rect& viewport, const ScrollbarState& state,
                           const Theme&, void* data) {
        auto& capture = *static_cast<ScrollbarCapture*>(data);
        capture.viewport = viewport;
        capture.state = state;
        ++capture.draws;
      }};
  const auto build = [&](UiStateStore* store) {
    frame.hits.Clear();
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = kViewport,
                      .state_store = store,
                      .next_hits = &frame.hits,
                      .focus = &focus,
                      .styles = &styles});
    page.ScrollView({.id = kScrollId, .axis = Axis::kHorizontal, .gap = 0}, [&] {
      page.Button({.id = kFirstRowId, .label = "A", .width = 20, .height = 18});
      page.Spacer(32767);
      page.VStack({.width = 20}, [&] {
        page.ListItem({.id = kFirstRowId + 1, .title = "B", .height = 18});
      });
    });
  };
  build(nullptr);
  CHECK(bar.draws == 1 && SameRect(bar.viewport, kViewport) &&
        bar.state.axis == Axis::kHorizontal && bar.state.offset == 0.0f &&
        bar.state.max_offset == 32765.0f && bar.state.viewport_extent == 42 &&
        bar.state.content_extent == 32767);
  CHECK(frame.hits.FindById(kFirstRowId + 1)->bounds.Empty());
  CHECK(focus.SetFocus(kFirstRowId + 1, frame.hits));
  build(&frame.state);
  CHECK(bar.state.offset == bar.state.max_offset);
  build(&frame.state);
  CHECK(SameRect(frame.hits.FindById(kFirstRowId + 1)->bounds, {32, 10, 20, 18}));
  CHECK(frame.hits.HitTest({42, 18}) == kFirstRowId + 1);
  return true;
}

}

bool RunTests() {
  return SliderCancelsPressWhenAnotherWidgetReceivesPointerDown() &&
         CustomInteractiveScrollFollowsKeyboardAndEncoder() &&
         CustomInteractiveScrollCancelsPointerPress() && ScrollViewCancelsSliderDragOnTakeover() &&
         ScrollViewClipsDrawingAndTouch() && ScrollViewSliderUsesFullTrack(Axis::kHorizontal) &&
         ScrollViewSliderUsesFullTrack(Axis::kVertical) &&
         ScrollViewTracksRealDragThroughDirectionChanges() &&
         ScrollViewAppliesThresholdDisplacementOnce() &&
         ScrollViewPreservesFlingWithFocusedChild() &&
         NestedScrollViewsAssignDragToOwningAncestor() && ScrolledListAndModalMatchFullRedraw() &&
         ScrollViewFollowsKeyboardAndEncoder() &&
         ImmediateScrollRevealPreservesIdsAndHandlesInputOnce() &&
         ImmediateScrollRevealPreservesExternalFocusAndDrag() &&
         ImmediateScrollRevealSkipsDraggingAndModalLayers() &&
         ImmediateScrollRevealMeasuresNestedViewsOncePerPass() &&
         ImmediateScrollRevealProjectsNewNestedScrollState() &&
         ImmediateScrollRevealReadsBindingsOnlyInFormalPass() &&
         ImmediateScrollRevealRestoresCombinedBuilderState() &&
         ImmediateScrollRevealLeavesExplicitWidgetStatesUntouchedDuringMeasurement() &&
         HorizontalScrollAndWideLogicalPlacement();
}
