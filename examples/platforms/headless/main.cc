#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <limits>
#include <optional>
#include <string_view>
#include <system_error>

#include "common/example_app.h"
#include "headless_backend.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/owned_surface.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"

namespace mcui::examples {
namespace {

using backend::HeadlessBackend;
using render::Canvas;
using render::Compositor;
using render::DisplayCaps;
using render::DisplayList;
using render::PixelFormat;
using render::RenderMode;
using render::RenderStatus;
using render::Surface;
using Clock = std::chrono::steady_clock;

constexpr uint32_t kFrameMs = 16;
constexpr auto kClearColor = render::Color::FromHex(0x000000);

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
  int16_t strip_rows = 0;
  bool round = false;
  bool swapped = false;
  uint32_t frames = 670;
  bool verify_pixels = false;
  const char* png_path = nullptr;
  const char* dirty_png_path = nullptr;
  const char* json_path = nullptr;
};

struct Summary {
  uint32_t frames_executed = 0;
  uint32_t rendered_frames = 0;
  uint32_t idle_frames = 0;
  uint64_t pixel_mismatches = 0;
  uint64_t total_dirty_pixels = 0;
  uint64_t total_replayed_pixels = 0;
};

struct PixelReference {
  render::OwnedSurface surface;
  render::SoftwareRasterizer rasterizer;
};

struct RenderWorkspace {
#if MCUI_RENDER_EFFECTS
  render::FrameArena effects_storage;
  render::EffectsScratch effects;
#endif
#if MCUI_RENDER_VECTOR
  render::FrameArena vector_storage;
#endif
#if MCUI_RENDER_EFFECTS || MCUI_RENDER_VECTOR
  render::FrameArena frame_arena;
#endif

  bool Init(render::IAllocator& allocator, const DisplayCaps& caps,
            render::SoftwareRasterizer& rasterizer, PixelReference* reference) {
#if MCUI_RENDER_EFFECTS
    const std::size_t area = static_cast<std::size_t>(caps.width) * caps.height;
    const std::size_t planes = 2 * area * render::BytesPerPixel(caps.format);
    const std::size_t blur = render::StackBlurScratchBytes(caps.width, caps.height, 1, caps.format);
    const std::size_t capacity = planes + blur;
    if (effects_storage.Init(allocator, capacity) != RenderStatus::kOk) {
      return false;
    }
    effects = {effects_storage.AllocRaw(capacity), capacity};
#endif
#if MCUI_RENDER_VECTOR
    const std::size_t vector_capacity = 96 * 1024 + sizeof(float) * caps.width;
    if (vector_storage.Init(allocator, vector_capacity) != RenderStatus::kOk) {
      return false;
    }
    const render::VectorScratch scratch{vector_storage.AllocRaw(vector_capacity), vector_capacity};
    rasterizer.SetVectorScratch(scratch);
    if (reference != nullptr) {
      reference->rasterizer.SetVectorScratch(scratch);
    }
#else
    (void)rasterizer;
    (void)reference;
#endif
#if MCUI_RENDER_EFFECTS || MCUI_RENDER_VECTOR
    return frame_arena.Init(allocator, 32 * 1024) == RenderStatus::kOk;
#else
    (void)allocator;
    (void)caps;
    return true;
#endif
  }

  render::FrameArena* BeginRecord() {
#if MCUI_RENDER_EFFECTS || MCUI_RENDER_VECTOR
    // History retains command hashes. The mesh geometry is only needed until this frame renders.
    frame_arena.Reset();
    return &frame_arena;
#else
    return nullptr;
#endif
  }

  RenderStatus RenderReference(PixelReference& pixels, const Surface& target,
                               const DisplayList& list, const DisplayCaps& caps) const {
#if MCUI_RENDER_EFFECTS
    return render::RenderToSurface(pixels.rasterizer, target, list, kClearColor, true, caps.mask,
                                   effects);
#else
    return render::RenderToSurface(pixels.rasterizer, target, list, kClearColor, true, caps.mask);
#endif
  }
};

template <typename Integer>
bool ParseInteger(std::string_view value, Integer& parsed) {
  const char* end = value.data() + value.size();
  const auto result = std::from_chars(value.data(), end, parsed);
  return result.ec == std::errc{} && result.ptr == end;
}

bool ParseOptions(int argc, char** argv, Options& options) {
  std::optional<int64_t> strip_rows;
  for (int i = 1; i < argc; ++i) {
    const std::string_view name = argv[i];
    if (name == "--round") {
      options.round = true;
      continue;
    }
    if (name == "--swapped") {
      options.swapped = true;
      continue;
    }
    if (name == "--verify-pixels") {
      options.verify_pixels = true;
      continue;
    }
    if (++i == argc) {
      return false;
    }
    const std::string_view value = argv[i];
    if (name == "--width" || name == "--height") {
      int64_t size = 0;
      if (!ParseInteger(value, size)) {
        return false;
      }
      (name == "--width" ? options.width : options.height) =
          static_cast<int16_t>(std::clamp<int64_t>(size, 64, 1920));
    } else if (name == "--strip-rows") {
      if (!ParseInteger(value, strip_rows.emplace())) {
        return false;
      }
    } else if (name == "--frames") {
      if (!ParseInteger(value, options.frames) || options.frames == 0) {
        return false;
      }
    } else if (name == "--save-png" || name == "--save-dirty-png" || name == "--json") {
      if (value.empty() || value.starts_with("--")) {
        return false;
      }
      if (name == "--save-png") {
        options.png_path = argv[i];
      } else if (name == "--save-dirty-png") {
        options.dirty_png_path = argv[i];
      } else {
        options.json_path = argv[i];
      }
    } else {
      return false;
    }
  }
  if (strip_rows) {
    if (*strip_rows < 1 || *strip_rows > options.height) {
      return false;
    }
    options.strip_rows = static_cast<int16_t>(*strip_rows);
  }
  return true;
}

uint32_t Microseconds(Clock::duration duration) {
  const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
  return static_cast<uint32_t>(
      std::clamp<int64_t>(elapsed, 0, std::numeric_limits<uint32_t>::max()));
}

void ComparePixels(const HeadlessBackend& backend, const Surface& reference, uint32_t frame,
                   uint64_t& mismatches) {
  const uint16_t* actual_pixels = backend.Framebuffer();
  for (int16_t y = 0; y < reference.height; ++y) {
    const uint16_t* expected_row = reference.RowPtr(y);
    const uint16_t* actual_row = actual_pixels + static_cast<std::size_t>(y) * reference.width;
    for (int16_t x = 0; x < reference.width; ++x) {
      if (expected_row[x] == actual_row[x]) {
        continue;
      }
      if (mismatches++ == 0) {
        std::fprintf(stderr,
                     "Pixel mismatch at frame=%" PRIu32
                     ", x=%d, y=%d: "
                     "expected=0x%04x, actual=0x%04x\n",
                     frame, x, y, static_cast<unsigned>(expected_row[x]),
                     static_cast<unsigned>(actual_row[x]));
      }
    }
  }
}

bool RunFrames(IExampleApp& app, const HeadlessBackend& backend, Compositor& compositor,
               DisplayList& list, uint32_t frames, PixelReference* pixels,
               RenderWorkspace& workspace, Summary& summary) {
  const DisplayCaps caps = backend.Caps();
  const Surface reference = pixels == nullptr ? Surface{} : pixels->surface.MutableSurface();
  for (uint32_t frame = 0; frame < frames; ++frame) {
    app.Update(kFrameMs, frame * kFrameMs);
    ++summary.frames_executed;
    if (!app.NeedsRedraw()) {
      ++summary.idle_frames;
      continue;
    }

    auto start = Clock::now();
    Canvas canvas(list, {0, 0, caps.width, caps.height}, workspace.BeginRecord());
    app.Render(canvas);
    Clock::duration record_time{};
    if (pixels != nullptr) {
      record_time = Clock::now() - start;
      const auto status = workspace.RenderReference(*pixels, reference, list, caps);
      if (status != RenderStatus::kOk) {
        std::fprintf(stderr, "Reference render failed at frame=%" PRIu32 " (status %d).\n", frame,
                     static_cast<int>(status));
        return false;
      }
      start = Clock::now();
    }
    const auto stats = compositor.RenderFrameSwap(list);
    const uint32_t frame_us = Microseconds(record_time + (Clock::now() - start));
    if (stats.status != RenderStatus::kOk && stats.status != RenderStatus::kIdle) {
      std::fprintf(stderr, "Compositor render failed at frame=%" PRIu32 " (status %d).\n", frame,
                   static_cast<int>(stats.status));
      return false;
    }
    if (stats.status == RenderStatus::kIdle) {
      ++summary.idle_frames;
    } else {
      ++summary.rendered_frames;
    }
    summary.total_dirty_pixels += stats.dirty_pixels;
    summary.total_replayed_pixels += stats.replayed_pixels;
    if (pixels != nullptr) {
      ComparePixels(backend, reference, frame, summary.pixel_mismatches);
    }
    app.OnFrameComplete({stats, frame_us, 0, frame_us});
  }
  return true;
}

bool WriteJson(const Options& options, const char* app_name, const Summary& summary, bool passed) {
  std::ofstream output(options.json_path);
  if (output) {
    output << "{\n"
           << "  \"app\": \"" << app_name << "\",\n"
           << "  \"width\": " << options.width << ",\n"
           << "  \"height\": " << options.height << ",\n"
           << "  \"frames_executed\": " << summary.frames_executed << ",\n"
           << "  \"rendered_frames\": " << summary.rendered_frames << ",\n"
           << "  \"idle_frames\": " << summary.idle_frames << ",\n"
           << "  \"pixel_verify_enabled\": " << (options.verify_pixels ? "true" : "false") << ",\n"
           << "  \"pixel_mismatches\": " << summary.pixel_mismatches << ",\n"
           << "  \"status\": \"" << (passed ? "PASS" : "FAIL") << "\",\n"
           << "  \"format\": \"" << (options.swapped ? "rgb565_swapped" : "rgb565") << "\",\n"
           << "  \"mode\": \"" << (options.strip_rows > 0 ? "strip" : "direct") << "\",\n"
           << "  \"strip_rows\": " << options.strip_rows << ",\n"
           << "  \"total_dirty_pixels\": " << summary.total_dirty_pixels << ",\n"
           << "  \"total_replayed_pixels\": " << summary.total_replayed_pixels << ",\n"
           << "  \"round\": " << (options.round ? "true" : "false") << "\n"
           << "}\n";
    output.close();
    if (output) {
      return true;
    }
  }
  std::fprintf(stderr, "Could not write JSON to '%s'.\n", options.json_path);
  return false;
}

int Run(const Options& options) {
  const RoundScreenMask mask(options.width, options.height);
  const DisplayCaps caps{
      .width = options.width,
      .height = options.height,
      .format = options.swapped ? PixelFormat::kRgb565Swapped : PixelFormat::kRgb565,
      .mask = options.round ? &mask : nullptr};
  const bool strip = options.strip_rows > 0;
  const int16_t surface_height = strip ? options.strip_rows : caps.height;
  render::StdHeapAllocator allocator;
  render::OwnedSurface primary, secondary;
  if (primary.Create(allocator, caps.width, surface_height, caps.format) != RenderStatus::kOk ||
      (strip && secondary.Create(allocator, caps.width, surface_height, caps.format) !=
                    RenderStatus::kOk)) {
    std::fputs("Could not allocate the compositor surfaces.\n", stderr);
    return 1;
  }

  std::optional<PixelReference> pixels;
  if (options.verify_pixels) {
    if (pixels.emplace().surface.Create(allocator, caps.width, caps.height, caps.format) !=
        RenderStatus::kOk) {
      std::fputs("Could not allocate the reference framebuffer.\n", stderr);
      return 1;
    }
  }

  HeadlessBackend backend(caps);
  render::SoftwareRasterizer rasterizer;
  RenderWorkspace workspace;
  PixelReference* const reference = pixels ? &*pixels : nullptr;
  if (!workspace.Init(allocator, caps, rasterizer, reference)) {
    std::fputs("Could not allocate the render workspace.\n", stderr);
    return 1;
  }
  if (options.round) {
    const render::Rect bounds{0, 0, caps.width, caps.height};
    if (!strip) {
      rasterizer.FillRectRaw(primary.MutableSurface(), {}, bounds, kClearColor, nullptr);
    }
    if (pixels) {
      pixels->rasterizer.FillRectRaw(pixels->surface.MutableSurface(), {}, bounds, kClearColor,
                                    nullptr);
    }
  }
  render::StaticDisplayList<256> current;
  render::StaticDisplayList<256> history;
  std::array<int32_t, decltype(history)::kIndexCapacity> history_index;
  Compositor compositor(backend, rasterizer,
                        {.mode = strip ? RenderMode::kPartialStrip : RenderMode::kDirectBuffer,
                         .primary_surface = primary.MutableSurface(),
                         .secondary_surface = secondary.MutableSurface(),
                         .prev_cmd_storage = history.List().MutableData(),
                         .prev_cmd_capacity = history.List().Capacity(),
                         .clear_color = kClearColor,
#if MCUI_RENDER_EFFECTS
                         .effects_scratch = workspace.effects,
#endif
                         .prev_cmd_index_slots = history_index.data(),
                         .prev_cmd_index_capacity = history_index.size()});

  IExampleApp& app = GetExampleApp();
  if (!app.Init({caps, &allocator})) {
    std::fputs("Could not initialize the example app.\n", stderr);
    return 1;
  }
  Summary summary;
  const bool frames_ok = RunFrames(app, backend, compositor, current.List(), options.frames,
                                   reference, workspace, summary);
  app.Shutdown();

  bool passed = frames_ok && summary.pixel_mismatches == 0;
  const char* pixel_status = !options.verify_pixels ? "SKIPPED" : (passed ? "PASS" : "FAIL");
  if (options.png_path != nullptr && !backend.SavePng(options.png_path)) {
    std::fprintf(stderr, "Could not write PNG to '%s'.\n", options.png_path);
    passed = false;
  }
  if (options.dirty_png_path != nullptr && !backend.SaveDirtyOverlayPng(options.dirty_png_path)) {
    std::fprintf(stderr, "Could not write dirty overlay to '%s'.\n", options.dirty_png_path);
    passed = false;
  }
  const char* app_name = app.Name();
  if (options.json_path != nullptr && !WriteJson(options, app_name, summary, passed)) {
    passed = false;
  }
  std::printf("%s | %dx%d | frames=%" PRIu32 " rendered=%" PRIu32 " idle=%" PRIu32
              " | pixel_mismatches=%" PRIu64 " | PIXEL_VERIFY: %s | RESULT: %s\n",
              app_name, caps.width, caps.height, summary.frames_executed, summary.rendered_frames,
              summary.idle_frames, summary.pixel_mismatches, pixel_status,
              passed ? "PASS" : "FAIL");
  return passed ? 0 : 1;
}

}
}

int main(int argc, char** argv) {
  mcui::examples::Options options;
  if (!mcui::examples::ParseOptions(argc, argv, options)) {
    std::fprintf(stderr,
                 "Usage: %s [--width W] [--height H] [--frames N] [--round] [--swapped] "
                 "[--strip-rows N] [--verify-pixels] "
                 "[--save-png PATH] [--save-dirty-png PATH] [--json PATH]\n",
                 argv[0]);
    return 1;
  }
  return mcui::examples::Run(options);
}
