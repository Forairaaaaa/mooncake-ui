#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <string_view>

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include "common/example_app.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/frame_arena.h"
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

class RoundScreenMask final : public render::IMaskSpanProvider {
 public:
  RoundScreenMask(int16_t width, int16_t height) : width_(width), height_(height) {}

  render::Span RowSpan(int16_t y) const override {
    if (y < 0 || y >= height_ || width_ <= 0) {
      return {};
    }
    const double dy = (2.0 * y + 1.0) / height_ - 1.0;
    const double center = (width_ - 1) * 0.5;
    const double half = width_ * 0.5 * std::sqrt(1.0 - dy * dy);
    return {static_cast<int16_t>(std::ceil(center - half)),
            static_cast<int16_t>(std::floor(center + half) + 1)};
  }

 private:
  int16_t width_;
  int16_t height_;
};

struct Options {
  int16_t width = 320;
  int16_t height = 240;
  bool round = false;
  uint32_t frames = 0;
};

bool ParseOptions(int argc, char** argv, Options& options) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view name = argv[i];
    if (name == "--round") {
      options.round = true;
      continue;
    }
    if (++i == argc) {
      return false;
    }
    const std::string_view value = argv[i];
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
    case SDLK_ESCAPE:
      return KeyCode::kBack;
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
    case SDL_MOUSEWHEEL: {
      const int delta = std::clamp(event.wheel.y, -INT16_MAX, INT16_MAX);
      input.type = InputEventType::kEncoderDelta;
      input.timestamp_ms = event.wheel.timestamp;
      input.encoder_delta = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -delta : delta;
      break;
    }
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
              render::DisplayList& list, render::FrameArena* arena, uint32_t max_frames,
              bool present_paces_frames) {
  const DisplayCaps caps = backend.Caps();
  const bool escape_quits = std::string_view(app.Name()) != "l1_cover_flow";
  uint32_t last_ms = SDL_GetTicks();
  for (uint32_t frame = 0; max_frames == 0 || frame < max_frames; ++frame) {
    bool new_input = false;
    SDL_Event event;
    while (SDL_PollEvent(&event) != 0) {
      if (event.type == SDL_QUIT ||
          (escape_quits && event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE)) {
        return 0;
      }
      new_input |= ForwardInput(app, event, caps);
    }
    const uint32_t now_ms = SDL_GetTicks();
    app.Update(now_ms - last_ms, now_ms);
    last_ms = now_ms;
    bool presented = false;
    if (app.NeedsRedraw() || new_input) {
      const auto start = Clock::now();
      Canvas canvas(list, {0, 0, caps.width, caps.height}, arena);
      app.Render(canvas);
      const auto stats = compositor.RenderFrameSwap(list);
      if (arena != nullptr) {
        arena->Reset();
      }
      const uint32_t frame_us = Microseconds(Clock::now() - start);
      if (stats.status != RenderStatus::kOk && stats.status != RenderStatus::kIdle) {
        std::fputs("Could not render the example frame.\n", stderr);
        return 1;
      }
      presented = stats.status == RenderStatus::kOk;
      const uint32_t present_us = presented ? backend.present_us() : 0;
      const uint32_t render_us = frame_us >= present_us ? frame_us - present_us : 0;
      app.OnFrameComplete({stats, render_us, present_us, frame_us});
      if (!backend.ok()) {
        std::fprintf(stderr, "Could not present the SDL frame: %s\n", SDL_GetError());
        return 1;
      }
    }
    const uint32_t elapsed = SDL_GetTicks() - now_ms;
    if ((!present_paces_frames || !presented) && elapsed < kFrameMs) {
      SDL_Delay(kFrameMs - elapsed);
    }
  }
  return 0;
}

int Run(const Options& options) {
  IExampleApp& app = GetExampleApp();
  const RoundScreenMask mask(options.width, options.height);
  const DisplayCaps caps{.width = options.width, .height = options.height,
                         .format = PixelFormat::kRgb565,
                         .mask = options.round ? &mask : nullptr};
  std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
      SDL_CreateWindow(app.Name(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                       caps.width, caps.height, 0), SDL_DestroyWindow);
  std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer(
      window ? SDL_CreateRenderer(window.get(), -1, SDL_RENDERER_PRESENTVSYNC) : nullptr,
      SDL_DestroyRenderer);
  if (window && !renderer) {
    renderer.reset(SDL_CreateRenderer(window.get(), -1, 0));
  }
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
  render::SoftwareRasterizer rasterizer;
  render::FrameArena* arena = nullptr;
  render::CompositorConfig config{.mode = RenderMode::kDirectBuffer};
#if MCUI_RENDER_VECTOR || MCUI_RENDER_EFFECTS
  render::FrameArena frame_arena;
  if (frame_arena.Init(allocator, 64 * 1024) != RenderStatus::kOk) {
    std::fputs("Could not allocate the frame arena.\n", stderr);
    return 1;
  }
  arena = &frame_arena;
#endif
#if MCUI_RENDER_VECTOR
  constexpr std::size_t kVectorBytes = 64 * 1024;
  render::FrameArena vector_storage;
  if (vector_storage.Init(allocator, kVectorBytes) != RenderStatus::kOk) {
    std::fputs("Could not allocate vector scratch.\n", stderr);
    return 1;
  }
  rasterizer.SetVectorScratch({vector_storage.AllocRaw(kVectorBytes), kVectorBytes});
#endif
#if MCUI_RENDER_EFFECTS
  constexpr std::size_t kEffectsBytes = 128 * 1024;
  render::FrameArena effects_storage;
  if (effects_storage.Init(allocator, kEffectsBytes) != RenderStatus::kOk) {
    std::fputs("Could not allocate effects scratch.\n", stderr);
    return 1;
  }
  config.effects_scratch = {effects_storage.AllocRaw(kEffectsBytes), kEffectsBytes};
#endif
  if (framebuffer.Create(allocator, caps.width, caps.height, caps.format) != RenderStatus::kOk ||
      !app.Init({caps, &allocator})) {
    std::fputs("Could not initialize the example app or framebuffer.\n", stderr);
    return 1;
  }

  SdlBackend backend(caps, *renderer, *texture);
  if (options.round) {
    rasterizer.FillRectRaw(framebuffer.MutableSurface(), {}, {0, 0, caps.width, caps.height},
                           render::Color::FromHex(0x000000), nullptr);
  }
  render::StaticDisplayList<256> current;
  render::StaticDisplayList<256> history;
  config.primary_surface = framebuffer.MutableSurface();
  config.prev_cmd_storage = history.List().MutableData();
  config.prev_cmd_capacity = history.List().Capacity();
  Compositor compositor(backend, rasterizer, config);
  SDL_RendererInfo renderer_info{};
  constexpr auto kPacedPresentFlags = SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC;
  const bool present_paces_frames = SDL_GetRendererInfo(renderer.get(), &renderer_info) == 0 &&
                                    (renderer_info.flags & kPacedPresentFlags) == kPacedPresentFlags;
  const int result =
      RunFrames(app, backend, compositor, current.List(), arena, options.frames,
                present_paces_frames);
  app.Shutdown();
  return result;
}

}
}

int main(int argc, char** argv) {
  mcui::examples::Options options;
  if (!mcui::examples::ParseOptions(argc, argv, options)) {
    std::fprintf(stderr, "Usage: %s [--width W] [--height H] [--frames N] [--round]\n", argv[0]);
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
