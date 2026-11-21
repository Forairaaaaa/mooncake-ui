#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "headless_backend.h"
#include "mooncake_ui/core/behaviors.h"
#include "mooncake_ui/core/gesture.h"
#include "mooncake_ui/core/hit_test.h"
#include "mooncake_ui/core/id.h"
#include "mooncake_ui/core/observable.h"
#include "mooncake_ui/core/state_store.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace {

using mcui::backend::HeadlessBackend;
using namespace mcui::core;
using namespace mcui::render;

constexpr Rect kScreen{0, 0, 288, 212};
constexpr ClickableConfig kToggle{HashId("power"), {206, 45, 52, 26}};
constexpr RangeConfig kRange{HashId("level"), {30, 95, 228, 30}, 0, 100, 5};
constexpr ClickableConfig kHold{HashId("apply"), {30, 144, 228, 37}, true, 450};
constexpr auto kInk = Color::FromHex(0xe6eeef);
constexpr auto kMuted = Color::FromHex(0x8ea5ad);
constexpr auto kTrack = Color::FromHex(0x30444f);
constexpr auto kTeal = Color::FromHex(0x62e0c2);

struct PanelModel {
  bool powered = false;
  Observable<float> level{25.0f};
  int confirmations = 0;
};

class Panel {
 public:
  bool Init() {
    if (!hits_.Register({kToggle.id, kToggle.bounds}) ||
        !hits_.Register({kRange.id, kRange.bounds}) || !hits_.Register({kHold.id, kHold.bounds})) {
      return false;
    }
    toggle_slot_ = state_.GetOrCreate(kToggle.id);
    range_slot_ = state_.GetOrCreate(kRange.id);
    hold_slot_ = state_.GetOrCreate(kHold.id);
    if (toggle_slot_ == nullptr || range_slot_ == nullptr || hold_slot_ == nullptr) {
      return false;
    }
    range_slot_->spring.SnapTo(model_.level.Get());
    model_.level.Subscribe(level_observer_);
    return true;
  }

  void Dispatch(const InputEvent& input) {
    if (input.type == InputEventType::kPointerDown) {
      capture_ = hits_.HitTest(input.pos);
    }
    GestureEvent gestures[2]{};
    const std::size_t count = recognizer_.ProcessPointer(input, gestures, 2);
    const GestureEvent* gesture = count == 0 ? nullptr : &gestures[count - 1];

    if (capture_ == kToggle.id) {
      // This switch consumes the recognized tap. The hold button uses raw press and release.
      const auto result =
          UpdateToggleable(kToggle, toggle_slot_, Binding<bool>::FromPointer(&model_.powered),
                           nullptr, gesture, 0, false);
      frame_requested_ |= result.changed;
    } else if (capture_ == kRange.id) {
      UpdateRange(kRange, range_slot_, Binding<float>::FromObservable(model_.level), &input,
                  gesture, false);
    } else if (capture_ == kHold.id) {
      UpdateHold(&input, 0);
    }

    if (input.type == InputEventType::kPointerUp) {
      capture_ = kInvalidWidgetId;
    }
  }

  void Tick(uint32_t dt_ms) {
    if (hold_slot_->pressed) {
      UpdateHold(nullptr, dt_ms);
    }
    // A final step can change the pixels even when it deactivates the animation.
    frame_requested_ |= state_.StepAll(dt_ms);
  }

  bool NeedsFrame() const {
    return frame_requested_ || state_.HasActiveAnimations() ||
           (hold_slot_->pressed && !hold_slot_->hold_confirmed);
  }

  void Draw(DisplayList& list) {
    list.Clear();
    Canvas canvas(list, kScreen);
    canvas.Clear(1, Color::FromHex(0x111b23));
    canvas.RoundRect(2, {12, 10, 264, 186}, 15, Color::FromHex(0x1a2933), 1, kTrack);
    canvas.Text(3, {30, 23}, "CONTROL PANEL", 1, kMuted);

    canvas.Text(4, {30, 51}, "POWER", 2, kInk);
    canvas.RoundRect(5, kToggle.bounds, 13, model_.powered ? kTeal : kTrack);
    const int16_t switch_x = model_.powered ? 234 : 210;
    canvas.RoundRect(6, {switch_x, 49, 20, 18}, 9,
                     model_.powered ? Color::FromHex(0x153c36) : kInk);

    canvas.Text(7, {30, 83}, "LEVEL", 1, kMuted);
    char label[8]{};
    std::snprintf(label, sizeof(label), "%3d%%", static_cast<int>(model_.level.Get()));
    canvas.Text(8, {234, 83}, label, 1, kInk);
    canvas.RoundRect(9, {30, 106, 228, 8}, 4, kTrack);
    const auto width = static_cast<int16_t>(std::lround(227 * range_slot_->spring.value / 100));
    if (width > 0) {
      canvas.RoundRect(10, {30, 106, width, 8}, 4, kTeal);
    }
    canvas.RoundRect(11, {static_cast<int16_t>(24 + width), 104, 12, 12}, 6, kInk);

    const bool applied = model_.confirmations != 0;
    canvas.RoundRect(12, kHold.bounds, 9, applied ? Color::FromHex(0x23473f) : kTrack);
    const auto progress = static_cast<int16_t>(std::lround(208 * hold_progress_));
    if (progress > 0) {
      canvas.FillRect(13, {40, 172, progress, 2}, kTeal);
    }
    canvas.Text(14, {39, 156}, applied ? "APPLIED" : "HOLD TO APPLY", 2, applied ? kTeal : kInk);
    frame_requested_ = false;
  }

  const PanelModel& model() const { return model_; }
  const UiStateStore& state() const { return state_; }
  int notifications() const { return notifications_; }
  float displayed_level() const { return range_slot_->spring.value; }

 private:
  static void LevelChanged(void* ctx) {
    auto& panel = *static_cast<Panel*>(ctx);
    panel.range_slot_->spring.SetTarget(panel.model_.level.Get());
    ++panel.notifications_;
    panel.frame_requested_ = true;
  }

  void UpdateHold(const InputEvent* input, uint32_t dt_ms) {
    const auto result = UpdateClickable(kHold, hold_slot_, input, nullptr, dt_ms, false);
    frame_requested_ |= result.confirmed || hold_progress_ != result.hold_progress;
    hold_progress_ = result.hold_progress;
    if (result.confirmed) {
      ++model_.confirmations;
    }
  }

  PanelModel model_;
  ObserverNode level_observer_{&LevelChanged, this};
  std::array<WidgetStateSlot, 3> slots_{};
  UiStateStore state_{slots_.data(), slots_.size()};
  std::array<HitEntry, 3> entries_{};
  HitRegistry hits_{entries_.data(), entries_.size()};
  GestureRecognizer recognizer_{{kScreen.width, kScreen.height}};
  WidgetStateSlot* toggle_slot_ = nullptr;
  WidgetStateSlot* range_slot_ = nullptr;
  WidgetStateSlot* hold_slot_ = nullptr;
  WidgetId capture_ = kInvalidWidgetId;
  int notifications_ = 0;
  float hold_progress_ = 0.0f;
  bool frame_requested_ = true;
};

std::string SnapshotJson(const HeadlessBackend& backend, const FrameStats& stats,
                         const Panel& panel) {
  std::string json = "{\"frame\":" + backend.ExportStatsJson(stats);
  json += panel.model().powered ? ",\"powered\":true" : ",\"powered\":false";
  json += ",\"level\":" + std::to_string(panel.model().level.Get());
  json += ",\"confirmations\":" + std::to_string(panel.model().confirmations);
  json += ",\"notifications\":" + std::to_string(panel.notifications());
  json += panel.state().HasActiveAnimations() ? ",\"active_animations\":true"
                                              : ",\"active_animations\":false";
  json += panel.NeedsFrame() ? ",\"needs_frame\":true}" : ",\"needs_frame\":false}";
  return json;
}

bool SaveFrame(const HeadlessBackend& backend, const FrameStats& stats, const Panel& panel,
               const std::filesystem::path& dir, const char* name) {
  const auto png = dir / (std::string(name) + ".png");
  const auto overlay = dir / (std::string(name) + "_dirty.png");
  std::ofstream json(dir / (std::string(name) + ".json"));
  json << SnapshotJson(backend, stats, panel) << '\n';
  json.close();
  return json && backend.SavePng(png.c_str()) && backend.SaveDirtyOverlayPng(overlay.c_str());
}

}  // namespace

int main(int argc, char** argv) {
  const std::filesystem::path dir = argc > 1 ? argv[1] : ".";
  std::error_code error;
  std::filesystem::create_directories(dir, error);
  Panel panel;
  if (error || !panel.Init()) {
    std::cerr << "Cannot initialize panel or output directory\n";
    return 1;
  }

  HeadlessBackend backend({.width = kScreen.width, .height = kScreen.height});
  SoftwareRasterizer rasterizer;
  std::array<uint16_t, kScreen.Area()> pixels{};
  std::array<DrawCmd, 24> previous{};
  std::array<DrawCmd, 24> current{};
  Compositor compositor(
      backend, rasterizer,
      {.primary_surface = {pixels.data(), kScreen.width, kScreen.height, kScreen.width},
       .prev_cmd_storage = previous.data(),
       .prev_cmd_capacity = previous.size()});
  DisplayList list(current.data(), current.size());
  const auto render = [&] {
    panel.Draw(list);
    return compositor.RenderFrame(list);
  };

  const FrameStats before = render();
  if (!before.full_frame || !SaveFrame(backend, before, panel, dir, "before")) {
    std::cerr << "Cannot save the initial panel frame\n";
    return 1;
  }

  panel.Dispatch({InputEventType::kPointerDown, 0, {228, 56}});
  panel.Dispatch({InputEventType::kPointerUp, 40, {228, 56}});
  panel.Dispatch({InputEventType::kPointerDown, 90, {87, 108}});
  panel.Dispatch({InputEventType::kPointerMove, 130, {201, 108}});
  panel.Dispatch({InputEventType::kPointerUp, 170, {201, 108}});
  panel.Dispatch({InputEventType::kPointerDown, 180, {70, 155}});
  if (!panel.state().HasActiveAnimations()) {
    std::cerr << "Observable did not activate the slider spring\n";
    return 1;
  }

  FrameStats after{};
  for (int frame = 0; frame < 240 && (frame <= 34 || panel.NeedsFrame()); ++frame) {
    panel.Tick(16);
    if (frame == 34) {
      panel.Dispatch({InputEventType::kPointerUp, 740, {70, 155}});
    }
    if (panel.NeedsFrame()) {
      const FrameStats stats = render();
      if (stats.dirty_rect_count != 0) {
        after = stats;
      }
    }
  }

  if (!panel.model().powered || panel.model().level.Get() != 75.0f ||
      panel.displayed_level() != panel.model().level.Get() || panel.notifications() != 1 ||
      panel.model().confirmations != 1 || panel.NeedsFrame() || after.dirty_rect_count == 0 ||
      !SaveFrame(backend, after, panel, dir, "after")) {
    std::cerr << "Panel interaction or idle verification failed\n";
    return 1;
  }
  std::cout << SnapshotJson(backend, after, panel) << '\n';
  return 0;
}
