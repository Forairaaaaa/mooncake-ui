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

bool IconsAndListItemsUseDefaultsAndHooks() {
  FrameStorage frame;
  constexpr auto kTint = Color::FromHex(0x2288dd);
  constexpr WidgetId kIconId = 100;
  constexpr WidgetId kRowId = 101;
  const GestureEvent tap{.type = GestureType::kTap, .start_pos = {16, 30}, .pos = {16, 30}};
  PageBuilder page({.canvas = &frame.canvas,
                    .viewport = kScreen,
                    .state_store = &frame.state,
                    .next_hits = &frame.hits,
                    .gesture = &tap});
  Rect icon_rect;
  Rect next_label;
  page.HStack({.gap = 2, .height = 8}, [&] {
    icon_rect = page.Icon({.id = kIconId, .asset = &kIcon, .color_override = kTint,
                           .use_color_override = true, .height = 5});
    constexpr AlphaMaskAsset kNullAsset{};
    page.Icon({.asset = &kNullAsset});
    next_label = page.Label({.text = "A"});
  });
  CHECK(SameRect(icon_rect, {0, 0, 3, 5}) && next_label.x == 5);
  const auto* icon = frame.list.FindById(SubDrawId(kIconId, 0));
  CHECK(icon != nullptr && icon->type == CmdType::kAlphaMask && icon->color.b == kTint.b);
  CHECK(SameRect(icon->bounds, {0, 2, 3, 1}));
  const ListItemProps row{.id = kRowId, .title = "Main", .subtitle = "Sub", .trailing_text = "On",
                          .icon = &kIcon, .show_chevron = true};
  CHECK(page.ListItem(row).clicked);
  CHECK(frame.hits.FindById(kRowId)->bounds.height == 48);
  const CmdType row_types[] = {CmdType::kRoundRect, CmdType::kAlphaMask, CmdType::kText,
                              CmdType::kText, CmdType::kText, CmdType::kLine, CmdType::kLine};
  for (uint32_t i = 0; i < std::size(row_types); ++i) {
    const auto* command = frame.list.FindById(SubDrawId(kRowId, i));
    CHECK(command != nullptr && command->type == row_types[i]);
  }
  CHECK(page.Diagnostics().dropped_cmds == 0);
  DisplayList empty_list(nullptr, 0);
  Canvas empty_canvas(empty_list, kScreen);
  PageBuilder empty_page({.canvas = &empty_canvas, .viewport = kScreen, .gesture = &tap});
  auto disabled = row;
  disabled.enabled = false;
  CHECK(!empty_page.ListItem(disabled).clicked && empty_page.Diagnostics().dropped_cmds == 7);

  int hook_calls = 0;
  const StyleHooks hooks{nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                         nullptr, &hook_calls};
  CHECK(hooks.draw_icon == nullptr && hooks.user_data == &hook_calls);
  auto custom = hooks;
  custom.draw_icon = [](Canvas&, WidgetId, const Rect&, const IconProps&, const Theme&,
                        void* data) {
    ++*static_cast<int*>(data);
  };
  custom.draw_list_item = [](Canvas&, WidgetId, const Rect&, const ListItemProps&,
                             const ClickableResult&, const Theme&, void* data) {
    ++*static_cast<int*>(data);
  };
  PageBuilder custom_page({.canvas = &frame.canvas, .viewport = kScreen, .styles = &custom});
  custom_page.Icon({.asset = &kIcon});
  custom_page.ListItem(row);
  CHECK(hook_calls == 2);
  return true;
}

bool StudioThemeTokens() {
  constexpr Color Theme::* kTokens[] = {
      &Theme::bg,         &Theme::surface,      &Theme::surface_pressed,
      &Theme::accent,     &Theme::accent_muted, &Theme::border,
      &Theme::focus_ring, &Theme::text_primary, &Theme::text_secondary,
      &Theme::disabled,   &Theme::on_accent,    &Theme::on_danger,
  };
  constexpr uint8_t kDark[] = {0x00, 0x18, 0x28, 0xf7, 0x38, 0x28,
                               0x8c, 0xf7, 0xa5, 0x5a, 0x08, 0xff};
  constexpr uint8_t kLight[] = {0xef, 0xff, 0xe7, 0x10, 0xd6, 0xe7,
                                0x52, 0x10, 0x6b, 0xad, 0xff, 0xff};
  constexpr bool kExactNeutral[] = {true,  true,  false, true,  false, false,
                                    false, true,  false, false, true,  true};
  const auto dark = DefaultDarkTheme();
  const auto light = DefaultLightTheme();
  for (std::size_t i = 0; i < std::size(kTokens); ++i) {
    const auto token = kTokens[i];
    CHECK(SameColor(dark.*token, Color::FromRgb(kDark[i], kDark[i], kDark[i])));
    CHECK(SameColor(light.*token, Color::FromRgb(kLight[i], kLight[i], kLight[i])));
    for (const auto color : {dark.*token, light.*token}) {
      const uint16_t rgb565 = color.ToRgb565();
      const int r5 = rgb565 >> 11;
      const int g6 = (rgb565 >> 5) & 63;
      const int b5 = rgb565 & 31;
      const int r8 = (r5 << 3) | (r5 >> 2);
      const int g8 = (g6 << 2) | (g6 >> 4);
      const int diff = g8 >= r8 ? g8 - r8 : r8 - g8;
      CHECK(r5 == b5 && diff <= (kExactNeutral[i] ? 0 : 2));
    }
  }
  for (const auto& theme : {dark, light}) {
    CHECK(theme.radius == 8 && theme.padding == 10 && theme.gap == 8);
    CHECK(theme.button_height == 34 && theme.slider_height == 28 && theme.progress_height == 6);
    CHECK(theme.switch_width == 42 && theme.switch_height == 24 && theme.caption_font == nullptr);
  }
  return true;
}

bool StudioButtonAndCardStyles() {
  FrameStorage frame;
  const Theme theme = DefaultLightTheme();
  const InputEvent press{.type = InputEventType::kPointerDown, .pos = {60, 15}};
  const auto build = [&](bool enabled, const InputEvent* input = nullptr) {
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = kScreen,
                      .state_store = &frame.state,
                      .input = input,
                      .theme = &theme});
    return page.Button(
        {.id = 1, .label = "Apply", .enabled = enabled, .variant = ButtonVariant::kPrimary});
  };
  CHECK(!build(true).pressed);
  const auto* fill = frame.list.FindById(SubDrawId(1, 0));
  const auto* text = frame.list.FindById(SubDrawId(1, 2));
  CHECK(fill != nullptr && fill->type == CmdType::kRoundRect &&
        fill->payload.round_rect.radius == 17 &&
        fill->payload.round_rect.border_width == 0 && SameColor(fill->color, theme.accent));
  CHECK(text != nullptr && SameColor(text->color, theme.on_accent) &&
        SameRect(text->clip, {10, 0, 140, 34}));
  CHECK(build(true, &press).pressed);
  CHECK(frame.list.Data()[0].color.r > theme.accent.r &&
        frame.list.Data()[0].color.r < theme.text_secondary.r);
  CHECK(!build(false).pressed);
  CHECK(SameColor(frame.list.Data()[0].color, theme.disabled) &&
        frame.list.Data()[0].payload.round_rect.border_width == 0 &&
        SameColor(frame.list.Data()[1].color, theme.on_accent));

  frame.list.Clear();
  PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .theme = &theme});
  page.Button({.id = 2, .label = "Cancel"});
  page.Card({.id = 5, .height = 36}, [] {});
  page.ProgressArc({.id = 6, .value = 0.5f, .size = 24});
  fill = frame.list.FindById(SubDrawId(2, 0));
  CHECK(fill != nullptr && fill->payload.round_rect.border_width == 1 &&
        fill->payload.round_rect.radius == 17 && SameColor(fill->color, theme.surface));
  const auto* card = frame.list.FindById(SubDrawId(5, 0));
  CHECK(card != nullptr && card->payload.round_rect.radius == theme.radius + 2);
  const auto* arc_fill = frame.list.FindById(SubDrawId(6, 1));
  CHECK(arc_fill != nullptr && SameColor(arc_fill->color, theme.accent));
  return true;
}

bool StudioSwitchTones(Theme theme, bool dark) {
  constexpr WidgetId kSwitchId = 3;
  const InputEvent press{.type = InputEventType::kPointerDown, .pos = {20, 12}};
  const auto check = [&](bool checked, bool enabled, bool pressed, Color track_color,
                         Color thumb_color, int16_t border_width) {
    FrameStorage frame;
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = kScreen,
                      .state_store = &frame.state,
                      .input = pressed ? &press : nullptr,
                      .theme = &theme});
    const auto state = page.Switch({.id = kSwitchId, .value = Binding<bool>::FromPointer(&checked),
                                   .enabled = enabled});
    CHECK(state.checked == checked && state.pressed == pressed);
    const auto* track = frame.list.FindById(SubDrawId(kSwitchId, 0));
    const auto* thumb = frame.list.FindById(SubDrawId(kSwitchId, 1));
    const int16_t thumb_x = checked ? 21 : 3;
    CHECK(track != nullptr && SameRect(track->bounds, {0, 0, 42, 24}) &&
          SameColor(track->color, track_color));
    CHECK(thumb != nullptr && SameRect(thumb->bounds, {thumb_x, 3, 18, 18}) &&
          SameColor(thumb->color, thumb_color) &&
          thumb->payload.round_rect.border_width == border_width);
    if (border_width != 0) {
      CHECK(SameColor(thumb->payload.round_rect.border_color, theme.border));
    }
    return true;
  };
  const Color off_thumb = dark ? theme.text_secondary : theme.surface;
  const Color disabled_thumb = dark ? theme.surface_pressed : theme.surface;
  CHECK(check(false, true, false, theme.accent_muted, off_thumb, 0));
  CHECK(check(false, true, true, theme.surface_pressed, off_thumb, 0));
  CHECK(check(true, true, false, theme.accent, theme.on_accent, 0));
  CHECK(check(true, false, false, theme.disabled, disabled_thumb, 0));
  CHECK(check(false, false, false, theme.disabled, disabled_thumb, 0));
  theme.accent = Color::FromHex(0x3878a8);
  theme.on_accent = Color::FromHex(0xf0f8f8);
  CHECK(check(true, true, false, theme.accent, theme.on_accent, 0));
  return true;
}

bool StudioSliderTones(const Theme& theme, bool dark) {
  constexpr WidgetId kSliderId = 4;
  const InputEvent press{.type = InputEventType::kPointerDown, .pos = {60, 15}};
  const auto check = [&](bool enabled, bool dragged) {
    FrameStorage frame;
    float value = 40.0f;
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = kScreen,
                      .state_store = &frame.state,
                      .input = dragged ? &press : nullptr,
                      .theme = &theme});
    const auto state = page.Slider(
        {.id = kSliderId, .value = Binding<float>::FromPointer(&value), .enabled = enabled});
    CHECK(state.dragging == dragged);
    const auto* track = frame.list.FindById(SubDrawId(kSliderId, 0));
    const auto* fill = frame.list.FindById(SubDrawId(kSliderId, 1));
    const auto* thumb = frame.list.FindById(SubDrawId(kSliderId, 2));
    CHECK(track != nullptr && track->bounds.height == 4 && track->payload.round_rect.radius == 2 &&
          SameColor(track->color, theme.accent_muted));
    CHECK(fill != nullptr && SameColor(fill->color, enabled ? theme.accent : theme.disabled));
    const Color enabled_thumb = dark ? theme.text_primary : theme.surface;
    CHECK(thumb != nullptr && thumb->bounds.height == 14 &&
          SameColor(thumb->color, enabled ? enabled_thumb : theme.disabled));
    const bool outlined = enabled && (!dark || dragged);
    CHECK(thumb->payload.round_rect.border_width == (outlined ? 1 : 0));
    if (outlined) {
      CHECK(SameColor(thumb->payload.round_rect.border_color,
                      dark ? theme.border : (dragged ? theme.accent : theme.disabled)));
    }
    return true;
  };
  CHECK(check(true, false));
  CHECK(check(true, true));
  CHECK(check(false, false));
  return true;
}

bool ButtonPillFocusAndHoldProgress() {
  constexpr WidgetId kButtonId = 6;
  const Theme theme = DefaultLightTheme();
  const InputEvent press{.type = InputEventType::kKeyDown, .key = KeyCode::kSelect};
  for (const int16_t width : {64, 8}) {
    for (const auto variant : {ButtonVariant::kPrimary, ButtonVariant::kSecondary}) {
      FrameStorage frame;
      const ButtonProps props{.id = kButtonId, .hold_confirm_ms = 20, .width = width,
                              .variant = variant};
      PageBuilder register_hit({.viewport = kScreen, .next_hits = &frame.hits, .theme = &theme});
      register_hit.Button(props);
      FocusManager focus;
      CHECK(focus.SetFocus(kButtonId, frame.hits));
      PageBuilder page({.canvas = &frame.canvas,
                        .viewport = kScreen,
                        .state_store = &frame.state,
                        .focus = &focus,
                        .input = &press,
                        .dt_ms = 20,
                        .theme = &theme});
      const auto result = page.Button(props);
      CHECK(result.focused && result.confirmed && result.hold_progress == 1.0f);
      const auto* face = frame.list.FindById(SubDrawId(kButtonId, 0));
      const auto* progress = frame.list.FindById(SubDrawId(kButtonId, 1));
      const auto* ring = frame.list.FindById(SubDrawId(kButtonId, 3));
      const bool primary = variant == ButtonVariant::kPrimary;
      const int radius = width == 64 ? 17 : 4;
      const int inset = width == 64 ? 17 : 3;
      CHECK(face != nullptr && face->payload.round_rect.radius == radius - (primary ? 2 : 0));
      CHECK(ring != nullptr && ring->payload.round_rect.radius == radius &&
            SameColor(ring->payload.round_rect.border_color, theme.focus_ring));
      CHECK(progress != nullptr && progress->type == CmdType::kFillRect &&
            SameColor(progress->color, primary ? theme.on_accent : theme.text_secondary) &&
            SameRect(progress->bounds, {static_cast<int16_t>(inset),
                                        static_cast<int16_t>(primary ? 28 : 30),
                                        static_cast<int16_t>(width - 2 * inset), 2}));
    }
  }
  return true;
}

bool SegmentedControlInteractionAndStyle(const Theme& theme, bool dark) {
  FrameStorage frame;
  const char* const options[] = {"First", "Second", "Third"};
  Observable<int> selected{-5};
  SegmentedControlProps props{.id = 17,
                              .options = options,
                              .option_count = std::size(options),
                              .selected = Binding<int>::FromObservable(selected),
                              .width = 101};
  FocusManager focus;
  const auto build = [&](const InputEvent* input = nullptr, const GestureEvent* gesture = nullptr) {
    frame.hits.Clear();
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = kScreen,
                      .next_hits = &frame.hits,
                      .focus = &focus,
                      .input = input,
                      .gesture = gesture,
                      .theme = &theme});
    return page.SegmentedControl(props);
  };
  const auto initial = build();
  CHECK(initial.selected == 0 && !initial.changed && !initial.focused && selected.Get() == -5);
  const auto* hit = frame.hits.FindById(props.id);
  CHECK(hit != nullptr && SameRect(hit->bounds, {0, 0, 101, 34}));
  const auto* track = frame.list.FindById(SubDrawId(props.id, 0));
  CHECK(track != nullptr && track->payload.round_rect.radius == 17 &&
        SameColor(track->color, dark ? theme.surface : theme.surface_pressed) &&
        track->payload.round_rect.border_width == 1 &&
        SameColor(track->payload.round_rect.border_color, theme.border));
  InputEvent right{.type = InputEventType::kKeyDown, .key = KeyCode::kRight};
  CHECK(!build(&right).changed);
  GestureEvent tap{.type = GestureType::kTap, .pos = {33, 10}};
  CHECK(!build(nullptr, &tap).changed);
  tap.pos.x = 34;
  CHECK(build(nullptr, &tap).changed && selected.Get() == 1);
  const auto* highlight = frame.list.FindById(SubDrawId(props.id, 1));
  CHECK(highlight != nullptr && highlight->payload.round_rect.radius == 15 &&
        highlight->bounds.x == 35 &&
        SameColor(highlight->color, dark ? theme.accent_muted : theme.surface) &&
        highlight->payload.round_rect.border_width == 0);
  const auto* active_text = frame.list.FindById(SubDrawId(props.id, 4));
  const auto* inactive_text = frame.list.FindById(SubDrawId(props.id, 3));
  CHECK(active_text != nullptr && SameColor(active_text->color, theme.text_primary));
  CHECK(inactive_text != nullptr && SameColor(inactive_text->color, theme.text_secondary));
  CHECK(!build(nullptr, &tap).changed);
  tap.pos.x = 101;
  CHECK(!build(nullptr, &tap).changed && selected.Get() == 1);

  CHECK(focus.SetFocus(props.id, frame.hits));
  const auto focused = build(&right);
  CHECK(focused.changed && focused.focused && focused.selected == 2 && selected.Get() == 2);
  const auto* ring = frame.list.FindById(SubDrawId(props.id, 2));
  CHECK(ring != nullptr && ring->payload.round_rect.radius == 17 &&
        SameColor(ring->payload.round_rect.border_color, theme.focus_ring));
  CHECK(!build(&right).changed);
  const InputEvent left{.type = InputEventType::kKeyDown, .key = KeyCode::kLeft};
  CHECK(build(&left).selected == 1 && selected.Get() == 1);
  const InputEvent encoder{.type = InputEventType::kEncoderDelta, .encoder_delta = -3};
  CHECK(build(&encoder).selected == 0 && selected.Get() == 0);
  selected.Set(99);
  CHECK(build().selected == 2 && selected.Get() == 99);
  props.enabled = false;
  tap.pos.x = 0;
  const auto disabled = build(&left, &tap);
  CHECK(!disabled.changed && !disabled.focused && disabled.selected == 2 && selected.Get() == 99);
  const auto* disabled_text = frame.list.FindById(SubDrawId(props.id, 3));
  CHECK(disabled_text != nullptr && SameColor(disabled_text->color, theme.disabled));
  const auto* selected_disabled_text = frame.list.FindById(SubDrawId(props.id, 5));
  CHECK(selected_disabled_text != nullptr &&
        SameColor(selected_disabled_text->color, theme.disabled));
  return true;
}

bool SegmentedControlBoundariesAndStyleHook() {
  FrameStorage frame;
  int selected = 0;
  const char* const options[] = {nullptr, "Middle", "Last"};
  SegmentedControlProps props{.id = 13,
                              .options = options,
                              .option_count = std::size(options),
                              .selected = Binding<int>::FromPointer(&selected),
                              .width = 2};
  const GestureEvent tap{.type = GestureType::kTap, .pos = {1, 2}};
  const auto context = PageContext{.canvas = &frame.canvas, .viewport = kScreen, .gesture = &tap};
  PageBuilder narrow(context);
  CHECK(narrow.SegmentedControl(props).changed && selected == 1);
  CHECK(narrow.Diagnostics().dropped_cmds == 0);
  const auto* frame_cmd = frame.list.FindById(SubDrawId(props.id, 0));
  const auto* highlight = frame.list.FindById(SubDrawId(props.id, 1));
  CHECK(frame_cmd != nullptr && frame_cmd->payload.round_rect.radius == 1);
  CHECK(highlight != nullptr && highlight->payload.round_rect.radius == 0);

  frame.list.Clear();
  props.option_count = 1;
  PageBuilder single(context);
  const auto one = single.SegmentedControl(props);
  CHECK(one.selected == 0 && !one.changed && frame.list.Count() == 2);
  const auto count = frame.list.Count();
  props.option_count = 0;
  const auto empty = single.SegmentedControl(props);
  CHECK(empty.selected == 0 && !empty.changed && !empty.focused && frame.list.Count() == count);
  props.option_count = std::size(options);
  props.options = nullptr;
  CHECK(!single.SegmentedControl(props).changed && frame.list.Count() == count);

  props.options = options;
  props.width = 100;
  DisplayList full_list(nullptr, 0);
  Canvas full_canvas(full_list, kScreen);
  PageBuilder full({.canvas = &full_canvas, .viewport = kScreen});
  full.SegmentedControl(props);
  CHECK(full.Diagnostics().dropped_cmds == 4);

  SegmentedControlResult observed;
  const StyleHooks styles{
      .user_data = &observed,
      .draw_segmented = [](Canvas&, WidgetId, const Rect&, const SegmentedControlProps&,
                           const SegmentedControlResult& state, const Theme&,
                           void* data) { *static_cast<SegmentedControlResult*>(data) = state; },
  };
  frame.list.Clear();
  auto custom_context = context;
  custom_context.styles = &styles;
  PageBuilder custom(custom_context);
  CHECK(custom.SegmentedControl(props).changed && observed.changed && observed.selected == 0);
  CHECK(frame.list.Count() == 0);
  return true;
}

bool SegmentedControlReportsCommittedBindingValue() {
  const char* const options[]{"First", "Middle", "Last"};
  const GestureEvent tap{.type = GestureType::kTap, .pos = {140, 5}};
  for (const bool writable : {false, true}) {
    for (const int max_selected : {0, 1}) {
      struct Model {
        int selected;
        int max_selected;
        int writes;
      } model{0, max_selected, 0};
      const auto getter = [](const void* data) {
        return static_cast<const Model*>(data)->selected;
      };
      const auto setter = [](void* data, const int& next) {
        auto& value = *static_cast<Model*>(data);
        value.selected = std::min(next, value.max_selected);
        ++value.writes;
      };
      FrameStorage frame;
      PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .gesture = &tap});
      const auto result = page.SegmentedControl(
          {.id = 1, .options = options, .option_count = std::size(options),
           .selected = Binding<int>::FromCallbacks(&model, getter, writable ? +setter : nullptr),
           .motion = MotionMode::kDisabled});
      const int expected = writable ? max_selected : 0;
      CHECK(result.selected == expected && result.changed == (expected != 0) &&
            result.visual_position == expected && model.selected == expected &&
            model.writes == writable);
    }
  }
  return true;
}

constexpr WidgetId kMotionSwitchId = 201;
constexpr WidgetId kMotionSegmentedId = 202;
constexpr WidgetId kMotionSliderId = 203;
constexpr WidgetId kMotionBarId = 204;
constexpr WidgetId kMotionArcId = 205;
constexpr const char* kMotionOptions[] = {"One", "Two", "Three"};

struct MotionFrame {
  ToggleableResult toggle;
  SegmentedControlResult segment;
  RangeResult range;
  PageDiagnostics diagnostics;
  std::array<int, 5> geometry{};
  Color track;
  Color thumb;
};

struct MotionPage {
  FrameStorage storage;
  Theme theme = DefaultDarkTheme();
  Observable<bool> checked{true};
  Observable<int> selected{2};
  Observable<float> slider{70.0f};
  float bar = 0.8f;
  float arc = 0.75f;

  MotionPage() { theme.animate_widgets = true; }

  MotionFrame Build(UiStateStore* store, MotionMode motion = MotionMode::kInherit,
                    const InputEvent* input = nullptr, const FocusManager* focus = nullptr) {
    storage.list.Clear();
    storage.hits.Clear();
    PageBuilder page({.canvas = &storage.canvas,
                      .viewport = kScreen,
                      .state_store = store,
                      .next_hits = &storage.hits,
                      .focus = focus,
                      .input = input,
                      .theme = &theme});
    MotionFrame frame;
    frame.toggle = page.Switch({.id = kMotionSwitchId,
                                .value = Binding<bool>::FromObservable(checked),
                                .motion = motion});
    frame.segment = page.SegmentedControl({.id = kMotionSegmentedId,
                                           .options = kMotionOptions,
                                           .option_count = std::size(kMotionOptions),
                                           .selected = Binding<int>::FromObservable(selected),
                                           .width = 101,
                                           .motion = motion});
    frame.range = page.Slider({.id = kMotionSliderId,
                               .value = Binding<float>::FromObservable(slider),
                               .step = 5.0f,
                               .motion = motion});
    page.ProgressBar({.id = kMotionBarId, .value = bar, .motion = motion});
    page.ProgressArc({.id = kMotionArcId, .value = arc, .size = 24, .motion = motion});
    frame.diagnostics = page.Diagnostics();
    const auto* thumb = storage.list.FindById(SubDrawId(kMotionSwitchId, 1));
    const auto* track = storage.list.FindById(SubDrawId(kMotionSwitchId, 0));
    const auto* segment = storage.list.FindById(SubDrawId(kMotionSegmentedId, 1));
    const auto* knob = storage.list.FindById(SubDrawId(kMotionSliderId, 2));
    const auto* fill = storage.list.FindById(SubDrawId(kMotionBarId, 1));
    const auto* sweep = storage.list.FindById(SubDrawId(kMotionArcId, 1));
    frame.geometry = {thumb != nullptr ? thumb->bounds.x : -1,
                      segment != nullptr ? segment->bounds.x : -1,
                      knob != nullptr ? knob->bounds.x : -1,
                      fill != nullptr ? fill->bounds.width : 0,
                      sweep != nullptr ? sweep->payload.arc.end_deg_10 : -900};
    frame.track = track != nullptr ? track->color : Color{};
    frame.thumb = thumb != nullptr ? thumb->color : Color{};
    return frame;
  }
};

bool MotionScopesRestoreAndSkipDisabledSlots() {
  FrameStorage frame;
  Theme theme = DefaultDarkTheme();
  CHECK(!theme.animate_widgets);
  theme.motion_spring.stiffness = 123.0f;
  PageBuilder page({.viewport = kScreen, .state_store = &frame.state, .theme = &theme});
  page.ProgressBar({.id = 1});
  page.WithMotion(true, [&] {
    page.ProgressBar({.id = 2});
    page.ProgressArc({.id = 3, .motion = MotionMode::kDisabled});
    page.WithMotion(false, [&] {
      page.ProgressArc({.id = 4});
      page.ProgressBar({.id = 5, .motion = MotionMode::kEnabled});
      page.SegmentedControl({.id = 6,
                             .options = kMotionOptions,
                             .option_count = std::size(kMotionOptions),
                             .motion = MotionMode::kEnabled});
    });
    page.ProgressBar({.id = 7});
  });
  page.ProgressBar({.id = 8});
  CHECK(!page.CurrentTheme().animate_widgets && page.CurrentTheme().motion_spring.stiffness == 123);
  CHECK(frame.state.Count() == 4 && page.Diagnostics().dropped_slots == 0);
  for (const WidgetId id : {1u, 3u, 4u, 8u}) {
    CHECK(frame.state.Find(id) == nullptr);
  }
  for (const WidgetId id : {2u, 5u, 6u, 7u}) {
    const auto* slot = frame.state.Find(id);
    CHECK(slot != nullptr && slot->spring_initialized && !slot->spring.active);
  }

  MotionPage demo;
  UiStateStore full(nullptr, 0);
  const auto missing = demo.Build(nullptr);
  const auto overflow = demo.Build(&full);
  const auto disabled = demo.Build(&full, MotionMode::kDisabled);
  CHECK(missing.toggle.visual_position == 1.0f && missing.segment.visual_position == 2.0f);
  CHECK(missing.geometry == overflow.geometry && missing.geometry == disabled.geometry);
  CHECK(overflow.diagnostics.dropped_slots == 5 && disabled.diagnostics.dropped_slots == 2);
  CHECK(!full.HasActiveAnimations() && full.Count() == 0);
  demo.Build(&demo.storage.state, MotionMode::kDisabled);
  CHECK(demo.storage.state.Count() == 2);
  CHECK(demo.storage.state.Find(kMotionSegmentedId) == nullptr &&
        demo.storage.state.Find(kMotionBarId) == nullptr &&
        demo.storage.state.Find(kMotionArcId) == nullptr);
  return true;
}

bool WidgetsAnimateFromFirstFrameAndSettle() {
  MotionPage demo;
  auto& slots = demo.storage.state;
  const auto initial = demo.Build(&slots);
  const auto target_initial = demo.Build(nullptr);
  CHECK(initial.toggle.checked && initial.toggle.visual_position == 1.0f);
  CHECK(initial.segment.selected == 2 && initial.segment.visual_position == 2.0f);
  CHECK(initial.range.normalized == 0.7f && initial.geometry == target_initial.geometry);
  CHECK(slots.Count() == 5 && !slots.HasActiveAnimations() &&
        initial.diagnostics.dropped_slots == 0);

  demo.checked.Set(false);
  demo.selected.Set(0);
  demo.slider.Set(20.0f);
  demo.bar = 0.2f;
  demo.arc = 0.25f;
  const auto launch = demo.Build(&slots);
  const auto target = demo.Build(nullptr);
  CHECK(launch.geometry == initial.geometry && !launch.toggle.checked &&
        launch.segment.selected == 0 && launch.range.normalized == 0.2f);
  CHECK(slots.HasActiveAnimations() && slots.StepAll(16, demo.theme.motion_spring));
  const auto middle = demo.Build(&slots);
  CHECK(middle.toggle.visual_position > 0.0f && middle.toggle.visual_position < 1.0f);
  CHECK(middle.segment.visual_position > 0.0f && middle.segment.visual_position < 2.0f);
  CHECK(middle.track.r < initial.track.r && middle.track.r > target.track.r);
  CHECK(middle.thumb.r > initial.thumb.r && middle.thumb.r < target.thumb.r);
  for (std::size_t i = 0; i < middle.geometry.size(); ++i) {
    CHECK(target.geometry[i] < middle.geometry[i] && middle.geometry[i] < initial.geometry[i]);
  }
  CHECK(middle.range.normalized == 0.2f);
  for (int frame = 0; frame < 120 && slots.HasActiveAnimations(); ++frame) {
    slots.StepAll(16, demo.theme.motion_spring);
    demo.Build(&slots);
  }
  const auto settled = demo.Build(&slots);
  CHECK(!slots.HasActiveAnimations() && settled.geometry == target.geometry);
  CHECK(SameColor(settled.track, target.track) && SameColor(settled.thumb, target.thumb));
  CHECK(settled.toggle.visual_position == 0.0f && settled.segment.visual_position == 0.0f);
  return true;
}

bool MotionSnapsDuringDragAndWhenDisabled() {
  MotionPage demo;
  auto& slots = demo.storage.state;
  demo.Build(&slots);
  FocusManager focus;
  CHECK(focus.MoveNext(demo.storage.hits) == kMotionSwitchId);
  CHECK(focus.MoveNext(demo.storage.hits) == kMotionSegmentedId);
  CHECK(focus.MoveNext(demo.storage.hits) == kMotionSliderId);
  InputEvent input{.type = InputEventType::kEncoderDelta, .encoder_delta = -4};
  const auto stepped = demo.Build(&slots, MotionMode::kInherit, &input, &focus);
  auto* slider_slot = slots.Find(kMotionSliderId);
  CHECK(slider_slot != nullptr && stepped.range.value == 50.0f && !stepped.range.dragging);
  CHECK(slider_slot->spring.active && slider_slot->spring.value == 0.7f);
  const auto* hit = demo.storage.hits.FindById(kMotionSliderId);
  CHECK(hit != nullptr);
  const Rect bounds = hit->bounds;
  input = {.type = InputEventType::kPointerDown, .pos = {20, bounds.y}};
  const auto pressed = demo.Build(&slots, MotionMode::kInherit, &input);
  CHECK(pressed.range.dragging && slider_slot->spring.value == pressed.range.normalized);
  input = {.type = InputEventType::kPointerMove, .pos = {100, bounds.y}};
  const auto dragged = demo.Build(&slots, MotionMode::kInherit, &input);
  CHECK(dragged.range.dragging && dragged.range.changed &&
        slider_slot->spring.value == dragged.range.normalized &&
        slider_slot->spring.velocity == 0.0f && !slider_slot->spring.active);
  input.type = InputEventType::kPointerUp;
  CHECK(!demo.Build(&slots, MotionMode::kInherit, &input).range.dragging);

  demo.checked.Set(false);
  demo.selected.Set(1);
  demo.slider.Set(90.0f);
  demo.bar = 0.5f;
  demo.arc = 0.5f;
  demo.Build(&slots);
  CHECK(slots.HasActiveAnimations());
  slots.BeginFrame(1);
  const auto off = demo.Build(&slots, MotionMode::kDisabled);
  CHECK(off.diagnostics.dropped_slots == 0 && !slots.HasActiveAnimations());
  CHECK(off.toggle.visual_position == 0.0f && off.segment.visual_position == 1.0f);
  CHECK(off.geometry == demo.Build(nullptr).geometry);
  slots.PruneStale(0);
  CHECK(slots.Count() == 2);
  const auto reused = demo.Build(&slots);
  CHECK(reused.geometry == off.geometry && !slots.HasActiveAnimations() && slots.Count() == 5);
  return true;
}

bool MotionDrawingClampsInvalidPositions() {
  MotionPage demo;
  auto& slots = demo.storage.state;
  const auto upper = demo.Build(&slots);
  demo.checked.Set(false);
  demo.selected.Set(0);
  const auto lower = demo.Build(nullptr);
  auto* toggle = slots.Find(kMotionSwitchId);
  auto* segment = slots.Find(kMotionSegmentedId);
  CHECK(toggle != nullptr && segment != nullptr);
  constexpr float kInfinity = std::numeric_limits<float>::infinity();
  constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
  for (float invalid : {kNan, -kInfinity, -10.0f, kInfinity, 10.0f}) {
    toggle->spring.value = invalid;
    segment->spring.value = invalid;
    const auto result = demo.Build(&slots);
    const auto& expected = invalid > 0.0f ? upper : lower;
    CHECK(result.geometry[0] == expected.geometry[0] && result.geometry[1] == expected.geometry[1]);
    CHECK(SameColor(result.track, expected.track) && SameColor(result.thumb, expected.thumb));
    CHECK(result.diagnostics.dropped_cmds == 0);
  }
  return true;
}

bool CaptionFontAndListItemLineGap() {
  constexpr Glyph kGlyph{'A', 1, 1, 0, -1, 2, 0};
  constexpr uint8_t kPixel = 0x80;
  const BitmapFont body{18, 13, FontBpp::k1Bit, &kGlyph, 1, &kPixel, 1};
  const BitmapFont caption{14, 10, FontBpp::k1Bit, &kGlyph, 1, &kPixel, 1};
  Theme theme;
  theme.body_font = &body;
  theme.caption_font = &caption;
  theme.caption_scale = 3;
  FrameStorage frame;
  const PageContext context{
      .canvas = &frame.canvas, .viewport = kScreen, .next_hits = &frame.hits, .theme = &theme};
  PageBuilder page(context);
  CHECK(page.Label({.id = 1, .text = "A", .role = TextRole::kCaption}).height == 18);
  const auto* label = frame.list.FindById(SubDrawId(1, 0));
  CHECK(label != nullptr && label->payload.text.font == &caption && label->payload.text.scale == 1);
  page.ListItem({.id = 2, .title = "A", .subtitle = "A", .trailing_text = "A"});
  const auto* row = frame.hits.FindById(2);
  const auto* row_fill = frame.list.FindById(SubDrawId(2, 0));
  CHECK(row_fill != nullptr && row_fill->payload.round_rect.radius == theme.radius);
  const auto* title = frame.list.FindById(SubDrawId(2, 2));
  const auto* subtitle = frame.list.FindById(SubDrawId(2, 3));
  const auto* trailing = frame.list.FindById(SubDrawId(2, 4));
  CHECK(row != nullptr && row->bounds.height == 48 && title != nullptr && subtitle != nullptr &&
        trailing != nullptr && trailing->payload.text.font == &caption);
  CHECK(title->payload.text.font == &body && subtitle->payload.text.font == &caption);
  CHECK(subtitle->payload.text.origin.y - title->payload.text.origin.y - body.line_height == 3);
  CHECK(title->clip.y - row->bounds.y == (48 - 18 - 14 - 3) / 2);
  CHECK(trailing->clip.Right() == row->bounds.Right() - theme.padding);

  theme.caption_font = nullptr;
  theme.body_font = nullptr;
  PageBuilder fallback(context);
  CHECK(fallback.Label({.id = 3, .text = "A", .role = TextRole::kCaption}).height == 25);
  const auto* fallback_text = frame.list.FindById(SubDrawId(3, 0));
  CHECK(fallback_text != nullptr && fallback_text->payload.text.font == nullptr &&
        fallback_text->payload.text.scale == 3);
  return true;
}

std::string_view RecordedText(const DrawCmd& cmd) {
  return {cmd.payload.text.text, cmd.payload.text.text_len};
}

bool LabelWrapAlignmentAndEllipsis() {
  FrameStorage frame;
  const auto draw = [&](const LabelProps& props) {
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen});
    return page.Label(props);
  };
  LabelProps props{.id = 1,
                   .text = "AB CD\r\nEF\nGH",
                   .width = 20,
                   .max_lines = 0,
                   .line_spacing = 2,
                   .wrap = true};
  for (const auto align : {TextAlign::kLeft, TextAlign::kCenter, TextAlign::kRight}) {
    props.align = align;
    CHECK(draw(props).height == 38 && frame.list.Count() == 4);
    const int x = align == TextAlign::kLeft ? 0 : align == TextAlign::kCenter ? 4 : 9;
    constexpr std::string_view kLines[] = {"AB", "CD", "EF", "GH"};
    for (std::size_t i = 0; i < std::size(kLines); ++i) {
      const auto& cmd = frame.commands[i];
      CHECK(RecordedText(cmd) == kLines[i] && cmd.payload.text.origin.x == x &&
            cmd.payload.text.origin.y == 2 + 9 * static_cast<int>(i));
    }
  }
  props.max_lines = -1;
  props.ellipsis = true;
  CHECK(draw(props).height == 38 && frame.list.Count() == 4);
  props.max_lines = 2;
  CHECK(draw(props).height == 20 && frame.list.Count() == 2 &&
        RecordedText(frame.commands[1]) == "...");
  props.max_lines = 1;
  props.ellipsis = false;
  CHECK(draw(props).height == 11 && frame.list.Count() == 1);
  DrawIdGen ids;
  CHECK(frame.commands[0].id == ids.Id(SubDrawId(1, 0)) && RecordedText(frame.commands[0]) == "AB");
  props.text = "ABCD";
  props.wrap = false;
  props.max_lines = -1;
  props.ellipsis = true;
  CHECK(draw(props).height == 11 && frame.list.Count() == 1 &&
        RecordedText(frame.commands[0]) == "...");
  props.width = 8;
  CHECK(draw(props).height == 11 && frame.list.Count() == 0);
  props.text = "A";
  CHECK(draw(props).height == 11 && frame.list.Count() == 1 &&
        frame.commands[0].id == SubDrawId(1, 0) && RecordedText(frame.commands[0]) == "A");
  props = {.id = 1, .text = "ABCD", .width = -1, .height = 8, .max_lines = 0};
  CHECK(draw(props).width == kScreen.width && frame.list.Count() == 1 &&
        frame.commands[0].payload.text.origin.y == 0);
  props = {.id = 1, .text = "AB", .width = 10, .height = 4};
  CHECK(draw(props).height == 4 && frame.list.Count() == 1 &&
        frame.commands[0].payload.text.origin.y == 0 && frame.commands[0].clip.height == 4);
  return true;
}

bool LabelHorizontalSizingAndScroll() {
  constexpr Rect kViewport{0, 0, 45, 68};
  constexpr WidgetId kScroll = 1;
  FrameStorage frame;
  for (const int16_t lines : {0, 1, 2}) {
    for (const bool ellipsis : {false, true}) {
      LabelProps props{.text = "A\nAAAA", .max_lines = lines, .ellipsis = ellipsis};
      Rect label, next;
      PageBuilder page({.viewport = kViewport});
      page.HStack({.gap = 0}, [&] {
        label = page.Label(props);
        next = page.Label({.text = "AB"});
      });
      const int width = lines == 1 || ellipsis ? 5 : 23;
      CHECK(label.width == width && next.x == width && next.width == 11);
      for (const float offset : {0.0f, 9.0f}) {
        auto* slot = frame.state.GetOrCreate(kScroll);
        slot->scroll.SetRange(0.0f, 100.0f);
        slot->scroll.offset = offset;
        PageBuilder scroll({.viewport = kViewport, .state_store = &frame.state});
        Rect wrapped;
        scroll.ScrollView({.id = kScroll, .axis = Axis::kHorizontal, .gap = 0}, [&] {
          label = scroll.Label(props);
          next = scroll.Label({.text = "AB"});
          wrapped = scroll.Label({.text = "ABCDEFGH ABCDEFGH", .max_lines = -1, .wrap = true});
        });
        CHECK(label.width == width && next.x - label.x == width && next.width == 11 &&
              wrapped.x - next.x == 11 && wrapped.width == kViewport.width &&
              wrapped.height == 32 && slot->scroll.max_offset == width + 11);
      }
    }
  }
  PageBuilder narrow({.canvas = &frame.canvas, .viewport = kViewport});
  Rect wrapped, exhausted;
  narrow.HStack({.gap = 0, .height = 68}, [&] {
    narrow.Spacer(37);
    wrapped = narrow.Label({.text = "ABC", .width = -8, .max_lines = 0, .wrap = true});
    exhausted = narrow.Label({.text = "ABC", .max_lines = 0, .wrap = true});
  });
  CHECK(wrapped.width == 8 && wrapped.height == 25 && exhausted.Empty() &&
        frame.list.Count() == 3 && narrow.Diagnostics().dropped_cmds == 0);
  return true;
}

bool LabelChunksFontFallbackAndFailures() {
  constexpr char kBytes[] =
      "ABCDEFGHIJKLMNOPQRSTUVW"
      "\xc3\xa9"
      "A";
  constexpr Glyph kGlyphs[] = {
      {' ', 0, 0, 0, 0, 2, 0}, {'A', 1, 1, 0, 0, 2, 0}, {0xe9, 1, 1, 0, 0, 2, 0}};
  constexpr uint8_t kPixel = 0x80;
  const BitmapFont bitmap{9, 0, FontBpp::k1Bit, kGlyphs, std::size(kGlyphs), &kPixel, 1};
  const BitmapFont invalid{};
  Theme theme{.body_font = &invalid};
  FrameStorage frame;
  const PageContext context{.canvas = &frame.canvas, .viewport = kScreen, .theme = &theme};
  PageBuilder builtin(context);
  CHECK(builtin.Label({.id = 1, .text = kBytes}).height == 11 && frame.list.Count() == 2);
  CHECK(RecordedText(frame.commands[0]) == std::string_view(kBytes, 24) &&
        RecordedText(frame.commands[1]) == std::string_view(kBytes + 24, 2) &&
        frame.commands[1].payload.text.origin.x - frame.commands[0].payload.text.origin.x == 144);

  theme.body_font = &bitmap;
  frame.list.Clear();
  PageBuilder utf8(context);
  CHECK(utf8.Label({.id = 1, .text = kBytes}).height == 13 && frame.list.Count() == 2);
  CHECK(RecordedText(frame.commands[0]) == std::string_view(kBytes, 23) &&
        RecordedText(frame.commands[1]) == std::string_view(kBytes + 23, 3) &&
        frame.commands[1].payload.text.origin.x == 2);
  utf8.Label({.id = 2, .text = "   "});
  CHECK(frame.list.Count() == 2 && utf8.Diagnostics().dropped_cmds == 0);

  DrawCmd storage[1]{};
  DisplayList tiny(storage, std::size(storage));
  Canvas canvas(tiny, kScreen);
  PageBuilder no_ink({.canvas = &canvas, .viewport = kScreen, .theme = &theme});
  no_ink.Label({.id = 3, .text = "A"});
  no_ink.Label({.id = 4, .text = " "});
  CHECK(tiny.Count() == 1 && no_ink.Diagnostics().dropped_cmds == 0);
  no_ink.Label({.id = 5, .text = "A"});
  CHECK(tiny.Count() == 1 && no_ink.Diagnostics().dropped_cmds == 1);
  tiny.Clear();
  PageBuilder partial({.canvas = &canvas, .viewport = kScreen});
  partial.Label({.id = 6, .text = kBytes});
  DrawIdGen ids;
  CHECK(tiny.Count() == 1 && partial.Diagnostics().dropped_cmds == 1 &&
        storage[0].id == ids.Id(SubDrawId(6, 0)));
  tiny.Clear();
  theme.body_font = nullptr;
  theme.body_scale = 0;
  PageBuilder zero({.canvas = &canvas, .viewport = kScreen, .theme = &theme});
  CHECK(zero.Label({.id = 7, .text = "A"}).height == 4 && tiny.Count() == 0 &&
        zero.Diagnostics().dropped_cmds == 0);
  for (int i = 0; i < 8; ++i) {
    CHECK(canvas.PushClip(kScreen));
  }
  PageBuilder full_clip({.canvas = &canvas, .viewport = kScreen});
  full_clip.Label({.id = 8, .text = kBytes});
  CHECK(tiny.Count() == 0 && full_clip.Diagnostics().dropped_cmds == 1);
  return true;
}

bool SingleLineWidgetText() {
  constexpr char kShort[] = "ABCDEFGHIJKLMNOPQRSTUVWX";
  constexpr char kLong[] = "ABCDEFGHIJKLMNOPQRSTUVWXY";
  constexpr char kBreak[] = "A\r\nLong second line";
  FrameStorage frame;
  constexpr Rect kWide{0, 0, 320, 160};
  Canvas canvas(frame.list, kWide);
  SoftwareRasterizer rasterizer;
  std::array<uint16_t, kWide.Area()> pixels{};
  const Surface target{pixels.data(), kWide.width, kWide.height, kWide.width};
  const char* options[] = {kShort};
  for (const auto* label : {kShort, kLong}) {
    frame.list.Clear();
    options[0] = label;
    PageBuilder page({.canvas = &canvas, .viewport = kWide});
    page.Button({.id = 1, .label = label, .width = 30});
    page.SegmentedControl({.id = 2, .options = options, .option_count = 1, .width = 30});
    page.ListItem({.id = 3, .title = label, .subtitle = label, .trailing_text = label});
    CHECK(RenderToSurface(rasterizer, target, frame.list, page.CurrentTheme().bg) ==
          RenderStatus::kOk);
    DrawIdGen ids;
    const bool fragmented = label == kLong;
    for (const auto base :
         {SubDrawId(1, 2), SubDrawId(2, 3), SubDrawId(3, 2), SubDrawId(3, 3), SubDrawId(3, 4)}) {
      const auto* cmd = frame.list.FindById(fragmented ? ids.Id(base) : base);
      CHECK(cmd != nullptr && RecordedText(*cmd) == std::string_view(kShort));
      if (base == SubDrawId(1, 2) || base == SubDrawId(2, 3)) {
        const int x = base == SubDrawId(1, 2) ? 10 : 4;
        CHECK(cmd->payload.text.origin.x == x && cmd->clip.x == x);
        bool first_pixel = false;
        const int top = cmd->payload.text.origin.y;
        for (int y = top; y < top + 7; ++y) {
          first_pixel |= pixels[y * kWide.width + x] == cmd->color.ToRgb565();
        }
        CHECK(first_pixel);
      }
      if (fragmented) {
        const auto* tail = frame.list.FindById(ids.Id(base, 1));
        CHECK(tail != nullptr && RecordedText(*tail) == "Y");
      }
    }
    CHECK(page.Diagnostics().dropped_cmds == 0);
  }
  frame.list.Clear();
  options[0] = kBreak;
  PageBuilder page({.canvas = &canvas, .viewport = kWide, .next_hits = &frame.hits});
  page.HStack({.gap = 0, .height = 34}, [&] { page.Button({.id = 4, .label = kBreak}); });
  CHECK(frame.hits.FindById(4) != nullptr && frame.hits.FindById(4)->bounds.width == 25);
  page.SegmentedControl({.id = 5, .options = options, .option_count = 1, .width = 30});
  page.ListItem({.id = 6, .title = kBreak, .trailing_text = kBreak});
  DrawIdGen ids;
  for (const auto base : {SubDrawId(4, 2), SubDrawId(5, 3), SubDrawId(6, 2), SubDrawId(6, 4)}) {
    const auto* cmd = frame.list.FindById(ids.Id(base));
    CHECK(cmd != nullptr && RecordedText(*cmd) == "A" &&
          frame.list.FindById(ids.Id(base, 1)) == nullptr);
  }
  return true;
}

bool ImageFitBoundsAndClipping() {
  std::array<uint16_t, 60> source;
  source.fill(0xf800);
  const auto surface = SurfaceView::FromRgb565(source.data(), 10, 6, 10);
  constexpr Rect kBox{10, 12, 9, 8};
  constexpr Color kNeighbor = Color::FromHex(0x00ff00);
  FrameStorage frame;
  const auto draw = [&](const ImageProps& props, Rect box) {
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas, .viewport = box, .z_layer = 4});
    return page.Image(props);
  };
  ImageProps props{.id = 1,
                   .surface = surface,
                   .src_rect = {1, 2, 4, 3},
                   .content_version = 27,
                   .dither = true,
                   .width = 9,
                   .height = 8};
  const auto check_transform = [&](float sx, float sy, float x, float y) {
    if (frame.list.Count() != 1) {
      return false;
    }
    const auto& cmd = frame.commands[0];
    const auto& blit = cmd.payload.blit_surface;
    return cmd.id == SubDrawId(1, 0) && cmd.type == CmdType::kBlitSurface &&
           cmd.content_version == 27 && cmd.dither && cmd.z_layer == 4 &&
           blit.src.data == source.data() + 21 && blit.src.width == 4 && blit.src.height == 3 &&
           blit.src.stride_bytes == surface.stride_bytes && blit.transform.a == sx &&
           blit.transform.d == sy && blit.transform.tx == x && blit.transform.ty == y;
  };
  CHECK(SameRect(draw(props, kBox), kBox) && check_transform(2.25f, 2.25f, 10, 12.625f));
  CHECK(frame.commands[0].payload.blit_surface.edge_mode == EdgeMode::kClamp);
  props.fit = ImageFit::kCover;
  CHECK(SameRect(draw(props, kBox), kBox) &&
        check_transform(8.0f / 3, 8.0f / 3, 10 + (9 - 4 * (8.0f / 3)) / 2, 12));
  props.fit = ImageFit::kFill;
  CHECK(SameRect(draw(props, kBox), kBox) && check_transform(2.25f, 8.0f / 3, 10, 12));
  props.fit = ImageFit::kCenter;
  CHECK(SameRect(draw(props, kBox), kBox) && check_transform(1, 1, 12, 14));
  CHECK(frame.commands[0].payload.blit_surface.edge_mode == EdgeMode::kTransparent);
  props.opacity = 254;
  CHECK(SameRect(draw(props, kBox), kBox) && check_transform(1, 1, 12, 14));
  CHECK(frame.commands[0].payload.blit_surface.edge_mode == EdgeMode::kClamp &&
        frame.commands[0].payload.blit_surface.opacity == 254);

  constexpr Rect kUnit{10, 12, 4, 3};
  props.fit = ImageFit::kFill;
  props.opacity = 255;
  CHECK(SameRect(draw(props, kUnit), kUnit) && check_transform(1, 1, 10, 12));
  CHECK(frame.commands[0].payload.blit_surface.edge_mode == EdgeMode::kTransparent);
  CHECK(frame.canvas.PushTransform(Matrix2D::Scale(2, 2)));
  props.sample = SampleMode::kNearest;
  CHECK(SameRect(draw(props, kUnit), kUnit) && check_transform(2, 2, 20, 24));
  CHECK(frame.commands[0].payload.blit_surface.sample_mode == SampleMode::kNearest &&
        frame.commands[0].payload.blit_surface.edge_mode == EdgeMode::kClamp);
  CHECK(frame.canvas.PopTransform());

  props.fit = ImageFit::kContain;
  const auto fast = draw(props, {10, 12, 4, 8});
  const auto fast_transform = frame.commands[0].payload.blit_surface.transform;
  props.opacity = 254;
  CHECK(SameRect(draw(props, {10, 12, 4, 8}), fast) &&
        check_transform(1, 1, fast_transform.tx, fast_transform.ty));
  props.fit = ImageFit::kCover;
  props.opacity = 255;
  draw(props, {10, 12, 4, 2});
  const auto cover_transform = frame.commands[0].payload.blit_surface.transform;
  props.opacity = 254;
  draw(props, {10, 12, 4, 2});
  CHECK(check_transform(1, 1, cover_transform.tx, cover_transform.ty));

  constexpr Rect kClipBox{5, 4, 4, 5};
  constexpr Rect kNeighborBox{4, 3, 15, 10};
  std::array<uint16_t, 20 * 16> pixels{};
  const Surface target{pixels.data(), 20, 16, 20};
  SoftwareRasterizer rasterizer;
  for (const auto fit : {ImageFit::kCenter, ImageFit::kCover}) {
    props.src_rect = {};
    props.fit = fit;
    props.opacity = 255;
    draw(props, kClipBox);
    CHECK(frame.list.Count() == 1 && SameRect(frame.commands[0].clip, kClipBox));
    CHECK(frame.canvas.FillRect(100, kNeighborBox, kNeighbor));
    CHECK(RenderToSurface(rasterizer, target, frame.list, Color::FromHex(0)) == RenderStatus::kOk);
    for (int y = kNeighborBox.y; y < kNeighborBox.Bottom(); ++y) {
      for (int x = kNeighborBox.x; x < kNeighborBox.Right(); ++x) {
        const bool inside =
            kClipBox.Contains({static_cast<int16_t>(x), static_cast<int16_t>(y), 1, 1});
        CHECK(pixels[y * 20 + x] == (inside ? 0xf800 : 0x07e0));
      }
    }
  }
  return true;
}

bool ImagePlaceholdersIdsAndStyles() {
  FrameStorage frame;
  const uint16_t pixel = 0xffff;
  const auto surface = SurfaceView::FromRgb565(&pixel, 1, 1, 1);
  uint32_t label_id = 0;
  int image_draws = 0;
  const StyleHooks styles{.user_data = &image_draws,
                          .draw_image = [](Canvas& canvas, WidgetId id, const Rect& rect,
                                           const ImageProps&, const Theme& theme, void* data) {
                            ++*static_cast<int*>(data);
                            canvas.FillRect(SubDrawId(id, 0), rect, theme.accent);
                          }};
  for (const bool loaded : {false, true}) {
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .styles = &styles});
    const auto image = page.Image({.surface = loaded ? surface : SurfaceView{}});
    CHECK(image.Empty() == !loaded);
    CHECK(SameRect(page.Image({.width = 5, .height = 6}),
                   {0, static_cast<int16_t>(loaded ? 9 : 0), 5, 6}));
    CHECK(page.Image({.surface = surface, .opacity = 0, .width = 2, .height = 3}).height == 3);
    CHECK(page.Image({.surface = surface, .src_rect = {2, 2, 1, 1}, .width = 2, .height = 3})
              .height == 3);
    page.Label({.text = "A"});
    CHECK(frame.list.Count() == (loaded ? 2 : 1) && page.Diagnostics().dropped_cmds == 0);
    if (loaded) {
      CHECK(frame.commands[0].type == CmdType::kFillRect && frame.commands[1].id == label_id);
    } else {
      label_id = frame.commands[0].id;
    }
  }
  CHECK(image_draws == 1);
  return true;
}

bool CardNineSlicePriorityAndFailures() {
  constexpr WidgetId kCard = 313030514;
  static_assert(SubDrawId(kCard, 0) == std::numeric_limits<uint32_t>::max());
  constexpr uint32_t kBase = std::numeric_limits<uint32_t>::max() - 8u;
  const uint16_t pixels[36]{};
  const auto surface = SurfaceView::FromRgb565(pixels, 6, 6, 6);
  NineSliceSurface instance{
      .surface = surface, .src_rect = {-1, -1, 5, 5}, .insets = {1, 1, 1, 1}, .content_version = 7};
  NineSliceSurface selected{.surface = surface, .insets = {1, 1, 1, 1}, .content_version = 8};
  NineSliceSurface invalid{};
  Theme theme{.card_background = &selected};
  StyleHooks styles{
      .draw_card = [](Canvas& canvas, WidgetId id, const Rect& rect, const Theme& used, void*) {
        canvas.FillRect(SubDrawId(id, 0), rect, used.accent);
      }};
  FrameStorage frame;
  const auto draw = [&](const NineSliceSurface* skin, const StyleHooks* custom) {
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = kScreen,
                      .z_layer = 4,
                      .theme = &theme,
                      .styles = custom});
    Rect child;
    page.Card({.id = kCard, .padding = 2, .width = 20, .height = 20, .background = skin},
              [&] { child = page.Label({.height = 4}); });
    return SameRect(child, {2, 2, 16, 4}) ? page.Diagnostics().dropped_cmds : 99u;
  };
  CHECK(draw(&instance, &styles) == 0 && frame.list.Count() == 9);
  const auto* center = frame.list.FindById(kBase + 4);
  CHECK(center != nullptr && center->z_layer == 4 && center->content_version == 7 &&
        center->payload.blit_surface.src.width == 2 &&
        center->payload.blit_surface.src.height == 2);
  CHECK(frame.list.FindById(std::numeric_limits<uint32_t>::max()) != nullptr);
  CHECK(draw(&invalid, &styles) == 0 && frame.list.Count() == 1 &&
        frame.commands[0].type == CmdType::kFillRect);
  CHECK(draw(nullptr, nullptr) == 0 && frame.list.Count() == 9 &&
        frame.commands[0].content_version == 8);
  theme.card_background = &invalid;
  CHECK(draw(nullptr, nullptr) == 0 && frame.list.Count() == 1 &&
        frame.commands[0].type == CmdType::kRoundRect);
  instance.opacity = 0;
  CHECK(draw(&instance, &styles) == 0 && frame.list.Count() == 0);
  instance.opacity = 255;
  instance.src_rect = {10, 10, 2, 2};
  CHECK(draw(&instance, &styles) == 0 && frame.list.Count() == 0);
  instance.src_rect = {};
  instance.insets.left = -1;
  CHECK(draw(&instance, &styles) == 1 && frame.list.Count() == 0);
  instance.insets.left = 1;
  DrawCmd one[1]{};
  DisplayList tiny(one, std::size(one));
  Canvas canvas(tiny, kScreen);
  PageBuilder full({.canvas = &canvas, .viewport = kScreen});
  Rect child;
  full.Card({.id = kCard, .padding = 2, .width = 20, .height = 20, .background = &instance},
            [&] { child = full.Label({.id = 2, .text = "A", .height = 8}); });
  CHECK(SameRect(child, {2, 2, 16, 8}) && full.Diagnostics().dropped_cmds == 1 &&
        tiny.Count() == 1 && one[0].id == SubDrawId(2, 0));
  PageBuilder no_space({.canvas = &canvas, .viewport = kScreen});
  no_space.Card({.id = kCard, .padding = 2, .width = 20, .height = 20, .background = &instance},
                [&] { child = no_space.Label({.height = 8}); });
  CHECK(SameRect(child, {2, 2, 16, 8}) && no_space.Diagnostics().dropped_cmds == 1 &&
        tiny.Count() == 1 && one[0].id == SubDrawId(2, 0));
  return true;
}

#if MCUI_RENDER_TTF
bool PageArenaOwnsLabelText() {
  const auto& data = mcui::examples::kMediaFont;
  TtfFont font;
  CHECK(font.Init(data, sizeof(data), 1));
  const Theme theme{.body_ttf = &font};
  constexpr char kLabel[] = "Safe label";
  FrameStorage owned, reference;
  char page_storage[sizeof(kLabel)]{};
  FrameArena previous, page_arena(page_storage, sizeof(page_storage));
  owned.canvas.SetFrameArena(&previous);
  {
    PageBuilder page({.canvas = &owned.canvas,
                      .viewport = kScreen,
                      .theme = &theme,
                      .frame_arena = &page_arena});
    char label[64];
    CHECK(std::snprintf(label, sizeof(label), "%s", kLabel) == sizeof(kLabel) - 1);
    page.Label({.id = 1, .text = label});
    CHECK(page.Diagnostics().dropped_cmds == 0);
    std::memset(label, 'X', sizeof(label));
  }
  CHECK(owned.canvas.GetFrameArena() == &previous && owned.list.Count() == 1);
  const auto& stored = owned.commands[0];
  CHECK(stored.type == CmdType::kTtfText && stored.payload.ttf_text.utf8 == page_storage);
  CHECK(std::string_view(page_storage) == kLabel && page_arena.RemainingBytes() == 0);

  PageBuilder page({.canvas = &reference.canvas, .viewport = kScreen, .theme = &theme});
  page.Label({.id = 1, .text = kLabel});
  CHECK(reference.list.Count() == 1);
  TtfGlyphSlot slots[16]{};
  uint8_t atlas[16 * 32 * 32]{};
  uint8_t scratch[24 * 1024]{};
  TtfGlyphCache cache(slots, std::size(slots), atlas, sizeof(atlas), 32, 32);
  SoftwareRasterizer rasterizer;
  rasterizer.SetTtfCache(&cache, {scratch, sizeof(scratch)});
  const Color clear = Color::FromHex(0);
  uint16_t pixels[kScreen.Area()]{};
  uint16_t expected[kScreen.Area()]{};
  CHECK(RenderToSurface(rasterizer, {pixels, kScreen.width, kScreen.height, kScreen.width},
                        owned.list, clear) == RenderStatus::kOk);
  CHECK(RenderToSurface(rasterizer, {expected, kScreen.width, kScreen.height, kScreen.width},
                        reference.list, clear) == RenderStatus::kOk);
  CHECK(std::memcmp(pixels, expected, sizeof(pixels)) == 0);
  CHECK(std::any_of(std::begin(pixels), std::end(pixels), [](auto p) { return p != 0; }));
  return true;
}

bool TtfRolePriorityAndFallback() {
  const auto& data = mcui::examples::kMediaFont;
  TtfFont title, body, caption, invalid;
  CHECK(title.Init(data, sizeof(data), 1) && body.Init(data, sizeof(data), 2) &&
        caption.Init(data, sizeof(data), 3));
  constexpr Glyph kGlyph{'A', 1, 1, 0, 0, 8, 0};
  constexpr uint8_t kInk = 0x80;
  const BitmapFont bitmap{.line_height = 9,
                          .bpp = FontBpp::k1Bit,
                          .glyphs = &kGlyph,
                          .glyph_count = 1,
                          .bitmap_data = &kInk,
                          .bitmap_size = 1};
  Theme theme{.title_font = &bitmap,
              .body_font = &bitmap,
              .caption_font = &bitmap,
              .title_ttf = &title,
              .body_ttf = &body,
              .caption_ttf = &caption,
              .title_ttf_size = 19.21f,
              .body_ttf_size = 15.1f,
              .caption_ttf_size = 11.6f};
  FrameStorage frame;
  Rect rect;
  const auto label = [&](TextRole role) -> const DrawCmd* {
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .theme = &theme});
    rect = page.Label({.id = 1, .text = "A", .role = role});
    return frame.list.FindById(SubDrawId(1, 0));
  };
  const auto uses_ttf = [&](TextRole role, const TtfFont& font, uint16_t size_x4) {
    const auto* cmd = label(role);
    return cmd != nullptr && cmd->type == CmdType::kTtfText &&
           cmd->payload.ttf_text.font == &font && cmd->payload.ttf_text.size_px_x4 == size_x4 &&
           rect.height == font.Metrics(size_x4 * 0.25f).line_height + 4;
  };
  const auto uses_bitmap = [&](TextRole role) {
    const auto* cmd = label(role);
    return cmd != nullptr && cmd->type == CmdType::kText && cmd->payload.text.font == &bitmap &&
           rect.height == 13;
  };
  CHECK(uses_ttf(TextRole::kTitle, title, 77) && uses_ttf(TextRole::kBody, body, 60) &&
        uses_ttf(TextRole::kCaption, caption, 46));
  theme.caption_ttf = &invalid;
  CHECK(uses_bitmap(TextRole::kCaption));
  theme.caption_font = nullptr;
  CHECK(uses_ttf(TextRole::kCaption, body, 46));
  for (const float invalid_size : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(),
                                   std::numeric_limits<float>::infinity()}) {
    theme.title_ttf_size = theme.body_ttf_size = theme.caption_ttf_size = invalid_size;
    CHECK(uses_bitmap(TextRole::kTitle) && uses_bitmap(TextRole::kBody) &&
          uses_bitmap(TextRole::kCaption));
  }
  theme.body_ttf = &invalid;
  theme.body_ttf_size = 14;
  CHECK(uses_bitmap(TextRole::kBody));
  theme.body_font = nullptr;
  const auto* builtin = label(TextRole::kBody);
  CHECK(builtin != nullptr && builtin->type == CmdType::kText &&
        builtin->payload.text.font == nullptr && rect.height == 11);
  return true;
}

bool TtfLayoutAndPixelReplay() {
  const auto& data = mcui::examples::kMediaFont;
  TtfFont font;
  CHECK(font.Init(data, sizeof(data), 1));
  Theme theme{.padding = 4, .gap = 2, .body_ttf = &font, .caption_ttf_size = 12};
  constexpr char kMulti[] = "AB\r\nCD\nEF";
  constexpr char kButton[] = "ABC";
  constexpr char kSegment[] = "DEF";
  constexpr char kLong[] = "ABCDEFGHIJKLMNOPQRSTUVWXY";
  const char* options[] = {kSegment};
  FrameStorage frame;
  PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .theme = &theme});
  const auto label = page.Label({.id = 1,
                                 .text = kMulti,
                                 .width = 90,
                                 .max_lines = 2,
                                 .line_spacing = 2,
                                 .wrap = true,
                                 .ellipsis = true});
  page.Button({.id = 2, .label = kButton});
  page.SegmentedControl({.id = 3, .options = options, .option_count = 1});
  page.ListItem({.id = 4, .title = kLong, .subtitle = "AB", .trailing_text = "CD"});
  page.Label({.id = 5, .text = "               ", .width = 15, .wrap = true});
  CHECK(page.Diagnostics().dropped_cmds == 0);
  const int line_height = font.Metrics(14).line_height;
  CHECK(label.height == 2 * line_height + 6);
  DrawIdGen ids;
  const auto* first = frame.list.FindById(ids.Id(SubDrawId(1, 0)));
  const auto* second = frame.list.FindById(ids.Id(SubDrawId(1, 0), 1));
  CHECK(first != nullptr && second != nullptr && first->type == CmdType::kTtfText &&
        second->type == CmdType::kTtfText);
  CHECK(first->payload.ttf_text.utf8 == kMulti && first->payload.ttf_text.text_len == 2 &&
        second->payload.ttf_text.utf8 == kMulti + 4 &&
        second->payload.ttf_text.ellipsis_dots == 3 &&
        second->payload.ttf_text.origin.y - first->payload.ttf_text.origin.y == line_height + 2);
  const auto* button = frame.list.FindById(SubDrawId(2, 2));
  const auto* segment = frame.list.FindById(SubDrawId(3, 3));
  const auto* item = frame.list.FindById(SubDrawId(4, 2));
  CHECK(button != nullptr && button->type == CmdType::kTtfText &&
        button->payload.ttf_text.utf8 == kButton);
  CHECK(segment != nullptr && segment->type == CmdType::kTtfText &&
        segment->payload.ttf_text.utf8 == kSegment);
  CHECK(item != nullptr && item->type == CmdType::kTtfText &&
        item->payload.ttf_text.utf8 == kLong && item->payload.ttf_text.text_len == 25);
  for (uint32_t slot : {3u, 4u}) {
    const auto* cmd = frame.list.FindById(SubDrawId(4, slot));
    CHECK(cmd != nullptr && cmd->type == CmdType::kTtfText &&
          cmd->payload.ttf_text.size_px_x4 == 48);
  }
  CHECK(frame.list.FindById(SubDrawId(5, 0)) == nullptr &&
        frame.list.FindById(ids.Id(SubDrawId(5, 0))) == nullptr);

  std::array<TtfGlyphSlot, 64> slots{};
  std::array<uint8_t, 64 * 24 * 24> atlas{};
  std::array<uint8_t, 24 * 1024> scratch{};
  TtfGlyphCache cache(slots.data(), slots.size(), atlas.data(), atlas.size(), 24, 24);
  SoftwareRasterizer rasterizer;
  rasterizer.SetTtfCache(&cache, {scratch.data(), scratch.size()});
  std::array<uint16_t, kScreen.Area()> with_text{}, backgrounds{};
  const Surface target{with_text.data(), kScreen.width, kScreen.height, kScreen.width};
  const Surface base{backgrounds.data(), kScreen.width, kScreen.height, kScreen.width};
  DrawCmd base_commands[8]{};
  DisplayList base_list(base_commands, std::size(base_commands));
  for (std::size_t i = 0; i < frame.list.Count(); ++i) {
    const auto& cmd = frame.commands[i];
    if (cmd.type != CmdType::kTtfText) {
      CHECK(base_list.Push(cmd));
    }
  }
  CHECK(RenderToSurface(rasterizer, base, base_list, theme.bg) == RenderStatus::kOk);
  CHECK(RenderToSurface(rasterizer, target, frame.list, theme.bg) == RenderStatus::kOk);
  for (const DrawCmd* cmd : {first, second, button, segment, item}) {
    const Rect region = cmd->bounds.Intersect(cmd->clip).Intersect(kScreen);
    int changed = 0;
    for (int y = region.y; y < region.Bottom(); ++y) {
      for (int x = region.x; x < region.Right(); ++x) {
        const int index = y * kScreen.width + x;
        changed += with_text[index] != backgrounds[index];
      }
    }
    CHECK(changed > 0);
  }
  return true;
}
#endif

bool AutomaticIdsAreIsolatedAcrossLayers() {
  constexpr WidgetId kBackground = 0x7fffffffu;
  constexpr WidgetId kBase = CombineId(0, 0x80000000u);
  constexpr uint32_t kLayerTag = 0x5a4c5952u ^ 10u;
  constexpr WidgetId kUpper = CombineId(kBase, kLayerTag);
  constexpr std::array kViewports{Rect{0, 0, 40, 24}, Rect{40, 0, 40, 24}};
  FrameStorage frame;
  const auto build = [&](std::size_t layer, const InputEvent* input, bool register_hits) {
    PageBuilder page({.canvas = &frame.canvas, .viewport = kViewports[layer],
                      .state_store = &frame.state,
                      .prev_hits = register_hits ? nullptr : &frame.hits,
                      .next_hits = register_hits ? &frame.hits : nullptr, .input = input,
                      .z_layer = static_cast<uint8_t>(layer * 10)});
    page.ClearBackground();
    const ClickableResult result = page.Button({.label = "A"});
    const auto& diag = page.Diagnostics();
    const bool healthy = diag.dropped_cmds == 0 && diag.dropped_hits == 0 &&
                         diag.dropped_slots == 0;
    return std::pair{healthy, result};
  };
  CHECK(build(0, nullptr, true).first && build(1, nullptr, true).first);
  CHECK(frame.hits.Count() == 2 && frame.list.Count() == 6);
  CHECK(frame.hits.HitTest({4, 4}) == kBase && frame.hits.HitTest({44, 4}) == kUpper);
  CHECK(frame.state.Find(kBase) != nullptr && frame.state.Find(kUpper) != nullptr &&
        frame.state.Find(kBase) != frame.state.Find(kUpper));
  CHECK(frame.list.FindById(kBackground) != nullptr &&
        frame.list.FindById(CombineId(kBackground, kLayerTag)) != nullptr);
  for (const WidgetId id : {kBase, kUpper}) {
    CHECK(frame.list.FindById(SubDrawId(id, 0)) != nullptr &&
          frame.list.FindById(SubDrawId(id, 2)) != nullptr);
  }
  for (std::size_t target = 0; target < kViewports.size(); ++target) {
    const Point pos{static_cast<int16_t>(kViewports[target].x + 4), 4};
    for (const auto type : {InputEventType::kPointerDown, InputEventType::kPointerUp}) {
      frame.list.Clear();
      const InputEvent input{.type = type, .pos = pos};
      for (std::size_t layer = 0; layer < kViewports.size(); ++layer) {
        const auto [healthy, result] = build(layer, &input, false);
        CHECK(healthy &&
              result.pressed == (layer == target && type == InputEventType::kPointerDown) &&
              result.clicked == (layer == target && type == InputEventType::kPointerUp));
      }
    }
  }

  FrameStorage scoped;
  const auto build_scoped = [&](uint32_t scope, uint8_t z_layer) {
    PageBuilder page({.canvas = &scoped.canvas, .viewport = kScreen, .state_store = &scoped.state,
                      .next_hits = &scoped.hits, .z_layer = z_layer});
    CHECK(scope == 0 || page.PushId(scope));
    page.Button({});
    const auto& diag = page.Diagnostics();
    CHECK(diag.dropped_cmds == 0 && diag.dropped_hits == 0 && diag.dropped_slots == 0);
    return true;
  };
  CHECK(build_scoped(10u, 0) && build_scoped(kLayerTag, 0) && build_scoped(0, 10));
  const WidgetId scoped_ids[] = {CombineId(CombineId(0, 10u), 0x80000000u),
                                 CombineId(CombineId(0, kLayerTag), 0x80000000u), kUpper};
  CHECK(scoped.hits.Count() == 3 && scoped.list.Count() == 3);
  for (const WidgetId id : scoped_ids) {
    CHECK(scoped.hits.FindById(id) != nullptr && scoped.state.Find(id) != nullptr &&
          scoped.list.FindById(SubDrawId(id, 0)) != nullptr);
  }
  return true;
}

bool AffineImageAndCardUseDeviceVisibilityAndClip() {
  constexpr Rect kLocal{10, 12, 4, 3};
  constexpr Rect kDevice{20, 24, 8, 6};
  constexpr Rect kScrollClip{18, 20, 14, 20};
  constexpr Rect kScrollView{10, 0, 28, 40};
  constexpr uint16_t kRed = 0xf800;
  std::array<uint16_t, 9> source;
  source.fill(kRed);
  const auto surface = SurfaceView::FromRgb565(source.data(), 3, 3, 3);
  const NineSliceSurface skin{.surface = surface, .insets = {1, 1, 1, 1}};
  const NineSliceSurface invalid_skin{};
  struct DrawCase {
    bool image;
    const NineSliceSurface* background;
  };
  const DrawCase cases[]{{true, nullptr}, {false, &skin},
                         {false, &invalid_skin}, {false, nullptr}};
  CHECK(!kLocal.Intersects(kScrollClip) && kScrollClip.Contains(kDevice));
  for (const bool scrolling : {false, true}) {
    for (const auto& draw_case : cases) {
      FrameStorage frame;
      CHECK(frame.canvas.PushTransform(Matrix2D::Scale(2, 2)));
      if (scrolling) {
        frame.canvas.SetClip(kScrollClip);
      }
      Theme theme = DefaultDarkTheme();
      theme.card_background = &skin;
      PageBuilder page({.canvas = &frame.canvas, .viewport = scrolling ? kScrollView : kLocal,
                        .theme = &theme});
      Rect image_rect;
      const auto draw = [&] {
        if (draw_case.image) {
          image_rect = page.Image({.surface = surface, .fit = ImageFit::kFill,
                                   .width = kLocal.width, .height = kLocal.height});
        } else {
          page.Card({.width = kLocal.width, .height = kLocal.height,
                     .background = draw_case.background}, [] {});
        }
      };
      if (scrolling) {
        page.ScrollView({.gap = 0}, [&] {
          page.Spacer(kLocal.y);
          draw();
        });
      } else {
        draw();
      }
      CHECK(!draw_case.image || SameRect(image_rect, kLocal));
      CHECK(frame.list.Count() == (draw_case.image ? 1 : 9) &&
            page.Diagnostics().dropped_cmds == 0);
      for (std::size_t i = 0; i < frame.list.Count(); ++i) {
        CHECK(SameRect(frame.list.Data()[i].clip, kDevice));
      }
      CHECK(frame.canvas.PopTransform());
      std::array<uint16_t, 64 * 64> pixels{};
      const Surface target{pixels.data(), 64, 64, 64};
      SoftwareRasterizer rasterizer;
      CHECK(RenderToSurface(rasterizer, target, frame.list) == RenderStatus::kOk);
      for (int16_t y = 0; y < target.height; ++y) {
        for (int16_t x = 0; x < target.width; ++x) {
          CHECK(target.RowPtr(y)[x] == (kDevice.Contains({x, y, 1, 1}) ? kRed : 0));
        }
      }
    }
  }
  return true;
}

bool ImageRejectsEnumsAcrossFastAndSlowPaths() {
  const uint16_t pixels[4]{};
  const auto surface = SurfaceView::FromRgb565(pixels, 2, 2, 2);
  for (const int16_t size : {int16_t{2}, int16_t{4}}) {
    for (const bool invalid_sample : {false, true}) {
      FrameStorage frame;
      const Rect box{0, 0, size, size};
      ImageProps props{.surface = surface, .fit = ImageFit::kFill, .width = size, .height = size};
      if (invalid_sample) {
        props.sample = static_cast<SampleMode>(255);
      } else {
        props.blend = static_cast<BlendMode>(255);
      }
      const auto draw = [&](const ImageProps& image, uint32_t expected_drops) {
        PageBuilder page({.canvas = &frame.canvas, .viewport = box});
        CHECK(SameRect(page.Image(image), box) && frame.list.Count() == 0 &&
              page.Diagnostics().dropped_cmds == expected_drops);
        return true;
      };
      CHECK(draw(props, 1));
      props.opacity = 0;
      CHECK(draw(props, 0));
      props.opacity = 255;
      props.surface = {};
      CHECK(draw(props, 0));
    }
  }
  return true;
}

bool SaturatedLabelUsesWideAlignment() {
  constexpr WidgetId kId = 1;
  constexpr Rect kBox{0, 0, 4000, 1800};
  constexpr char kBuiltInText[] = "AAAAAAAAAAAAAAAAAAAAAAA";
  DrawCmd command{};
  DisplayList list(&command, 1);
  Canvas canvas(list, kBox);
  Theme theme = DefaultDarkTheme();
  theme.body_font = nullptr;
  theme.body_scale = 255;
  const DrawIdGen ids;
  const auto verify = [&](const char* text, int right, int center, bool ttf) {
    for (const auto align : {TextAlign::kRight, TextAlign::kCenter}) {
      list.Clear();
      PageBuilder page({.canvas = &canvas, .viewport = kBox, .theme = &theme});
      page.Label({.id = kId, .text = text, .align = align});
      CHECK(list.Count() == 1 && page.Diagnostics().dropped_cmds == 0 &&
            command.id == ids.Id(SubDrawId(kId, 0), 0));
      const int expected = align == TextAlign::kRight ? right : center;
#if MCUI_RENDER_TTF
      if (ttf) {
        CHECK(command.type == CmdType::kTtfText && command.payload.ttf_text.origin.x == expected &&
              command.payload.ttf_text.text_len == 609);
      } else
#endif
      {
        CHECK(!ttf && command.type == CmdType::kText && command.payload.text.origin.x == expected &&
              command.payload.text.text_len == 23);
      }
    }
    list.Clear();
    for (std::size_t i = 0; i < Canvas::kMaxClipStackDepth; ++i) {
      CHECK(canvas.PushClip(kBox));
    }
    PageBuilder full({.canvas = &canvas, .viewport = kBox, .theme = &theme});
    full.Label({.id = kId, .text = text, .align = TextAlign::kRight});
    CHECK(list.Count() == 0 && full.Diagnostics().dropped_cmds == 1);
    for (std::size_t i = 0; i < Canvas::kMaxClipStackDepth; ++i) {
      CHECK(canvas.PopClip());
    }
    CHECK(!canvas.PopClip() && SameRect(canvas.Clip(), kBox));
    return true;
  };
  CHECK(verify(kBuiltInText, -30935, -15467, false));
  {
    PageBuilder page({.canvas = &canvas, .viewport = {0, 0, 1000, kBox.height}, .theme = &theme});
    page.Label({.id = kId, .text = kBuiltInText, .align = TextAlign::kRight});
    CHECK(list.Count() == 0 && page.Diagnostics().dropped_cmds == 0);
  }
#if MCUI_RENDER_TTF
  TtfFont font;
  const auto& font_data = mcui::examples::kMediaFont;
  CHECK(font.Init(font_data, sizeof(font_data), 1));
  theme.body_ttf = &font;
  theme.body_ttf_size = 100.0f;
  std::array<char, 610> text;
  text.fill('A');
  text.back() = '\0';
  CHECK(verify(text.data(), -28809, -14404, true));
  for (const auto align : {TextAlign::kRight, TextAlign::kCenter}) {
    list.Clear();
    const Rect text_box{0, 0, kBox.width, static_cast<int16_t>(font.Metrics(100).line_height)};
    DrawIdGen reference_ids;
    CHECK(DrawTtfTextLayout(canvas, reference_ids, SubDrawId(kId, 0), text_box, text.data(),
                            text.size() - 1, font, 100.0f, {}, {.align = align}));
    CHECK(list.Count() == 1 && command.payload.ttf_text.origin.x ==
          (align == TextAlign::kRight ? -28809 : -14404));
  }
#endif
  return true;
}

}

bool RunTests() {
#if MCUI_RENDER_TTF
  if (!PageArenaOwnsLabelText() || !TtfRolePriorityAndFallback() || !TtfLayoutAndPixelReplay()) {
    return false;
  }
#endif
  const Theme dark = DefaultDarkTheme();
  const Theme light = DefaultLightTheme();
  return IconsAndListItemsUseDefaultsAndHooks() && StudioThemeTokens() &&
         StudioButtonAndCardStyles() && ButtonPillFocusAndHoldProgress() &&
         StudioSwitchTones(dark, true) && StudioSwitchTones(light, false) &&
         StudioSliderTones(dark, true) && StudioSliderTones(light, false) &&
         SegmentedControlInteractionAndStyle(dark, true) &&
         SegmentedControlInteractionAndStyle(light, false) &&
         SegmentedControlReportsCommittedBindingValue() &&
         SegmentedControlBoundariesAndStyleHook() && MotionScopesRestoreAndSkipDisabledSlots() &&
         WidgetsAnimateFromFirstFrameAndSettle() && MotionSnapsDuringDragAndWhenDisabled() &&
         MotionDrawingClampsInvalidPositions() && CaptionFontAndListItemLineGap() &&
         LabelWrapAlignmentAndEllipsis() && LabelHorizontalSizingAndScroll() &&
         LabelChunksFontFallbackAndFailures() && SingleLineWidgetText() &&
         ImageFitBoundsAndClipping() && ImagePlaceholdersIdsAndStyles() &&
         CardNineSlicePriorityAndFailures() && AutomaticIdsAreIsolatedAcrossLayers() &&
         AffineImageAndCardUseDeviceVisibilityAndClip() &&
         ImageRejectsEnumsAcrossFastAndSlowPaths() && SaturatedLabelUsesWideAlignment();
}
