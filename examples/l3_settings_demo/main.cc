#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>

#include "../shared/studio_fonts.h"
#include "../shared/studio_icons.h"
#include "headless_backend.h"
#include "mooncake_ui/core/gesture.h"
#include "mooncake_ui/core/observable.h"
#include "mooncake_ui/kit/builder.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace {

using mcui::backend::HeadlessBackend;
using namespace mcui::core;
using namespace mcui::kit;
using namespace mcui::render;

constexpr Rect kScreen{0, 0, 320, 240};
constexpr int16_t kMargin = 12;
constexpr int16_t kContentWidth = kScreen.width - 2 * kMargin - 8;
constexpr WidgetId kScrollId = HashId("settings-scroll");
constexpr WidgetId kProfileId = HashId("profile");
constexpr WidgetId kMonitorId = HashId("monitor");
constexpr WidgetId kLevelId = HashId("level");
constexpr WidgetId kApplyId = HashId("apply");
constexpr WidgetId kLastItemId = HashId("limiter");
constexpr uint32_t kConfirmMs = 480;
constexpr const char* kProfiles[] = {"Standard", "Voice", "Cinema"};

class SettingsDemo {
 public:
  explicit SettingsDemo(Theme theme) : theme_(theme) {
    theme_.title_font = &kStudioTitleFont;
    theme_.body_font = &kStudioBodyFont;
    theme_.caption_font = &kStudioCaptionFont;
    profile_.Subscribe(profile_observer_);
    monitor_.Subscribe(monitor_observer_);
    level_.Subscribe(level_observer_);
  }

  void Draw(DisplayList& list, const InputEvent* input = nullptr,
            const GestureEvent* gesture = nullptr, uint32_t dt_ms = 0) {
    list.Clear();
    Canvas canvas(list, kScreen);
    state_.BeginFrame(++frame_);
    state_.StepAll(dt_ms);
    auto& next_hits = hits_[1 - active_hits_];
    next_hits.Clear();
    // Register this frame's hit regions while routing input through the previous frame.
    PageBuilder ui({.canvas = &canvas,
                    .viewport = kScreen,
                    .state_store = &state_,
                    .prev_hits = &hits_[active_hits_],
                    .next_hits = &next_hits,
                    .focus = &focus_,
                    .input = input,
                    .gesture = gesture,
                    .dt_ms = dt_ms,
                    .theme = &theme_});
    ui.ClearBackground();
    ui.VStack({.padding = kMargin}, [&] {
      ui.HStack({.height = 24}, [&] {
        ui.Icon({.asset = &kStudioTuneIcon, .height = 24});
        ui.Label({.text = "Audio settings", .role = TextRole::kTitle, .height = 24});
      });
      ui.ScrollView({.id = kScrollId}, [&] {
        ui.HStack({.width = kContentWidth, .height = theme_.button_height}, [&] {
          ui.Label({.text = "Profile", .width = 44, .height = theme_.button_height});
          const auto profile =
              ui.SegmentedControl({.id = kProfileId,
                                   .options = kProfiles,
                                   .option_count = std::size(kProfiles),
                                   .selected = Binding<int>::FromObservable(profile_)});
          applied_ &= !profile.changed;
        });
        DrawControls(ui);
        DrawApply(ui);
        DrawListItems(ui);
      });
    });
    diagnostics_ = ui.Diagnostics();
    active_hits_ = 1 - active_hits_;
    state_.PruneStale();
  }

  Rect Bounds(WidgetId id) const {
    const auto* hit = hits_[active_hits_].FindById(id);
    return hit == nullptr ? Rect{} : hit->bounds;
  }

  bool FocusNext(WidgetId id) { return focus_.MoveNext(hits_[active_hits_]) == id; }
  void ClearFocus() { focus_.ClearFocus(); }
  void AdvanceSignal() { phase_ += 1.0f; }

  std::string Diagnostics(const HeadlessBackend& backend, const FrameStats& frame) const {
    std::string result = "{\"frame\":" + backend.ExportStatsJson(frame);
    result += std::string(",\"monitor\":") + (monitor_.Get() ? "true" : "false");
    result += ",\"profile\":" + std::to_string(profile_.Get());
    result += ",\"level\":" + std::to_string(static_cast<int>(level_.Get()));
    result += ",\"notifications\":" + std::to_string(notifications_);
    result += ",\"hold_progress\":" + std::to_string(hold_progress_);
    result += ",\"scroll_offset\":" + std::to_string(state_.Find(kScrollId)->scroll.offset);
    result += ",\"dropped_cmds\":" + std::to_string(diagnostics_.dropped_cmds);
    result += ",\"dropped_hits\":" + std::to_string(diagnostics_.dropped_hits);
    result += ",\"dropped_slots\":" + std::to_string(diagnostics_.dropped_slots);
    result += ",\"confirmations\":" + std::to_string(confirmations_) + "}";
    return result;
  }

  bool Applied() const {
    return applied_ && monitor_.Get() && profile_.Get() == 2 && level_.Get() == 70.0f &&
           notifications_ >= 4 && confirmations_ == 1 && hold_progress_ == 0.0f;
  }

  bool Healthy() const {
    return diagnostics_.dropped_cmds == 0 && diagnostics_.dropped_hits == 0 &&
           diagnostics_.dropped_slots == 0;
  }

  float hold_progress() const { return hold_progress_; }
  int confirmations() const { return confirmations_; }

 private:
  static void Notify(void* data) { ++*static_cast<int*>(data); }

  void DrawControls(PageBuilder& ui) {
    constexpr int16_t kPadding = 10;
    constexpr int16_t kRowWidth = kContentWidth - 2 * kPadding;
    constexpr int16_t kRowGap = 8;
    ui.Card({.gap = 4, .padding = kPadding, .width = kContentWidth, .height = 100}, [&] {
      char value[8];
      std::snprintf(value, sizeof(value), "%d%%", static_cast<int>(level_.Get()));
      const int16_t value_width = kStudioCaptionFont.MeasureText(value, sizeof(value)).width;
      ui.HStack({.gap = kRowGap, .height = 20}, [&] {
        ui.Label({.text = "Output level",
                  .width = static_cast<int16_t>(kRowWidth - value_width - kRowGap),
                  .height = 20});
        ui.Label({.text = value, .role = TextRole::kCaption, .height = 20});
      });
      const auto level = ui.Slider(
          {.id = kLevelId, .value = Binding<float>::FromObservable(level_), .step = 5.0f});
      ui.HStack({.gap = kRowGap, .height = 24}, [&] {
        constexpr int16_t kLabelWidth = 92;
        const auto meter_width =
            static_cast<int16_t>(kRowWidth - kLabelWidth - theme_.switch_width - 2 * kRowGap);
        ui.Label({.text = "Signal preview", .width = kLabelWidth, .height = 24});
        DrawMeter(ui, meter_width);
        const auto monitor =
            ui.Switch({.id = kMonitorId, .value = Binding<bool>::FromObservable(monitor_)});
        applied_ &= !monitor.changed;
      });
      applied_ &= !level.changed;
    });
  }

  void DrawMeter(PageBuilder& ui, int16_t width) const {
    // Stable bar IDs keep a signal update local to the meter.
    ui.CustomCanvas({.id = HashId("signal"), .width = width, .height = 24},
                    [&](Canvas& canvas, const Rect& rect, WidgetId id) {
                      constexpr int kBars = 15;
                      const int spacing = rect.width / kBars;
                      const int16_t bar_width = std::max(1, spacing - 2);
                      const int margin = (rect.width - spacing * kBars) / 2;
                      const float frequency = 0.32f + profile_.Get() * 0.12f;
                      const float level = limiter_ ? std::min(level_.Get(), 85.0f) : level_.Get();
                      const Color color = monitor_.Get() ? theme_.accent : theme_.border;
                      for (int i = 0; i < kBars; ++i) {
                        const float wave = std::abs(std::sin(i * frequency + phase_));
                        const int16_t height =
                            monitor_.Get() ? 2 + static_cast<int>(wave * 20.0f * level / 100) : 2;
                        const int16_t x = rect.x + margin + i * spacing;
                        const int16_t y = rect.y + (rect.height - height) / 2;
                        canvas.FillRect(SubDrawId(id, i), {x, y, bar_width, height}, color);
                      }
                    });
  }

  void DrawApply(PageBuilder& ui) {
    if (applied_) {
      ui.Card({.padding = 8, .width = kContentWidth, .height = theme_.button_height}, [&] {
        ui.Label({.text = "Settings applied", .height = kStudioBodyFont.line_height});
      });
      hold_progress_ = 0.0f;
      return;
    }
    const auto apply = ui.Button({.id = kApplyId,
                                  .label = "Hold to apply",
                                  .hold_confirm_ms = kConfirmMs,
                                  .width = kContentWidth,
                                  .variant = ButtonVariant::kPrimary});
    applied_ = apply.confirmed;
    confirmations_ += apply.confirmed;
    hold_progress_ = apply.hold_progress;
  }

  static void DrawReadout(PageBuilder& ui, const AlphaMaskAsset& icon, const char* title,
                          const char* subtitle, const char* value, int16_t height) {
    constexpr int16_t kPadding = 10;
    const int value_width = kStudioCaptionFont.MeasureText(value, 24).width;
    const auto text_width =
        static_cast<int16_t>(kContentWidth - 4 * kPadding - icon.width - value_width);
    ui.Card({.padding = 0, .height = height}, [&] {
      ui.HStack({.gap = 0, .height = height}, [&] {
        ui.Spacer(kPadding);
        ui.Icon({.asset = &icon, .height = height});
        ui.Spacer(kPadding);
        if (subtitle == nullptr) {
          ui.Label({.text = title, .width = text_width, .height = height});
        } else {
          ui.VStack({.gap = 0, .width = text_width, .height = height}, [&] {
            ui.Spacer((height - kStudioBodyFont.line_height - kStudioCaptionFont.line_height - 3) /
                      2);
            ui.Label({.text = title, .height = kStudioBodyFont.line_height});
            ui.Spacer(3);
            ui.Label({.text = subtitle,
                      .role = TextRole::kCaption,
                      .height = kStudioCaptionFont.line_height});
          });
        }
        ui.Spacer(kPadding);
        ui.Label({.text = value, .role = TextRole::kCaption, .height = height});
      });
    });
  }

  void DrawListItems(PageBuilder& ui) {
    ui.VStack({.gap = 4, .width = kContentWidth, .height = 180}, [&] {
      DrawReadout(ui, kStudioSpeakerIcon, "Output device", "Built-in audio", "Speaker", 48);
      DrawReadout(ui, kStudioSpeedIcon, "Sample rate", nullptr, "48 kHz", 36);
      ui.ListItem({.id = HashId("external-output"),
                   .title = "External output",
                   .trailing_text = "Unavailable",
                   .icon = &kStudioHeadphonesIcon,
                   .enabled = false,
                   .height = 36});
      const auto limiter = ui.ListItem({.id = kLastItemId,
                                        .title = "Limiter",
                                        .subtitle = "Prevents clipping",
                                        .trailing_text = limiter_ ? "On" : "Off",
                                        .icon = &kStudioGraphicEqIcon});
      limiter_ ^= limiter.clicked;
      applied_ &= !limiter.clicked;
    });
  }

  Theme theme_;
  int notifications_ = 0;
  Observable<int> profile_{0};
  Observable<bool> monitor_{false};
  Observable<float> level_{25.0f};
  ObserverNode profile_observer_{&Notify, &notifications_};
  ObserverNode monitor_observer_{&Notify, &notifications_};
  ObserverNode level_observer_{&Notify, &notifications_};
  std::array<WidgetStateSlot, 8> slots_{};
  UiStateStore state_{slots_.data(), slots_.size()};
  std::array<std::array<HitEntry, 8>, 2> entries_{};
  std::array<HitRegistry, 2> hits_{HitRegistry{entries_[0].data(), entries_[0].size()},
                                   HitRegistry{entries_[1].data(), entries_[1].size()}};
  FocusManager focus_;
  std::size_t active_hits_ = 0;
  uint32_t frame_ = 0;
  int confirmations_ = 0;
  bool applied_ = false;
  bool limiter_ = true;
  float hold_progress_ = 0.0f;
  float phase_ = 0.0f;
  PageDiagnostics diagnostics_{};
};

Point At(const Rect& rect, float fraction = 0.5f) {
  return {static_cast<int16_t>(rect.x + fraction * (rect.width - 1)),
          static_cast<int16_t>(rect.y + rect.height / 2)};
}

bool SaveFrame(const HeadlessBackend& backend, const FrameStats& stats, const SettingsDemo& demo,
               const std::filesystem::path& directory, std::string_view name) {
  const auto png = directory / (std::string(name) + ".png");
  const auto overlay = directory / (std::string(name) + "_dirty.png");
  std::ofstream json(directory / (std::string(name) + ".json"));
  json << demo.Diagnostics(backend, stats) << '\n';
  json.close();
  return json && demo.Healthy() && backend.SavePng(png.c_str()) &&
         backend.SaveDirtyOverlayPng(overlay.c_str());
}

template <typename Render, typename Save>
bool Interact(SettingsDemo& demo, Render render, Save save) {
  const Rect profile = demo.Bounds(kProfileId);
  const Rect monitor = demo.Bounds(kMonitorId);
  const Rect level = demo.Bounds(kLevelId);
  const Rect apply = demo.Bounds(kApplyId);
  if (profile.Empty() || monitor.Empty() || level.Empty() || apply.Empty()) {
    return false;
  }

  GestureRecognizer recognizer({kScreen.width, kScreen.height});
  const auto tap = [&](Point point, uint32_t time) {
    GestureEvent gesture;
    recognizer.ProcessPointer({InputEventType::kPointerDown, time, point}, &gesture, 1);
    const auto count =
        recognizer.ProcessPointer({InputEventType::kPointerUp, time + 30, point}, &gesture, 1);
    if (count != 1 || gesture.type != GestureType::kTap) {
      return false;
    }
    render(nullptr, &gesture);
    return true;
  };
  if (!tap(At(profile, 0.5f), 0) || !demo.FocusNext(kProfileId)) {
    return false;
  }
  InputEvent input{.type = InputEventType::kEncoderDelta, .timestamp_ms = 40, .encoder_delta = 1};
  if (!save(render(&input), "focused") || !tap(At(monitor), 60)) {
    return false;
  }
  demo.ClearFocus();

  input = {InputEventType::kPointerDown, 100, At(level, 0.25f)};
  render(&input);
  input = {InputEventType::kPointerMove, 125, At(level, 0.70f)};
  render(&input);
  if (!save(render(), "dragged")) {
    return false;
  }
  input = {InputEventType::kPointerUp, 150, At(level, 0.70f)};
  render(&input);

  if (!demo.FocusNext(kProfileId) || !demo.FocusNext(kLevelId) || !demo.FocusNext(kMonitorId) ||
      !demo.FocusNext(kApplyId)) {
    return false;
  }
  input = {.type = InputEventType::kKeyDown, .timestamp_ms = 200, .key = KeyCode::kSelect};
  render(&input);
  const FrameStats pressed = render(nullptr, nullptr, kConfirmMs / 2);
  if (demo.hold_progress() != 0.5f || demo.confirmations() != 0 || !save(pressed, "pressed")) {
    return false;
  }
  render(nullptr, nullptr, kConfirmMs / 2);
  input = {.type = InputEventType::kKeyUp, .timestamp_ms = 700, .key = KeyCode::kSelect};
  const auto applied = render(&input);
  demo.ClearFocus();
  if (!demo.Applied() || !demo.Bounds(kApplyId).Empty() || !save(applied, "applied")) {
    return false;
  }
  demo.AdvanceSignal();
  const FrameStats meter = render();
  return !meter.full_frame && meter.dirty_pixels > 0 && meter.dirty_pixels < kScreen.Area() / 8 &&
         save(meter, "signal");
}

template <typename Render, typename Save>
bool ExerciseScroll(SettingsDemo& demo, Render render, Save save) {
  if (!demo.Bounds(kLastItemId).Empty()) {
    return false;
  }
  GestureRecognizer recognizer({kScreen.width, kScreen.height});
  const auto dispatch = [&](InputEvent input) {
    GestureEvent gesture;
    const auto count = recognizer.ProcessPointer(input, &gesture, 1);
    render(&input, count == 0 ? nullptr : &gesture);
  };
  dispatch({InputEventType::kPointerDown, 800, {304, 217}});
  dispatch({InputEventType::kPointerMove, 920, {304, 122}});
  dispatch({InputEventType::kPointerMove, 960, {304, 32}});
  dispatch({InputEventType::kPointerUp, 980, {304, 32}});
  const auto stats = render(nullptr, nullptr, 1200);
  return demo.Bounds(kLastItemId).height == 48 && demo.Bounds(kMonitorId).Empty() &&
         demo.Applied() && save(stats, "scrolled");
}

bool RunStudio(Theme theme, const std::filesystem::path& directory) {
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error) {
    return false;
  }

  HeadlessBackend backend({.width = kScreen.width, .height = kScreen.height});
  SoftwareRasterizer rasterizer;
  std::array<uint16_t, kScreen.Area()> pixels{};
  std::array<DrawCmd, 96> previous{};
  std::array<DrawCmd, 96> current{};
  Compositor compositor(
      backend, rasterizer,
      {.primary_surface = {pixels.data(), kScreen.width, kScreen.height, kScreen.width},
       .prev_cmd_storage = previous.data(),
       .prev_cmd_capacity = previous.size()});
  DisplayList list(current.data(), current.size());
  SettingsDemo demo(theme);
  const auto render = [&](const InputEvent* input = nullptr, const GestureEvent* gesture = nullptr,
                          uint32_t dt_ms = 0) {
    demo.Draw(list, input, gesture, dt_ms);
    return compositor.RenderFrame(list);
  };
  const auto save = [&](const FrameStats& stats, std::string_view name) {
    return SaveFrame(backend, stats, demo, directory, name);
  };

  const auto initial = render();
  return initial.full_frame && save(initial, "initial") && Interact(demo, render, save) &&
         ExerciseScroll(demo, render, save);
}

}  // namespace

int main(int argc, char** argv) {
  const std::filesystem::path directory = argc > 1 ? argv[1] : ".";
  if (!RunStudio(DefaultDarkTheme(), directory / "studio-dark") ||
      !RunStudio(DefaultLightTheme(), directory / "studio-light")) {
    std::cerr << "Studio settings interaction or snapshot verification failed\n";
    return 1;
  }
  return 0;
}
