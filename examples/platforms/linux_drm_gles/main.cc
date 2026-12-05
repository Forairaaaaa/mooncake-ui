#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <string_view>

#include "common/example_app.h"
#include "drm_egl_display.h"
#include "gles_backend.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/std_allocator.h"
#include "../linux_drm/evdev_input.h"

namespace mcui::examples {
namespace {

using namespace backend;
using namespace render;
using Clock = std::chrono::steady_clock;

volatile std::sig_atomic_t stop_requested = 0;

void SignalStop(int) { stop_requested = 1; }

struct Options {
  const char* device = nullptr;
  const char* input = nullptr;
  uint32_t frames = 0;
  bool round = false;
  bool help = false;
};

bool Parse(int argc, char** argv, Options& options) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view flag = argv[i];
    if (flag == "--round") {
      options.round = true;
    } else if (flag == "--help") {
      options.help = true;
    } else {
      if (++i == argc || std::string_view(argv[i]).empty() ||
          std::string_view(argv[i]).starts_with("--"))
        return false;
      if (flag == "--device") {
        options.device = argv[i];
      } else if (flag == "--input") {
        options.input = argv[i];
      } else if (flag == "--frames") {
        const std::string_view value = argv[i];
        const auto end = value.data() + value.size();
        const auto [ptr, ec] = std::from_chars(value.data(), end, options.frames);
        if (ec != std::errc{} || ptr != end || options.frames == 0) return false;
      } else {
        return false;
      }
    }
  }
  return true;
}

class RoundScreenMask final : public IMaskSpanProvider {
 public:
  RoundScreenMask(int16_t width, int16_t height) : width_(width), height_(height) {}

  Span RowSpan(int16_t y) const override {
    if (y < 0 || y >= height_) return {};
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

int RunFrames(IExampleApp& app, DrmEglDisplay& display, GlesRenderer& renderer,
              const Options& options) {
  EvdevInput input(options.input, display.width(), display.height(), 0);
  StaticDisplayList<1024> commands;
  std::array<std::byte, 65536> arena_bytes{};
  FrameArena arena(arena_bytes.data(), arena_bytes.size());
  const GlesFrameTarget target{
      .width = display.width(), .height = display.height(), .round_mask = options.round};
  const auto origin = Clock::now();
  uint32_t previous_ms = 0;
  for (uint32_t frame = 0; !stop_requested && (options.frames == 0 || frame < options.frames);
       ++frame) {
    const auto begin = Clock::now();
    const auto now = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(begin - origin).count());
    if (input.Poll(app, now).quit || stop_requested) break;
    app.Update(now - previous_ms, now);
    previous_ms = now;
    commands.List().Clear();
    arena.Reset();
    Canvas canvas(commands.List(), {0, 0, target.width, target.height}, &arena);
    app.Render(canvas);
    const auto stats = renderer.RenderDisplayList(commands.List(), target);
    if (stats.status != RenderStatus::kOk) {
      std::fprintf(stderr, "GLES frame %u failed: %s\n", frame + 1, renderer.LastError());
      return 1;
    }
    const auto present = Clock::now();
    if (!display.Present()) return 1;
    const auto end = Clock::now();
    const auto us = [](Clock::duration delta) {
      return static_cast<uint32_t>(
          std::chrono::duration_cast<std::chrono::microseconds>(delta).count());
    };
    const auto pixel_count = static_cast<uint32_t>(target.width) * target.height;
    app.OnFrameComplete({{.cmd_count = stats.commands_processed,
                          .dirty_rect_count = 1,
                          .dirty_pixels = pixel_count,
                          .full_frame = true,
                          .replayed_pixels = pixel_count},
                         us(present - begin),
                         us(end - present),
                         us(end - begin)});
  }
  return 0;
}

int Run(const Options& options) {
  DrmEglDisplay display;
  if (!display.Init(options.device)) return 1;
  GlApi gl;
  const char* missing = nullptr;
  const auto load = [](const char* name, void* user_data) {
    void* proc = DrmEglDisplay::LoadProc(name, nullptr);
    auto& first_missing = *static_cast<const char**>(user_data);
    if (proc == nullptr && first_missing == nullptr) first_missing = name;
    return proc;
  };
  if (!LoadGlApi(load, &missing, gl)) {
    std::fprintf(stderr, "Required GLES 3 entry point unavailable: %s\n", missing);
    return 1;
  }
  GlesRenderer renderer;
  if (renderer.Init(gl) != RenderStatus::kOk) {
    std::fprintf(stderr, "Could not initialize GLES: %s\n", renderer.LastError());
    return 1;
  }
  StdHeapAllocator allocator;
  const RoundScreenMask mask(display.width(), display.height());
  IExampleApp& app = GetExampleApp();
  if (!app.Init({{.width = display.width(),
                  .height = display.height(),
                  .format = PixelFormat::kRgb565,
                  .mask = options.round ? &mask : nullptr},
                 &allocator})) {
    std::fputs("Could not initialize the example app.\n", stderr);
    return 1;
  }

  const int status = RunFrames(app, display, renderer, options);
  app.Shutdown();
  return status;
}

}
}

int main(int argc, char** argv) {
  mcui::examples::Options options;
  const bool valid = mcui::examples::Parse(argc, argv, options);
  if (!valid || options.help) {
    std::fprintf(valid ? stdout : stderr,
                 "Usage: %s [--device PATH] [--input PATH] [--frames N] [--round] [--help]\n",
                 argv[0]);
    return valid ? 0 : 1;
  }
  std::signal(SIGINT, mcui::examples::SignalStop);
  std::signal(SIGTERM, mcui::examples::SignalStop);
  return mcui::examples::Run(options);
}
