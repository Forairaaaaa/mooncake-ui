#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>

#include "M5Unified.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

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

constexpr char kTag[] = "mooncake_ui";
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
    const int margin = screen.width < 160 ? screen.width / 12
                                         : std::min(screen.width, screen.height) / 6;
    const auto width = static_cast<int16_t>(screen.width - 2 * margin);
    title_scale = width >= 132 ? 2 : 1;
    title_height = 7 * title_scale + 3;
    gap = screen.height >= 160 ? 4 : 2;
    control_height = std::clamp(screen.height / 9, 10, 24);
    meter_height = std::clamp(screen.height / 16, 4, 14);
    const int content_height = title_height + 3 * control_height + meter_height +
                               4 * kLabelHeight + 8 * gap;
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
    ui.Label({.text = "Mooncake UI", .role = kit::TextRole::kTitle,
              .height = layout_.title_height});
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
    ui.CustomCanvas({.id = core::HashId("meter"), .height = layout_.meter_height},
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
    std::snprintf(text, sizeof(text), "Dirty %" PRIu32 " %.1f%%",
                  telemetry.frame.dirty_rect_count, telemetry.dirty_ratio);
    ui.Label({.text = text, .role = kRole, .height = kHeight});
    std::snprintf(text, sizeof(text), "Culled %" PRIu32 "  %.0f FPS",
                  telemetry.frame.culled_cmds, telemetry.fps);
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

}  // namespace

extern "C" void app_main(void) {
  M5.begin();
  const int32_t width = M5.Display.width();
  const int32_t height = M5.Display.height();
  constexpr int32_t kMaxExtent = std::numeric_limits<int16_t>::max();
  if (width <= 0 || height <= 0 || width > kMaxExtent || height > kMaxExtent) {
    ESP_LOGE(kTag, "Invalid display size %" PRId32 "x%" PRId32, width, height);
    return;
  }

  const Rect screen{0, 0, static_cast<int16_t>(width), static_cast<int16_t>(height)};
  const int16_t strip_rows = std::min(screen.height, kStripRows);
  const std::size_t strip_bytes = sizeof(uint16_t) * screen.width * strip_rows;
  auto* pixels = static_cast<uint16_t*>(heap_caps_malloc(strip_bytes, kInternalRam));
  if (pixels == nullptr) {
    ESP_LOGE(kTag, "Could not allocate %zu bytes for the internal SRAM strip", strip_bytes);
    return;
  }

  // A synchronous push consumes each tile before the compositor reuses the strip.
  mcui::backend::M5GfxBackend backend(M5.Display, {.use_dma = false, .byte_swap_565 = true});
  render::SoftwareRasterizer rasterizer;
  std::array<render::DrawCmd, 32> previous{};
  std::array<render::DrawCmd, 32> current{};
  render::Compositor compositor(
      backend, rasterizer,
      {.mode = render::RenderMode::kPartialStrip,
       .primary_surface = {pixels, screen.width, strip_rows, screen.width, backend.Caps().format},
       .prev_cmd_storage = previous.data(),
       .prev_cmd_capacity = previous.size()});
  render::DisplayList list(current.data(), current.size());
  DemoPage page(screen);
  TouchInput touch;
  Telemetry telemetry;
  page.Draw(list, telemetry, 0);

  int64_t previous_us = esp_timer_get_time();
  int64_t report_start_us = previous_us;
  uint32_t frames = 0;
  while (true) {
    M5.update();
    const int64_t now_us = esp_timer_get_time();
    const auto now_ms = static_cast<uint32_t>(now_us / 1000);
    const auto dt_ms = static_cast<uint32_t>(now_us / 1000 - previous_us / 1000);
    previous_us = now_us;
    page.Tick(now_ms, dt_ms);
    if (const auto input = touch.Poll(M5.Touch, screen, now_ms)) {
      page.HandlePointer(*input);
    }
    page.HandleKey(M5.BtnB, KeyCode::kSelect, now_ms);
    page.HandleKey(M5.BtnA, KeyCode::kLeft, now_ms);
    page.HandleKey(M5.BtnC, KeyCode::kRight, now_ms);

    page.Draw(list, telemetry, now_ms);
    const int64_t start_us = esp_timer_get_time();
    telemetry.frame = compositor.RenderFrame(list);
    const int64_t end_us = esp_timer_get_time();
    telemetry.render_us = end_us - start_us;
    telemetry.dirty_ratio = 100.0 * telemetry.frame.dirty_pixels / screen.Area();
    ++frames;

    const int64_t elapsed_us = end_us - report_start_us;
    if (elapsed_us >= 1000000) {
      telemetry.fps = 1000000.0 * frames / elapsed_us;
      ESP_LOGI(kTag,
               "fps=%.1f render_us=%" PRId64 " dirty_rects=%" PRIu32 " dirty_ratio=%.2f%% "
               "culled_cmds=%" PRIu32 " free_internal_kb=%zu",
               telemetry.fps, telemetry.render_us, telemetry.frame.dirty_rect_count,
               telemetry.dirty_ratio, telemetry.frame.culled_cmds,
               heap_caps_get_free_size(kInternalRam) / 1024);
      frames = 0;
      report_start_us = end_us;
    }
    vTaskDelay(pdMS_TO_TICKS(16));
  }
}
