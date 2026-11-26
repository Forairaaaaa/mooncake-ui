#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <utility>

#include <emscripten.h>

#include "gallery_app.h"
#include "wasm_backend.h"

namespace {

using mcui::backend::WasmBackend;
using mcui::gallery::GalleryApp;
using mcui::render::RenderStatus;

struct Workbench {
  GalleryApp app;
  WasmBackend backend{{}};
  mcui::gallery::FrameReport report;
  mcui::render::FrameStats presented;
  std::string json;

  bool Configure(int width, int height, int radius, bool first) {
    if (width < GalleryApp::kMinWidth || width > GalleryApp::kMaxWidth ||
        height < GalleryApp::kMinHeight || height > GalleryApp::kMaxHeight) {
      return false;
    }
    const auto w = static_cast<int16_t>(width);
    const auto h = static_cast<int16_t>(height);
    const auto r = static_cast<int16_t>(std::clamp(radius, 0, std::min(width, height) / 2));
    const auto caps = backend.Caps();
    if (!first && caps.width == w && caps.height == h && app.Mask().CornerRadius() == r) {
      return true;
    }
    if (!backend.Resize({.width = w, .height = h, .mask = &app.Mask()})) {
      return false;
    }
    const bool configured =
        first ? app.Init(backend, w, h, r) : app.Resize(backend, w, h, r);
    if (configured) {
      report = {};
      presented = {};
    }
    return configured;
  }
};

std::unique_ptr<Workbench> workbench;

int16_t NarrowCoordinate(int value) {
  return static_cast<int16_t>(std::clamp<int>(value, std::numeric_limits<int16_t>::min(),
                                              std::numeric_limits<int16_t>::max()));
}

}  // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE int mcui_init(int width, int height, int corner_radius) {
  std::unique_ptr<Workbench> next(new (std::nothrow) Workbench);
  if (!next || !next->Configure(width, height, corner_radius, true)) {
    return 0;
  }
  workbench = std::move(next);
  return 1;
}

EMSCRIPTEN_KEEPALIVE int mcui_resize(int width, int height, int corner_radius) {
  return workbench && workbench->Configure(width, height, corner_radius, false);
}

EMSCRIPTEN_KEEPALIVE void mcui_pointer(int type, int x, int y, uint32_t timestamp_ms) {
  if (workbench && type >= 0 && type <= 2) {
    workbench->app.HandleInput({.type = static_cast<mcui::core::InputEventType>(type),
                                .timestamp_ms = timestamp_ms,
                                .pos = {NarrowCoordinate(x), NarrowCoordinate(y)}});
  }
}

EMSCRIPTEN_KEEPALIVE void mcui_key(int key_code, int down, uint32_t timestamp_ms) {
  if (workbench && key_code >= 0 && key_code <= std::numeric_limits<uint16_t>::max()) {
    const auto type =
        down != 0 ? mcui::core::InputEventType::kKeyDown : mcui::core::InputEventType::kKeyUp;
    workbench->app.HandleInput({.type = type, .timestamp_ms = timestamp_ms,
                                .key = static_cast<mcui::core::KeyCode>(key_code)});
  }
}

EMSCRIPTEN_KEEPALIVE void mcui_wheel(int delta, uint32_t timestamp_ms) {
  if (workbench && delta != 0) {
    workbench->app.HandleInput({.type = mcui::core::InputEventType::kEncoderDelta,
                                .timestamp_ms = timestamp_ms,
                                .encoder_delta = NarrowCoordinate(delta)});
  }
}

EMSCRIPTEN_KEEPALIVE int mcui_tick(uint32_t dt_ms) {
  if (!workbench) {
    return 0;
  }
  auto& state = *workbench;
  state.report = state.app.TickAndRender(state.backend, dt_ms);
  if (state.report.status != RenderStatus::kOk || state.report.stats.dirty_rect_count == 0) {
    return 0;
  }
  state.presented = state.report.stats;
  return 1;
}

EMSCRIPTEN_KEEPALIVE const uint8_t* mcui_fb_ptr() {
  return workbench ? workbench->backend.RgbaFramebuffer() : nullptr;
}

EMSCRIPTEN_KEEPALIVE std::size_t mcui_fb_bytes() {
  return workbench ? workbench->backend.RgbaByteCount() : 0;
}

EMSCRIPTEN_KEEPALIVE const char* mcui_stats_json() {
  if (!workbench) {
    return "{}";
  }
  auto& state = *workbench;
  const auto& diagnostics = state.report.diagnostics;
  state.json = state.backend.ExportStatsJson(state.presented);
  state.json.pop_back();
  state.json += ",\"corner_radius\":" + std::to_string(state.app.Mask().CornerRadius());
  state.json += ",\"page_index\":" + std::to_string(state.app.PageIndex());
  state.json += ",\"page_count\":" + std::to_string(state.report.page_count);
  state.json += ",\"dark_theme\":";
  state.json += state.app.DarkTheme() ? "true" : "false";
  state.json += ",\"animating\":";
  state.json += state.report.animating ? "true" : "false";
  state.json += ",\"status\":" + std::to_string(static_cast<int>(state.report.status));
  state.json += ",\"dropped_cmds\":" + std::to_string(diagnostics.dropped_cmds);
  state.json += ",\"dropped_hits\":" + std::to_string(diagnostics.dropped_hits);
  state.json += ",\"dropped_slots\":" + std::to_string(diagnostics.dropped_slots);
  state.json += '}';
  return state.json.c_str();
}

EMSCRIPTEN_KEEPALIVE void mcui_set_page(int index) {
  if (workbench) {
    workbench->app.SetPage(index);
  }
}

EMSCRIPTEN_KEEPALIVE void mcui_set_theme(int dark) {
  if (workbench) {
    workbench->app.SetDarkTheme(dark != 0);
  }
}

}  // extern "C"
