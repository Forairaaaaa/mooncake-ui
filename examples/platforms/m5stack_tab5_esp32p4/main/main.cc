#include "tab5_display.h"
#include "tab5_dual_core.h"

#include <algorithm>
#include <cinttypes>
#include <cstdint>
#include <limits>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>

#include "common/example_app.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"

namespace mcui::examples::m5stack_tab5_esp32p4 {
namespace {

#if defined(MCUI_TAB5_TOUCH)
constexpr bool kEnableTouch = true;
#else
constexpr bool kEnableTouch = false;
#endif

bool InitNvs() {
  auto result = nvs_flash_init();
  if (result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    result = nvs_flash_erase();
    if (result != ESP_OK) {
      ESP_LOGE(kTag, "NVS erase failed: %s", esp_err_to_name(result));
      return false;
    }
    result = nvs_flash_init();
  }
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "NVS initialization failed: %s", esp_err_to_name(result));
  }
  return result == ESP_OK;
}

struct Telemetry {
  uint32_t frames = 0;
  int64_t render_us = 0;
  int64_t present_us = 0;
  uint32_t dirty_rects = 0;
  uint32_t dirty_pixels = 0;

  void Record(const render::FrameStats& stats, int64_t elapsed_us, int64_t submit_us) {
    ++frames;
    render_us += elapsed_us - submit_us;
    present_us += submit_us;
    dirty_rects += stats.dirty_rect_count;
    dirty_pixels += stats.dirty_pixels;
  }

  void Log(const char* app_name, int64_t elapsed_us) const {
    const double fps = frames * 1'000'000.0 / elapsed_us;
    const uint32_t divisor = frames == 0 ? 1 : frames;
    ESP_LOGI(kTag,
             "app=%s fps=%.1f render_us=%" PRId64 " present_us=%" PRId64
             " dirty_rects=%" PRIu32 " dirty_px=%" PRIu32 " free_psram=%zu stack_hwm=%" PRIu32,
             app_name, fps, render_us / divisor, present_us / divisor, dirty_rects / divisor,
             dirty_pixels / divisor, heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr)));
  }
};

void RunApp(Tab5DisplayBackend& backend) {
  const auto caps = backend.Caps();
  auto& app = GetExampleApp();
  render::StdHeapAllocator allocator;
  render::FrameArena arena;
  if (arena.Init(allocator, 64 * 1024) != render::RenderStatus::kOk) {
    ESP_LOGE(kTag, "Frame arena allocation failed");
    return;
  }

  Tab5DualCoreRasterizer rasterizer;
  rasterizer.Init(kTag);
  render::CompositorConfig config{};
#if MCUI_RENDER_VECTOR
  constexpr std::size_t kVectorBytes = 64 * 1024;
  render::FrameArena vector_storage;
  if (vector_storage.Init(allocator, kVectorBytes) != render::RenderStatus::kOk) {
    ESP_LOGE(kTag, "Vector scratch allocation failed");
    return;
  }
  rasterizer.Primary().SetVectorScratch({vector_storage.AllocRaw(kVectorBytes), kVectorBytes});
#endif
#if MCUI_RENDER_EFFECTS
  constexpr std::size_t kEffectsBytes = 128 * 1024;
  render::FrameArena effects_storage;
  if (effects_storage.Init(allocator, kEffectsBytes) != render::RenderStatus::kOk) {
    ESP_LOGE(kTag, "Effects scratch allocation failed");
    return;
  }
  config.effects_scratch = {effects_storage.AllocRaw(kEffectsBytes), kEffectsBytes};
#endif

  if (!app.Init({.caps = caps, .allocator = &allocator})) {
    ESP_LOGE(kTag, "App initialization failed: %s", app.Name());
    return;
  }

  constexpr std::size_t kDisplayListCapacity = kEnableTouch ? 256 : 128;
  static render::StaticDisplayList<kDisplayListCapacity> current;
  static render::StaticDisplayList<kDisplayListCapacity> history;
  auto& list = current.List();
  config.mode = render::RenderMode::kPartialStrip;
  config.primary_surface = backend.PrimaryStripSurface();
  config.secondary_surface = backend.SecondaryStripSurface();
  config.prev_cmd_storage = history.List().MutableData();
  config.prev_cmd_capacity = history.List().Capacity();
  config.dirty_config.full_frame_threshold_percent = 85;
  render::Compositor compositor(backend, rasterizer, config);

  int64_t telemetry_start = esp_timer_get_time();
  uint32_t last_ms = static_cast<uint32_t>(telemetry_start / 1'000);
  uint32_t last_touch_ms = last_ms;
  uint32_t last_yield_ms = last_ms;
  render::Point touch_position{};
  bool touched = false;
  const bool touch_ready = kEnableTouch && backend.has_touch();
  if constexpr (kEnableTouch) {
    ESP_LOGI(kTag, "M5GFX touch %s", touch_ready ? "ready" : "unavailable");
  }
  Telemetry telemetry;
  for (;;) {
    const auto now_ms = static_cast<uint32_t>(esp_timer_get_time() / 1'000);
    if (touch_ready && now_ms - last_touch_ms >= 8) {
      last_touch_ms = now_ms;
      render::Point point;
      const bool down = backend.ReadTouch(point);
      if (down && (!touched || point.x != touch_position.x || point.y != touch_position.y)) {
        const auto type =
            touched ? core::InputEventType::kPointerMove : core::InputEventType::kPointerDown;
        app.OnInput({.type = type, .timestamp_ms = now_ms, .pos = point});
        touch_position = point;
      } else if (!down && touched) {
        app.OnInput({.type = core::InputEventType::kPointerUp, .timestamp_ms = now_ms,
                     .pos = touch_position});
      }
      touched = down;
    }
    app.Update(now_ms - last_ms, now_ms);
    last_ms = now_ms;
    bool rendered_frame = false;
    if (app.NeedsRedraw()) {
      const int64_t start_us = esp_timer_get_time();
      render::Canvas canvas(list, {0, 0, caps.width, caps.height}, &arena);
      app.Render(canvas);
      const auto stats = compositor.RenderFrameSwap(list);
      arena.Reset();
      const int64_t elapsed_us = esp_timer_get_time() - start_us;
      if (!backend.present_ok()) {
        ESP_LOGE(kTag, "Display submission failed");
        break;
      }
      const auto status = stats.status;
      if (status != render::RenderStatus::kOk && status != render::RenderStatus::kIdle) {
        ESP_LOGE(kTag, "Render failed: %d", static_cast<int>(stats.status));
        break;
      }
      int64_t submit_us = 0;
      if (status == render::RenderStatus::kOk) {
        rendered_frame = true;
        submit_us = backend.present_us();
        telemetry.Record(stats, elapsed_us, submit_us);
      }
      constexpr uint32_t kMaxFrameUs = std::numeric_limits<uint32_t>::max();
      const auto frame_us = static_cast<uint32_t>(std::clamp<int64_t>(elapsed_us, 0, kMaxFrameUs));
      const auto present_us = static_cast<uint32_t>(std::clamp<int64_t>(submit_us, 0, kMaxFrameUs));
      const uint32_t render_us = frame_us >= present_us ? frame_us - present_us : 0;
      app.OnFrameComplete({stats, render_us, present_us, frame_us});
    }

    const int64_t now_us = esp_timer_get_time();
    if (now_us - telemetry_start >= 1'000'000) {
      telemetry.Log(app.Name(), now_us - telemetry_start);
      telemetry_start = now_us;
      telemetry = {};
    }
    const uint32_t post_ms = static_cast<uint32_t>(now_us / 1'000);
    if (!rendered_frame || post_ms - last_yield_ms >= 25) {
      last_yield_ms = post_ms;
      vTaskDelay(1);
    }
  }
  app.Shutdown();
}

}
}

extern "C" void app_main() {
  using namespace mcui::examples::m5stack_tab5_esp32p4;
  if (!InitNvs()) {
    return;
  }
  Tab5DisplayBackend backend;
  if (!backend.Init()) {
    return;
  }
  RunApp(backend);
}
