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

static_assert(!std::is_copy_constructible_v<PageBuilder> &&
              !std::is_copy_assignable_v<PageBuilder> &&
              !std::is_move_constructible_v<PageBuilder> &&
              !std::is_move_assignable_v<PageBuilder>);
static_assert(sizeof(PageBuilder) <= 1408);

bool PageArenaScopesRestoreTheCanvas() {
  FrameStorage frame;
  FrameArena first, second;
  CHECK(frame.canvas.GetFrameArena() == nullptr);
  {
    PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .frame_arena = &first});
    CHECK(frame.canvas.GetFrameArena() == &first);
    {
      PageBuilder inherited({.canvas = &frame.canvas, .viewport = kScreen});
      CHECK(frame.canvas.GetFrameArena() == &first);
      PageBuilder nested({.canvas = &frame.canvas, .viewport = kScreen, .frame_arena = &second});
      CHECK(frame.canvas.GetFrameArena() == &second);
    }
    CHECK(frame.canvas.GetFrameArena() == &first);
  }
  CHECK(frame.canvas.GetFrameArena() == nullptr);
  PageBuilder no_canvas({.viewport = kScreen, .frame_arena = &first});
  return true;
}

bool ScopedThemesRestoreAndSetContainerDefaults() {
  const Theme base = DefaultDarkTheme();
  Theme local = DefaultLightTheme();
  local.gap = 7;
  local.padding = 5;
  PageBuilder page({.viewport = kScreen, .theme = &base});
  CHECK(SameColor(page.CurrentTheme().bg, base.bg));

  std::array<Rect, 6> children{};
  std::size_t child = 0;
  const auto add_children = [&] {
    children[child++] = page.Label({.height = 4});
    children[child++] = page.Label({.height = 4});
  };
  bool entered = false;
  bool patched = false;
  bool restored = false;
  page.WithTheme(local, [&] {
    entered = SameColor(page.CurrentTheme().bg, local.bg) &&
              page.CurrentTheme().gap == local.gap && page.CurrentTheme().padding == local.padding;
    page.VStack({.height = 28}, add_children);
    page.Card({.height = 35}, add_children);
    page.ScrollView({.height = 30}, add_children);
    page.WithTheme([](Theme& theme) { theme.padding = 12; }, [&] {
      patched = SameColor(page.CurrentTheme().bg, local.bg) &&
                page.CurrentTheme().gap == local.gap && page.CurrentTheme().padding == 12;
    });
    restored = SameColor(page.CurrentTheme().bg, local.bg) &&
               page.CurrentTheme().gap == local.gap && page.CurrentTheme().padding == local.padding;
  });
  CHECK(entered && patched && restored && child == children.size());
  CHECK(SameRect(children[0], {0, 0, 160, 4}) && SameRect(children[1], {0, 11, 160, 4}));
  CHECK(SameRect(children[2], {5, 41, 150, 4}) && SameRect(children[3], {5, 52, 150, 4}));
  CHECK(SameRect(children[4], {0, 79, 160, 4}) && SameRect(children[5], {0, 90, 160, 4}));
  CHECK(SameColor(page.CurrentTheme().bg, base.bg) && page.CurrentTheme().gap == base.gap &&
        page.CurrentTheme().padding == base.padding);
  return true;
}

bool ScopedAccentAndRadiusAffectOnlyLocalDraws() {
  FrameStorage frame;
  const Theme base = DefaultDarkTheme();
  PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .theme = &base});
  constexpr std::array<Color, 3> kAccents{
      Color::FromHex(0xa02020), Color::FromHex(0x20a020), Color::FromHex(0x2020a0)};
  constexpr Color kOnAccent = Color::FromHex(0xf0f0f0);
  for (std::size_t i = 0; i < kAccents.size(); ++i) {
    const WidgetId id = 10 + static_cast<WidgetId>(i);
    page.WithAccent(kAccents[i], [&] {
      page.Button({.id = id, .label = "A", .height = 18, .variant = ButtonVariant::kPrimary});
    });
    const auto* fill = frame.list.FindById(SubDrawId(id, 0));
    const auto* label = frame.list.FindById(SubDrawId(id, 2));
    CHECK(fill != nullptr && SameColor(fill->color, kAccents[i]));
    CHECK(label != nullptr && SameColor(label->color, base.on_accent));
  }
  CHECK(SameColor(page.CurrentTheme().accent, base.accent));
  bool clamped = false;
  bool radius_restored = false;
  page.WithRadius(3, [&] {
    page.Card({.id = 20, .height = 18}, [] {});
    page.WithRadius(std::numeric_limits<int16_t>::min(), [&] {
      clamped = page.CurrentTheme().radius == 0;
      page.WithAccent(kAccents[0], kOnAccent, [&] {
        page.Button({.id = 21, .label = "A", .height = 18, .variant = ButtonVariant::kPrimary});
      });
    });
    radius_restored = page.CurrentTheme().radius == 3;
  });
  const auto* card = frame.list.FindById(SubDrawId(20, 0));
  const auto* pill = frame.list.FindById(SubDrawId(21, 0));
  const auto* label = frame.list.FindById(SubDrawId(21, 2));
  CHECK(card != nullptr && card->payload.round_rect.radius == 5);
  CHECK(pill != nullptr && pill->payload.round_rect.radius == 9 &&
        SameColor(pill->color, kAccents[0]));
  CHECK(label != nullptr && SameColor(label->color, kOnAccent));
  CHECK(clamped && radius_restored && page.CurrentTheme().radius == base.radius);
  CHECK(SameColor(page.CurrentTheme().accent, base.accent) &&
        SameColor(page.CurrentTheme().on_accent, base.on_accent));
  return true;
}

bool ScopedStylesReplaceAndRestoreHooks() {
  FrameStorage frame;
  Color base = Color::FromHex(0x202020);
  Color local = Color::FromHex(0x404040);
  constexpr auto kDraw = [](Canvas& canvas, WidgetId id, const Rect& rect, const LabelProps&,
                            const Theme&, void* data) {
    canvas.FillRect(SubDrawId(id, 0), rect, *static_cast<const Color*>(data));
  };
  const StyleHooks base_styles{.draw_label = kDraw, .user_data = &base};
  const StyleHooks local_styles{.draw_label = kDraw, .user_data = &local};
  PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .styles = &base_styles});
  page.Label({.id = 1, .text = "A"});
  bool cleared = false;
  bool local_restored = false;
  page.WithStyles(local_styles, [&] {
    page.Label({.id = 2, .text = "A"});
    page.WithStyles({}, [&] {
      cleared = page.CurrentStyles().draw_label == nullptr &&
                page.CurrentStyles().user_data == nullptr;
      page.Label({.id = 3, .text = "A"});
    });
    local_restored = page.CurrentStyles().draw_label == local_styles.draw_label &&
                     page.CurrentStyles().user_data == &local;
    page.Label({.id = 4, .text = "A"});
  });
  CHECK(cleared && local_restored && page.CurrentStyles().draw_label == base_styles.draw_label &&
        page.CurrentStyles().user_data == &base);
  page.Label({.id = 5, .text = "A"});
  const std::array<Color, 5> expected{base, local, page.CurrentTheme().text_primary, local, base};
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const auto* draw = frame.list.FindById(SubDrawId(static_cast<WidgetId>(i) + 1, 0));
    CHECK(draw != nullptr && SameColor(draw->color, expected[i]));
  }
  CHECK(frame.list.FindById(SubDrawId(3, 0))->type == CmdType::kText);
  return true;
}

bool StackPositionsAndClipping() {
  Theme theme = DefaultDarkTheme();
  theme.gap = 3;
  theme.padding = 4;
  PageBuilder page({.viewport = {10, 20, 100, 100}, .theme = &theme});
  CHECK(SameRect(page.Label({.text = "TITLE", .role = TextRole::kTitle}), {10, 20, 100, 18}));

  Rect label, divider, bar, overflow;
  page.HStack({.gap = 2, .padding = 3, .height = 22}, [&] {
    label = page.Label({.text = "AB"});
    page.Spacer(5);
    page.Spacer(0);
    page.Spacer(-1);
    divider = page.Divider({.thickness = 2});
    bar = page.ProgressBar({.width = 100});
    overflow = page.Label({.text = "OVERFLOW"});
  });
  CHECK(SameRect(label, {13, 44, 11, 11}));
  CHECK(SameRect(divider, {33, 44, 2, 16}));
  CHECK(SameRect(bar, {37, 44, 70, 6}));
  CHECK(overflow.Empty());

  page.Card({.height = 35}, [&] {
    bar = page.ProgressBar({});
    page.Spacer(4);
    label = page.Label({.text = "CARD"});
  });
  CHECK(SameRect(bar, {14, 70, 92, 6}));
  CHECK(SameRect(label, {14, 86, 92, 11}));

  Rect arc;
  page.ZStack({.padding = 1, .height = 12}, [&] {
    arc = page.ProgressArc({});
    page.Spacer(99);
    label = page.Label({.width = 20});
  });
  CHECK(SameRect(arc, {11, 105, 64, 10}));
  CHECK(SameRect(label, {11, 105, 20, 10}));
  CHECK(SameRect(page.Divider(), {10, 119, 100, 1}));
  CHECK(page.Label({.text = "OVERFLOW"}).Empty());

  PageBuilder nested({.viewport = kScreen});
  std::size_t visited = 0;
  bool exceeded_limit = false;
  const auto descend_to_limit = [&](auto&& self, std::size_t level) -> void {
    ++visited;
    if (level < PageBuilder::kMaxLayoutDepth) {
      nested.VStack({}, [&] { self(self, level + 1); });
    } else {
      nested.VStack({}, [&] { exceeded_limit = true; });
      nested.Card({}, [&] { exceeded_limit = true; });
    }
  };
  descend_to_limit(descend_to_limit, 1);
  CHECK(visited == PageBuilder::kMaxLayoutDepth && !exceeded_limit);
  nested.ZStack({}, [&] { ++visited; });
  CHECK(visited == PageBuilder::kMaxLayoutDepth + 1);
  return true;
}

bool FontAndProgressDefaults() {
  constexpr Glyph kGlyph{'A', 1, 1, 0, 0, 9, 0};
  constexpr uint8_t kPixel = 0x80;
  const BitmapFont font{.line_height = 13,
                        .bpp = FontBpp::k1Bit,
                        .glyphs = &kGlyph,
                        .glyph_count = 1,
                        .bitmap_data = &kPixel,
                        .bitmap_size = 1};
  Theme theme;
  theme.title_font = &font;
  theme.padding = 3;
  FrameStorage frame;
  PageBuilder page(
      {.canvas = &frame.canvas, .viewport = kScreen, .next_hits = &frame.hits, .theme = &theme});
  Rect label, empty;
  page.HStack({.gap = 2, .height = 40}, [&] {
    label = page.Label({.id = 31, .text = "AA", .role = TextRole::kTitle});
    empty = page.Label({.text = nullptr});
    page.Button({.id = 32, .label = "A"});
  });
  CHECK(SameRect(label, {0, 0, 18, 17}) && empty.Empty());
  const auto* hit = frame.hits.FindById(32);
  CHECK(hit != nullptr && SameRect(hit->bounds, {22, 0, 11, 34}));
  const auto* text = frame.list.FindById(SubDrawId(31, 0));
  CHECK(text != nullptr && text->payload.text.font == &font);

  page.ProgressBar({.id = 33, .value = std::numeric_limits<float>::quiet_NaN()});
  page.ProgressBar({.id = 34, .value = 2.0f, .width = 20});
  page.ProgressBar({.id = 35, .value = -0.5f});
  page.ProgressArc({.id = 36, .value = std::numeric_limits<float>::infinity()});
  CHECK(frame.list.FindById(SubDrawId(33, 0)) != nullptr);
  CHECK(frame.list.FindById(SubDrawId(33, 1)) == nullptr);
  const auto* fill = frame.list.FindById(SubDrawId(34, 1));
  CHECK(fill != nullptr && fill->bounds.width == 20 && SameColor(fill->color, theme.accent));
  CHECK(frame.list.FindById(SubDrawId(35, 1)) == nullptr);
  CHECK(frame.list.FindById(SubDrawId(36, 0)) != nullptr);
  CHECK(frame.list.FindById(SubDrawId(36, 1)) == nullptr);
  return true;
}

bool ButtonsAndHitRegistration() {
  FrameStorage frame;
  PageContext context{
      .viewport = kScreen, .state_store = &frame.state, .next_hits = &frame.hits, .z_layer = 3};
  constexpr ButtonProps kButton{.id = 1, .label = "GO"};
  constexpr ButtonProps kHold{.id = 2, .label = "HOLD", .hold_confirm_ms = 200};
  FocusManager focus;
  const auto build = [&](const InputEvent* input, uint32_t elapsed) {
    frame.hits.Clear();
    context.input = input;
    context.dt_ms = elapsed;
    PageBuilder ui(context);
    return std::array{ui.Button(kButton), ui.Button(kHold), ui.Button({.id = 3, .enabled = false})};
  };
  InputEvent input{.type = InputEventType::kPointerDown, .pos = {15, 10}};
  CHECK(build(&input, 0)[0].pressed);
  CHECK(frame.hits.Count() == 3);
  const auto* button = frame.hits.FindById(kButton.id);
  CHECK(button != nullptr && SameRect(button->bounds, {0, 0, 160, 34}));
  CHECK(button->z_layer == 3 && button->focusable && button->enabled);
  const auto* disabled = frame.hits.FindById(3);
  CHECK(disabled != nullptr && disabled->focusable && !disabled->enabled);
  CHECK(!focus.SetFocus(3, frame.hits) && focus.SetFocus(kButton.id, frame.hits));
  context.focus = &focus;
  input.type = InputEventType::kPointerUp;
  const auto click = build(&input, 0)[0];
  CHECK(click.clicked && click.focused && !click.pressed);

  input = {.type = InputEventType::kPointerDown, .pos = {15, 55}};
  const auto half = build(&input, 100)[1];
  CHECK(half.pressed && !half.confirmed && half.hold_progress == 0.5f);
  const auto full = build(nullptr, 100)[1];
  CHECK(full.confirmed && full.hold_progress == 1.0f);
  CHECK(!build(nullptr, 100)[1].confirmed);
  input.type = InputEventType::kPointerUp;
  CHECK(!build(&input, 0)[1].pressed);
  CHECK(build(nullptr, 300)[1].hold_progress == 0.0f);
  return true;
}

bool SwitchAndSliderBindings() {
  FrameStorage frame;
  Observable<bool> enabled{false};
  Observable<float> level{0.0f};
  bool read_only_value = false;
  const auto read = [](const void* data) { return *static_cast<const bool*>(data); };
  const SwitchProps checked{.id = 1, .value = Binding<bool>::FromObservable(enabled)};
  const SwitchProps locked{.id = 2, .value = Binding<bool>::FromCallbacks(&read_only_value, read)};
  const SliderProps range{.id = 3, .value = Binding<float>::FromObservable(level), .step = 20};
  FocusManager focus;
  PageContext context{
      .viewport = kScreen, .state_store = &frame.state, .next_hits = &frame.hits, .focus = &focus};

  GestureEvent tap{.type = GestureType::kTap, .pos = {10, 10}};
  context.gesture = &tap;
  PageBuilder first(context);
  const auto flip = first.Switch(checked);
  CHECK(flip.changed && flip.checked && enabled.Get());
  tap.pos = {10, 40};
  const auto rejected = first.Switch(locked);
  CHECK(!rejected.changed && !rejected.checked && !read_only_value);
  first.Slider(range);
  const auto* slider = frame.hits.FindById(3);
  CHECK(slider != nullptr && SameRect(slider->bounds, {0, 64, 160, 28}) &&
        focus.SetFocus(range.id, frame.hits));

  const auto build_range = [&](const InputEvent* input, const GestureEvent* gesture = nullptr) {
    context.input = input;
    context.gesture = gesture;
    frame.hits.Clear();
    PageBuilder ui(context);
    ui.Switch(checked);
    ui.Switch(locked);
    return ui.Slider(range);
  };
  InputEvent input{.type = InputEventType::kPointerDown, .pos = {49, 80}};
  const auto down = build_range(&input);
  CHECK(down.dragging && down.changed && down.value == 40.0f && down.focused);
  const GestureEvent drag{.type = GestureType::kDragMove, .pos = {103, 80}};
  const auto moved = build_range(nullptr, &drag);
  CHECK(moved.dragging && moved.changed && moved.value == 60.0f);
  input.type = InputEventType::kPointerUp;
  CHECK(!build_range(&input).dragging);
  input = {.type = InputEventType::kEncoderDelta, .encoder_delta = 1};
  const auto encoded = build_range(&input);
  CHECK(encoded.changed && encoded.value == 80.0f && encoded.normalized == 0.8f);

  frame.hits.Clear();
  PageBuilder vertical({.viewport = kScreen, .next_hits = &frame.hits});
  vertical.Slider({.id = 4, .axis = Axis::kVertical});
  const auto* vertical_hit = frame.hits.FindById(4);
  CHECK(vertical_hit != nullptr && SameRect(vertical_hit->bounds, {0, 0, 28, 160}));
  return true;
}

bool OcclusionAndPointerRelease() {
  FrameStorage frame;
  std::array<HitEntry, 2> entries{};
  HitRegistry previous(entries.data(), entries.size());
  CHECK(previous.Register({1, kScreen, 0, true, true}));
  CHECK(previous.Register({2, kScreen, 1, true, true}));
  InputEvent pointer{.type = InputEventType::kPointerDown, .pos = {7, 8}};
  GestureEvent tap{.type = GestureType::kTap, .pos = pointer.pos};
  const auto build = [&](const InputEvent* input, const GestureEvent* gesture) {
    PageContext context{.viewport = kScreen,
                        .state_store = &frame.state,
                        .prev_hits = &previous,
                        .input = input,
                        .gesture = gesture};
    PageBuilder lower(context);
    context.z_layer = 1;
    PageBuilder upper(context);
    return std::array{lower.Button({.id = 1}), upper.Button({.id = 2})};
  };
  const auto down = build(&pointer, nullptr);
  CHECK(!down[0].pressed && down[1].pressed);
  pointer.type = InputEventType::kPointerUp;
  previous.Clear();
  CHECK(previous.Register({1, kScreen, 2, true, true}));
  const auto up = build(&pointer, nullptr);
  CHECK(!up[0].clicked && up[1].clicked && !up[1].pressed);
  CHECK(previous.Register({2, kScreen, 3, true, true}));
  const auto taps = build(nullptr, &tap);
  CHECK(!taps[0].clicked && taps[1].clicked);
  previous.Clear();
  CHECK(build(nullptr, &tap)[0].clicked);
  return true;
}

bool StyleOverrideKeepsInteraction() {
  FrameStorage frame;
  int callbacks = 0;
  bool saw_click = false;
  struct HookData {
    int& count;
    bool& clicked;
  } data{callbacks, saw_click};
  StyleHooks styles{
      .draw_button =
          [](Canvas& canvas, WidgetId id, const Rect& rect, const ButtonProps&,
             const ClickableResult& state, const Theme& theme, void* user_data) {
            auto& hook = *static_cast<HookData*>(user_data);
            ++hook.count;
            hook.clicked = state.clicked;
            canvas.FillRect(SubDrawId(id, 7), rect, theme.accent);
          },
      .user_data = &data,
  };
  const GestureEvent tap{.type = GestureType::kTap, .pos = {1, 1}};
  PageBuilder ui({.canvas = &frame.canvas,
                  .viewport = kScreen,
                  .gesture = &tap,
                  .z_layer = 7,
                  .styles = &styles});
  CHECK(ui.Button({.id = 1, .label = "TAP"}).clicked);
  ui.Divider({.id = 2});
  CHECK(callbacks == 1 && saw_click && frame.list.Count() == 2);
  CHECK(frame.list.FindById(SubDrawId(1, 0)) == nullptr);
  const auto* command = frame.list.FindById(SubDrawId(1, 7));
  CHECK(command != nullptr && command->z_layer == 7 && command->type == CmdType::kFillRect);
  CHECK(frame.canvas.Layer() == 0);
  CHECK(frame.list.FindById(SubDrawId(2, 0)) != nullptr);
  return true;
}

bool OnlyTopSliderHandlesOverlappingGestures() {
  FrameStorage frame;
  constexpr Rect kTop{0, 0, 100, 28};
  CHECK(frame.hits.Register({1, {0, 0, 160, 28}, 0, true, true}));
  CHECK(frame.hits.Register({2, kTop, 1, true, true}));
  float lower_value = 0;
  float upper_value = 0;
  GestureEvent gesture{.type = GestureType::kDragStart, .start_pos = {30, 10}, .pos = {60, 10}};
  const auto build = [&] {
    PageContext context{.viewport = kScreen,
                        .state_store = &frame.state,
                        .prev_hits = &frame.hits,
                        .gesture = &gesture};
    PageBuilder lower(context);
    context.z_layer = 1;
    PageBuilder upper(context);
    return std::array{
        lower.Slider({.id = 1, .value = Binding<float>::FromPointer(&lower_value)}),
        upper.Slider(
            {.id = 2, .value = Binding<float>::FromPointer(&upper_value), .width = kTop.width}),
    };
  };
  const auto start = build();
  CHECK(!start[0].dragging && !start[0].changed && lower_value == 0.0f);
  CHECK(start[1].dragging && start[1].changed && upper_value > 60.0f);
  gesture.type = GestureType::kDragMove;
  gesture.pos = {120, 10};
  const auto move = build();
  CHECK(!move[0].dragging && !move[0].changed && lower_value == 0.0f);
  CHECK(move[1].dragging && move[1].changed && upper_value == 100.0f);

  frame.hits.Clear();
  CHECK(frame.hits.Register({1, {0, 0, 160, 28}, 0, true, true}));
  gesture.type = GestureType::kDragEnd;
  const auto end = build();
  CHECK(!end[0].dragging && !end[0].committed && !end[0].cancelled);
  CHECK(!end[1].dragging && end[1].committed && !end[1].cancelled && !end[1].changed &&
        upper_value == 100.0f);
  const auto repeated = build();
  CHECK(!repeated[1].dragging && !repeated[1].committed && !repeated[1].cancelled);
  return true;
}

bool CountsEachDroppedCommandHitAndSlot() {
  DrawCmd commands[2]{};
  DisplayList list(commands, 2);
  Canvas canvas(list, kScreen);
  HitEntry entries[1]{};
  HitRegistry hits(entries, 1);
  WidgetStateSlot slots[1]{};
  UiStateStore state(slots, 1);
  PageBuilder ui(
      {.canvas = &canvas, .viewport = kScreen, .state_store = &state, .next_hits = &hits});
  CHECK(ui.Diagnostics().dropped_cmds == 0 && ui.Diagnostics().dropped_hits == 0 &&
        ui.Diagnostics().dropped_slots == 0);
  ui.ClearBackground();
  ui.ClearBackground();
  CHECK(list.Count() == 1 && ui.Diagnostics().dropped_cmds == 1);
  ui.ProgressBar({.value = 0.0f});
  ui.ProgressBar({.value = 1.0f});
  CHECK(list.Count() == 2 && ui.Diagnostics().dropped_cmds == 3);
  ui.Button({.id = 1, .label = "First"});
  CHECK(ui.Diagnostics().dropped_cmds == 5 && ui.Diagnostics().dropped_hits == 0 &&
        ui.Diagnostics().dropped_slots == 0);
  ui.Button({.id = 2, .label = "Second"});
  CHECK(ui.Diagnostics().dropped_cmds == 7 && ui.Diagnostics().dropped_hits == 1 &&
        ui.Diagnostics().dropped_slots == 1);
  CHECK(hits.FindById(1) != nullptr && state.Find(1) != nullptr);
  CHECK(hits.FindById(2) == nullptr && state.Find(2) == nullptr);
  return true;
}

bool CustomCanvasScopes() {
  FrameStorage frame;
  constexpr Rect kOuter{4, 5, 30, 30};
  constexpr Rect kExpected{4, 5, 16, 15};
  CHECK(frame.canvas.PushClip(kOuter));
  frame.canvas.SetLayer(9);
  PageBuilder ui({.canvas = &frame.canvas, .viewport = kScreen, .z_layer = 3});
  bool drew = false;
  bool guarded = false;
  const Rect allocated = ui.CustomCanvas(
      {.id = 11, .width = 20, .height = 20}, [&](Canvas& canvas, const Rect&, WidgetId id) {
        guarded = !canvas.PopClip() && SameRect(canvas.Clip(), kExpected);
        canvas.SetClip({8, 8, 1, 1});
        canvas.ResetClip();
        drew = canvas.FillRect(SubDrawId(id, 0), kScreen, Color{});
        canvas.SetClip(kScreen);
        canvas.SetLayer(6);
        drew &= canvas.FillRect(SubDrawId(id, 1), kScreen, Color{});
        const auto nested = canvas.EnterClipScope({9, 9, 2, 2});
        guarded &= nested.active && !canvas.PopClip();
        canvas.ExitClipScope(nested);
        guarded &= !canvas.PopClip() && SameRect(canvas.Clip(), kExpected);
        guarded &= canvas.PushClip({10, 10, 3, 3}) && canvas.PushClip({11, 11, 2, 2});
      });
  CHECK(drew && guarded && SameRect(allocated, {0, 0, 20, 20}));
  CHECK(frame.list.Count() == 2 && frame.list.Data()[0].z_layer == 3 &&
        frame.list.Data()[1].z_layer == 6);
  CHECK(SameRect(frame.list.Data()[0].clip, kExpected));
  CHECK(SameRect(frame.list.Data()[1].clip, kExpected));
  CHECK(SameRect(frame.canvas.Clip(), kOuter) && frame.canvas.Layer() == 9);
  CHECK(frame.canvas.PopClip() && SameRect(frame.canvas.Clip(), kScreen));
  CHECK(!frame.canvas.PopClip());

  frame.canvas.SetClip({10, 11, 2, 3});
  CHECK(frame.canvas.PushClip({11, 12, 1, 2}));
  CHECK(SameRect(frame.canvas.Clip(), {11, 12, 1, 2}));
  CHECK(frame.canvas.PopClip() && SameRect(frame.canvas.Clip(), {10, 11, 2, 3}));
  frame.canvas.SetClip(kOuter);
  CHECK(frame.canvas.PushClip({8, 9, 10, 10}));
  for (std::size_t depth = 1; depth < Canvas::kMaxClipStackDepth; ++depth) {
    CHECK(frame.canvas.PushClip(kScreen));
  }
  CHECK(!frame.canvas.PushClip(kScreen));
  bool called = false;
  ui.CustomCanvas({.height = 20}, [&](Canvas&, const Rect&, WidgetId) { called = true; });
  CHECK(!called && SameRect(frame.canvas.Clip(), {8, 9, 10, 10}) && frame.canvas.Layer() == 9);
  for (std::size_t depth = 0; depth < Canvas::kMaxClipStackDepth; ++depth) {
    CHECK(frame.canvas.PopClip());
  }
  CHECK(!frame.canvas.PopClip() && SameRect(frame.canvas.Clip(), kOuter));
  frame.canvas.ResetClip();
  CHECK(SameRect(frame.canvas.Clip(), kScreen));

  PageBuilder no_canvas({.viewport = kScreen});
  const auto rect = no_canvas.CustomCanvas({.height = 20},
                                           [&](Canvas&, const Rect&, WidgetId) { called = true; });
  CHECK(!called && SameRect(rect, {0, 0, 160, 20}));
  return true;
}

bool CustomInteractiveRoutesTouchAndSkipsUnusedSlots() {
  FrameStorage frame;
  constexpr WidgetId kId = 40;
  constexpr WidgetId kOverlay = 41;
  constexpr WidgetId kSlotless = 42;
  constexpr Rect kBounds{0, 0, 60, 24};
  std::array<HitEntry, 2> previous_entries{};
  HitRegistry previous(previous_entries.data(), previous_entries.size());
  CHECK(previous.Register({kId, kBounds, 2, true, true}));
  FocusManager focus;
  CHECK(focus.SetFocus(kId, previous));
  const InputEvent down{.type = InputEventType::kPointerDown, .pos = {8, 8}};
  const InputEvent up{.type = InputEventType::kPointerUp, .pos = down.pos};
  const GestureEvent tap{.type = GestureType::kTap, .pos = down.pos};
  const InputEvent select{.type = InputEventType::kKeyDown, .key = KeyCode::kSelect};
  CustomInteraction observed;
  ClickableResult result;
  int calls = 0;
  const auto route = [&](const InputEvent* input, const GestureEvent* gesture, bool enabled = true,
                         bool focusable = false) {
    frame.hits.Clear();
    PageBuilder page({.viewport = kScreen,
                      .state_store = &frame.state,
                      .prev_hits = &previous,
                      .next_hits = &frame.hits,
                      .focus = &focus,
                      .input = input,
                      .gesture = gesture,
                      .dt_ms = 12,
                      .z_layer = 2});
    auto* callback_canvas = &frame.canvas;
    const Rect rect = page.CustomInteractive(
        {.id = kId, .enabled = enabled, .focusable = focusable, .width = 60, .height = 24},
        [&](Canvas* canvas, const CustomInteraction& info) {
          callback_canvas = canvas;
          observed = info;
          result = UpdateCustomClick(info, enabled);
          ++calls;
        });
    return callback_canvas == nullptr && SameRect(rect, kBounds) &&
           page.Diagnostics().dropped_hits == 0 && page.Diagnostics().dropped_slots == 0;
  };
  CHECK(route(&down, nullptr) && calls == 1 && result.pressed && !result.clicked);
  CHECK(observed.id == kId && SameRect(observed.rect, kBounds) &&
        SameRect(observed.hit_rect, kBounds) && observed.slot == frame.state.Find(kId) &&
        observed.input == &down && observed.gesture == nullptr && observed.dt_ms == 12 &&
        !observed.focused && observed.visible);
  const auto* hit = frame.hits.FindById(kId);
  CHECK(hit != nullptr && !hit->focusable && hit->enabled && hit->z_layer == 2 &&
        frame.hits.HitTest(down.pos) == kId);
  CHECK(route(&up, nullptr) && calls == 2 && result.clicked && !result.pressed);
  CHECK(route(&select, nullptr) && calls == 3 && !result.clicked && !result.focused);
  CHECK(route(nullptr, &tap, false, true) && calls == 4 && !result.clicked && !observed.focused &&
        !frame.hits.FindById(kId)->enabled);
  CHECK(previous.Register({kOverlay, kBounds, 3, false, true}));
  CHECK(route(&down, &tap) && calls == 5 && observed.input == nullptr &&
        observed.gesture == nullptr && !result.pressed && !result.clicked);

  UiStateStore full_store(nullptr, 0);
  PageBuilder page({.viewport = kScreen, .state_store = &full_store, .gesture = &tap});
  page.CustomInteractive({.id = kSlotless, .needs_slot = false, .height = 24},
                         [&](Canvas*, const CustomInteraction& info) {
                           observed = info;
                           result = UpdateCustomClick(info);
                         });
  CHECK(observed.id == kSlotless && observed.slot == nullptr && result.clicked &&
        page.Diagnostics().dropped_slots == 0);
  page.CustomInteractive({.id = kSlotless + 1, .height = 24},
                         [&](Canvas*, const CustomInteraction& info) { observed = info; });
  CHECK(observed.id == kSlotless + 1 && observed.slot == nullptr &&
        page.Diagnostics().dropped_slots == 1);
  return true;
}

bool CustomInteractiveIsolatesClipAndLayer() {
  FrameStorage frame;
  constexpr Rect kOuter{4, 5, 30, 30};
  constexpr Rect kExpected{4, 5, 16, 15};
  const auto outer_scope = frame.canvas.EnterClipScope(kOuter);
  CHECK(outer_scope.active);
  frame.canvas.SetLayer(9);
  PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .z_layer = 3});
  bool drew = false;
  bool guarded = false;
  int calls = 0;
  const Rect rect = page.CustomInteractive(
      {.id = 11, .width = 20, .height = 20}, [&](Canvas* canvas, const CustomInteraction& info) {
        ++calls;
        if (canvas == nullptr) {
          return;
        }
        guarded = info.visible && SameRect(info.rect, {0, 0, 20, 20}) && !canvas->PopClip() &&
                  SameRect(canvas->Clip(), kExpected);
        canvas->SetClip({8, 8, 1, 1});
        canvas->ResetClip();
        drew = canvas->FillRect(SubDrawId(info.id, 0), kScreen, Color{});
        canvas->SetLayer(6);
        guarded &= canvas->PushClip({10, 10, 3, 3}) && canvas->PopClip() &&
                   !canvas->PopClip() && canvas->PushClip({10, 10, 3, 3}) &&
                   canvas->PushClip({11, 11, 2, 2});
      });
  CHECK(calls == 1 && drew && guarded && SameRect(rect, {0, 0, 20, 20}));
  CHECK(frame.list.Count() == 1 && frame.list.Data()[0].z_layer == 3 &&
        SameRect(frame.list.Data()[0].clip, kExpected));
  CHECK(!frame.canvas.PopClip() && SameRect(frame.canvas.Clip(), kOuter) &&
        frame.canvas.Layer() == 9);
  for (std::size_t depth = 1; depth < Canvas::kMaxClipStackDepth; ++depth) {
    CHECK(frame.canvas.PushClip(kScreen));
  }
  CHECK(!frame.canvas.PushClip(kScreen));
  const GestureEvent tap{.type = GestureType::kTap, .pos = {8, 8}};
  PageBuilder full({.canvas = &frame.canvas, .viewport = kScreen, .gesture = &tap, .z_layer = 3});
  bool handled = false;
  full.CustomInteractive({.width = 20, .height = 20},
                         [&](Canvas* canvas, const CustomInteraction& info) {
                           ++calls;
                           handled = canvas == nullptr && info.visible && info.gesture == &tap &&
                                     UpdateCustomClick(info).clicked;
                         });
  CHECK(calls == 2 && handled && frame.list.Count() == 1 && !frame.canvas.PushClip(kScreen));
  CHECK(SameRect(frame.canvas.Clip(), kOuter) && frame.canvas.Layer() == 9);
  frame.canvas.ExitClipScope(outer_scope);
  CHECK(!frame.canvas.PopClip() && SameRect(frame.canvas.Clip(), kScreen) &&
        frame.canvas.Layer() == 0);
  return true;
}

bool ModalLayerFiltersControlsAndPreservesHits() {
  FrameStorage frame;
  constexpr WidgetId kButton = 1;
  constexpr WidgetId kSwitch = 2;
  constexpr WidgetId kSlider = 3;
  constexpr WidgetId kModal = 4;
  constexpr Rect kViewport{0, 0, 40, 60};
  HitEntry entries[4]{};
  HitRegistry previous(entries, std::size(entries));
  CHECK(previous.Register({kButton, {0, 0, 40, 20}, 1, true, true}));
  CHECK(previous.Register({kSwitch, {0, 20, 40, 20}, 1, true, true}));
  CHECK(previous.Register({kSlider, {0, 40, 40, 20}, 1, true, true}));
  CHECK(previous.Register({kModal, {0, 0, 8, 20}, 3, true, true}));
  LayerEntry layer_entries[2]{};
  LayerStack layers(layer_entries, std::size(layer_entries));
  CHECK(layers.Push({.id = 30, .z_layer = 1}));
  CHECK(layers.Push({.id = 31, .z_layer = 3, .modal = true}));
  const uint8_t min_z_layer = layers.MinInteractiveZLayer();
  CHECK(min_z_layer == 3);
  FocusManager focus;
  float value = 25.0f;
  bool checked = false;
  struct Results {
    ClickableResult button;
    ToggleableResult toggle;
    RangeResult slider;
  };
  const auto draw_lower = [&](const InputEvent* input, const GestureEvent* gesture,
                             const HitRegistry* prev_hits, uint8_t min_layer,
                             bool slider_enabled = true, HitRegistry* next_hits = nullptr) {
    frame.list.Clear();
    PageBuilder page({.canvas = &frame.canvas,
                      .viewport = kViewport,
                      .state_store = &frame.state,
                      .prev_hits = prev_hits,
                      .next_hits = next_hits,
                      .focus = &focus,
                      .input = input,
                      .gesture = gesture,
                      .z_layer = 1,
                      .min_z_layer = min_layer});
    Results result;
    page.VStack({.gap = 0}, [&] {
      result.button = page.Button({.id = kButton, .height = 20});
      result.toggle = page.Switch({.id = kSwitch, .value = Binding<bool>::FromPointer(&checked),
                                   .width = 40, .height = 20});
      result.slider = page.Slider({.id = kSlider, .value = Binding<float>::FromPointer(&value),
                                   .enabled = slider_enabled, .height = 20});
    });
    return result;
  };
  const InputEvent down{.type = InputEventType::kPointerDown, .pos = {3, 3}};
  const InputEvent up{.type = InputEventType::kPointerUp, .pos = down.pos};
  const InputEvent select{.type = InputEventType::kKeyDown, .key = KeyCode::kSelect};
  const InputEvent right{.type = InputEventType::kKeyDown, .key = KeyCode::kRight};
  const GestureEvent button_tap{.type = GestureType::kTap, .pos = down.pos};
  const GestureEvent switch_tap{.type = GestureType::kTap, .pos = {15, 25}};
  const GestureEvent slider_drag{.type = GestureType::kDragStart, .start_pos = {15, 45},
                                 .pos = {35, 45}};

  CHECK(focus.SetFocus(kButton, previous));
  auto result = draw_lower(&down, &button_tap, &previous, min_z_layer, true, &frame.hits);
  CHECK(!result.button.focused && !result.button.clicked && !result.button.pressed);
  CHECK(frame.hits.Count() == 3 && frame.hits.HitTest(down.pos) == kButton &&
        frame.hits.HitTest(down.pos, min_z_layer) == kInvalidWidgetId);
  CHECK(!draw_lower(&up, nullptr, nullptr, min_z_layer).button.clicked);
  CHECK(!draw_lower(&select, &button_tap, nullptr, min_z_layer).button.clicked);
  CHECK(focus.SetFocus(kSwitch, previous));
  result = draw_lower(&select, &switch_tap, nullptr, min_z_layer);
  CHECK(!result.toggle.focused && !result.toggle.changed && !result.toggle.pressed && !checked);
  CHECK(focus.SetFocus(kSlider, previous));
  result = draw_lower(&right, &slider_drag, nullptr, min_z_layer);
  CHECK(!result.slider.focused && !result.slider.dragging && !result.slider.changed &&
        value == 25.0f);
  CHECK(!draw_lower(&right, &slider_drag, &previous, min_z_layer, false).slider.focused);
  CHECK(frame.list.FindById(SubDrawId(kSlider, 3)) == nullptr);
  CHECK(draw_lower(nullptr, nullptr, &previous, 0, false).slider.focused);
  CHECK(frame.list.FindById(SubDrawId(kSlider, 3)) != nullptr);

  const InputEvent modal_down{.type = InputEventType::kPointerDown, .pos = {15, 3}};
  const InputEvent modal_up{.type = InputEventType::kPointerUp, .pos = modal_down.pos};
  const GestureEvent modal_tap{.type = GestureType::kTap, .pos = modal_down.pos};
  const auto draw_modal = [&](const InputEvent* input, const GestureEvent* gesture, uint8_t min) {
    PageBuilder page({.viewport = kViewport, .state_store = &frame.state, .prev_hits = &previous,
                      .input = input, .gesture = gesture, .z_layer = 3, .min_z_layer = min});
    return page.Button({.id = kModal, .height = 20});
  };
  CHECK(!draw_modal(&modal_down, &modal_tap, 0).pressed);
  CHECK(!draw_modal(nullptr, &modal_tap, 0).clicked);
  CHECK(draw_modal(&modal_down, nullptr, min_z_layer).pressed);
  CHECK(draw_modal(&modal_up, nullptr, min_z_layer).clicked);
  CHECK(draw_modal(nullptr, &modal_tap, min_z_layer).clicked);

  CHECK(layers.Pop() && layers.MinInteractiveZLayer() == 0);
  CHECK(focus.SetFocus(kButton, frame.hits));
  CHECK(!draw_lower(&down, nullptr, &previous, 0).button.pressed);
  result = draw_lower(&down, nullptr, &frame.hits, layers.MinInteractiveZLayer());
  CHECK(result.button.pressed && result.button.focused);
  CHECK(draw_lower(&up, nullptr, &frame.hits, 0).button.clicked);

  const auto started = draw_lower(nullptr, &slider_drag, &previous, 0).slider;
  CHECK(started.dragging && started.changed && !started.committed && !started.cancelled);
  auto slider_release = slider_drag;
  slider_release.type = GestureType::kDragEnd;
  const auto cancelled = draw_lower(nullptr, &slider_release, &previous, min_z_layer).slider;
  CHECK(cancelled.cancelled && !cancelled.committed && !cancelled.dragging && !cancelled.changed &&
        cancelled.value == started.value && value == started.value);
  const auto repeated = draw_lower(nullptr, &slider_release, &previous, min_z_layer).slider;
  CHECK(!repeated.cancelled && !repeated.committed && !repeated.dragging);
  return true;
}

bool ModalLayerCancelsCustomPressAcrossFrames() {
  constexpr WidgetId kId = 5;
  constexpr Rect kBounds{0, 0, 40, 20};
  const InputEvent pointer_down{.type = InputEventType::kPointerDown, .pos = {4, 4}};
  const InputEvent pointer_up{.type = InputEventType::kPointerUp, .pos = pointer_down.pos};
  const InputEvent key_down{.type = InputEventType::kKeyDown, .key = KeyCode::kSelect};
  const InputEvent key_up{.type = InputEventType::kKeyUp, .key = KeyCode::kSelect};
  const GestureEvent tap{.type = GestureType::kTap, .pos = pointer_down.pos};
  for (const bool keyboard : {false, true}) {
    for (const bool needs_slot : {false, true}) {
      for (const bool has_canvas : {false, true}) {
        FrameStorage frame;
        CHECK(frame.hits.Register({kId, kBounds, 1, true, true}));
        FocusManager focus;
        CHECK(focus.SetFocus(kId, frame.hits));
        const auto& down = keyboard ? key_down : pointer_down;
        const auto& up = keyboard ? key_up : pointer_up;
        CustomInteraction observed;
        ClickableResult result;
        bool cleared_before_callback = false;
        bool drew = false;
        int callbacks = 0;
        const auto build = [&](const InputEvent* input, const GestureEvent* gesture, uint32_t dt,
                               uint8_t min_z_layer) {
          frame.list.Clear();
          PageBuilder page({.canvas = has_canvas ? &frame.canvas : nullptr,
                            .viewport = kBounds,
                            .state_store = &frame.state,
                            .focus = &focus,
                            .input = input,
                            .gesture = gesture,
                            .dt_ms = dt,
                            .z_layer = 1,
                            .min_z_layer = min_z_layer});
          page.CustomInteractive({.id = kId, .needs_slot = needs_slot},
                                 [&](Canvas* canvas, const CustomInteraction& info) {
            ++callbacks;
            observed = info;
            cleared_before_callback =
                info.slot == nullptr || (!info.slot->pressed &&
                                         info.slot->press_source == PressSource::kNone &&
                                         !info.slot->hold_confirmed &&
                                         info.slot->hold_elapsed_ms == 0);
            result = UpdateCustomClick(info, true, 50);
            drew = canvas != nullptr && canvas->FillRect(SubDrawId(info.id, 0), info.rect, {});
          });
        };
        build(&down, nullptr, 10, 0);
        auto* slot = frame.state.Find(kId);
        CHECK((slot != nullptr) == needs_slot && result.pressed == needs_slot &&
              observed.focused && observed.input == &down && drew == has_canvas);
        if (slot != nullptr) {
          CHECK(slot->press_source == (keyboard ? PressSource::kKey : PressSource::kPointer) &&
                slot->hold_elapsed_ms == 10);
          slot->hold_confirmed = true;
        }
        build(&down, &tap, 1, 2);
        CHECK(observed.slot == slot && observed.input == nullptr && observed.gesture == nullptr &&
              !observed.focused && cleared_before_callback && !result.pressed &&
              !result.confirmed && drew == has_canvas);
        if (slot != nullptr) {
          CHECK(!slot->pressed && slot->press_source == PressSource::kNone &&
                !slot->hold_confirmed && slot->hold_elapsed_ms == 0);
        }
        build(nullptr, nullptr, 80, 2);
        CHECK(!result.confirmed && !result.pressed);
        build(&up, nullptr, 0, 0);
        CHECK(!result.clicked && !result.confirmed && !result.pressed && callbacks == 4);
      }
    }
  }
  return true;
}

bool ModalLayerStopsScrollDragAndFocusReveal() {
  FrameStorage frame;
  constexpr WidgetId kScroll = 6;
  constexpr WidgetId kOffscreen = 7;
  constexpr Rect kViewport{0, 0, 60, 30};
  FocusManager focus;
  const GestureEvent start{.type = GestureType::kDragStart, .start_pos = {5, 17}, .pos = {5, 5},
                           .delta = {0, -12}};
  const auto draw = [&](const GestureEvent* gesture, uint8_t min_z_layer) {
    frame.hits.Clear();
    PageBuilder page({.viewport = kViewport, .state_store = &frame.state, .next_hits = &frame.hits,
                      .focus = &focus, .gesture = gesture, .z_layer = 1,
                      .min_z_layer = min_z_layer});
    page.ScrollView({.id = kScroll, .gap = 0}, [&] {
      page.Spacer(60);
      page.Button({.id = kOffscreen, .height = 20});
    });
  };
  draw(nullptr, 0);
  auto* slot = frame.state.Find(kScroll);
  CHECK(slot != nullptr && slot->scroll.max_offset == 50.0f);
  const auto* hit = frame.hits.FindById(kOffscreen);
  CHECK(hit != nullptr && hit->bounds.Empty());
  draw(&start, 0);
  CHECK(slot->scroll.dragging && slot->scroll.offset == 12.0f);
  CHECK(focus.SetFocus(kOffscreen, frame.hits));
  draw(&start, 2);
  CHECK(!slot->scroll.dragging && slot->scroll.velocity == 0.0f && slot->scroll.offset == 12.0f);
  CHECK(frame.hits.FindById(kOffscreen) != nullptr);
  slot->scroll.EndDrag(50.0f);
  draw(&start, 2);
  CHECK(!slot->scroll.dragging && slot->scroll.velocity == 50.0f && slot->scroll.offset == 12.0f);
  draw(nullptr, 0);
  CHECK(slot->scroll.offset == 50.0f && slot->scroll.velocity == 0.0f);
  return true;
}

bool ModalBlockClearsExistingSlotWhenOptedOut() {
  constexpr WidgetId kId = 5;
  constexpr Rect kBounds{0, 0, 40, 20};
  const InputEvent down{.type = InputEventType::kPointerDown, .pos = {4, 4}};
  FrameStorage frame;
  CustomInteraction observed;
  ClickableResult result;
  const auto build = [&](WidgetId id, bool needs_slot, uint8_t min_z_layer,
                         const InputEvent* input, uint32_t dt_ms) {
    PageBuilder page({.viewport = kBounds, .state_store = &frame.state, .input = input,
                      .dt_ms = dt_ms, .z_layer = 1, .min_z_layer = min_z_layer});
    page.CustomInteractive({.id = id, .needs_slot = needs_slot}, [&](Canvas*, auto info) {
      observed = info;
      result = UpdateCustomClick(info, true, 50);
    });
    return page.Diagnostics().dropped_slots;
  };
  CHECK(build(kId, true, 0, &down, 10) == 0 && observed.slot != nullptr && result.pressed);
  const auto* slot = observed.slot;
  CHECK(slot->hold_elapsed_ms == 10 && slot->press_source == PressSource::kPointer);
  CHECK(build(kId, false, 2, &down, 10) == 0 && observed.slot == nullptr &&
        observed.input == nullptr && !result.confirmed);
  CHECK(frame.state.Find(kId) == slot && !slot->pressed &&
        slot->press_source == PressSource::kNone && !slot->hold_confirmed &&
        slot->hold_elapsed_ms == 0);
  CHECK(build(kId + 1, false, 2, &down, 10) == 0 && observed.slot == nullptr &&
        frame.state.Find(kId + 1) == nullptr);
  CHECK(build(kId, true, 0, nullptr, 100) == 0 && observed.slot == slot && !result.pressed &&
        !result.confirmed);
  return true;
}

bool OverlappingScrollViewsStartDragOnTopHit() {
  constexpr Rect kViewport{0, 0, 60, 30};
  constexpr WidgetId kLowerScroll = 11;
  constexpr WidgetId kUpperScroll = 12;
  constexpr WidgetId kLowerItem = 21;
  constexpr WidgetId kUpperItem = 22;
  constexpr Point kStart{5, 17};
  const GestureEvent start{.type = GestureType::kDragStart, .start_pos = kStart, .pos = {5, 5},
                           .delta = {0, -12}};
  const GestureEvent move{.type = GestureType::kDragMove, .start_pos = kStart, .pos = {5, 0},
                          .delta = {0, -5}};
  const GestureEvent end{.type = GestureType::kDragEnd, .start_pos = kStart, .pos = {5, 0},
                         .elapsed_ms = 100};
  FrameStorage frame;
  const auto draw = [&](uint8_t layer, const GestureEvent* gesture, uint8_t min_z_layer = 1) {
    const bool lower = layer == 1;
    PageBuilder page({.viewport = kViewport, .state_store = &frame.state,
                      .prev_hits = gesture == nullptr ? nullptr : &frame.hits,
                      .next_hits = gesture == nullptr ? &frame.hits : nullptr,
                      .gesture = gesture, .z_layer = layer, .min_z_layer = min_z_layer});
    page.ScrollView({.id = lower ? kLowerScroll : kUpperScroll, .gap = 0}, [&] {
      page.Button({.id = lower ? kLowerItem : kUpperItem, .height = 20});
      page.Spacer(60);
    });
  };
  draw(1, nullptr);
  draw(2, nullptr);
  CHECK(frame.hits.HitTest(kStart, 1) == kUpperItem);
  const auto* lower_slot = frame.state.Find(kLowerScroll);
  const auto* upper_slot = frame.state.Find(kUpperScroll);
  CHECK(lower_slot != nullptr && upper_slot != nullptr);
  const auto& lower = lower_slot->scroll;
  const auto& upper = upper_slot->scroll;
  for (const auto* event : {&start, &move, &end}) {
    draw(1, event);
    draw(2, event);
    CHECK(!lower.dragging && lower.offset == 0 && lower.velocity == 0);
    CHECK(upper.dragging == (event != &end) && upper.offset == (event == &start ? 12 : 17));
  }
  CHECK(upper.velocity == 170.0f);
  frame.hits.Clear();
  draw(1, nullptr);
  CHECK(frame.hits.HitTest(kStart, 1) == kLowerItem);
  draw(1, &start);
  CHECK(lower.dragging && lower.offset == 12.0f);
  draw(1, &move, 2);
  CHECK(!lower.dragging && lower.offset == 12.0f && lower.velocity == 0.0f);
  return true;
}

bool AlphaMaskScopesReplaceSuspendAndRestore() {
  FrameStorage frame;
  constexpr Rect kViewport{0, 0, 12, 8};
  const uint8_t outer_pixels[30]{};
  const uint8_t inner_pixels[20]{};
  const AlphaMaskDesc outer{SurfaceView::FromAlpha8(outer_pixels, 6, 5, 6), {2, 1}};
  const AlphaMaskDesc inner{SurfaceView::FromAlpha8(inner_pixels, 5, 4, 5), {5, 2}};
  const AlphaMaskDesc invalid{SurfaceView::FromAlpha8(nullptr, 5, 4, 5), {5, 2}};
  CHECK(outer.Valid() && inner.Valid() && !invalid.Valid());
  PageBuilder page({.canvas = &frame.canvas, .viewport = kViewport, .next_hits = &frame.hits});
  page.ZStack({}, [&] {
    page.WithAlphaMask(&outer, [&] {
      page.Backdrop({.id = 1});
      page.WithAlphaMask(&inner, [&] { page.Backdrop({.id = 2}); });
      page.WithAlphaMask(&invalid, [&] { page.Backdrop({.id = 3}); });
      page.WithAlphaMask(nullptr, [&] { page.Backdrop({.id = 4}); });
      page.Backdrop({.id = 5});
      page.Button({.id = 8, .height = 8});
    });
    page.Backdrop({.id = 6});
  });
  const AlphaMaskDesc* masks[]{&outer, &inner, &outer, nullptr, &outer, nullptr};
  for (std::size_t i = 0; i < std::size(masks); ++i) {
    const auto* cmd = frame.list.FindById(SubDrawId(static_cast<WidgetId>(i + 1), 0));
    CHECK(cmd != nullptr && cmd->alpha_mask == masks[i] && SameRect(cmd->bounds, kViewport));
    const auto* mask = masks[i];
    const Rect clip = mask == nullptr ? kViewport : Rect{mask->origin.x, mask->origin.y,
                                                        mask->mask.width, mask->mask.height};
    CHECK(SameRect(cmd->clip, clip));
  }
  CHECK(frame.hits.HitTest({0, 0}) == 8 && frame.hits.HitTest({4, 4}) == 8);
  CHECK(page.Diagnostics().dropped_cmds == 0 && SameRect(frame.canvas.Clip(), kScreen));
  PageBuilder headless({.viewport = kViewport});
  bool called = false;
  headless.WithAlphaMask(&outer, [&] { called = true; });
  CHECK(called);
  return true;
}

bool ContentMasksAndScrollbarAreIsolated() {
  FrameStorage frame;
  constexpr Rect kViewport{0, 0, 16, 12};
  constexpr Rect kScrollClip{2, 4, 14, 4};
  constexpr auto kBlue = Color::FromHex(0x0000ff);
  constexpr auto kGreen = Color::FromHex(0x00ff00);
  constexpr auto kRed = Color::FromHex(0xff0000);
  std::array<uint8_t, 14 * 12> outer_pixels;
  std::array<uint8_t, 4 * 6> content_pixels;
  outer_pixels.fill(255);
  content_pixels.fill(255);
  outer_pixels[(6 * 14) + 10] = 0;
  const AlphaMaskDesc outer{SurfaceView::FromAlpha8(outer_pixels.data(), 14, 12, 14), {2, 0}};
  const AlphaMaskDesc content{SurfaceView::FromAlpha8(content_pixels.data(), 4, 6, 4), {3, 2}};
  const AlphaMaskDesc invalid{};
  struct Capture {
    const AlphaMaskDesc* content;
    Color color;
    bool drew = false;
    bool guarded = false;
    bool changed_transform = false;
  } capture{&content, kRed};
  const StyleHooks styles{
      .user_data = &capture,
      .draw_scrollbar = [](Canvas& canvas, WidgetId id, const Rect& rect, const ScrollbarState&,
                           const Theme&, void* user_data) {
        auto& state = *static_cast<Capture*>(user_data);
        canvas.SetClip({12, 5, 1, 1});
        canvas.ResetClip();
        state.guarded = SameRect(canvas.Clip(), rect) && !canvas.PopClip() &&
                        !canvas.PopTransform() && canvas.Transform().tx == 1.0f &&
                        canvas.Quality() == QualityHint::kSmooth &&
                        !canvas.PushClip(kScreen);
        state.drew = canvas.FillRect(SubDrawId(id, 0), {10, 0, 6, 12}, state.color);
        canvas.SetAlphaMask(state.content);
        state.changed_transform = canvas.PushTransform(Matrix2D::Translate(4, 3));
        canvas.SetQuality(QualityHint::kFast);
      }};
  CHECK(frame.canvas.SetAlphaMask(&outer));
  CHECK(frame.canvas.PushTransform(Matrix2D::Translate(1, 0)));
  frame.canvas.SetClip({2, 0, 14, 12});
  for (std::size_t i = 1; i < Canvas::kMaxClipStackDepth; ++i) {
    CHECK(frame.canvas.PushClip(kViewport));
  }
  constexpr WidgetId kScrollId = 21;
  auto* slot = frame.state.GetOrCreate(kScrollId);
  CHECK(slot != nullptr);
  slot->scroll.SetRange(0, 8);
  slot->scroll.offset = 2;
  PageBuilder page({.canvas = &frame.canvas, .viewport = kViewport, .state_store = &frame.state,
                    .styles = &styles});
  Rect scrolled_rect;
  bool content_transform = false;
  page.VStack({.gap = 0}, [&] {
    page.Card({.id = 20, .gap = 0, .padding = 0, .height = 4, .content_mask = &content}, [&] {
      page.Backdrop({.id = 22, .fallback_tint = kBlue});
    });
    page.ScrollView({.id = kScrollId, .height = 4, .content_mask = &content}, [&] {
      scrolled_rect = page.Backdrop({.id = 23, .fallback_tint = kGreen, .height = 12});
      frame.canvas.SetQuality(QualityHint::kFast);
      content_transform = frame.canvas.PushTransform(Matrix2D::Translate(2, 0));
      frame.canvas.ClearAlphaMask();
    });
    page.Card({.id = 24, .padding = 0, .height = 2, .content_mask = &invalid}, [&] {
      page.Backdrop({.id = 25, .fallback_tint = kBlue});
    });
    page.ScrollView({.id = 26, .height = 2, .show_scrollbar = false, .content_mask = &invalid},
                    [&] { page.Backdrop({.id = 27, .fallback_tint = kBlue, .height = 2}); });
  });
  CHECK(capture.drew && capture.guarded && capture.changed_transform && content_transform);
  CHECK(SameRect(scrolled_rect, {0, 2, 16, 12}) && slot->scroll.offset == 2.0f);
  CHECK(frame.canvas.Transform().tx == 1.0f && frame.canvas.Transform().ty == 0.0f &&
        frame.canvas.Quality() == QualityHint::kSmooth &&
        SameRect(frame.canvas.Clip(), {2, 0, 14, 12}));
  for (const WidgetId id : {20, 21, 22, 23, 24, 25, 27}) {
    const auto* cmd = frame.list.FindById(SubDrawId(id, 0));
    CHECK(cmd != nullptr && cmd->alpha_mask == ((id == 22 || id == 23) ? &content : &outer));
  }
  CHECK(SameRect(frame.list.FindById(SubDrawId(kScrollId, 0))->clip, kScrollClip));
  CHECK(SameRect(frame.list.FindById(SubDrawId(23, 0))->clip, {3, 4, 4, 4}));
  CHECK(page.Diagnostics().dropped_cmds == 0);
  for (std::size_t i = 1; i < Canvas::kMaxClipStackDepth; ++i) {
    CHECK(frame.canvas.PopClip());
  }
  CHECK(!frame.canvas.PopClip() && frame.canvas.PopTransform() && !frame.canvas.PopTransform());
  std::array<uint32_t, kViewport.Area()> pixels{};
  const Surface surface = Surface::FromArgb8888(pixels.data(), kViewport.width, kViewport.height,
                                                  kViewport.width);
  SoftwareRasterizer rasterizer;
  CHECK(RenderToSurface(rasterizer, surface, frame.list) == RenderStatus::kOk);
  CHECK(surface.RowArgb8888(3)[4] == kBlue.ToPremulArgb8888());
  CHECK(surface.RowArgb8888(5)[4] == kGreen.ToPremulArgb8888());
  CHECK(surface.RowArgb8888(5)[8] == 0 && surface.RowArgb8888(5)[12] == kRed.ToPremulArgb8888());
  CHECK(surface.RowArgb8888(6)[12] == 0);
  CHECK(surface.RowArgb8888(3)[12] != kRed.ToPremulArgb8888());
  CHECK(surface.RowArgb8888(8)[12] == kBlue.ToPremulArgb8888());
  CHECK(surface.RowArgb8888(10)[12] == kBlue.ToPremulArgb8888());
  return true;
}

bool FullClipStackPreservesMaskAndSuppressesScrollDrawing() {
  FrameStorage frame;
  constexpr Rect kViewport{0, 0, 4, 4};
  std::array<uint8_t, kViewport.Area()> parent_pixels{}, content_pixels{};
  const AlphaMaskDesc parent{SurfaceView::FromAlpha8(parent_pixels.data(), 4, 4, 4)};
  const AlphaMaskDesc content{SurfaceView::FromAlpha8(content_pixels.data(), 4, 4, 4)};
  CHECK(frame.canvas.SetAlphaMask(&parent));
  for (std::size_t i = 0; i < Canvas::kMaxClipStackDepth; ++i) {
    CHECK(frame.canvas.PushClip(kViewport));
  }
  const GestureEvent tap{.type = GestureType::kTap, .pos = {1, 1}};
  PageBuilder page({.canvas = &frame.canvas, .viewport = kViewport, .next_hits = &frame.hits,
                    .gesture = &tap});
  bool body_called = false;
  ClickableResult button;
  page.ZStack({}, [&] {
    page.WithAlphaMask(&content, [&] { page.Backdrop({.id = 1}); });
    page.WithAlphaMask(nullptr, [&] { page.Backdrop({.id = 2}); });
    page.Card({.id = 3, .padding = 0, .content_mask = &content}, [&] { page.Backdrop({.id = 4}); });
    page.ScrollView({.id = 5, .content_mask = &content}, [&] {
      body_called = true;
      button = page.Button({.id = 6, .height = 8});
    });
    page.Backdrop({.id = 7});
  });
  CHECK(body_called && !button.clicked && frame.list.Count() == 5);
  const auto* hit = frame.hits.FindById(6);
  CHECK(hit != nullptr && hit->focusable && hit->bounds.Empty() &&
        frame.hits.HitTest(tap.pos) == kInvalidWidgetId);
  for (std::size_t i = 0; i < frame.list.Count(); ++i) {
    CHECK(frame.list.Data()[i].alpha_mask == &parent);
  }
  CHECK(page.Diagnostics().dropped_cmds == 0 && !frame.canvas.PushClip(kViewport));
  return true;
}

bool AlphaMaskVersionTracksSameAddressPixelChanges() {
  constexpr Rect kViewport{0, 0, 12, 8};
  constexpr Rect kMaskRect{3, 2, 3, 2};
  constexpr auto kWhite = Color::FromHex(0xffffff);
  std::array<uint8_t, kMaskRect.Area()> mask_pixels{};
  AlphaMaskDesc mask{SurfaceView::FromAlpha8(mask_pixels.data(), 3, 2, 3), {3, 2}, 1};
  FrameStorage previous, current;
  const auto draw = [&](FrameStorage& frame) {
    PageBuilder page({.canvas = &frame.canvas, .viewport = kViewport});
    page.WithAlphaMask(&mask, [&] { page.Backdrop({.id = 1, .fallback_tint = kWhite}); });
  };
  std::array<uint32_t, kViewport.Area()> pixels{};
  const Surface target = Surface::FromArgb8888(pixels.data(), 12, 8, 12);
  SoftwareRasterizer rasterizer;
  draw(previous);
  CHECK(RenderToSurface(rasterizer, target, previous.list) == RenderStatus::kOk);
  CHECK(target.RowArgb8888(2)[3] == 0);
  mask_pixels[0] = 255;
  ++mask.version;
  draw(current);
  DirtyTracker tracker;
  const DisplayCaps caps{.width = kViewport.width, .height = kViewport.height};
  const auto dirty = tracker.Compute(previous.list, current.list, caps);
  CHECK(dirty.count == 1 && SameRect(dirty.union_rect, kMaskRect));
  CHECK(RenderToSurface(rasterizer, target, current.list) == RenderStatus::kOk);
  CHECK(target.RowArgb8888(2)[3] == kWhite.ToPremulArgb8888() && target.RowArgb8888(2)[4] == 0);
  CHECK(tracker.Compute(current.list, current.list, caps).count == 0);
  return true;
}

bool FullClipStackRestoresMaskChangedByBody() {
  constexpr Rect kViewport{0, 0, 4, 4};
  const uint8_t pixels[16]{};
  const AlphaMaskDesc parent{SurfaceView::FromAlpha8(pixels, 4, 4, 4), {}, 1};
  const AlphaMaskDesc requested{parent.mask, {}, 2};
  const AlphaMaskDesc other{parent.mask, {}, 3};
  for (const bool use_card : {false, true}) {
    for (const AlphaMaskDesc* saved : {static_cast<const AlphaMaskDesc*>(nullptr), &parent}) {
      FrameStorage frame;
      CHECK(frame.canvas.SetAlphaMask(saved));
      for (std::size_t i = 0; i < Canvas::kMaxClipStackDepth; ++i) {
        CHECK(frame.canvas.PushClip(kViewport));
      }
      PageBuilder page({.canvas = &frame.canvas, .viewport = kViewport});
      bool body_saw_saved_mask = false;
      const auto* body_mask = saved == nullptr ? &other : nullptr;
      const auto body = [&] {
        body_saw_saved_mask = frame.canvas.AlphaMask() == saved;
        if (body_mask == nullptr) {
          frame.canvas.ClearAlphaMask();
        } else {
          frame.canvas.SetAlphaMask(body_mask);
        }
        page.Backdrop({.id = 2});
      };
      page.ZStack({}, [&] {
        if (use_card) {
          page.Card({.id = 1, .padding = 0, .content_mask = &requested}, body);
        } else {
          page.WithAlphaMask(&requested, body);
        }
        page.Backdrop({.id = 3});
      });
      const auto* inside = frame.list.FindById(SubDrawId(2, 0));
      const auto* sibling = frame.list.FindById(SubDrawId(3, 0));
      CHECK(body_saw_saved_mask && inside != nullptr && inside->alpha_mask == body_mask);
      CHECK(sibling != nullptr && sibling->alpha_mask == saved &&
            frame.canvas.AlphaMask() == saved);
      CHECK(page.Diagnostics().dropped_cmds == 0 && !frame.canvas.PushClip(kViewport));
    }
  }
  return true;
}

bool BackdropLayoutTintAndStyleOverride() {
  constexpr Rect kViewport{0, 0, 20, 16};
  constexpr Rect kClip{4, 3, 10, 9};
  FrameStorage frame;
  frame.canvas.SetClip(kClip);
  CHECK(frame.canvas.PushTransform(Matrix2D::Translate(6, 5)));
  PageBuilder page({.canvas = &frame.canvas, .viewport = kViewport});
  Rect fallback;
  page.ZStack({}, [&] {
    fallback = page.Backdrop({});
    page.Backdrop({.id = 2, .fallback_tint = Color::FromHex(0xffffff, 0)});
  });
  CHECK(SameRect(fallback, kViewport) && frame.list.Count() == 1);
  const auto& tint = frame.list.Data()[0];
  CHECK(tint.id == SubDrawId(CombineId(0, 0x80000000u), 0) && tint.type == CmdType::kFillRect &&
        SameRect(tint.bounds, {6, 5, 20, 16}) && SameRect(tint.clip, kClip) &&
        SameColor(tint.color, Color::FromHex(0x000000, 140)));
  CHECK(page.Diagnostics().dropped_cmds == 0 && frame.canvas.PopTransform());

  struct Capture {
    const Theme* theme = nullptr;
    WidgetId id = kInvalidWidgetId;
    Rect rect;
    uint32_t version = 0;
    bool drew = false;
  } capture;
  const StyleHooks styles{
      .user_data = &capture,
      .draw_backdrop = [](Canvas& canvas, WidgetId id, const Rect& rect, const BackdropProps& props,
                          const Theme& theme, void* user_data) {
        auto& observed = *static_cast<Capture*>(user_data);
        observed = {&theme, id, rect, props.content_version,
                    canvas.FillRect(SubDrawId(id, 1), rect, theme.accent)};
      }};
  frame.list.Clear();
  PageBuilder styled({.canvas = &frame.canvas, .viewport = kViewport, .styles = &styles});
  Rect custom;
  styled.HStack({.gap = 0}, [&] {
    styled.Spacer(6);
    custom = styled.Backdrop(
        {.id = 3, .fallback_tint = Color::FromHex(0, 0), .content_version = 8});
  });
  CHECK(SameRect(custom, {6, 0, 14, 16}) && SameRect(capture.rect, custom));
  CHECK(capture.theme == &styled.CurrentTheme() && capture.id == 3 && capture.version == 8 &&
        capture.drew && frame.list.Count() == 1);
  const auto* command = frame.list.FindById(SubDrawId(3, 1));
  CHECK(command != nullptr && SameColor(command->color, styled.CurrentTheme().accent));

  const auto before_scroll = frame.list.Count();
  PageBuilder scroll({.canvas = &frame.canvas, .viewport = kViewport});
  Rect empty;
  scroll.ScrollView({.show_scrollbar = false}, [&] { empty = scroll.Backdrop({.id = 4}); });
  CHECK(empty.Empty() && frame.list.Count() == before_scroll &&
        scroll.Diagnostics().dropped_cmds == 0);

  DrawCmd one_command[1]{};
  DisplayList one(one_command, std::size(one_command));
  Canvas limited(one, kViewport);
  PageBuilder queued({.canvas = &limited, .viewport = kViewport});
  queued.ZStack({}, [&] {
    queued.Backdrop({.id = 1});
    queued.Backdrop({.id = 2, .fallback_tint = Color::FromHex(0, 0)});
    queued.Backdrop({.id = 3});
  });
  CHECK(one.Count() == 1 && queued.Diagnostics().dropped_cmds == 1);
  return true;
}

#if MCUI_RENDER_EFFECTS
bool BackdropBlurRecordsParametersAndFallsBackUnderTransform() {
  FrameStorage frame;
  constexpr Rect kViewport{0, 0, 20, 16};
  constexpr Rect kClip{4, 3, 10, 9};
  constexpr StackBlurPassParams kBlur{.radius = 2};
  constexpr StackBlurPassParams kZero{};
  frame.canvas.SetClip(kClip);
  PageBuilder page({.canvas = &frame.canvas, .viewport = kViewport});
  bool translated = false;
  bool restored = false;
  page.ZStack({}, [&] {
    page.Backdrop({.id = 1, .content_version = 7, .blur = &kBlur});
    page.Backdrop({.id = 2, .blur = &kZero});
    page.Backdrop({.id = 3});
    translated = frame.canvas.PushTransform(Matrix2D::Translate(6, 5));
    page.Backdrop({.id = 4, .blur = &kBlur});
    page.Backdrop({.id = 5, .fallback_tint = Color::FromHex(0, 0), .blur = &kBlur});
    restored = frame.canvas.PopTransform();
    frame.canvas.SetClip({});
    page.Backdrop({.id = 6, .blur = &kBlur});
    page.Backdrop({.id = 7});
  });
  CHECK(translated && restored && frame.list.Count() == 5 && page.Diagnostics().dropped_cmds == 0);
  const auto* pass = frame.list.FindById(SubDrawId(1, 0));
  CHECK(pass != nullptr && pass->type == CmdType::kCustomPass && pass->content_version == 7 &&
        pass->payload.custom_pass.fn == EffectsPassStackBlur &&
        pass->payload.custom_pass.user_data == &kBlur &&
        pass->payload.custom_pass.read_radius == 2);
  CHECK(SameRect(pass->bounds.Intersect(pass->clip), kClip));
  for (const WidgetId id : {2, 3, 4, 7}) {
    const auto* cmd = frame.list.FindById(SubDrawId(id, 0));
    const Rect expected = id == 4 ? Rect{6, 5, 20, 16} : kViewport;
    CHECK(cmd != nullptr && cmd->type == CmdType::kFillRect && SameRect(cmd->bounds, expected) &&
          SameColor(cmd->color, Color::FromHex(0x000000, 140)));
    CHECK(id == 7 ? cmd->clip.Empty() : SameRect(cmd->clip, kClip));
  }
  CHECK(frame.list.FindById(SubDrawId(5, 0)) == nullptr &&
        frame.list.FindById(SubDrawId(6, 0)) == nullptr);

  DisplayList full(nullptr, 0);
  Canvas limited(full, kViewport);
  PageBuilder rejected({.canvas = &limited, .viewport = kViewport});
  rejected.Backdrop({.blur = &kBlur});
  CHECK(full.Count() == 0 && rejected.Diagnostics().dropped_cmds == 1);
  return true;
}

bool BackdropBlurAndTintReplayWithCommandMasks() {
  constexpr Rect kViewport{0, 0, 12, 6};
  constexpr Rect kBackdrop{2, 1, 8, 4};
  constexpr auto kBlack = Color::FromHex(0x000000);
  constexpr auto kWhite = Color::FromHex(0xffffff);
  constexpr auto kRed = Color::FromHex(0xff0000);
  const uint8_t mask_pixels[]{255, 0};
  const AlphaMaskDesc mask{SurfaceView::FromAlpha8(mask_pixels, 1, 2, 1), {4, 2}};
  StackBlurPassParams blur{.radius = 1, .tint = Color::FromHex(0, 0), .noise_amplitude = 0};
  FrameStorage blurred, tinted, updated;
  const auto draw = [&](FrameStorage& frame, const StackBlurPassParams* params, uint32_t version) {
    if (!frame.canvas.FillRect(10, kViewport, kBlack) ||
        !frame.canvas.FillRect(11, {6, 0, 6, 6}, kWhite)) {
      return false;
    }
    PageBuilder page({.canvas = &frame.canvas, .viewport = kBackdrop});
    page.WithAlphaMask(&mask, [&] {
      page.Backdrop({.id = 12, .fallback_tint = kRed, .content_version = version, .blur = params});
    });
    return page.Diagnostics().dropped_cmds == 0;
  };
  CHECK(draw(blurred, &blur, 1) && draw(tinted, nullptr, 1));
  const auto* pass = blurred.list.FindById(SubDrawId(12, 0));
  const auto* tint = tinted.list.FindById(SubDrawId(12, 0));
  CHECK(pass != nullptr && pass->type == CmdType::kCustomPass && pass->alpha_mask == nullptr);
  CHECK(tint != nullptr && tint->type == CmdType::kFillRect && tint->alpha_mask == &mask);

  std::array<uint32_t, kViewport.Area()> blur_pixels{}, tint_pixels{};
  const Surface blurred_target = Surface::FromArgb8888(blur_pixels.data(), 12, 6, 12);
  const Surface tinted_target = Surface::FromArgb8888(tint_pixels.data(), 12, 6, 12);
  alignas(uint32_t) std::array<uint8_t, 4096> memory{};
  const EffectsScratch scratch{memory.data(), memory.size()};
  SoftwareRasterizer rasterizer;
  CHECK(RenderToSurface(rasterizer, blurred_target, blurred.list, {}, true, nullptr, scratch) ==
        RenderStatus::kOk);
  CHECK(RenderToSurface(rasterizer, tinted_target, tinted.list) == RenderStatus::kOk);
  for (int16_t y = 0; y < kViewport.height; ++y) {
    for (int16_t x = 0; x < kViewport.width; ++x) {
      const auto base = x < 6 ? kBlack : kWhite;
      auto expected_blur = base;
      if (kBackdrop.Contains({x, y, 1, 1})) {
        if (x == 5) {
          expected_blur = Color::FromHex(0x404040);
        } else if (x == 6) {
          expected_blur = Color::FromHex(0xbfbfbf);
        }
      }
      const auto expected_tint = x == 4 && y == 2 ? kRed : base;
      CHECK(blurred_target.RowArgb8888(y)[x] == expected_blur.ToPremulArgb8888());
      CHECK(tinted_target.RowArgb8888(y)[x] == expected_tint.ToPremulArgb8888());
    }
  }
  blur.tint = kRed;
  CHECK(draw(updated, &blur, 2));
  DirtyTracker tracker;
  const DisplayCaps caps{.width = kViewport.width, .height = kViewport.height};
  CHECK(tracker.Compute(blurred.list, updated.list, caps).union_rect.Contains(kBackdrop));
  CHECK(tracker.Compute(updated.list, updated.list, caps).count == 0);
  CHECK(RenderToSurface(rasterizer, blurred_target, updated.list, {}, true, nullptr, scratch) ==
        RenderStatus::kOk);
  CHECK(blurred_target.RowArgb8888(2)[5] == kRed.ToPremulArgb8888());
  return true;
}
#endif

bool PageDrawIdsAreStableAndUnique() {
  FrameStorage frame;
  constexpr auto kButton = HashId("button");
  static_assert(SubDrawId(kButton, 3) == CombineId(kButton, 0x9e3779bcu));
  const auto build = [&] {
    frame.list.Clear();
    PageBuilder ui({.canvas = &frame.canvas, .viewport = kScreen});
    ui.ClearBackground();
    ui.ZStack({}, [&] {
      ui.Label({.text = "AUTO"});
      ui.Divider();
      ui.Card({.id = 9, .height = 30}, [&] { ui.Label({.text = "CARD"}); });
      ui.ProgressBar({.id = 10, .value = 0.4f});
      ui.ProgressArc({.id = 11, .value = 0.7f});
      ui.Button({.id = kButton, .label = "OK"});
      ui.Switch({.id = 12});
      ui.Slider({.id = 13});
      ui.PushId("scope");
      ui.Label({.id = 9, .text = "SCOPED"});
      ui.PopId();
      ui.PushId(42u);
      ui.Label({.text = "INDEXED AUTO"});
      ui.PopId();
    });
  };
  build();
  std::array<uint32_t, 17> ids = {
      0x7fffffffu,
      SubDrawId(CombineId(0, 0x80000000u), 0),
      SubDrawId(CombineId(0, 0x80000001u), 0),
      SubDrawId(9, 0),
      SubDrawId(CombineId(0, 0x80000002u), 0),
      SubDrawId(10, 0),
      SubDrawId(10, 1),
      SubDrawId(11, 0),
      SubDrawId(11, 1),
      SubDrawId(kButton, 0),
      SubDrawId(kButton, 2),
      SubDrawId(12, 0),
      SubDrawId(12, 1),
      SubDrawId(13, 0),
      SubDrawId(13, 1),
      SubDrawId(13, 2),
      SubDrawId(CombineId(HashId("scope"), 9), 0),
  };
  CHECK(frame.list.Count() == ids.size() + 1);
  const auto indexed = SubDrawId(CombineId(CombineId(0, 42), 0x80000003u), 0);
  for (std::size_t i = 0; i < ids.size(); ++i) {
    CHECK(frame.list.Data()[i].id == ids[i]);
  }
  CHECK(frame.list.Data()[ids.size()].id == indexed);
  build();
  CHECK(frame.list.Count() == ids.size() + 1);
  for (std::size_t i = 0; i < ids.size(); ++i) {
    CHECK(frame.list.Data()[i].id == ids[i]);
  }
  CHECK(frame.list.Data()[ids.size()].id == indexed);
  return true;
}

bool PageDiagnosticsTrackResolvedIds() {
  constexpr WidgetId kId = HashId("card");
  constexpr auto kScope = "settings";
  const auto check = [&](WidgetId child, bool scoped, bool duplicate) {
    std::array<WidgetId, 2> seen_ids;
    PageBuilder page({.viewport = kScreen, .seen_id_buffer = seen_ids.data(),
                      .seen_id_capacity = seen_ids.size()});
    bool scope_applied = true;
    page.Card({.id = kId}, [&] {
      if (scoped) {
        scope_applied = page.PushId(kScope);
      }
      page.Switch({.id = child});
      if (scoped) {
        scope_applied &= page.PopId();
      }
    });
    const auto& diagnostics = page.Diagnostics();
    CHECK(scope_applied && diagnostics.duplicate_ids == (duplicate ? 1u : 0u) &&
          diagnostics.last_duplicate_id == (duplicate ? kId : kInvalidWidgetId));
    return true;
  };
  CHECK(check(kId, false, true));
  CHECK(check(kId, true, false));
  CHECK(check(CombineId(HashId(kScope), kId), false, false));
  return true;
}

bool PageDiagnosticsTrackAllWidgetKinds() {
  constexpr WidgetId kId = HashId("shared");
  const char* const options[]{"One"};
  std::array<WidgetId, 8> seen_ids;
  PageBuilder page({.viewport = kScreen, .seen_id_buffer = seen_ids.data(),
                    .seen_id_capacity = seen_ids.size()});
  page.Card({.id = kId}, [] {});
  page.ScrollView({.id = kId}, [] {});
  page.Label({.id = kId});
  page.Divider({.id = kId});
  page.ProgressBar({.id = kId});
  page.ProgressArc({.id = kId});
  page.Icon({.id = kId});
  page.Image({.id = kId});
  page.Backdrop({.id = kId});
  page.Button({.id = kId});
  page.SegmentedControl({.id = kId, .options = options, .option_count = std::size(options)});
  page.ListItem({.id = kId});
  page.Switch({.id = kId});
  page.Slider({.id = kId});
  page.Roller({.id = kId, .options = options, .option_count = std::size(options)});
  page.NumberFlow({.id = kId});
  page.CustomCanvas({.id = kId}, [](Canvas&, const Rect&, WidgetId) {});
  page.CustomInteractive({.id = kId}, [](Canvas*, const CustomInteraction&) {});
  CHECK(page.Diagnostics().duplicate_ids == 17 && page.Diagnostics().last_duplicate_id == kId);
  return true;
}

bool PageDiagnosticsProbeFullIdTable() {
  constexpr int kTableCapacity = 256;
  constexpr int kWidgetCount = 300;
  std::array<WidgetId, kTableCapacity> seen_ids;
  PageBuilder page({.viewport = {0, 0, 100, kWidgetCount}, .seen_id_buffer = seen_ids.data(),
                    .seen_id_capacity = seen_ids.size()});
  WidgetId retained = kInvalidWidgetId;
  WidgetId skipped = kInvalidWidgetId;
  page.VStack({.gap = 0}, [&] {
    for (int i = 0; i < kWidgetCount; ++i) {
      page.CustomInteractive({.needs_slot = false, .height = 1},
                             [&](Canvas*, const CustomInteraction& info) {
        if (i == kTableCapacity - 1) {
          retained = info.id;
        } else if (i == kTableCapacity) {
          skipped = info.id;
        }
      });
    }
  });
  CHECK(retained != kInvalidWidgetId && skipped != kInvalidWidgetId &&
        page.Diagnostics().duplicate_ids == 0 &&
        page.Diagnostics().last_duplicate_id == kInvalidWidgetId);
  page.Divider({.id = skipped});
  CHECK(page.Diagnostics().duplicate_ids == 0);
  page.Divider({.id = retained});
  CHECK(page.Diagnostics().duplicate_ids == 1 && page.Diagnostics().last_duplicate_id == retained);
  return true;
}

bool PageDiagnosticsSkipDisabledIdTables() {
  constexpr WidgetId kId = 10;
  WidgetId unused = kId;
  const PageContext contexts[] = {
      {.viewport = kScreen},
      {.viewport = kScreen, .seen_id_buffer = nullptr, .seen_id_capacity = 1},
      {.viewport = kScreen, .seen_id_buffer = &unused, .seen_id_capacity = 0},
  };
  for (const auto& context : contexts) {
    PageBuilder page(context);
    page.Divider({.id = kId});
    page.Divider({.id = kId});
    CHECK(page.Diagnostics().duplicate_ids == 0 &&
          page.Diagnostics().last_duplicate_id == kInvalidWidgetId && unused == kId);
  }
  return true;
}

bool PageDiagnosticsProbeSmallIdTables() {
  constexpr WidgetId kSentinel = 99;
  constexpr std::array<WidgetId, 6> kCollidingIds{4, 9, 14, 19, 24, 29};
  for (const std::size_t capacity : {5u, 1u}) {
    std::array<WidgetId, kCollidingIds.size()> seen_ids;
    seen_ids.fill(kSentinel);
    PageBuilder page({.viewport = kScreen, .seen_id_buffer = seen_ids.data(),
                      .seen_id_capacity = capacity});
    for (std::size_t i = 0; i < capacity; ++i) {
      CHECK(seen_ids[i] == kInvalidWidgetId);
    }
    for (std::size_t i = 0; i < capacity; ++i) {
      page.Divider({.id = kCollidingIds[i]});
    }
    page.Divider({.id = kCollidingIds[capacity]});
    page.Divider({.id = kCollidingIds[capacity]});
    CHECK(page.Diagnostics().duplicate_ids == 0 &&
          page.Diagnostics().last_duplicate_id == kInvalidWidgetId);
    for (std::size_t i = 0; i < capacity; ++i) {
      page.Divider({.id = kCollidingIds[i]});
      CHECK(page.Diagnostics().duplicate_ids == i + 1 &&
            page.Diagnostics().last_duplicate_id == kCollidingIds[i]);
    }
    CHECK(seen_ids[capacity] == kSentinel);
  }
  return true;
}

bool PageDiagnosticsResetReusedIdTable() {
  constexpr WidgetId kId = 12;
  WidgetId seen_id = kInvalidWidgetId;
  const PageContext context{.viewport = kScreen, .seen_id_buffer = &seen_id, .seen_id_capacity = 1};
  {
    PageBuilder page(context);
    page.Divider({.id = kId});
    CHECK(page.Diagnostics().duplicate_ids == 0);
  }
  CHECK(seen_id == kId);
  PageBuilder page(context);
  page.Divider({.id = kId});
  CHECK(page.Diagnostics().duplicate_ids == 0 &&
        page.Diagnostics().last_duplicate_id == kInvalidWidgetId);
  page.Divider({.id = kId});
  CHECK(page.Diagnostics().duplicate_ids == 1 && page.Diagnostics().last_duplicate_id == kId);
  return true;
}

}

bool RunTests() {
#if MCUI_RENDER_EFFECTS
  if (!BackdropBlurRecordsParametersAndFallsBackUnderTransform() ||
      !BackdropBlurAndTintReplayWithCommandMasks()) {
    return false;
  }
#endif
  return PageArenaScopesRestoreTheCanvas() && ScopedThemesRestoreAndSetContainerDefaults() &&
         ScopedAccentAndRadiusAffectOnlyLocalDraws() && ScopedStylesReplaceAndRestoreHooks() &&
         StackPositionsAndClipping() && FontAndProgressDefaults() && ButtonsAndHitRegistration() &&
         SwitchAndSliderBindings() && OcclusionAndPointerRelease() &&
         StyleOverrideKeepsInteraction() && OnlyTopSliderHandlesOverlappingGestures() &&
         CountsEachDroppedCommandHitAndSlot() && CustomCanvasScopes() &&
         CustomInteractiveRoutesTouchAndSkipsUnusedSlots() &&
         CustomInteractiveIsolatesClipAndLayer() && ModalLayerFiltersControlsAndPreservesHits() &&
         ModalLayerCancelsCustomPressAcrossFrames() && ModalBlockClearsExistingSlotWhenOptedOut() &&
         OverlappingScrollViewsStartDragOnTopHit() && ModalLayerStopsScrollDragAndFocusReveal() &&
         AlphaMaskScopesReplaceSuspendAndRestore() && ContentMasksAndScrollbarAreIsolated() &&
         FullClipStackPreservesMaskAndSuppressesScrollDrawing() &&
         FullClipStackRestoresMaskChangedByBody() &&
         AlphaMaskVersionTracksSameAddressPixelChanges() && BackdropLayoutTintAndStyleOverride() &&
         PageDrawIdsAreStableAndUnique() && PageDiagnosticsTrackResolvedIds() &&
         PageDiagnosticsTrackAllWidgetKinds() && PageDiagnosticsProbeFullIdTable() &&
         PageDiagnosticsSkipDisabledIdTables() && PageDiagnosticsProbeSmallIdTables() &&
         PageDiagnosticsResetReusedIdTable();
}
