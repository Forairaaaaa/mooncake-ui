#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <string>

#include "headless_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace {

using mcui::backend::HeadlessBackend;
using namespace mcui::render;

constexpr Rect kScreen{0, 0, 240, 240};
constexpr Point kCenter{120, 120};
constexpr std::size_t kCommandCapacity = 64;

Point DialPoint(int radius, int angle) {
  const double radians = angle * (std::numbers::pi / 180);
  return {static_cast<int16_t>(kCenter.x + std::lround(radius * std::cos(radians))),
          static_cast<int16_t>(kCenter.y + std::lround(radius * std::sin(radians)))};
}

void DrawDial(DisplayList& list, int needle_angle, const char* reading) {
  list.Clear();
  Canvas canvas(list, kScreen);
  constexpr auto kCream = Color::FromHex(0xe6eee8);
  constexpr auto kMint = Color::FromHex(0x75e3b7);

  // Stable IDs allow the compositor to redraw just the changed needle and reading.
  canvas.Clear(1, Color::FromHex(0x101a20));
  canvas.RoundRect(2, {12, 12, 216, 216}, 22, Color::FromHex(0x18272e), 1,
                   Color::FromHex(0x35474e));
  canvas.Arc(3, kCenter, 83, 2, 1400, 4000, Color::FromHex(0x4d6469));
  canvas.Arc(4, kCenter, 83, 4, 3250, 4000, kMint);

  for (int i = 0; i <= 26; ++i) {
    const bool major = i % 5 == 0;
    const int angle = 140 + 10 * i;
    canvas.Line(10 + i, DialPoint(major ? 66 : 71, angle), DialPoint(77, angle), major ? 2 : 1,
                major ? kCream : Color::FromHex(0x72898b));
  }

  canvas.Text(40, {42, 149}, "0", 1, kCream);
  canvas.Text(41, {110, 49}, "50", 1, kCream);
  canvas.Text(42, {173, 149}, "100", 1, kCream);
  canvas.Text(43, {82, 191}, "OUTPUT  /  %", 1, kCream);
  canvas.RoundRect(44, {83, 151, 74, 33}, 8, Color::FromHex(0x0b171d), 1, Color::FromHex(0x35474e));
  canvas.Text(45, {94, 157}, reading, 3, kMint);
  canvas.Line(46, kCenter, DialPoint(64, needle_angle), 3, kMint);
  canvas.Arc(47, kCenter, 4, 9, 0, 3600, kCream);
}

bool SaveFrame(const HeadlessBackend& backend, const FrameStats& stats,
               const std::filesystem::path& dir, const char* name) {
  const auto png = dir / (std::string(name) + ".png");
  const auto overlay = dir / (std::string(name) + "_dirty.png");
  std::ofstream json(dir / (std::string(name) + ".json"));
  json << backend.ExportStatsJson(stats) << '\n';
  json.close();
  return json && backend.SavePng(png.c_str()) && backend.SaveDirtyOverlayPng(overlay.c_str());
}

}

int main(int argc, char** argv) {
  const std::filesystem::path dir = argc > 1 ? argv[1] : ".";
  std::error_code error;
  std::filesystem::create_directories(dir, error);
  if (error) {
    std::cerr << "Cannot create " << dir << '\n';
    return 1;
  }

  HeadlessBackend backend(
      {.width = kScreen.width, .height = kScreen.height, .align_x = 2, .align_y = 2});
  SoftwareRasterizer rasterizer;
  std::array<uint16_t, kScreen.Area()> pixels{};
  std::array<DrawCmd, kCommandCapacity> previous{};
  std::array<DrawCmd, kCommandCapacity> current{};
  Compositor compositor(
      backend, rasterizer,
      {.primary_surface = {pixels.data(), kScreen.width, kScreen.height, kScreen.width},
       .prev_cmd_storage = previous.data(),
       .prev_cmd_capacity = previous.size()});
  DisplayList list(current.data(), current.size());

  DrawDial(list, 332, "074");
  const FrameStats first = compositor.RenderFrame(list);
  const bool saved_first = SaveFrame(backend, first, dir, "frame_01");

  DrawDial(list, 346, "079");
  const FrameStats second = compositor.RenderFrame(list);
  const bool saved_second = SaveFrame(backend, second, dir, "frame_02");

  if (!saved_first || !saved_second || !first.full_frame || second.full_frame ||
      second.dirty_pixels == 0 || second.dirty_pixels >= first.dirty_pixels / 4) {
    std::cerr << "Dial rendering or output verification failed\n";
    return 1;
  }
  std::cout << backend.ExportStatsJson(second) << '\n';
  return 0;
}
