#pragma once

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>

#include "M5Unified.h"
#include "mooncake_ui/kit/builder.h"
#include "mooncake_ui/render/compositor.h"
#include "studio_fonts.h"
#include "studio_icons.h"

namespace mcui::examples::m5unified_demo {

using core::InputEvent;
using core::InputEventType;
using core::KeyCode;
using render::Point;
using render::Rect;

constexpr uint32_t kConfirmMs = 600;
constexpr auto kScrollId = core::HashId("settings-scroll");
constexpr auto kProfileId = core::HashId("profile");
constexpr auto kOutputId = core::HashId("output");
constexpr auto kSwitchId = core::HashId("signal-switch");
constexpr auto kConfirmId = core::HashId("confirm");
constexpr const char* kProfiles[] = {"Standard", "Voice", "Cinema"};

struct Telemetry {
  render::FrameStats frame{};
  int64_t render_us = 0;
  double dirty_ratio = 0;
  double fps = 0;
};

struct PageLayout {
  explicit PageLayout(const Rect& screen) {
    const int16_t margin_x = std::min(12, screen.width / 20);
    const int16_t margin_y = std::min(12, screen.height / 20);
    bounds = {static_cast<int16_t>(screen.x + margin_x), static_cast<int16_t>(screen.y + margin_y),
              static_cast<int16_t>(screen.width - 2 * margin_x),
              static_cast<int16_t>(screen.height - 2 * margin_y)};
    content_width = std::max(1, bounds.width - 8);
  }

  static constexpr int16_t kTitleHeight = 24;
  static constexpr int16_t kLabelHeight = 18;
  Rect bounds;
  int16_t content_width;
};

// Convert the board's active touch into a single pointer stream.
class TouchInput {
 public:
  std::optional<InputEvent> Poll(const m5::Touch_Class& touch, const Rect& screen,
                                 uint32_t now_ms) {
    if (!touch.isEnabled()) {
      return std::nullopt;
    }
    for (std::size_t i = 0; i < touch.getCount(); ++i) {
      const auto& detail = touch.getDetail(i);
      if (!detail.isPressed()) {
        continue;
      }
      const Point pos{detail.x, detail.y};
      if (touch_id_ == -1 && detail.wasPressed() && screen.Contains({pos.x, pos.y, 1, 1})) {
        touch_id_ = detail.id;
        last_pos_ = pos;
        return InputEvent{InputEventType::kPointerDown, now_ms, pos};
      }
      if (detail.id == touch_id_) {
        if (pos.x == last_pos_.x && pos.y == last_pos_.y) {
          return std::nullopt;
        }
        last_pos_ = pos;
        return InputEvent{InputEventType::kPointerMove, now_ms, pos};
      }
    }
    if (touch_id_ != -1) {
      touch_id_ = -1;
      return InputEvent{InputEventType::kPointerUp, now_ms, last_pos_};
    }
    return std::nullopt;
  }

 private:
  int touch_id_ = -1;
  Point last_pos_{};
};

class DemoPage {
 public:
  explicit DemoPage(const Rect& screen)
      : screen_(screen), layout_(screen), gestures_({screen.width, screen.height}) {
    theme_.title_font = &kStudioTitleFont;
    theme_.body_font = &kStudioBodyFont;
    theme_.caption_font = &kStudioCaptionFont;
    theme_.animate_widgets = true;
  }

  void Tick(uint32_t now_ms, uint32_t dt_ms) {
    state_.BeginFrame(++frame_index_);
    state_.StepAll(dt_ms, theme_.motion_spring);
    std::array<core::GestureEvent, 2> events;
    const std::size_t count = gestures_.Tick(now_ms, events.data(), events.size());
    Route(nullptr, count == 0 ? nullptr : &events[count - 1], dt_ms);
  }

  void HandlePointer(const InputEvent& input) {
    if (input.type == InputEventType::kPointerDown) {
      pointer_mode_ = true;
      focus_.ClearFocus();
      editing_ = false;
    }
    std::array<core::GestureEvent, 2> events;
    const std::size_t count = gestures_.ProcessPointer(input, events.data(), events.size());
    const core::GestureEvent* gesture = count == 0 ? nullptr : &events[0];
    if (gesture != nullptr && gesture->type == core::GestureType::kTap &&
        hits_.HitTest(gesture->start_pos) != hits_.HitTest(gesture->pos)) {
      gesture = nullptr;
    }
    Route(&input, gesture, 0);
  }

  void HandleKey(const m5::Button_Class& button, KeyCode key, uint32_t now_ms) {
    if (!button.wasPressed() && !button.wasReleased()) {
      return;
    }
    const bool pressed = button.wasPressed();
    const InputEvent input{.type = pressed ? InputEventType::kKeyDown : InputEventType::kKeyUp,
                           .timestamp_ms = now_ms,
                           .key = key};
    if (pressed) {
      pointer_mode_ = false;
    }
    if (key == KeyCode::kSelect) {
      select_down_ = pressed;
      if (pressed && (focus_.Focused() == kOutputId || focus_.Focused() == kProfileId)) {
        editing_ = !editing_;
      }
    } else if (!editing_) {
      if (pressed && !select_down_) {
        focus_.HandleNavigation(input, hits_);
      }
      return;
    }
    Route(&input, nullptr, 0);
  }

  // Build the frame and refresh the hit registry for the next input event.
  void Draw(render::DisplayList& list, const Telemetry& telemetry, uint32_t now_ms) {
    list.Clear();
    render::Canvas canvas(list, screen_);
    canvas.FillRect(core::HashId("background"), screen_, theme_.bg);
    hits_.Clear();
    kit::PageBuilder ui({.canvas = &canvas,
                         .viewport = layout_.bounds,
                         .state_store = &state_,
                         .next_hits = &hits_,
                         .focus = &focus_,
                         .theme = &theme_});
    DrawPage(ui, telemetry, now_ms);
    if (focus_.Sync(hits_) == core::kInvalidWidgetId) {
      editing_ = false;
      if (!pointer_mode_) {
        focus_.MoveNext(hits_);
      }
    }
  }

 private:
  void Route(const InputEvent* input, const core::GestureEvent* gesture, uint32_t dt_ms) {
    kit::PageBuilder ui({.viewport = layout_.bounds,
                         .state_store = &state_,
                         .prev_hits = &hits_,
                         .focus = &focus_,
                         .input = input,
                         .gesture = gesture,
                         .dt_ms = dt_ms,
                         .theme = &theme_});
    DrawPage(ui, {}, 0);
  }

  void DrawPage(kit::PageBuilder& ui, const Telemetry& telemetry, uint32_t now_ms) {
    ui.HStack({.height = PageLayout::kTitleHeight}, [&] {
      ui.Icon({.asset = &kStudioTuneIcon, .height = PageLayout::kTitleHeight});
      ui.Label({.text = "Mooncake UI",
                .role = kit::TextRole::kTitle,
                .height = PageLayout::kTitleHeight});
    });
    ui.ScrollView({.id = kScrollId}, [&] {
      ui.HStack({.width = layout_.content_width, .height = theme_.button_height}, [&] {
        ui.Label({.text = editing_ && focus_.Focused() == kProfileId ? "Adjust" : "Profile",
                  .width = 44,
                  .height = theme_.button_height});
        const auto profile =
            ui.SegmentedControl({.id = kProfileId,
                                 .options = kProfiles,
                                 .option_count = std::size(kProfiles),
                                 .selected = core::Binding<int>::FromObservable(profile_)});
        confirmed_ &= !profile.changed;
      });
      DrawControls(ui, now_ms);
      DrawApply(ui);
      ui.ListItem({.id = core::HashId("signal-info"),
                   .title = "Signal info",
                   .trailing_text = signal_.Get() ? "On" : "Off",
                   .icon = &kStudioGraphicEqIcon,
                   .width = layout_.content_width});
      ui.ListItem({.id = core::HashId("render-stats"),
                   .title = "Render stats",
                   .icon = &kStudioAnalyticsIcon,
                   .width = layout_.content_width});
      DrawTelemetry(ui, telemetry);
    });
  }

  void DrawControls(kit::PageBuilder& ui, uint32_t now_ms) {
    constexpr int16_t kPadding = 10;
    constexpr int16_t kGap = 8;
    const int row_width = layout_.content_width - 2 * kPadding;
    ui.Card({.gap = 4, .padding = kPadding, .width = layout_.content_width, .height = 100}, [&] {
      char value[8];
      std::snprintf(value, sizeof(value), "%d%%", static_cast<int>(output_.Get()));
      const int value_width = kStudioCaptionFont.MeasureText(value, sizeof(value)).width;
      ui.HStack({.gap = kGap, .height = 20}, [&] {
        ui.Label(
            {.text = editing_ && focus_.Focused() == kOutputId ? "Adjust output" : "Output level",
             .width = static_cast<int16_t>(std::max(1, row_width - value_width - kGap)),
             .height = 20});
        ui.Label({.text = value, .role = kit::TextRole::kCaption, .height = 20});
      });
      const auto output = ui.Slider(
          {.id = kOutputId, .value = core::Binding<float>::FromObservable(output_), .step = 5.0f});
      ui.HStack({.gap = kGap, .height = theme_.switch_height}, [&] {
        const int available = std::max(1, row_width - theme_.switch_width - kGap);
        const int16_t label_width = std::min(92, available);
        ui.Label({.text = "Signal preview", .width = label_width, .height = theme_.switch_height});
        const int16_t meter_width = std::max(0, available - label_width - kGap);
        if (meter_width > 0) {
          const auto period = 1200u - static_cast<uint32_t>(profile_.Get()) * 200u;
          const auto phase = now_ms % period;
          const float pulse = 2.0f * std::min(phase, period - phase) / period;
          DrawSignalMeter(ui, meter_width, signal_.Get() ? output.normalized * pulse : 0.0f);
        }
        const auto signal =
            ui.Switch({.id = kSwitchId, .value = core::Binding<bool>::FromObservable(signal_)});
        confirmed_ &= !signal.changed;
      });
      confirmed_ &= !output.changed;
    });
  }

  void DrawSignalMeter(kit::PageBuilder& ui, int16_t width, float level) const {
    ui.CustomCanvas({.id = core::HashId("signal-preview"), .width = width,
                     .height = theme_.switch_height},
                    [&](render::Canvas& canvas, const Rect& rect, core::WidgetId id) {
      const int16_t height = std::min(rect.height, theme_.progress_height);
      const int16_t y = rect.y + (rect.height - height) / 2;
      canvas.RoundRect(kit::SubDrawId(id, 0), {rect.x, y, rect.width, height}, height / 2,
                       theme_.border);
      const auto fill = static_cast<int16_t>(std::lround(rect.width * level));
      if (fill > 0) {
        canvas.RoundRect(kit::SubDrawId(id, 1), {rect.x, y, fill, height}, height / 2,
                         theme_.accent);
      }
    });
  }

  void DrawApply(kit::PageBuilder& ui) {
    if (confirmed_) {
      ui.Card({.padding = 8, .width = layout_.content_width, .height = theme_.button_height}, [&] {
        ui.Label({.text = "Settings applied", .height = kStudioBodyFont.line_height});
      });
      return;
    }
    const auto confirm = ui.Button({.id = kConfirmId,
                                    .label = "Hold to apply",
                                    .hold_confirm_ms = kConfirmMs,
                                    .width = layout_.content_width,
                                    .variant = kit::ButtonVariant::kPrimary});
    confirmed_ = confirm.confirmed;
  }

  static void DrawTelemetry(kit::PageBuilder& ui, const Telemetry& telemetry) {
    constexpr auto kHeight = PageLayout::kLabelHeight;
    constexpr auto kRole = kit::TextRole::kCaption;
    char text[48];
    std::snprintf(text, sizeof(text), "Render %" PRId64 "us", telemetry.render_us);
    ui.Label({.text = text, .role = kRole, .height = kHeight});
    std::snprintf(text, sizeof(text), "Dirty %" PRIu32 " %.1f%%", telemetry.frame.dirty_rect_count,
                  telemetry.dirty_ratio);
    ui.Label({.text = text, .role = kRole, .height = kHeight});
    std::snprintf(text, sizeof(text), "Culled %" PRIu32 "  %.0f FPS", telemetry.frame.culled_cmds,
                  telemetry.fps);
    ui.Label({.text = text, .role = kRole, .height = kHeight});
  }

  Rect screen_;
  PageLayout layout_;
  kit::Theme theme_ = kit::DefaultDarkTheme();
  core::Observable<int> profile_{0};
  core::Observable<float> output_{60.0f};
  core::Observable<bool> signal_{true};
  std::array<core::WidgetStateSlot, 7> slots_{};
  core::UiStateStore state_{slots_.data(), slots_.size()};
  std::array<core::HitEntry, 6> entries_{};
  core::HitRegistry hits_{entries_.data(), entries_.size()};
  core::FocusManager focus_;
  core::GestureRecognizer gestures_;
  uint32_t frame_index_ = 0;
  bool editing_ = false;
  bool select_down_ = false;
  bool pointer_mode_ = false;
  bool confirmed_ = false;
};

}  // namespace mcui::examples::m5unified_demo
