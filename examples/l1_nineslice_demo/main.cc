#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "../shared/studio_fonts.h"
#include "headless_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/draw_id.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/owned_surface.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"

namespace {

using mcui::backend::HeadlessBackend;
using namespace mcui::render;

constexpr Rect kScreen{0, 0, 320, 240};
constexpr Rect kTexture{0, 0, 24, 24};
constexpr NineSliceInsets kInsets{8, 8, 8, 8};
constexpr Rect kStage{16, 56, 288, 140};
constexpr Color kBackground = Color::FromHex(0x101010);
constexpr Color kPrimary = Color::FromHex(0xe8e8e8);
constexpr Color kSecondary = Color::FromHex(0xa0a0a0);
constexpr int16_t kStripHeight = 16;
constexpr std::size_t kCommands = 24;
constexpr Rect kPanels[]{{88, 102, 144, 48}, {24, 86, 272, 80}, {156, 122, 8, 8}, {156, 122, 8, 8}};

bool MakeTexture(OwnedSurface& texture, IAllocator& allocator, SoftwareRasterizer& rasterizer) {
  DrawCmd commands[1]{};
  DisplayList list(commands, 1);
  Canvas canvas(list, kTexture);
  return texture.Create(allocator, kTexture.width, kTexture.height, PixelFormat::kArgb8888) ==
             RenderStatus::kOk &&
         canvas.RoundRect(1, kTexture, 8, Color::FromHex(0x85b0b4, 144), 1,
                          Color::FromHex(0xc2e4df, 236)) &&
         texture.RenderTo(rasterizer, list) == RenderStatus::kOk;
}

bool RecordScene(Canvas& canvas, const OwnedSurface& texture, const Rect& panel,
                 const char* dimensions, const SurfaceView* reference = nullptr) {
  DrawIdGen ids;
  const DrawIdScopeGuard scene(ids, "nine-slice-demo");
  if (!canvas.Text(ids.Id("title"), {16, 19}, "Nine-slice", kStudioTitleFont, kPrimary) ||
      !canvas.Text(ids.Id("sampler"), {16, 38}, "Bilinear sampling", kStudioCaptionFont,
                   kSecondary) ||
      !canvas.Text(ids.Id("insets"), {248, 38}, "8 px insets", kStudioCaptionFont, kSecondary) ||
      !canvas.FillRect(ids.Id("stage"), kStage, Color::FromHex(0x181818)) ||
      !canvas.FillRect(ids.Id("stage-middle"), {96, 56, 128, 140}, Color::FromHex(0x282828)) ||
      !canvas.FillRect(ids.Id("stage-right"), {224, 56, 80, 140}, Color::FromHex(0x202020)) ||
      !canvas.Text(ids.Id("size"), {16, 211}, dimensions, kStudioBodyFont, kPrimary) ||
      !canvas.Text(ids.Id("source"), {196, 212}, "24 x 24 source", kStudioCaptionFont,
                   kSecondary) ||
      !canvas.BlitSurface(ids.Id("source-image"), texture.View(), {280, 204}, texture.Version())) {
    return false;
  }
  const uint32_t panel_id = ids.Id("translucent-panel");
  return reference == nullptr
             ? canvas.BlitNineSlice(panel_id, texture.View(), kTexture, kInsets, panel,
                                    SampleMode::kBilinear, texture.Version())
             : canvas.BlitSurface(panel_id, *reference, {panel.x, panel.y});
}

struct SampleAxis {
  int lower;
  int upper;
  float weight;
};

SampleAxis ReferenceAxis(int index, int dst_length) {
  const int corner = std::min(8, dst_length / 2);
  const int first = index < corner ? 0 : index >= dst_length - corner ? 16 : 8;
  const int start = first == 0 ? 0 : first == 8 ? corner : dst_length - corner;
  const int length = first == 8 ? dst_length - 2 * corner : corner;
  const float local = std::clamp((index - start + 0.5f) * 8.0f / length - 0.5f, 0.0f, 7.0f);
  const int lower = static_cast<int>(local);
  return {first + lower, first + std::min(7, lower + 1), local - lower};
}

// The reference selects a single source cell per output pixel without recording any slice blits.
SurfaceView BuildReference(const SurfaceView& src, const Rect& panel, uint32_t* output) {
  for (int y = 0; y < panel.height; ++y) {
    const SampleAxis rows = ReferenceAxis(y, panel.height);
    const auto* upper = reinterpret_cast<const uint32_t*>(src.RowBytes(rows.lower));
    const auto* lower = reinterpret_cast<const uint32_t*>(src.RowBytes(rows.upper));
    for (int x = 0; x < panel.width; ++x) {
      const SampleAxis cols = ReferenceAxis(x, panel.width);
      uint32_t pixel = 0;
      for (int shift = 0; shift < 32; shift += 8) {
        const auto channel = [shift](uint32_t value) {
          return static_cast<float>((value >> shift) & 0xff);
        };
        const float top =
            std::lerp(channel(upper[cols.lower]), channel(upper[cols.upper]), cols.weight);
        const float bottom =
            std::lerp(channel(lower[cols.lower]), channel(lower[cols.upper]), cols.weight);
        pixel |= static_cast<uint32_t>(std::lerp(top, bottom, rows.weight) + 0.5f) << shift;
      }
      output[y * panel.width + x] = pixel;
    }
  }
  return SurfaceView::FromArgb8888(output, panel.width, panel.height, panel.width);
}

bool SaveFrame(const std::filesystem::path& dir, std::size_t index, const HeadlessBackend& direct,
               const HeadlessBackend& strip, const HeadlessBackend& empty, FrameStats direct_stats,
               FrameStats strip_stats, std::size_t arena_peak, std::size_t compared_bytes) {
  const auto stem = dir / ("frame_" + std::to_string(index + 1));
  const std::string png = stem.string() + ".png";
  const std::string overlay = stem.string() + "_dirty.png";
  const bool idle = direct_stats.status == RenderStatus::kIdle;
  if (!direct.SavePng(png.c_str()) ||
      !(idle ? direct.SavePng(overlay.c_str()) : direct.SaveDirtyOverlayPng(overlay.c_str()))) {
    return false;
  }
  std::ofstream report(stem.string() + ".json");
  report << "{\"status\":\"" << (idle ? "kIdle" : "kOk") << "\",\"reference_match\":true"
         << ",\"compared_bytes\":" << compared_bytes << ",\"arena_peak_bytes\":" << arena_peak
         << ",\"direct\":" << (idle ? empty : direct).ExportStatsJson(direct_stats)
         << ",\"strip\":" << (idle ? empty : strip).ExportStatsJson(strip_stats) << "}\n";
  return static_cast<bool>(report.flush());
}

bool RunDemo(const std::filesystem::path& dir) {
  const DisplayCaps caps{.width = kScreen.width, .height = kScreen.height};
  using Frame = std::array<uint16_t, kScreen.Area()>;
  Frame pixels{}, expected{};
  std::array<uint32_t, kPanels[1].Area()> reference_panel{};
  uint16_t first[kScreen.width * kStripHeight]{}, second[kScreen.width * kStripHeight]{};
  DrawCmd direct_history[kCommands]{}, strip_history[kCommands]{}, reference_commands[kCommands]{};
  SoftwareRasterizer rasterizer;
  HeadlessBackend direct_backend(caps), strip_backend(caps), empty_backend(caps);
  Compositor direct(direct_backend, rasterizer,
                    {.primary_surface = {pixels.data(), caps.width, caps.height, caps.width},
                     .prev_cmd_storage = direct_history,
                     .prev_cmd_capacity = kCommands,
                     .clear_color = kBackground});
  Compositor strip(strip_backend, rasterizer,
                   {.mode = RenderMode::kPartialStrip,
                    .primary_surface = {first, caps.width, kStripHeight, caps.width},
                    .secondary_surface = {second, caps.width, kStripHeight, caps.width},
                    .prev_cmd_storage = strip_history,
                    .prev_cmd_capacity = kCommands,
                    .clear_color = kBackground});
  const Surface reference_surface{expected.data(), caps.width, caps.height, caps.width};
  StdHeapAllocator allocator;
  OwnedSurface texture;
  FrameArena arena;
  if (!MakeTexture(texture, allocator, rasterizer) ||
      arena.Init(allocator, sizeof(DrawCmd) * kCommands + 32) != RenderStatus::kOk) {
    return false;
  }

  for (std::size_t frame = 0; frame < std::size(kPanels); ++frame) {
    const Rect panel = kPanels[frame];
    char text[24];
    const int length = std::snprintf(text, sizeof(text), "%d x %d px", panel.width, panel.height);
    if (length < 0 || static_cast<std::size_t>(length) >= sizeof(text)) {
      return false;
    }
    DrawCmd* commands = arena.Alloc<DrawCmd>(kCommands);
    const char* dimensions = arena.CopyString(text, length);
    if (commands == nullptr || dimensions == nullptr) {
      return false;
    }
    DisplayList list(commands, kCommands);
    Canvas canvas(list, kScreen);
    if (!RecordScene(canvas, texture, panel, dimensions)) {
      return false;
    }
    const FrameStats direct_stats = direct.RenderFrame(list);
    const FrameStats strip_stats = strip.RenderFrame(list);
    const auto status = frame == 3 ? RenderStatus::kIdle : RenderStatus::kOk;
    const auto reference = BuildReference(texture.View(), panel, reference_panel.data());
    DisplayList reference_list(reference_commands, kCommands);
    Canvas reference_canvas(reference_list, kScreen);
    if (direct_stats.status != status || strip_stats.status != status ||
        !RecordScene(reference_canvas, texture, panel, dimensions, &reference) ||
        RenderToSurface(rasterizer, reference_surface, reference_list, kBackground) !=
            RenderStatus::kOk ||
        std::memcmp(expected.data(), direct_backend.Framebuffer(), sizeof(Frame)) != 0 ||
        std::memcmp(expected.data(), strip_backend.Framebuffer(), sizeof(Frame)) != 0) {
      std::cerr << "Frame " << frame + 1 << " differs from the full-frame reference.\n";
      return false;
    }
    if (!SaveFrame(dir, frame, direct_backend, strip_backend, empty_backend, direct_stats,
                   strip_stats, arena.PeakBytes(), sizeof(Frame))) {
      return false;
    }
    // The command storage stays borrowed through both compositors' final replay.
    arena.Reset();
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  const std::filesystem::path dir = argc > 1 ? argv[1] : ".";
  std::error_code error;
  std::filesystem::create_directories(dir, error);
  if (error || !RunDemo(dir)) {
    std::cerr << "Nine-slice demo failed.\n";
    return 1;
  }
  return 0;
}
