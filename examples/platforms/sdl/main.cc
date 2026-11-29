#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <string_view>

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include "common/example_app.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/owned_surface.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"

namespace mcui::examples {
namespace {

using core::InputEvent;
using core::InputEventType;
using core::KeyCode;
using render::Canvas;
using render::Compositor;
using render::DisplayCaps;
using render::PixelFormat;
using render::Point;
using render::Rect;
using render::RenderMode;
using render::RenderStatus;
using render::Surface;
using Clock = std::chrono::steady_clock;

constexpr uint32_t kFrameMs = 16;

uint32_t Microseconds(Clock::duration duration) {
  const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
  return static_cast<uint32_t>(
      std::clamp<int64_t>(elapsed, 0, std::numeric_limits<uint32_t>::max()));
}

struct Options {
  int16_t width = 320;
  int16_t height = 240;
  uint32_t frames = 0;
};

bool ParseOptions(int argc, char** argv, Options& options) {
  for (int i = 1; i < argc; i += 2) {
    if (i + 1 >= argc) {
      return false;
    }
    const std::string_view name = argv[i];
    const std::string_view value = argv[i + 1];
    const char* end = value.data() + value.size();
    if (name == "--frames") {
      const auto result = std::from_chars(value.data(), end, options.frames);
      if (result.ec != std::errc{} || result.ptr != end) {
        return false;
      }
    } else if (name == "--width" || name == "--height") {
      int64_t size = 0;
      const auto result = std::from_chars(value.data(), end, size);
      if (result.ec != std::errc{} || result.ptr != end) {
        return false;
      }
      (name == "--width" ? options.width : options.height) =
          static_cast<int16_t>(std::clamp<int64_t>(size, 64, 1920));
    } else {
      return false;
    }
  }
  return true;
}

class SdlBackend final : public render::IDisplayBackend {
 public:
  SdlBackend(DisplayCaps caps, SDL_Renderer& renderer, SDL_Texture& texture)
      : caps_(caps), renderer_(renderer), texture_(texture) {}

  DisplayCaps Caps() const override { return caps_; }

  void BeginFrame(const Rect&) override { present_time_ = {}; }

  void Present(const Rect& area, const Surface& src) override {
    const auto start = Clock::now();
    const SDL_Rect rect{area.x, area.y, area.width, area.height};
    if (SDL_UpdateTexture(&texture_, &rect, src.BytesData(), src.EffectiveStrideBytes()) != 0) {
      ok_ = false;
    }
    present_time_ += Clock::now() - start;
  }

  void EndFrame() override {
    const auto start = Clock::now();
    if (ok_) {
      ok_ = SDL_RenderCopy(&renderer_, &texture_, nullptr, nullptr) == 0;
      if (ok_) {
        SDL_RenderPresent(&renderer_);
      }
    }
    present_time_ += Clock::now() - start;
  }

  bool ok() const { return ok_; }
  uint32_t present_us() const { return Microseconds(present_time_); }

 private:
  DisplayCaps caps_;
  SDL_Renderer& renderer_;
  SDL_Texture& texture_;
  bool ok_ = true;
  Clock::duration present_time_{};
};

KeyCode TranslateKey(SDL_Keycode key) {
  switch (key) {
    case SDLK_UP:
      return KeyCode::kUp;
    case SDLK_DOWN:
      return KeyCode::kDown;
    case SDLK_LEFT:
      return KeyCode::kLeft;
    case SDLK_RIGHT:
      return KeyCode::kRight;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
    case SDLK_SPACE:
      return KeyCode::kSelect;
    default:
      return KeyCode::kNone;
  }
}

Point PointerPosition(int x, int y, DisplayCaps caps) {
  return {static_cast<int16_t>(std::clamp(x, 0, caps.width - 1)),
          static_cast<int16_t>(std::clamp(y, 0, caps.height - 1))};
}

bool ForwardInput(IExampleApp& app, const SDL_Event& event, DisplayCaps caps) {
  InputEvent input;
  switch (event.type) {
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
      if (event.button.button != SDL_BUTTON_LEFT) {
        return false;
      }
      input.type = event.type == SDL_MOUSEBUTTONDOWN ? InputEventType::kPointerDown
                                                    : InputEventType::kPointerUp;
      input.pos = PointerPosition(event.button.x, event.button.y, caps);
      input.timestamp_ms = event.button.timestamp;
      break;
    case SDL_MOUSEMOTION:
      input.type = InputEventType::kPointerMove;
      input.pos = PointerPosition(event.motion.x, event.motion.y, caps);
      input.timestamp_ms = event.motion.timestamp;
      break;
    case SDL_KEYDOWN:
    case SDL_KEYUP:
      input.key = TranslateKey(event.key.keysym.sym);
      if (input.key == KeyCode::kNone) {
        return false;
      }
      input.type = event.type == SDL_KEYDOWN ? InputEventType::kKeyDown : InputEventType::kKeyUp;
      input.timestamp_ms = event.key.timestamp;
      break;
    default:
      return false;
  }
  app.OnInput(input);
  return true;
}

int RunFrames(IExampleApp& app, SdlBackend& backend, Compositor& compositor,
              render::DisplayList& list, uint32_t max_frames) {
  const DisplayCaps caps = backend.Caps();
  uint32_t last_ms = SDL_GetTicks();
  for (uint32_t frame = 0; max_frames == 0 || frame < max_frames; ++frame) {
    const uint32_t now_ms = SDL_GetTicks();
    bool new_input = false;
    SDL_Event event;
    while (SDL_PollEvent(&event) != 0) {
      if (event.type == SDL_QUIT ||
          (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE)) {
        return 0;
      }
      new_input |= ForwardInput(app, event, caps);
    }
    app.Update(now_ms - last_ms, now_ms);
    last_ms = now_ms;
    if (app.NeedsRedraw() || new_input) {
      const auto start = Clock::now();
      Canvas canvas(list, {0, 0, caps.width, caps.height});
      app.Render(canvas);
      const auto stats = compositor.RenderFrameSwap(list);
      const uint32_t frame_us = Microseconds(Clock::now() - start);
      if (stats.status != RenderStatus::kOk && stats.status != RenderStatus::kIdle) {
        std::fputs("Could not render the example frame.\n", stderr);
        return 1;
      }
      const uint32_t present_us = stats.status == RenderStatus::kOk ? backend.present_us() : 0;
      const uint32_t render_us = frame_us >= present_us ? frame_us - present_us : 0;
      app.OnFrameComplete({stats, render_us, present_us, frame_us});
      if (!backend.ok()) {
        std::fprintf(stderr, "Could not present the SDL frame: %s\n", SDL_GetError());
        return 1;
      }
    }
    const uint32_t elapsed = SDL_GetTicks() - now_ms;
    if (elapsed < kFrameMs) {
      SDL_Delay(kFrameMs - elapsed);
    }
  }
  return 0;
}

int Run(const Options& options) {
  IExampleApp& app = GetExampleApp();
  const DisplayCaps caps{.width = options.width, .height = options.height,
                         .format = PixelFormat::kRgb565};
  std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
      SDL_CreateWindow(app.Name(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                       caps.width, caps.height, 0), SDL_DestroyWindow);
  std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer(
      window ? SDL_CreateRenderer(window.get(), -1, 0) : nullptr, SDL_DestroyRenderer);
  std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> texture(
      renderer ? SDL_CreateTexture(renderer.get(), SDL_PIXELFORMAT_RGB565,
                                   SDL_TEXTUREACCESS_STREAMING, caps.width, caps.height)
               : nullptr,
      SDL_DestroyTexture);
  if (!texture || SDL_RenderSetLogicalSize(renderer.get(), caps.width, caps.height) != 0) {
    std::fprintf(stderr, "Could not create the SDL display: %s\n", SDL_GetError());
    return 1;
  }

  render::StdHeapAllocator allocator;
  render::OwnedSurface framebuffer;
  if (framebuffer.Create(allocator, caps.width, caps.height, caps.format) != RenderStatus::kOk ||
      !app.Init({caps, &allocator})) {
    std::fputs("Could not initialize the example app or framebuffer.\n", stderr);
    return 1;
  }

  SdlBackend backend(caps, *renderer, *texture);
  render::SoftwareRasterizer rasterizer;
  render::StaticDisplayList<128> current;
  render::StaticDisplayList<128> history;
  Compositor compositor(backend, rasterizer,
                        {.mode = RenderMode::kDirectBuffer,
                         .primary_surface = framebuffer.MutableSurface(),
                         .prev_cmd_storage = history.List().MutableData(),
                         .prev_cmd_capacity = history.List().Capacity()});
  const int result = RunFrames(app, backend, compositor, current.List(), options.frames);
  app.Shutdown();
  return result;
}

}
}

int main(int argc, char** argv) {
  mcui::examples::Options options;
  if (!mcui::examples::ParseOptions(argc, argv, options)) {
    std::fprintf(stderr, "Usage: %s [--width W] [--height H] [--frames N]\n", argv[0]);
    return 1;
  }

  SDL_SetMainReady();
  if (SDL_Init(SDL_INIT_VIDEO) != 0) {
    std::fprintf(stderr, "Could not initialize SDL: %s\n", SDL_GetError());
    return 1;
  }
  const int result = mcui::examples::Run(options);
  SDL_Quit();
  return result;
}
