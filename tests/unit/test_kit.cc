#include <array>
#include <cstdint>
#include <iostream>
#include <limits>

#include "mooncake_ui/core/observable.h"
#include "mooncake_ui/kit/builder.h"
#include "mooncake_ui/render/display_list.h"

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
  CHECK(!end[0].dragging && !end[1].dragging && upper_value == 100.0f);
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
  const GestureEvent tap{.type = GestureType::kTap, .pos = {16, 30}};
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
}

bool RunTests() {
  const Theme dark = DefaultDarkTheme();
  const Theme light = DefaultLightTheme();
  return ScopedThemesRestoreAndSetContainerDefaults() &&
         ScopedAccentAndRadiusAffectOnlyLocalDraws() && ScopedStylesReplaceAndRestoreHooks() &&
         StackPositionsAndClipping() && FontAndProgressDefaults() && ButtonsAndHitRegistration() &&
         SwitchAndSliderBindings() && OcclusionAndPointerRelease() &&
         StyleOverrideKeepsInteraction() && OnlyTopSliderHandlesOverlappingGestures() &&
         CountsEachDroppedCommandHitAndSlot() && CustomCanvasScopes() &&
         CustomInteractiveRoutesTouchAndSkipsUnusedSlots() &&
         CustomInteractiveIsolatesClipAndLayer() &&
         CustomInteractiveScrollFollowsKeyboardAndEncoder() &&
         CustomInteractiveScrollCancelsPointerPress() &&
         PageDrawIdsAreStableAndUnique() && ScrollViewClipsDrawingAndTouch() &&
         ScrollViewTracksRealDragThroughDirectionChanges() &&
         ScrollViewFollowsKeyboardAndEncoder() && HorizontalScrollAndWideLogicalPlacement() &&
         IconsAndListItemsUseDefaultsAndHooks() && StudioThemeTokens() &&
         StudioButtonAndCardStyles() && ButtonPillFocusAndHoldProgress() &&
         StudioSwitchTones(dark, true) && StudioSwitchTones(light, false) &&
         StudioSliderTones(dark, true) && StudioSliderTones(light, false) &&
         SegmentedControlInteractionAndStyle(dark, true) &&
         SegmentedControlInteractionAndStyle(light, false) &&
         SegmentedControlBoundariesAndStyleHook() && MotionScopesRestoreAndSkipDisabledSlots() &&
         WidgetsAnimateFromFirstFrameAndSettle() && MotionSnapsDuringDragAndWhenDisabled() &&
         MotionDrawingClampsInvalidPositions() && CaptionFontAndListItemLineGap();
}
