#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>

#include "headless_backend.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "showcase_page.h"

namespace {

using namespace mcui::core;
using namespace mcui::kit;
using namespace mcui::render;
using mcui::backend::HeadlessBackend;

using namespace mcui::examples::l3_widgets;

bool SaveFrame(const HeadlessBackend& backend, const FrameStats& frame, const ShowcasePage& page,
               const std::filesystem::path& directory, std::string_view name) {
  const auto& diagnostics = page.diagnostics();
  const auto& preset = page.preset();
  const auto& level = page.level();
  const auto stem = std::string(name);
  const bool idle = frame.status == RenderStatus::kIdle;
  auto stats = backend.ExportStatsJson(frame);
  if (idle) {
    const auto begin = stats.find('[', stats.find("\"dirty_rects\"")) + 1;
    stats.erase(begin, stats.find(']', begin) - begin);
  }
  std::ofstream json(directory / (stem + ".json"));
  json << "{\"frame\":" << stats << ",\"dropped_cmds\":" << diagnostics.dropped_cmds
       << ",\"dropped_hits\":" << diagnostics.dropped_hits
       << ",\"dropped_slots\":" << diagnostics.dropped_slots << ",\"selected\":" << preset.selected
       << ",\"visual_index\":" << preset.visual_index << ",\"dragging\":" << preset.dragging
       << ",\"focused\":" << preset.focused << ",\"number_animating\":" << level.animating << "}\n";
  json.close();
  return json && diagnostics.dropped_cmds == 0 && diagnostics.dropped_hits == 0 &&
         diagnostics.dropped_slots == 0 &&
         (frame.status == RenderStatus::kIdle || frame.status == RenderStatus::kOk) &&
         backend.SavePng((directory / (stem + ".png")).c_str()) &&
         (idle ? backend.SavePng((directory / (stem + "_dirty.png")).c_str())
               : backend.SaveDirtyOverlayPng((directory / (stem + "_dirty.png")).c_str()));
}

bool Run(Theme theme, const std::filesystem::path& directory) {
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error) {
    return false;
  }
  HeadlessBackend backend({.width = kScreen.width, .height = kScreen.height});
  SoftwareRasterizer rasterizer;
  std::array<uint16_t, kScreen.Area()> pixels{};
  std::array<DrawCmd, 64> previous{};
  std::array<DrawCmd, 64> current{};
  Compositor compositor(
      backend, rasterizer,
      {.primary_surface = {pixels.data(), kScreen.width, kScreen.height, kScreen.width},
       .prev_cmd_storage = previous.data(),
       .prev_cmd_capacity = previous.size()});
  DisplayList list(current.data(), current.size());
  ShowcasePage showcase(theme);
  const auto render = [&](uint32_t dt_ms, const GestureEvent* event = nullptr) {
    showcase.Draw(list, dt_ms, event);
    return compositor.RenderFrame(list);
  };
  const auto save = [&](const FrameStats& frame, std::string_view name) {
    return SaveFrame(backend, frame, showcase, directory, name);
  };

  if (!save(render(0), "initial") || !showcase.FocusPreset() || !save(render(0), "focused") ||
      !showcase.preset().focused) {
    return false;
  }
  const Point center = showcase.PresetCenter();
  const Point moved{center.x, static_cast<int16_t>(center.y - 16)};
  const GestureEvent drag{
      .type = GestureType::kDragStart, .start_pos = center, .pos = moved, .delta = {0, -16}};
  if (!save(render(0, &drag), "roller-drag") || !showcase.preset().dragging) {
    return false;
  }
  const GestureEvent release{
      .type = GestureType::kDragEnd, .start_pos = center, .pos = moved, .elapsed_ms = 78};
  if (!save(render(16, &release), "roller-coast") || showcase.preset().dragging) {
    return false;
  }
  for (int i = 0; i < 100; ++i) {
    render(16);
  }
  showcase.SetGain(-9.9);
  if (!save(render(55), "number-roll") || !showcase.level().animating) {
    return false;
  }
  for (int i = 0; i < 240 && showcase.level().animating; ++i) {
    render(16);
  }
  const auto settled = render(16);
  if (settled.status != RenderStatus::kIdle || settled.dirty_pixels != 0 ||
      showcase.level().animating || !save(settled, "settled")) {
    return false;
  }
  showcase.SetPresetEnabled(false);
  return save(render(0), "disabled") && !showcase.preset().focused;
}

}

int main(int argc, char** argv) {
  const std::filesystem::path output = argc > 1 ? argv[1] : ".";
  if (!Run(DefaultDarkTheme(), output / "studio-dark") ||
      !Run(DefaultLightTheme(), output / "studio-light")) {
    std::cerr << "Widget showcase snapshot verification failed\n";
    return 1;
  }
}
