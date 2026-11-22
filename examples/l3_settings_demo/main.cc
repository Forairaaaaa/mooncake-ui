#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>

#include "../shared/demo_icons.h"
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

constexpr Rect kScreen{0, 0, 320, 264};
constexpr WidgetId kScrollId = HashId("settings-scroll");
constexpr WidgetId kMonitorId = HashId("monitor");
constexpr WidgetId kLevelId = HashId("level");
constexpr WidgetId kApplyId = HashId("apply");
constexpr WidgetId kLastItemId = HashId("limiter");
constexpr uint32_t kConfirmMs = 480;

class SettingsDemo {
 public:
  SettingsDemo() {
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
    // Build a fresh hit map while dispatching input against the last rendered frame.
    PageBuilder ui({.canvas = &canvas,
                    .viewport = kScreen,
                    .state_store = &state_,
                    .prev_hits = &hits_[active_hits_],
                    .next_hits = &next_hits,
                    .focus = &focus_,
                    .input = input,
                    .gesture = gesture,
                    .dt_ms = dt_ms});
    ui.ClearBackground();
    ui.VStack({.padding = 12}, [&] {
      ui.ScrollView({.id = kScrollId}, [&] {
        ui.HStack({.height = 18}, [&] {
          ui.Icon({.asset = &kDemoSignalIcon, .color_override = Color::FromHex(0x75e3b7),
                   .use_color_override = true, .height = 18});
          ui.Label({.text = "Audio settings", .role = TextRole::kTitle});
        });
        ui.Label({.text = "PLAYBACK CONTROLS", .role = TextRole::kCaption});
        DrawControls(ui);
        DrawSignal(ui);
        const auto apply =
            ui.Button({.id = kApplyId,
                       .label = confirmations_ == 0 ? "Hold to apply" : "Settings applied",
                       .hold_confirm_ms = kConfirmMs});
        confirmations_ += apply.confirmed;
        hold_progress_ = apply.hold_progress;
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

  bool FocusLevel() { return focus_.SetFocus(kLevelId, hits_[active_hits_]); }
  void ClearFocus() { focus_.ClearFocus(); }
  void AdvanceSignal() { phase_ += 1.0f; }

  std::string Diagnostics(const HeadlessBackend& backend, const FrameStats& frame) const {
    std::string result = "{\"frame\":" + backend.ExportStatsJson(frame);
    result += std::string(",\"monitor\":") + (monitor_.Get() ? "true" : "false");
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
    return monitor_.Get() && level_.Get() == 70.0f && notifications_ >= 3 && confirmations_ == 1 &&
           hold_progress_ == 0.0f;
  }

  float hold_progress() const { return hold_progress_; }
  int confirmations() const { return confirmations_; }

 private:
  static void Notify(void* data) { ++*static_cast<int*>(data); }

  void DrawControls(PageBuilder& ui) {
    ui.Card({.gap = 6, .height = 98}, [&] {
      char level_text[24]{};
      std::snprintf(level_text, sizeof(level_text), "Output level  %d%%",
                    static_cast<int>(level_.Get()));
      ui.Label({.text = level_text});
      ui.HStack({.gap = 12, .height = 26}, [&] {
        ui.Label(
            {.text = "Monitor signal", .role = TextRole::kCaption, .width = 216, .height = 26});
        ui.Switch({.id = kMonitorId, .value = Binding<bool>::FromObservable(monitor_)});
      });
      ui.Slider({.id = kLevelId, .value = Binding<float>::FromObservable(level_), .step = 5.0f});
    });
  }

  void DrawSignal(PageBuilder& ui) const {
    ui.Card({.padding = 8, .height = 44}, [&] {
      ui.HStack({.gap = 10}, [&] {
        ui.Label({.text = "SIGNAL", .role = TextRole::kCaption, .width = 48, .height = 28});
        // Draw each meter bar directly through L1 with an ID stable across frames.
        ui.CustomCanvas({.id = HashId("signal"), .height = 28}, [&](Canvas& canvas,
                                                                    const Rect& rect, WidgetId id) {
          constexpr int kBars = 29;
          const int spacing = rect.width / kBars;
          const int bar_width = std::max(1, spacing - 2);
          const int margin = (rect.width - spacing * kBars) / 2;
          const auto color = Color::FromHex(monitor_.Get() ? 0x75e3b7 : 0x3a5749);
          for (int i = 0; i < kBars; ++i) {
            const float wave = std::abs(std::sin(i * 0.43f + phase_));
            const int height =
                monitor_.Get() ? 3 + static_cast<int>(wave * 22.0f * level_.Get() / 100.0f) : 3;
            const int16_t x = rect.x + margin + i * spacing;
            const int16_t y = rect.y + (rect.height - height) / 2;
            canvas.FillRect(SubDrawId(id, i),
                            {x, y, static_cast<int16_t>(bar_width), static_cast<int16_t>(height)},
                            color);
          }
        });
      });
    });
  }

  static void DrawListItems(PageBuilder& ui) {
    ui.ListItem({.id = HashId("output-device"),
                 .title = "Output device",
                 .subtitle = "Built-in audio",
                 .trailing_text = "Speaker",
                 .icon = &kDemoSignalIcon,
                 .show_chevron = true});
    ui.ListItem({.id = HashId("sample-rate"),
                 .title = "Sample rate",
                 .trailing_text = "48 kHz",
                 .icon = &kDemoSignalIcon});
    ui.ListItem({.id = HashId("channels"), .title = "Channels", .trailing_text = "Stereo"});
    ui.ListItem({.id = kLastItemId,
                 .title = "Limiter",
                 .subtitle = "Prevents clipping",
                 .trailing_text = "On",
                 .show_chevron = true});
  }

  int notifications_ = 0;
  Observable<bool> monitor_{false};
  Observable<float> level_{25.0f};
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
  return json && backend.SavePng(png.c_str()) && backend.SaveDirtyOverlayPng(overlay.c_str());
}

template <typename Render>
bool Interact(SettingsDemo& demo, Render render) {
  const Rect monitor = demo.Bounds(kMonitorId);
  const Rect level = demo.Bounds(kLevelId);
  const Rect apply = demo.Bounds(kApplyId);
  if (monitor.Empty() || level.Empty() || apply.Empty()) {
    return false;
  }

  GestureRecognizer recognizer({kScreen.width, kScreen.height});
  GestureEvent gesture;
  recognizer.ProcessPointer({InputEventType::kPointerDown, 0, At(monitor)}, &gesture, 1);
  if (recognizer.ProcessPointer({InputEventType::kPointerUp, 40, At(monitor)}, &gesture, 1) != 1 ||
      gesture.type != GestureType::kTap) {
    return false;
  }
  render(nullptr, &gesture);

  InputEvent input{InputEventType::kPointerDown, 80, At(level, 0.25f)};
  render(&input);
  input = {InputEventType::kPointerMove, 110, At(level, 0.65f)};
  render(&input);
  input = {InputEventType::kPointerUp, 140, At(level, 0.65f)};
  render(&input);
  if (!demo.FocusLevel()) {
    return false;
  }
  input = {.type = InputEventType::kEncoderDelta, .timestamp_ms = 170, .encoder_delta = 1};
  render(&input);

  input = {InputEventType::kPointerDown, 200, At(apply)};
  render(&input);
  render(nullptr, nullptr, kConfirmMs / 2);
  if (demo.hold_progress() != 0.5f || demo.confirmations() != 0) {
    return false;
  }
  render(nullptr, nullptr, kConfirmMs / 2);
  render(nullptr, nullptr, 16);
  input = {InputEventType::kPointerUp, 696, At(apply)};
  render(&input);
  return demo.Applied();
}

template <typename Render>
bool ExerciseScroll(SettingsDemo& demo, Render render, FrameStats& stats) {
  if (!demo.Bounds(kLastItemId).Empty()) {
    return false;
  }
  demo.ClearFocus();
  GestureRecognizer recognizer({kScreen.width, kScreen.height});
  const auto dispatch = [&](InputEvent input) {
    GestureEvent gesture;
    const auto count = recognizer.ProcessPointer(input, &gesture, 1);
    render(&input, count == 0 ? nullptr : &gesture);
  };
  dispatch({InputEventType::kPointerDown, 800, {220, 220}});
  dispatch({InputEventType::kPointerMove, 920, {220, 95}});
  dispatch({InputEventType::kPointerMove, 960, {220, 45}});
  dispatch({InputEventType::kPointerUp, 980, {234, 45}});
  stats = render(nullptr, nullptr, 1200);
  return demo.Bounds(kLastItemId).height == 44 && demo.Bounds(kMonitorId).Empty() && demo.Applied();
}

}  // namespace

int main(int argc, char** argv) {
  const std::filesystem::path directory = argc > 1 ? argv[1] : ".";
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error) {
    std::cerr << "Cannot create the settings snapshot directory\n";
    return 1;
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
  SettingsDemo demo;
  const auto render = [&](const InputEvent* input = nullptr, const GestureEvent* gesture = nullptr,
                          uint32_t dt_ms = 0) {
    demo.Draw(list, input, gesture, dt_ms);
    return compositor.RenderFrame(list);
  };

  const FrameStats before = render();
  if (!before.full_frame || !SaveFrame(backend, before, demo, directory, "before") ||
      !Interact(demo, render)) {
    std::cerr << "Settings initialization or interaction verification failed\n";
    return 1;
  }
  demo.AdvanceSignal();
  const FrameStats after = render();
  if (after.full_frame || after.dirty_pixels == 0 ||
      after.dirty_pixels >= before.dirty_pixels / 4 ||
      !SaveFrame(backend, after, demo, directory, "after")) {
    std::cerr << "Settings partial refresh or output verification failed\n";
    return 1;
  }
  FrameStats scrolled;
  if (!ExerciseScroll(demo, render, scrolled) ||
      !SaveFrame(backend, scrolled, demo, directory, "scrolled")) {
    std::cerr << "Settings scroll or output verification failed\n";
    return 1;
  }
  std::cout << demo.Diagnostics(backend, scrolled) << '\n';
  return 0;
}
