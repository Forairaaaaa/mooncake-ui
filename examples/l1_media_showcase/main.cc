#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "../shared/media_ttf.h"
#include "gallery_assets.h"
#include "headless_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/codecs.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace {

using mcui::backend::HeadlessBackend;
using namespace mcui::render;
using namespace mcui::examples;

constexpr Rect kScreen{0, 0, 320, 240};
constexpr Rect kTextArea{16, 64, 156, 28};
constexpr Rect kGalleryCards[] = {{16, 108, 92, 116}, {114, 108, 92, 116}, {212, 108, 92, 116}};
constexpr int16_t kImageWidth = 72;
constexpr int16_t kImageHeight = 64;
constexpr int16_t kStripHeight = 16;
constexpr Color kBackground = Color::FromHex(0x101010);
constexpr Color kPanel = Color::FromHex(0x181818);
constexpr Color kBorder = Color::FromHex(0x282828);
constexpr Color kTitle = Color::FromHex(0xe8e8e8);
constexpr Color kSecondary = Color::FromHex(0xa0a0a0);

class Media {
 public:
  bool Load() {
    if (!font_.Init(kMediaFont, sizeof(kMediaFont), 1)) {
      return false;
    }
    alignas(std::max_align_t) uint8_t scratch[52 * 1024];
    const CodecScratch work{scratch, sizeof(scratch)};
    if (DecodeQoiToSurface(kDuskQoi, sizeof(kDuskQoi), Image(0)) != CodecStatus::kOk ||
        DecodePngToSurface(kTidePng, sizeof(kTidePng), Image(1), work) != CodecStatus::kOk ||
        DecodeJpegToSurface(kDunesJpeg, sizeof(kDunesJpeg), Image(2), work, JpegScale::kHalf) !=
            CodecStatus::kOk) {
      return false;
    }
#if defined(MCUI_RENDER_VECTOR)
    PathBuilder builder(verbs_.data(), verbs_.size(), points_.data(), points_.size());
    if (!font_.BuildGlyphPath('A', 106, builder, {234, 85})) {
      return false;
    }
    letter_ = builder.View();
#endif
    return true;
  }

  bool Record(DisplayList& list, bool type_changed, bool rotated) {
    list.Clear();
    Canvas canvas(list, kScreen);
    bool ok = canvas.Clear(1, kBackground);
    ok &= canvas.TextTtf(2, {16, 17}, "Media lab", font_, 26, kTitle);
    ok &= canvas.TextTtf(3, {16, 45}, "Runtime type & imagery", font_, 12, kSecondary);
    ok &= canvas.TextTtf(4, {16, 66}, type_changed ? "20 px \xc2\xb7 AV" : "18 px \xc2\xb7 AV",
                         font_, type_changed ? 20 : 18, kTitle);
    ok &= canvas.FillRect(5, {16, 98, 288, 1}, kBorder);
#if defined(MCUI_RENDER_VECTOR)
    ok &= canvas.FillPath(6, letter_, Paint::Linear(&gradient_));
#endif
    constexpr const char* kFormats[] = {"QOI", "PNG", "JPEG"};
    constexpr const char* kDescriptions[] = {"Dusk / Alpha", "Tide / Alpha",
                                             "Dunes / \xc2\xbd scale"};
    for (int i = 0; i < 3; ++i) {
      const Rect card = kGalleryCards[i];
      const uint32_t id = 10 + i * 4;
      const auto left = static_cast<int16_t>(card.x + 10);
      ok &= canvas.RoundRect(id, card, 10, kPanel, 1, kBorder);
      if (i == 0) {
        const auto shift = Matrix2D::Translate(left + kImageWidth / 2, 150);
        const auto pivot = Matrix2D::Translate(-kImageWidth / 2, -kImageHeight / 2);
        const auto transform = Matrix2D::Multiply(
            shift, Matrix2D::Multiply(Matrix2D::Rotate(rotated ? -0.115f : 0.0f), pivot));
        ok &= canvas.BlitTransform(id + 1, SurfaceView::FromSurface(Image(i)), transform);
      } else {
        ok &= canvas.BlitSurface(id + 1, SurfaceView::FromSurface(Image(i)), {left, 118});
      }
      ok &= canvas.TextTtf(id + 2, {left, 189}, kFormats[i], font_, 18, kTitle);
      ok &= canvas.TextTtf(id + 3, {left, 206}, kDescriptions[i], font_, 12, kSecondary);
    }
    return ok;
  }

 private:
  Surface Image(int i) {
    return Surface::FromArgb8888(images_[i].data(), kImageWidth, kImageHeight, kImageWidth);
  }

  TtfFont font_;
  std::array<uint32_t, kImageWidth * kImageHeight> images_[3]{};
#if defined(MCUI_RENDER_VECTOR)
  std::array<PathVerb, 128> verbs_{};
  std::array<PointF, 128> points_{};
  PathView letter_{};
  LinearGradient gradient_{
      .p0 = {239, 26},
      .p1 = {281, 85},
      .stops = {{0.0f, Color::FromHex(0xfad4a6)}, {1.0f, Color::FromHex(0xd78377)}},
      .stop_count = 2};
#endif
};

struct Renderer {
  DrawCmd history[32]{};
  TtfGlyphSlot slots[80]{};
  uint8_t atlas[80 * 30 * 32]{};
  alignas(std::max_align_t) uint8_t scratch[24 * 1024];
#if defined(MCUI_RENDER_VECTOR)
  alignas(std::max_align_t) uint8_t vector_scratch[48 * 1024];
#endif
  TtfGlyphCache cache{slots, std::size(slots), atlas, sizeof(atlas), 30, 32};
  SoftwareRasterizer rasterizer;
  HeadlessBackend backend{{.width = kScreen.width, .height = kScreen.height}};

  Renderer() {
    rasterizer.SetTtfCache(&cache, {scratch, sizeof(scratch)});
#if defined(MCUI_RENDER_VECTOR)
    rasterizer.SetVectorScratch({vector_scratch, sizeof(vector_scratch)});
#endif
  }

  CompositorConfig Config(RenderMode mode, const Surface& target, const Surface& secondary = {}) {
    return {.mode = mode,
            .primary_surface = target,
            .secondary_surface = secondary,
            .prev_cmd_storage = history,
            .prev_cmd_capacity = std::size(history),
            .clear_color = kBackground};
  }
};

bool VerifyFrame(const FrameStats& stats, const HeadlessBackend& backend, int index) {
  if (index == 0) {
    return stats.status == RenderStatus::kOk && stats.full_frame &&
           stats.dirty_pixels == kScreen.Area();
  }
  if (index == 3) {
    return stats.status == RenderStatus::kIdle && stats.dirty_pixels == 0;
  }
  if (stats.status != RenderStatus::kOk || stats.full_frame || stats.dirty_pixels == 0) {
    return false;
  }
  const Rect area = index == 1 ? kTextArea : kGalleryCards[0];
  const auto* rects = backend.LastFrameDirtyRects();
  for (std::size_t i = 0; i < backend.LastFrameDirtyRectCount(); ++i) {
    if (!area.Contains(rects[i])) {
      return false;
    }
  }
  return true;
}

bool SaveFrame(const Renderer& result, const FrameStats& stats, bool equal, int index,
               const std::filesystem::path& dir) {
  const auto base = (dir / ("frame_0" + std::to_string(index + 1))).string();
  auto json = result.backend.ExportStatsJson(stats);
  json.pop_back();
  const bool idle = stats.status == RenderStatus::kIdle;
  if (idle) {
    json.erase(json.find("\"dirty_rects\":"));
    json += "\"dirty_rects\":[]";
  }
  std::ofstream out(base + ".json");
  const auto peak = idle ? 0 : result.rasterizer.LastTtfScratchPeakBytes();
  out << json << ",\"status\":\"" << (idle ? "idle" : "ok") << "\""
      << ",\"ttf_scratch_peak_bytes\":" << peak
      << ",\"ttf_used_slots\":" << result.cache.UsedSlots()
      << ",\"direct_strip_equal\":" << (equal ? "true" : "false") << "}\n";
  const std::string overlay = base + "_dirty.png";
  const bool overlay_saved = stats.dirty_pixels != 0
                                 ? result.backend.SaveDirtyOverlayPng(overlay.c_str())
                                 : result.backend.SavePng(overlay.c_str());
  return out && overlay_saved && result.backend.SavePng((base + ".png").c_str());
}

}

int main(int argc, char** argv) {
  const std::filesystem::path dir = argc > 1 ? argv[1] : ".";
  std::error_code error;
  std::filesystem::create_directories(dir, error);
  Media media;
  if (error || !media.Load()) {
    std::cerr << "Could not prepare media assets or output directory.\n";
    return 1;
  }

  Renderer direct, strip;
  std::array<uint16_t, kScreen.Area()> direct_pixels{};
  uint16_t strip_pixels[2][kScreen.width * kStripHeight]{};
  const auto surface = [](uint16_t* pixels, int16_t height) {
    return Surface{pixels, kScreen.width, height, kScreen.width};
  };
  Compositor direct_comp(
      direct.backend, direct.rasterizer,
      direct.Config(RenderMode::kDirectBuffer, surface(direct_pixels.data(), kScreen.height)));
  Compositor strip_comp(
      strip.backend, strip.rasterizer,
      strip.Config(RenderMode::kPartialStrip, surface(strip_pixels[0], kStripHeight),
                   surface(strip_pixels[1], kStripHeight)));

  DrawCmd commands[32]{};
  DisplayList list(commands, std::size(commands));
  for (int frame = 0; frame < 4; ++frame) {
    if (!media.Record(list, frame >= 1, frame >= 2)) {
      std::cerr << "Could not record frame " << frame + 1 << '\n';
      return 1;
    }
    const auto direct_stats = direct_comp.RenderFrame(list);
    const auto strip_stats = strip_comp.RenderFrame(list);
    const bool equal =
        std::equal(direct.backend.Framebuffer(), direct.backend.Framebuffer() + kScreen.Area(),
                   strip.backend.Framebuffer());
    if (!equal || !VerifyFrame(direct_stats, direct.backend, frame) ||
        !VerifyFrame(strip_stats, strip.backend, frame) ||
        !SaveFrame(strip, strip_stats, equal, frame, dir)) {
      std::cerr << "Frame " << frame + 1 << " failed: status "
                << static_cast<int>(strip_stats.status) << ", dirty pixels "
                << strip_stats.dirty_pixels << ", equal " << equal << '\n';
      return 1;
    }
  }
  return 0;
}
