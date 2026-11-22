#include <Arduino.h>
#include <M5Unified.h>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "m5gfx_backend.h"
#include "mooncake_ui/kit/builder.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace {

namespace core = mcui::core;
namespace kit = mcui::kit;
namespace render = mcui::render;

using core::InputEvent;
using core::InputEventType;
using core::KeyCode;
using render::Point;
using render::Rect;

constexpr uint32_t kConfirmMs = 600;
constexpr int16_t kStripRows = 32;
constexpr uint32_t kInternalRam = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
constexpr auto kOutputId = core::HashId("output");
constexpr auto kSwitchId = core::HashId("signal-switch");
constexpr auto kConfirmId = core::HashId("confirm");

struct Telemetry {
  render::FrameStats frame{};
  int64_t render_us = 0;
  double dirty_ratio = 0;
  double fps = 0;
};

struct PageLayout {
  explicit PageLayout(const Rect& screen) {
    const int margin =
        screen.width < 160 ? screen.width / 12 : std::min(screen.width, screen.height) / 6;
    const auto width = static_cast<int16_t>(screen.width - 2 * margin);
    title_scale = width >= 132 ? 2 : 1;
    title_height = 7 * title_scale + 3;
    gap = screen.height >= 160 ? 4 : 2;
    control_height = std::clamp(screen.height / 9, 10, 24);
    meter_height = std::clamp(screen.height / 16, 4, 14);
    const int content_height =
        title_height + 3 * control_height + meter_height + 4 * kLabelHeight + 8 * gap;
    const auto height = static_cast<int16_t>(std::min<int>(screen.height, content_height));
    bounds = {static_cast<int16_t>(margin), static_cast<int16_t>((screen.height - height) / 2),
              width, height};
  }

  static constexpr int16_t kLabelHeight = 9;
  Rect bounds;
  uint8_t title_scale;
  int16_t title_height;
  int16_t gap;
  int16_t control_height;
  int16_t meter_height;
};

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
    theme_.title_scale = layout_.title_scale;
    theme_.gap = layout_.gap;
  }

  void Tick(uint32_t now_ms, uint32_t dt_ms) {
    state_.BeginFrame(++frame_index_);
    std::array<core::GestureEvent, 2> events;
    const std::size_t count = gestures_.Tick(now_ms, events.data(), events.size());
    Route(nullptr, count == 0 ? nullptr : &events[count - 1], dt_ms);
  }

  void HandlePointer(const InputEvent& input) {
    std::array<core::GestureEvent, 2> events;
    const std::size_t count = gestures_.ProcessPointer(input, events.data(), events.size());
    const core::GestureEvent* gesture = nullptr;
    if (count != 0) {
      const auto target = hits_.HitTest(events[0].start_pos);
      if (target != core::kInvalidWidgetId && target == hits_.HitTest(events[0].pos)) {
        gesture = &events[0];
      }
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
    if (key == KeyCode::kSelect) {
      select_down_ = pressed;
      if (pressed && focus_.Focused() == kOutputId) {
        adjusting_output_ = !adjusting_output_;
      }
    } else if (!adjusting_output_) {
      if (pressed && !select_down_) {
        focus_.HandleNavigation(input, hits_);
      }
      return;
    }
    Route(&input, nullptr, 0);
  }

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
    DrawPage(ui, &telemetry, now_ms);
    if (focus_.Sync(hits_) == core::kInvalidWidgetId) {
      focus_.MoveNext(hits_);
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
    DrawPage(ui, nullptr, 0);
  }

  void DrawPage(kit::PageBuilder& ui, const Telemetry* telemetry, uint32_t now_ms) {
    ui.Label(
        {.text = "Mooncake UI", .role = kit::TextRole::kTitle, .height = layout_.title_height});
    char output_label[24];
    std::snprintf(output_label, sizeof(output_label), "%s %d%%",
                  adjusting_output_ ? "Adjust" : "Output", static_cast<int>(output_.Get()));
    ui.Label({.text = output_label, .height = PageLayout::kLabelHeight});
    const auto output = ui.Slider({.id = kOutputId,
                                   .value = core::Binding<float>::FromObservable(output_),
                                   .step = 5.0f,
                                   .height = layout_.control_height});

    ui.HStack({.height = layout_.control_height}, [&] {
      ui.Label({.text = "Signal", .height = layout_.control_height});
      const auto signal = ui.Switch({.id = kSwitchId,
                                     .value = core::Binding<bool>::FromObservable(signal_),
                                     .height = layout_.control_height});
      confirmed_ &= !signal.changed;
    });
    ui.CustomCanvas(
        {.id = core::HashId("meter"), .height = layout_.meter_height},
        [&](render::Canvas& canvas, const Rect& rect, core::WidgetId id) {
          const auto phase = now_ms % 1200;
          const float pulse = static_cast<float>(std::min(phase, 1200 - phase)) / 600.0f;
          const auto fill_width = static_cast<int16_t>(rect.width * output.normalized * pulse);
          canvas.FillRect(kit::SubDrawId(id, 0), rect, theme_.accent_muted);
          if (signal_.Get() && fill_width > 0) {
            canvas.FillRect(kit::SubDrawId(id, 1), {rect.x, rect.y, fill_width, rect.height},
                            theme_.accent);
          }
        });
    confirmed_ &= !output.changed;
    const auto confirm = ui.Button({.id = kConfirmId,
                                    .label = confirmed_ ? "Applied" : "Hold to confirm",
                                    .hold_confirm_ms = kConfirmMs,
                                    .height = layout_.control_height});
    confirmed_ |= confirm.confirmed;
    if (telemetry != nullptr) {
      DrawTelemetry(ui, *telemetry);
    }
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
  core::Observable<float> output_{60.0f};
  core::Observable<bool> signal_{true};
  std::array<core::WidgetStateSlot, 3> slots_{};
  core::UiStateStore state_{slots_.data(), slots_.size()};
  std::array<core::HitEntry, 3> entries_{};
  core::HitRegistry hits_{entries_.data(), entries_.size()};
  core::FocusManager focus_;
  core::GestureRecognizer gestures_;
  uint32_t frame_index_ = 0;
  bool adjusting_output_ = false;
  bool select_down_ = false;
  bool confirmed_ = false;
};

class Demo {
 public:
  Demo(const Rect& screen, uint16_t* pixels, int16_t strip_rows)
      : screen_(screen),
        backend_(M5.Display, {.use_dma = false, .byte_swap_565 = true}),
        compositor_(backend_, rasterizer_,
                    {.mode = render::RenderMode::kPartialStrip,
                     .primary_surface = {pixels, screen.width, strip_rows, screen.width,
                                         backend_.Caps().format},
                     .prev_cmd_storage = previous_.data(),
                     .prev_cmd_capacity = previous_.size()}),
        list_(current_.data(), current_.size()),
        page_(screen),
        previous_us_(esp_timer_get_time()),
        report_start_us_(previous_us_) {
    page_.Draw(list_, telemetry_, 0);
  }

  void Update() {
    M5.update();
    const int64_t now_us = esp_timer_get_time();
    const auto now_ms = static_cast<uint32_t>(now_us / 1000);
    const auto dt_ms = static_cast<uint32_t>(now_us / 1000 - previous_us_ / 1000);
    previous_us_ = now_us;
    page_.Tick(now_ms, dt_ms);
    if (const auto input = touch_.Poll(M5.Touch, screen_, now_ms)) {
      page_.HandlePointer(*input);
    }
    page_.HandleKey(M5.BtnB, KeyCode::kSelect, now_ms);
    page_.HandleKey(M5.BtnA, KeyCode::kLeft, now_ms);
    page_.HandleKey(M5.BtnC, KeyCode::kRight, now_ms);
    page_.Draw(list_, telemetry_, now_ms);

    const int64_t start_us = esp_timer_get_time();
    telemetry_.frame = compositor_.RenderFrame(list_);
    const int64_t end_us = esp_timer_get_time();
    telemetry_.render_us = end_us - start_us;
    telemetry_.dirty_ratio = 100.0 * telemetry_.frame.dirty_pixels / screen_.Area();
    ++frames_;
    if (end_us - report_start_us_ >= 1000000) {
      Report(end_us);
    }
  }

 private:
  void Report(int64_t end_us) {
    telemetry_.fps = 1000000.0 * frames_ / (end_us - report_start_us_);
    Serial.printf("fps=%.1f render_us=%" PRId64 " dirty_rects=%" PRIu32
                  " dirty_ratio=%.2f%% "
                  "culled_cmds=%" PRIu32 " free_internal_kb=%zu\n",
                  telemetry_.fps, telemetry_.render_us, telemetry_.frame.dirty_rect_count,
                  telemetry_.dirty_ratio, telemetry_.frame.culled_cmds,
                  heap_caps_get_free_size(kInternalRam) / 1024);
    frames_ = 0;
    report_start_us_ = end_us;
  }

  Rect screen_;
  mcui::backend::M5GfxBackend<decltype(M5.Display)> backend_;
  render::SoftwareRasterizer rasterizer_;
  std::array<render::DrawCmd, 32> previous_{};
  std::array<render::DrawCmd, 32> current_{};
  render::Compositor compositor_;
  render::DisplayList list_;
  DemoPage page_;
  TouchInput touch_;
  Telemetry telemetry_;
  int64_t previous_us_;
  int64_t report_start_us_;
  uint32_t frames_ = 0;
};

std::optional<Demo> demo;

}  // namespace

void setup() {
  Serial.begin(115200);
  M5.begin();
  const int32_t width = M5.Display.width();
  const int32_t height = M5.Display.height();
  constexpr int32_t kMaxExtent = std::numeric_limits<int16_t>::max();
  if (width <= 0 || height <= 0 || width > kMaxExtent || height > kMaxExtent) {
    Serial.printf("Invalid display size %" PRId32 "x%" PRId32 "\n", width, height);
    return;
  }

  const Rect screen{0, 0, static_cast<int16_t>(width), static_cast<int16_t>(height)};
  const int16_t strip_rows = std::min(screen.height, kStripRows);
  const std::size_t strip_bytes = sizeof(uint16_t) * screen.width * strip_rows;
  auto* pixels = static_cast<uint16_t*>(heap_caps_malloc(strip_bytes, kInternalRam));
  if (pixels == nullptr) {
    Serial.printf("Could not allocate %zu bytes for the internal SRAM strip\n", strip_bytes);
    return;
  }

  // The synchronous backend consumes each tile before the compositor reuses the strip.
  demo.emplace(screen, pixels, strip_rows);
}

void loop() {
  if (demo.has_value()) {
    demo->Update();
  }
  delay(16);
}
