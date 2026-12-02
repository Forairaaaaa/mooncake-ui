#include <algorithm>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <limits>
#include <string_view>

#include <poll.h>
#include <sys/signalfd.h>
#include <unistd.h>

#include "common/example_app.h"
#include "drm_backend.h"
#include "evdev_input.h"
#include "mooncake_ui/render/owned_surface.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"

namespace mcui::examples {
namespace {

using Clock = std::chrono::steady_clock;
constexpr auto kFrameInterval = std::chrono::milliseconds(16);
constexpr std::size_t kCommandCapacity = 256;

struct Options {
  const char* device = nullptr;
  const char* input = nullptr;
  uint32_t connector_id = 0;
  uint32_t frames = 0;
};

void PrintUsage(FILE* stream, const char* program) {
  std::fprintf(stream, "Usage: %s [--device /dev/dri/cardN] [--connector ID] "
                       "[--input /dev/input/eventN] [--frames N]\n", program);
}

bool ParseOptions(int argc, char** argv, Options& options) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view option = argv[i];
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
    } else if (option == "--frames" || option == "--connector") {
      auto& number = option == "--frames" ? options.frames : options.connector_id;
      const char* end = value.data() + value.size();
      const auto result = std::from_chars(value.data(), end, number);
      if (result.ec != std::errc{} || result.ptr != end || number == 0) {
        return false;
      }
    } else {
      return false;
    }
  }
  return true;
}

uint32_t Milliseconds(Clock::duration elapsed) {
  return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed)
                                   .count());
}

uint32_t Microseconds(Clock::duration elapsed) {
  return static_cast<uint32_t>(std::clamp<int64_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count(), 0,
      std::numeric_limits<uint32_t>::max()));
}

int RunFrames(IExampleApp& app, DrmBackend& backend, EvdevInput& input,
              render::Compositor& compositor, render::DisplayList& list, int signal_fd,
              uint32_t max_frames) {
  const auto caps = backend.Caps();
  auto last = Clock::now();
  for (uint32_t frame = 0; max_frames == 0 || frame < max_frames; ++frame) {
    const bool redraw = frame == 0 || app.NeedsRedraw();
    int timeout = -1;
    if (frame == 0) {
      timeout = 0;
    } else if (redraw || max_frames != 0) {
      const auto delay = std::chrono::ceil<std::chrono::milliseconds>(
          last + kFrameInterval - Clock::now()).count();
      timeout = static_cast<int>(std::max<int64_t>(0, delay));
    }
    pollfd events[] = {{signal_fd, POLLIN, 0}, {input.fd(), POLLIN, 0}};
    int ready;
    do {
      ready = poll(events, 2, timeout);
    } while (ready < 0 && errno == EINTR);
    if (ready < 0) {
      std::perror("Wait for input");
      return 1;
    }
    if ((events[0].revents & POLLIN) != 0) {
      return 0;
    }
    if ((events[1].revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
      std::fputs("The evdev input device is no longer available.\n", stderr);
      return 1;
    }

    const auto now = Clock::now();
    const uint32_t now_ms = Milliseconds(now.time_since_epoch());
    app.Update(Milliseconds(now - last), now_ms);
    last = now;
    bool new_input = false;
    if ((events[1].revents & POLLIN) != 0 && !input.Read(app, now_ms, new_input)) {
      return 1;
    }
    if (redraw || new_input || app.NeedsRedraw()) {
      const auto start = Clock::now();
      render::Canvas canvas(list, {0, 0, caps.width, caps.height});
      app.Render(canvas);
      const auto stats = compositor.RenderFrameSwap(list);
      const uint32_t frame_us = Microseconds(Clock::now() - start);
      if (!backend.ok() || (stats.status != render::RenderStatus::kOk &&
                            stats.status != render::RenderStatus::kIdle)) {
        std::fprintf(stderr, "Display frame failed (render status %u).\n",
                     static_cast<unsigned>(stats.status));
        return 1;
      }
      const uint32_t present_us =
          stats.status == render::RenderStatus::kOk ? Microseconds(backend.present_time()) : 0;
      app.OnFrameComplete({stats, frame_us - present_us, present_us, frame_us});
    }
  }
  return 0;
}

int Run(const Options& options, int signal_fd) {
  DrmBackend backend;
  if (!backend.Open(options.device, options.connector_id)) {
    return 1;
  }
  const auto caps = backend.Caps();
  EvdevInput input;
  if (!input.Open(options.input, caps)) {
    return 1;
  }

  render::StdHeapAllocator allocator;
  render::OwnedSurface framebuffer;
  if (framebuffer.Create(allocator, caps.width, caps.height, caps.format) !=
      render::RenderStatus::kOk) {
    std::fputs("Could not allocate the RGB565 shadow framebuffer.\n", stderr);
    return 1;
  }
  IExampleApp& app = GetExampleApp();
  if (!app.Init({caps, &allocator})) {
    std::fputs("Could not initialize the example app.\n", stderr);
    return 1;
  }

  int result = 1;
  if (backend.Start(framebuffer.MutableSurface())) {
    render::SoftwareRasterizer rasterizer;
    render::StaticDisplayList<kCommandCapacity> current;
    render::DrawCmd history[kCommandCapacity];
    int32_t history_index[render::DisplayList::RecommendedIndexCapacity(kCommandCapacity)];
    render::Compositor compositor(backend, rasterizer,
                                  {.primary_surface = framebuffer.MutableSurface(),
                                   .prev_cmd_storage = history,
                                   .prev_cmd_capacity = std::size(history),
                                   .prev_cmd_index_slots = history_index,
                                   .prev_cmd_index_capacity = std::size(history_index)});
    result = RunFrames(app, backend, input, compositor, current.List(), signal_fd, options.frames);
  }
  app.Shutdown();
  return backend.Restore() ? result : 1;
}

}

int RunLinuxDrm(int argc, char** argv) {
  if (argc == 2 && std::string_view(argv[1]) == "--help") {
    PrintUsage(stdout, argv[0]);
    return 0;
  }
  Options options;
  if (!ParseOptions(argc, argv, options)) {
    PrintUsage(stderr, argv[0]);
    return 1;
  }
  sigset_t signals;
  sigemptyset(&signals);
  sigaddset(&signals, SIGINT);
  sigaddset(&signals, SIGTERM);
  if (sigprocmask(SIG_BLOCK, &signals, nullptr) != 0) {
    std::perror("Block termination signals");
    return 1;
  }
  const int signal_fd = signalfd(-1, &signals, SFD_CLOEXEC);
  if (signal_fd < 0) {
    std::perror("Create signal fd");
    return 1;
  }
  const int result = Run(options, signal_fd);
  close(signal_fd);
  return result;
}

}

int main(int argc, char** argv) {
  return mcui::examples::RunLinuxDrm(argc, argv);
}
