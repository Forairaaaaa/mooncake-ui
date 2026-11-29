#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#define EMSCRIPTEN_KEEPALIVE
#endif

#include "common/example_app.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/owned_surface.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"
#include "wasm_backend.h"

namespace mcui::examples {
namespace {

using core::InputEvent;
using core::InputEventType;
using core::KeyCode;
using render::Canvas;
using render::DisplayCaps;
using render::PixelFormat;
using render::RenderStatus;

class WasmHost {
 public:
  bool Init(IExampleApp& app, int width, int height) {
    Reset();
    constexpr int kMaxDimension = std::numeric_limits<int16_t>::max();
    if (width <= 0 || height <= 0 || width > kMaxDimension || height > kMaxDimension) {
      return false;
    }

    const DisplayCaps caps{.width = static_cast<int16_t>(width),
                           .height = static_cast<int16_t>(height),
                           .format = PixelFormat::kRgb565};
    const auto status = framebuffer_.Create(allocator_, caps.width, caps.height, caps.format);
    if (status != RenderStatus::kOk) {
      return false;
    }
    backend_.emplace(caps);
    if (backend_->RgbaFramebuffer() == nullptr || !app.Init({caps, &allocator_})) {
      Reset();
      return false;
    }
    app_ = &app;

    current_.emplace();
    compositor_.emplace(*backend_, rasterizer_, render::CompositorConfig{
        .mode = render::RenderMode::kDirectBuffer,
        .primary_surface = framebuffer_.MutableSurface(),
        .prev_cmd_storage = history_.List().MutableData(),
        .prev_cmd_capacity = history_.List().Capacity()});
    return true;
  }

  bool Step(uint32_t dt_ms) {
    presented_ = false;
    if (app_ == nullptr) {
      return false;
    }
    now_ms_ += dt_ms;
    app_->Update(dt_ms, now_ms_);
    if (!app_->NeedsRedraw() && !new_input_) {
      return false;
    }
    new_input_ = false;
    const DisplayCaps caps = backend_->Caps();
    const auto start = std::chrono::steady_clock::now();
    Canvas canvas(current_->List(), {0, 0, caps.width, caps.height});
    app_->Render(canvas);
    const auto stats = compositor_->RenderFrameSwap(current_->List());
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
    const auto frame_us = static_cast<uint32_t>(
        std::clamp<int64_t>(elapsed_us, 0, std::numeric_limits<uint32_t>::max()));
    presented_ = stats.status == RenderStatus::kOk && backend_->LastFrameDirtyRectCount() != 0;
    if (stats.status == RenderStatus::kOk || stats.status == RenderStatus::kIdle) {
      app_->OnFrameComplete({stats, frame_us, 0, frame_us});
    } else {
      current_->List().Clear();
    }
    return presented_;
  }

  const uint8_t* Rgba() const { return backend_ ? backend_->RgbaFramebuffer() : nullptr; }

  uint32_t RgbaLength() const {
    return backend_ ? static_cast<uint32_t>(backend_->RgbaByteCount()) : 0;
  }

  uint32_t DirtyCount() const {
    return presented_ ? static_cast<uint32_t>(backend_->LastFrameDirtyRectCount()) : 0;
  }

  bool DirtyRect(uint32_t index, int32_t* out_xywh) const {
    if (out_xywh == nullptr || index >= DirtyCount()) {
      return false;
    }
    const auto& rect = backend_->LastFrameDirtyRects()[index];
    out_xywh[0] = rect.x;
    out_xywh[1] = rect.y;
    out_xywh[2] = rect.width;
    out_xywh[3] = rect.height;
    return true;
  }

  void Pointer(int type, int x, int y) {
    if (app_ == nullptr || type < 0 || type > 2) {
      return;
    }
    const DisplayCaps caps = backend_->Caps();
    ForwardInput({.type = static_cast<InputEventType>(type), .timestamp_ms = now_ms_,
                  .pos = {static_cast<int16_t>(std::clamp(x, 0, caps.width - 1)),
                          static_cast<int16_t>(std::clamp(y, 0, caps.height - 1))}});
  }

  void Key(int key_code, int pressed) {
    if (app_ == nullptr || key_code <= 0 || key_code > std::numeric_limits<uint16_t>::max()) {
      return;
    }
    ForwardInput({.type = pressed ? InputEventType::kKeyDown : InputEventType::kKeyUp,
                  .timestamp_ms = now_ms_, .key = static_cast<KeyCode>(key_code)});
  }

 private:
  void Reset() {
    if (app_ != nullptr) {
      app_->Shutdown();
      app_ = nullptr;
    }
    compositor_.reset();
    current_.reset();
    backend_.reset();
    framebuffer_.Destroy();
    now_ms_ = 0;
    new_input_ = false;
    presented_ = false;
  }

  void ForwardInput(const InputEvent& input) {
    app_->OnInput(input);
    new_input_ = true;
  }

  render::StdHeapAllocator allocator_;
  render::OwnedSurface framebuffer_;
  render::SoftwareRasterizer rasterizer_;
  render::StaticDisplayList<128> history_;
  std::optional<render::StaticDisplayList<128>> current_;
  std::optional<backend::WasmBackend> backend_;
  std::optional<render::Compositor> compositor_;
  IExampleApp* app_ = nullptr;
  uint32_t now_ms_ = 0;
  bool new_input_ = false;
  bool presented_ = false;
};

WasmHost host;

}
}

extern "C" {

EMSCRIPTEN_KEEPALIVE int mcui_init(int width, int height) {
  return mcui::examples::host.Init(mcui::examples::GetExampleApp(), width, height);
}

EMSCRIPTEN_KEEPALIVE int mcui_step(uint32_t dt_ms) { return mcui::examples::host.Step(dt_ms); }

EMSCRIPTEN_KEEPALIVE const uint8_t* mcui_rgba_ptr() { return mcui::examples::host.Rgba(); }

EMSCRIPTEN_KEEPALIVE uint32_t mcui_rgba_len() { return mcui::examples::host.RgbaLength(); }

EMSCRIPTEN_KEEPALIVE uint32_t mcui_dirty_count() { return mcui::examples::host.DirtyCount(); }

EMSCRIPTEN_KEEPALIVE int mcui_dirty_rect(uint32_t index, int32_t* out_xywh) {
  return mcui::examples::host.DirtyRect(index, out_xywh);
}

EMSCRIPTEN_KEEPALIVE void mcui_pointer(int type, int x, int y) {
  mcui::examples::host.Pointer(type, x, y);
}

EMSCRIPTEN_KEEPALIVE void mcui_key(int key_code, int pressed) {
  mcui::examples::host.Key(key_code, pressed);
}

}

#ifndef __EMSCRIPTEN__
int main() {
  constexpr int kWidth = 320;
  constexpr int kHeight = 240;
  if (!mcui_init(kWidth, kHeight)) {
    std::fputs("WASM smoke initialization failed.\n", stderr);
    return 1;
  }
  int rendered = 0;
  for (int frame = 0; frame < 10; ++frame) {
    rendered += mcui_step(16);
  }
  if (rendered == 0 || mcui_rgba_ptr() == nullptr || mcui_rgba_len() != kWidth * kHeight * 4) {
    std::fputs("WASM smoke framebuffer check failed.\n", stderr);
    return 1;
  }
  std::printf("WASM smoke passed: %d/10 frames rendered, %u RGBA bytes.\n", rendered,
              mcui_rgba_len());
  return 0;
}
#endif
