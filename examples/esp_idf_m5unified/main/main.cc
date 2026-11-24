#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "../../shared/m5unified_demo_page.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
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

constexpr char kTag[] = "mooncake_ui";
constexpr int16_t kStripRows = 32;
constexpr uint32_t kInternalRam = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

class TimedBackend final : public render::IDisplayBackend {
 public:
  explicit TimedBackend(render::IDisplayBackend& backend) : backend_(backend) {}

  render::DisplayCaps Caps() const override { return backend_.Caps(); }

  void BeginFrame(const Rect& area) override {
    Measure(present_wait_us_, [&] { backend_.BeginFrame(area); });
  }

  void WaitSurfaceReady(const render::Surface& surface) override {
    Measure(present_wait_us_, [&] { backend_.WaitSurfaceReady(surface); });
  }

  void Present(const Rect& area, const render::Surface& surface) override {
    Measure(present_wait_us_, [&] { backend_.Present(area, surface); });
  }

  void EndFrame() override { Measure(end_frame_us_, [&] { backend_.EndFrame(); }); }

  void Reset() {
    present_wait_us_ = 0;
    end_frame_us_ = 0;
  }

  int64_t present_wait_us() const { return present_wait_us_; }
  int64_t end_frame_us() const { return end_frame_us_; }

 private:
  template <typename Call>
  static void Measure(int64_t& elapsed_us, const Call& call) {
    const int64_t start_us = esp_timer_get_time();
    call();
    elapsed_us += esp_timer_get_time() - start_us;
  }

  render::IDisplayBackend& backend_;
  int64_t present_wait_us_ = 0;
  int64_t end_frame_us_ = 0;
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
  mcui::backend::M5GfxBackend display_backend(M5.Display,
                                             {.use_dma = false, .byte_swap_565 = true});
  TimedBackend backend(display_backend);
  render::SoftwareRasterizer rasterizer;
  static std::array<render::DrawCmd, 32> previous{};
  static std::array<render::DrawCmd, 32> current{};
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

    backend.Reset();
    const int64_t start_us = esp_timer_get_time();
    page.Draw(list, telemetry, now_ms);
    telemetry.frame = compositor.RenderFrame(list);
    const int64_t end_us = esp_timer_get_time();
    const int64_t total_us = end_us - start_us;
    const int64_t present_wait_us = backend.present_wait_us();
    const int64_t end_frame_us = backend.end_frame_us();
    telemetry.render_us = total_us - std::min(total_us, present_wait_us + end_frame_us);
    telemetry.dirty_ratio = 100.0 * telemetry.frame.dirty_pixels / screen.Area();
    ++frames;

    const int64_t elapsed_us = end_us - report_start_us;
    if (elapsed_us >= 1000000) {
      telemetry.fps = 1000000.0 * frames / elapsed_us;
      ESP_LOGI(kTag,
               "fps=%.1f render_us=%" PRId64 " present_wait_us=%" PRId64 " end_frame_us=%" PRId64
               " dirty_rects=%" PRIu32 " dirty_ratio=%.2f%% "
               "culled_cmds=%" PRIu32 " free_internal_kb=%zu",
               telemetry.fps, telemetry.render_us, present_wait_us, end_frame_us,
               telemetry.frame.dirty_rect_count,
               telemetry.dirty_ratio, telemetry.frame.culled_cmds,
               heap_caps_get_free_size(kInternalRam) / 1024);
      frames = 0;
      report_start_us = end_us;
    }
    vTaskDelay(pdMS_TO_TICKS(16));
  }
}
