#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string_view>

#include <poll.h>

#include "common/example_app.h"
#include "drm_display.h"
#include "evdev_input.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"

namespace mcui::examples {
namespace {

using Clock = std::chrono::steady_clock;
using render::RenderStatus;

volatile std::sig_atomic_t stop_requested = 0;

struct Options {
  const char* device = nullptr;
  const char* input = nullptr;
  uint32_t frames = 0;
  int rotation = 0;
  bool round = false;
  bool help = false;
};

void RequestStop(int) { stop_requested = 1; }

bool InstallSignalHandlers() {
  struct sigaction action{};
  action.sa_handler = RequestStop;
  return sigemptyset(&action.sa_mask) == 0 && sigaction(SIGINT, &action, nullptr) == 0 &&
         sigaction(SIGTERM, &action, nullptr) == 0;
}

void PrintUsage(FILE* stream, const char* program) {
  std::fprintf(stream,
               "Usage: %s [--device PATH] [--input PATH] [--frames N] [--round]\n"
               "       [--rotate 0|90|180|270] [--help]\n",
               program);
}

bool ParseOptions(int argc, char** argv, Options& options) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view option = argv[i];
    if (option == "--help") {
      options.help = true;
      continue;
    }
    if (option == "--round") {
      options.round = true;
      continue;
    }
    if (++i == argc) {
      return false;
    }

    const std::string_view value = argv[i];
    if (value.empty() || value.starts_with("--")) {
      return false;
    }
    if (option == "--device") {
      options.device = argv[i];
    } else if (option == "--input") {
      options.input = argv[i];
    } else if (option == "--frames") {
      const char* end = value.data() + value.size();
      const auto parsed = std::from_chars(value.data(), end, options.frames);
      if (parsed.ec != std::errc{} || parsed.ptr != end || options.frames == 0) {
        return false;
      }
    } else if (option == "--rotate") {
      if (value != "0" && value != "90" && value != "180" && value != "270") {
        return false;
      }
      std::from_chars(value.data(), value.data() + value.size(), options.rotation);
    } else {
      return false;
    }
  }
  return true;
}

class RoundScreenMask final : public render::IMaskSpanProvider {
 public:
  RoundScreenMask(int16_t width, int16_t height) : width_(width), height_(height) {}

  render::Span RowSpan(int16_t y) const override {
    if (y < 0 || y >= height_) {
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

uint32_t Microseconds(Clock::duration duration) {
  const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
  return static_cast<uint32_t>(std::min<int64_t>(elapsed, std::numeric_limits<uint32_t>::max()));
}

uint32_t Milliseconds(Clock::time_point time) {
  const auto elapsed =
      std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch());
  return static_cast<uint32_t>(elapsed.count());
}

int RunFrames(IExampleApp& app, DrmDisplay& display, EvdevInput& input,
              render::Compositor& compositor, render::DisplayList& list, uint32_t max_frames) {
  const auto caps = display.Caps();
  const uint32_t refresh_hz = display.refresh_hz();
  const auto frame_period =
      std::chrono::nanoseconds(1'000'000'000) / (refresh_hz == 0 ? 60 : refresh_hz);
  uint32_t last_ms = Milliseconds(Clock::now());

  for (uint32_t frame = 0; !stop_requested && (max_frames == 0 || frame < max_frames); ++frame) {
    const auto frame_start = Clock::now();
    const uint32_t now_ms = Milliseconds(frame_start);
    const auto events = input.Poll(app, now_ms);
    if (events.quit || stop_requested) {
      break;
    }
    app.Update(now_ms - last_ms, now_ms);
    last_ms = now_ms;

    bool presented = false;
    if (frame == 0 || events.changed || app.NeedsRedraw()) {
      const auto render_start = Clock::now();
      render::Canvas canvas(list, {0, 0, caps.width, caps.height});
      app.Render(canvas);
      const auto stats = compositor.RenderFrameSwap(list);
      const uint32_t frame_us = Microseconds(Clock::now() - render_start);
      if (stats.status != RenderStatus::kOk && stats.status != RenderStatus::kIdle) {
        std::fputs("Could not render the example frame.\n", stderr);
        return 1;
      }
      if (!display.ok()) {
        return 1;
      }
      presented = stats.status == RenderStatus::kOk;
      const uint32_t present_us = presented ? std::min(display.present_us(), frame_us) : 0;
      app.OnFrameComplete({stats, frame_us - present_us, present_us, frame_us});
    }

    if (!stop_requested && (max_frames == 0 || frame + 1 < max_frames) &&
        (!presented || !display.flip_paces_frames())) {
      const auto delay = std::chrono::ceil<std::chrono::milliseconds>(
          frame_start + frame_period - Clock::now());
      if (delay.count() > 0) {
        poll(nullptr, 0, static_cast<int>(delay.count()));
      }
    }
  }
  return 0;
}

int Run(const Options& options) {
  render::StdHeapAllocator allocator;
  DrmDisplay display;
  if (!display.Open(options.device, options.rotation, allocator)) {
    const bool restored = display.Close();
    return stop_requested && restored ? 0 : 1;
  }

  auto caps = display.Caps();
  const RoundScreenMask mask(caps.width, caps.height);
  if (options.round) {
    display.set_mask(&mask);
    caps = display.Caps();
  }

  IExampleApp& app = GetExampleApp();
  if (!app.Init({caps, &allocator})) {
    std::fprintf(stderr, "Could not initialize %s for the display mode.\n", app.Name());
    app.Shutdown();
    display.Close();
    return 1;
  }

  EvdevInput input(options.input, caps.width, caps.height, options.rotation);
  render::SoftwareRasterizer rasterizer;
  const auto surface = display.RenderSurface();
  rasterizer.FillRectRaw(surface, {}, {0, 0, caps.width, caps.height},
                         render::Color::FromHex(0x000000), nullptr);
  render::StaticDisplayList<256> current;
  render::StaticDisplayList<256> history;
  render::Compositor compositor(display, rasterizer,
                                {.mode = render::RenderMode::kDirectBuffer,
                                 .primary_surface = surface,
                                 .prev_cmd_storage = history.List().MutableData(),
                                 .prev_cmd_capacity = history.List().Capacity()});
  const int status = RunFrames(app, display, input, compositor, current.List(), options.frames);
  app.Shutdown();
  return display.Close() ? status : 1;
}

}
}

int main(int argc, char** argv) {
  mcui::examples::Options options;
  if (!mcui::examples::ParseOptions(argc, argv, options)) {
    mcui::examples::PrintUsage(stderr, argv[0]);
    return 1;
  }
  if (options.help) {
    mcui::examples::PrintUsage(stdout, argv[0]);
    return 0;
  }
  if (!mcui::examples::InstallSignalHandlers()) {
    std::perror("Could not install signal handlers");
    return 1;
  }
  return mcui::examples::Run(options);
}
