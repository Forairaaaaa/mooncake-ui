#include <emscripten/emscripten.h>

#include <algorithm>
#include <array>
#include <new>
#include <string>

#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "showcase_page.h"
#include "wasm_backend.h"

namespace {

using namespace mcui::examples::l3_widgets;
using mcui::backend::WasmBackend;

class Simulator {
 public:
  bool Step(uint32_t dt_ms) {
    page_.Draw(list_, dt_ms);
    const auto frame = compositor_.RenderFrame(list_);
    if (frame.status == RenderStatus::kOk && frame.dirty_rect_count > 0) {
      stats_ = backend_.ExportStatsJson(frame);
      return true;
    }
    return false;
  }

  void Pointer(int type, int x, int y, uint32_t time_ms) {
    if (type < 0 || type > 2) {
      return;
    }
    constexpr InputEventType kPointer[]{InputEventType::kPointerDown, InputEventType::kPointerMove,
                                        InputEventType::kPointerUp};
    const InputEvent input{
        .type = kPointer[type],
        .timestamp_ms = time_ms,
        .pos = {static_cast<int16_t>(std::clamp<int>(x, 0, kScreen.width - 1)),
                static_cast<int16_t>(std::clamp<int>(y, 0, kScreen.height - 1))}};
    std::array<GestureEvent, 4> gestures{};
    const auto count = recognizer_.ProcessPointer(input, gestures.data(), gestures.size());
    for (std::size_t i = 0; i < count; ++i) {
      page_.Draw(list_, 0, &gestures[i]);
    }
  }

  void MovePreset(int step) {
    page_.FocusPreset();
    const InputEvent input{.type = InputEventType::kEncoderDelta,
                           .encoder_delta = static_cast<int16_t>(std::clamp(step, -32768, 32767))};
    page_.Draw(list_, 0, nullptr, &input);
  }

  void FocusPreset() { page_.FocusPreset(); }
  void SetGain(double gain) { page_.SetGain(gain); }
  void SetReducedGainMotion(bool reduced) { page_.SetReducedGainMotion(reduced); }
  void SetLight(bool light) { page_.SetTheme(light ? DefaultLightTheme() : DefaultDarkTheme()); }
  void SetPresetEnabled(bool enabled) { page_.SetPresetEnabled(enabled); }

  const WasmBackend& backend() const { return backend_; }
  const char* stats() const { return stats_.c_str(); }
  int selected() const { return page_.preset().selected; }
  bool animating() const { return page_.level().animating; }

 private:
  WasmBackend backend_{{.width = kScreen.width, .height = kScreen.height}};
  SoftwareRasterizer rasterizer_;
  std::array<uint16_t, kScreen.Area()> pixels_{};
  std::array<DrawCmd, 64> previous_{};
  std::array<DrawCmd, 64> current_{};
  Compositor compositor_{
      backend_,
      rasterizer_,
      {.primary_surface = {pixels_.data(), kScreen.width, kScreen.height, kScreen.width},
       .prev_cmd_storage = previous_.data(),
       .prev_cmd_capacity = previous_.size()}};
  DisplayList list_{current_.data(), current_.size()};
  ShowcasePage page_{DefaultDarkTheme(), true};
  GestureRecognizer recognizer_{{kScreen.width, kScreen.height}};
  std::string stats_;
};

}

extern "C" {

EMSCRIPTEN_KEEPALIVE Simulator* mcui_widgets_create() {
  auto* simulator = new (std::nothrow) Simulator;
  if (simulator != nullptr && !simulator->Step(0)) {
    delete simulator;
    return nullptr;
  }
  return simulator;
}

EMSCRIPTEN_KEEPALIVE void mcui_widgets_destroy(Simulator* simulator) { delete simulator; }

EMSCRIPTEN_KEEPALIVE int mcui_widgets_step(Simulator* simulator, uint32_t dt_ms) {
  return simulator->Step(dt_ms);
}

EMSCRIPTEN_KEEPALIVE const uint8_t* mcui_widgets_rgba(Simulator* simulator) {
  return simulator->backend().RgbaFramebuffer();
}

EMSCRIPTEN_KEEPALIVE const char* mcui_widgets_stats(Simulator* simulator) {
  return simulator->stats();
}

EMSCRIPTEN_KEEPALIVE void mcui_widgets_pointer(Simulator* simulator, int type, int x, int y,
                                               uint32_t time_ms) {
  simulator->Pointer(type, x, y, time_ms);
}

EMSCRIPTEN_KEEPALIVE void mcui_widgets_focus(Simulator* simulator) { simulator->FocusPreset(); }

EMSCRIPTEN_KEEPALIVE void mcui_widgets_move(Simulator* simulator, int step) {
  simulator->MovePreset(step);
}

EMSCRIPTEN_KEEPALIVE void mcui_widgets_gain(Simulator* simulator, double gain) {
  simulator->SetGain(gain);
}

EMSCRIPTEN_KEEPALIVE void mcui_widgets_reduce_gain_motion(Simulator* simulator, int reduced) {
  simulator->SetReducedGainMotion(reduced != 0);
}

EMSCRIPTEN_KEEPALIVE void mcui_widgets_light(Simulator* simulator, int light) {
  simulator->SetLight(light != 0);
}

EMSCRIPTEN_KEEPALIVE void mcui_widgets_enable(Simulator* simulator, int enabled) {
  simulator->SetPresetEnabled(enabled != 0);
}

EMSCRIPTEN_KEEPALIVE int mcui_widgets_selected(Simulator* simulator) {
  return simulator->selected();
}

EMSCRIPTEN_KEEPALIVE int mcui_widgets_animating(Simulator* simulator) {
  return simulator->animating();
}
}
