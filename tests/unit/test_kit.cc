#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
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
using namespace mcui::render;

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                             \
    }                                                                           \
  } while (false)

constexpr Rect kScreen{0, 0, 160, 160};

static_assert(!std::is_copy_constructible_v<PageBuilder> &&
              !std::is_copy_assignable_v<PageBuilder> &&
              !std::is_move_constructible_v<PageBuilder> &&
              !std::is_move_assignable_v<PageBuilder>);
static_assert(sizeof(PageBuilder) <= 1408);

bool SameRect(const Rect& a, const Rect& b) {
  return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

bool SameColor(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

struct FrameStorage {
  std::array<DrawCmd, 96> commands{};
  DisplayList list{commands.data(), commands.size()};
  Canvas canvas{list, kScreen};
  std::array<HitEntry, 12> entries{};
  HitRegistry hits{entries.data(), entries.size()};
  std::array<WidgetStateSlot, 12> slots{};
  UiStateStore state{slots.data(), slots.size()};
};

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

ClickableResult UpdateCustomClick(const CustomInteraction& info, bool enabled = true,
                                 uint32_t hold_confirm_ms = 0) {
  return UpdateClickable({info.id, info.hit_rect, enabled, hold_confirm_ms}, info.slot, info.input,
                         info.gesture, info.dt_ms, info.focused);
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

constexpr WidgetId kScrollId = 80;
constexpr WidgetId kFirstRowId = 81;
constexpr uint8_t kIconBytes[]{0xff, 0x80};
constexpr AlphaMaskAsset kIcon{kIconBytes, 3, 1, 2, 4};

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
      &Theme::disabled,   &Theme::on_accent,
  };
  constexpr uint8_t kDark[] = {16, 24, 40, 232, 48, 40, 120, 232, 136, 80, 16};
  constexpr uint8_t kLight[] = {240, 248, 232, 32, 224, 224, 136, 24, 104, 176, 248};
  const auto dark = DefaultDarkTheme();
  const auto light = DefaultLightTheme();
  for (std::size_t i = 0; i < std::size(kTokens); ++i) {
    const auto token = kTokens[i];
    CHECK(SameColor(dark.*token, Color::FromRgb(kDark[i], kDark[i], kDark[i])));
    CHECK(SameColor(light.*token, Color::FromRgb(kLight[i], kLight[i], kLight[i])));
    for (const auto color : {dark.*token, light.*token}) {
      const uint16_t rgb565 = color.ToRgb565();
      CHECK(((rgb565 >> 5) & 63) == 2 * (rgb565 >> 11) && (rgb565 >> 11) == (rgb565 & 31));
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
  CHECK(SameColor(frame.list.Data()[0].color, theme.text_secondary));
  CHECK(!build(false).pressed);
  CHECK(SameColor(frame.list.Data()[0].color, theme.disabled) &&
        frame.list.Data()[0].payload.round_rect.border_width == 0 &&
        SameColor(frame.list.Data()[1].color, theme.on_accent));

  frame.list.Clear();
  PageBuilder page({.canvas = &frame.canvas, .viewport = kScreen, .theme = &theme});
  page.Button({.id = 2, .label = "Cancel"});
  page.Card({.id = 5, .height = 36}, [] {});
  fill = frame.list.FindById(SubDrawId(2, 0));
  CHECK(fill != nullptr && fill->payload.round_rect.border_width == 1 &&
        fill->payload.round_rect.radius == 17 && SameColor(fill->color, theme.surface));
  const auto* card = frame.list.FindById(SubDrawId(5, 0));
  CHECK(card != nullptr && card->payload.round_rect.radius == theme.radius + 2);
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
  const int16_t border_width = dark ? 0 : 1;
  CHECK(check(false, true, false, theme.accent_muted, off_thumb, border_width));
  CHECK(check(false, true, true, theme.surface_pressed, off_thumb, border_width));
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
                      dark ? theme.border : (dragged ? theme.accent : theme.text_secondary)));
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
        highlight->payload.round_rect.border_width == (dark ? 0 : 1));
  CHECK(dark || SameColor(highlight->payload.round_rect.border_color, theme.border));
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
#if MCUI_RENDER_EFFECTS
  if (!BackdropBlurRecordsParametersAndFallsBackUnderTransform() ||
      !BackdropBlurAndTintReplayWithCommandMasks()) {
    return false;
  }
#endif
#if MCUI_RENDER_TTF
  if (!PageArenaOwnsLabelText() || !TtfRolePriorityAndFallback() || !TtfLayoutAndPixelReplay() ||
      !KitWidgetsTtfReplayAfterBuild() || !StepperAutoFormattedTextLivesThroughReplay()) {
    return false;
  }
#endif
  const Theme dark = DefaultDarkTheme();
  const Theme light = DefaultLightTheme();
  return ExpandedButtonsDividersAndInfoRows() &&
         SelectionRowsHonorBindingsAndWholeRowActivation() &&
         ExpandedRangeControlsReportStoredValue() && StepperFormatsValuesWithoutTrailingZeros() &&
         BadgeAndPageIndicatorHaveStableVisuals() &&
         ExpandedHooksSkipFocusRevealMeasurement() &&
         HeaderAndCompactDialogRouteDistinctActions() && PageArenaScopesRestoreTheCanvas() &&
         KitStateStoreLifetimeAndFailure() &&
         KitStateStoreErasesCustomTypesAndPrunesInOrder() &&
         KitStateStoreRejectsReentrantMutationDuringCallbacks() &&
         RollerSetterCanReplaceManagedState() && RollerAdoptsExternalSelectionBeforeInput() &&
         RollerTapCoastAndDiscreteTargets() &&
         RollerDragPrecisionAndCancellation() && RollerWrapsAndRebases() &&
         RollerScrollOwnershipAndClipping() && KitWidgetStatePriorityAndStyles() &&
         NumberFlowFormattingAndNonFinite() && NumberFlowImmediateRevealMatchesBaseline() &&
         NumberFlowSnapshotMatchesMotionDisabledStore() &&
         NumberFlowReadsPropsAfterReplacingState() &&
         NumberFlowDrawHookCanClearManagedState() &&
         NumberFlowStaggerAndDigitTransitions() &&
         NumberFlowRollCrossfadeCanBeDisabled() &&
         NumberFlowRetargetKeepsSuffixAndFadeContinuous() &&
         NumberFlowShrinkingKeepsTrailingTextAndMovesSignSmoothly() &&
         NumberFlowMonotonicAndQuiescent() &&
         ScopedThemesRestoreAndSetContainerDefaults() &&
         ScopedAccentAndRadiusAffectOnlyLocalDraws() && ScopedStylesReplaceAndRestoreHooks() &&
         StackPositionsAndClipping() && FontAndProgressDefaults() && ButtonsAndHitRegistration() &&
         SwitchAndSliderBindings() && OcclusionAndPointerRelease() &&
         SliderCancelsPressWhenAnotherWidgetReceivesPointerDown() &&
         StyleOverrideKeepsInteraction() && OnlyTopSliderHandlesOverlappingGestures() &&
         CountsEachDroppedCommandHitAndSlot() && CustomCanvasScopes() &&
         CustomInteractiveRoutesTouchAndSkipsUnusedSlots() &&
         CustomInteractiveIsolatesClipAndLayer() &&
         ModalLayerFiltersControlsAndPreservesHits() &&
         ModalLayerCancelsCustomPressAcrossFrames() &&
         ModalBlockClearsExistingSlotWhenOptedOut() && OverlappingScrollViewsStartDragOnTopHit() &&
         ModalLayerStopsScrollDragAndFocusReveal() && AlphaMaskScopesReplaceSuspendAndRestore() &&
         ContentMasksAndScrollbarAreIsolated() &&
         FullClipStackPreservesMaskAndSuppressesScrollDrawing() &&
         FullClipStackRestoresMaskChangedByBody() &&
         AlphaMaskVersionTracksSameAddressPixelChanges() && BackdropLayoutTintAndStyleOverride() &&
         CustomInteractiveScrollFollowsKeyboardAndEncoder() &&
         CustomInteractiveScrollCancelsPointerPress() && PageDrawIdsAreStableAndUnique() &&
         ScrollViewCancelsSliderDragOnTakeover() && PageDiagnosticsTrackResolvedIds() &&
         PageDiagnosticsTrackAllWidgetKinds() && PageDiagnosticsProbeFullIdTable() &&
         PageDiagnosticsSkipDisabledIdTables() && PageDiagnosticsProbeSmallIdTables() &&
         PageDiagnosticsResetReusedIdTable() &&
         ScrollViewClipsDrawingAndTouch() && ScrollViewSliderUsesFullTrack(Axis::kHorizontal) &&
         ScrollViewSliderUsesFullTrack(Axis::kVertical) &&
         ScrollViewTracksRealDragThroughDirectionChanges() &&
         ScrollViewAppliesThresholdDisplacementOnce() &&
         ScrollViewPreservesFlingWithFocusedChild() &&
         NestedScrollViewsAssignDragToOwningAncestor() &&
         ScrolledListAndModalMatchFullRedraw() && ScrollViewFollowsKeyboardAndEncoder() &&
         ImmediateScrollRevealPreservesIdsAndHandlesInputOnce() &&
         ImmediateScrollRevealPreservesExternalFocusAndDrag() &&
         ImmediateScrollRevealSkipsDraggingAndModalLayers() &&
         ImmediateScrollRevealMeasuresNestedViewsOncePerPass() &&
         ImmediateScrollRevealProjectsNewNestedScrollState() &&
         ImmediateScrollRevealReadsBindingsOnlyInFormalPass() &&
         ImmediateScrollRevealRestoresCombinedBuilderState() &&
         ImmediateScrollRevealLeavesExplicitWidgetStatesUntouchedDuringMeasurement() &&
         HorizontalScrollAndWideLogicalPlacement() &&
         IconsAndListItemsUseDefaultsAndHooks() && StudioThemeTokens() &&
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
