#include <Arduino.h>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>

#include "../../shared/m5unified_demo_page.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "m5gfx_backend.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace {

namespace render = mcui::render;

using mcui::core::KeyCode;
using mcui::examples::m5unified_demo::DemoPage;
using mcui::examples::m5unified_demo::Telemetry;
using mcui::examples::m5unified_demo::TouchInput;
using render::Rect;

constexpr int16_t kStripRows = 32;
constexpr uint32_t kInternalRam = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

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

    const int64_t start_us = esp_timer_get_time();
    page_.Draw(list_, telemetry_, now_ms);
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
