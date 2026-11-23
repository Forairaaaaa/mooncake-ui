#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>

#include "../shared/studio_fonts.h"
#include "headless_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/effects.h"
#include "mooncake_ui/render/owned_surface.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"
#include "mooncake_ui/render/text_layout.h"

namespace {

using mcui::backend::HeadlessBackend;
using namespace mcui::render;

constexpr Rect kScreen{0, 0, 320, 240};
constexpr Rect kLeft{16, 57, 132, 72};
constexpr Rect kRight{172, 57, 132, 72};
constexpr int16_t kRadius = 6;
constexpr int16_t kLocalWidth = kLeft.width + 2 * kRadius;
constexpr int16_t kLocalHeight = kLeft.height + 2 * kRadius;
constexpr Point kLocalOrigin{kLeft.x - kRadius, kLeft.y - kRadius};
constexpr int16_t kSampleWidth = 68;
constexpr int16_t kSampleHeight = 52;
constexpr int16_t kGlowSize = 48;
constexpr int16_t kStripHeight = 16;
constexpr int16_t kMaskWidth = 48;
constexpr int16_t kMaskHeight = 44;
constexpr Rect kShadowTile{238, 166, 72, 62};
constexpr Color kGlassText = Color::FromHex(0xe8e8e8);
constexpr Color kGlowStage = Color::FromHex(0x181818);

struct Palette {
  Color bg;
  Color surface;
  Color border;
  Color text;
  Color secondary;
  Color shadow_stage;
  Color shadow_card;
};

constexpr Palette kDark{
    Color::FromHex(0x101010), Color::FromHex(0x181818), Color::FromHex(0x282828),
    Color::FromHex(0xe8e8e8), Color::FromHex(0xa8a8a8), Color::FromHex(0x505050),
    Color::FromHex(0x282828),
};
constexpr Palette kLight{
    Color::FromHex(0xf0f0f0), Color::FromHex(0xf8f8f8), Color::FromHex(0xe0e0e0),
    Color::FromHex(0x181818), Color::FromHex(0x686868), Color::FromHex(0xe8e8e8),
    Color::FromHex(0xf8f8f8),
};
constexpr Color kBackplate = Color::FromHex(0x202028);
constexpr Color kTint = Color::FromHex(0x161b29, 78);
constexpr Color kHighlight = Color::FromHex(0xf0f4ff, 140);
constexpr Color kTransparent = Color::FromHex(0, 0);
constexpr StackBlurPassParams kBlur{.radius = kRadius, .tint = kTint, .noise_amplitude = 6,
                                    .noise_seed = 147};

Point Offset(Point p, Point origin) {
  return {static_cast<int16_t>(p.x - origin.x), static_cast<int16_t>(p.y - origin.y)};
}

Rect Offset(Rect rect, Point origin) {
  const Point p = Offset(Point{rect.x, rect.y}, origin);
  return {p.x, p.y, rect.width, rect.height};
}

bool Backdrop(Canvas& canvas, Point origin, bool moved) {
  constexpr Rect kStage{8, 49, 304, 88};
  constexpr Rect kBands[] = {{25, 49, 17, 88}, {43, 49, 10, 88}, {54, 49, 32, 88},
                             {90, 49, 6, 88},  {119, 49, 13, 88}, {134, 49, 24, 88},
                             {176, 49, 28, 88}, {206, 49, 9, 88}, {217, 49, 32, 88},
                             {250, 49, 12, 88}, {270, 49, 20, 88}, {295, 49, 6, 88}};
  constexpr uint32_t kBandColors[] = {0x246276, 0x79dbe3, 0x354678, 0x756aad, 0xe8a46e, 0x925b62,
                                      0x2c6975, 0x75cec9, 0x435283, 0x9885c2, 0xa56d62, 0xefac7a};
  bool ok = canvas.FillRect(10, Offset(kStage, origin), kBackplate);
  for (std::size_t i = 0; i < std::size(kBands); ++i) {
    ok &= canvas.FillRect(11 + i, Offset(kBands[i], origin), Color::FromHex(kBandColors[i]));
  }
  ok &= canvas.Arc(24, Offset(Point{89, 93}, origin), 30, 3, 0, 3600,
                   Color::FromHex(0xffe5bf, 210));
  ok &= canvas.Arc(25, Offset(Point{242, 93}, origin), 29, 3, 0, 3600,
                   Color::FromHex(0xd5f7ee, 205));
  ok &= canvas.FillRect(26, Offset({167, static_cast<int16_t>(moved ? 88 : 74), 4, 11}, origin),
                        Color::FromHex(0xffdd91));
  return ok;
}

SurfaceView Glow(std::array<uint32_t, kGlowSize * kGlowSize>& pixels, Color tint) {
  for (int y = 0; y < kGlowSize; ++y) {
    for (int x = 0; x < kGlowSize; ++x) {
      const int dx = 2 * x + 1 - kGlowSize;
      const int dy = 2 * y + 1 - kGlowSize;
      constexpr int kRange = kGlowSize * kGlowSize;
      const int falloff = std::max(0, kRange - dx * dx - dy * dy);
      tint.a = static_cast<uint8_t>(falloff * falloff * 168LL / (kRange * kRange));
      pixels[y * kGlowSize + x] = tint.ToPremulArgb8888();
    }
  }
  return SurfaceView::FromArgb8888(pixels.data(), kGlowSize, kGlowSize, kGlowSize);
}

class Showcase {
 public:
  explicit Showcase(const Palette& palette) : palette_(palette) {}
  bool Prepare(SoftwareRasterizer& rasterizer);
  bool Record(DisplayList& list, bool marker_moved, bool particles_moved) const;

 private:
  bool BuildLocalGlass(SoftwareRasterizer& rasterizer);
  bool BuildClippedTexture(SoftwareRasterizer& rasterizer);
  bool BuildShadow(SoftwareRasterizer& rasterizer);
  bool DrawShadow(Canvas& canvas) const;
  bool DrawGlass(Canvas& canvas) const;
  bool DrawBlendSamples(Canvas& canvas, bool moved) const;

  const Palette& palette_;
  StdHeapAllocator allocator_;
  OwnedSurface shadow_;
  std::array<uint8_t, kMaskWidth * kMaskHeight> moving_mask_{};
  AlphaMaskDesc masks_[2]{};
  std::array<uint16_t, kLocalWidth * kLocalHeight> local_{};
  std::array<uint32_t, kSampleWidth * kSampleHeight> sample_{};
  std::array<uint32_t, kGlowSize * kGlowSize> cool_glow_{};
  std::array<uint32_t, kGlowSize * kGlowSize> warm_glow_{};
  std::array<uint16_t, 16 * 28> swatch_{};
  SurfaceView glass_view_{};
  SurfaceView sample_view_{};
  SurfaceView cool_view_{};
  SurfaceView warm_view_{};
  SurfaceView swatch_view_{};
};

bool Showcase::Prepare(SoftwareRasterizer& rasterizer) {
  cool_view_ = Glow(cool_glow_, Color::FromHex(0x4ad8fc));
  warm_view_ = Glow(warm_glow_, Color::FromHex(0xff9868));
  swatch_.fill(Color::FromHex(0xe39972).ToRgb565());
  swatch_view_ = SurfaceView::FromRgb565(swatch_.data(), 16, 28, 16);
  const Rect stencil{0, 0, kMaskWidth, kMaskHeight};
  const Surface mask = Surface::FromAlpha8(moving_mask_.data(), stencil.width, stencil.height,
                                          stencil.width);
  DrawCmd storage[1]{};
  DisplayList list(storage, std::size(storage));
  Canvas canvas(list, stencil);
  const auto view = SurfaceView::FromSurface(mask);
  masks_[0] = {view, {86, 174}};
  masks_[1] = {view, {103, 174}};
  return canvas.RoundRect(1, stencil, 18, Color::FromHex(0xffffff)) &&
         RenderToSurface(rasterizer, mask, list) == RenderStatus::kOk &&
         BuildLocalGlass(rasterizer) && BuildClippedTexture(rasterizer) && BuildShadow(rasterizer);
}

bool Showcase::BuildLocalGlass(SoftwareRasterizer& rasterizer) {
  DrawCmd storage[20]{};
  DisplayList list(storage, std::size(storage));
  Canvas canvas(list, {0, 0, kLocalWidth, kLocalHeight});
  const Surface local{local_.data(), kLocalWidth, kLocalHeight, kLocalWidth};
  std::array<uint8_t, kLocalWidth * kLocalHeight * 3> scratch{};
  if (!Backdrop(canvas, kLocalOrigin, false) ||
      RenderToSurface(rasterizer, local, list, palette_.bg) != RenderStatus::kOk ||
      FilterStackBlur(local, kRadius, {scratch.data(), scratch.size()}) != RenderStatus::kOk) {
    return false;
  }
  const Surface center = local.SubSurface({kRadius, kRadius, kLeft.width, kLeft.height});
  list.Clear();
  Canvas tint(list, {0, 0, center.width, center.height});
  glass_view_ = SurfaceView::FromSurface(center);
  return tint.Clear(1, kTint) &&
         RenderToSurface(rasterizer, center, list, {}, false) == RenderStatus::kOk &&
         FilterNoiseOverlay(center, {kLeft.x, kLeft.y}, kBlur.noise_amplitude, kBlur.noise_seed) ==
             RenderStatus::kOk;
}

bool Showcase::BuildClippedTexture(SoftwareRasterizer& rasterizer) {
  constexpr Rect kArea{0, 0, kSampleWidth, kSampleHeight};
  std::array<uint8_t, kArea.Area()> mask{};
  const Surface mask_surface = Surface::FromAlpha8(mask.data(), kArea.width, kArea.height,
                                                 kArea.width);
  const Surface sample = Surface::FromArgb8888(sample_.data(), kArea.width, kArea.height,
                                              kArea.width);
  DrawCmd storage[8]{};
  DisplayList list(storage, std::size(storage));
  Canvas canvas(list, kArea);
  if (!canvas.RoundRect(1, kArea, 13, Color::FromHex(0xffffff)) ||
      RenderToSurface(rasterizer, mask_surface, list) != RenderStatus::kOk) {
    return false;
  }
  list.Clear();
  sample_view_ = SurfaceView::FromSurface(sample);
  return canvas.Clear(1, Color::FromHex(0x335a7b)) &&
         canvas.FillRect(2, {11, 0, 16, 52}, Color::FromHex(0x66c4ca)) &&
         canvas.FillRect(3, {44, 0, 24, 52}, Color::FromHex(0xca8e71)) &&
         canvas.Arc(4, {36, 26}, 19, 3, 0, 3600, Color::FromHex(0xffead0)) &&
         canvas.AlphaMaskTransform(5, SurfaceView::FromSurface(mask_surface), Matrix2D::Identity(),
                                   Color::FromHex(0xffffff), SampleMode::kNearest, 0,
                                   BlendMode::kDstIn) &&
         RenderToSurface(rasterizer, sample, list) == RenderStatus::kOk;
}

bool Showcase::DrawGlass(Canvas& canvas) const {
  bool ok = canvas.BlitTransform(30, glass_view_, Matrix2D::Translate(kLeft.x, kLeft.y),
                                 SampleMode::kBilinear);
  ok &= canvas.CustomPixelPass(31, kRight, EffectsPassStackBlur, &kBlur, kRadius);
  for (const Rect card : {kLeft, kRight}) {
    const uint32_t id = card.x == kLeft.x ? 32 : 38;
    ok &= canvas.FillRect(id, {static_cast<int16_t>(card.x + 1), 105,
                               static_cast<int16_t>(card.width - 2), 23},
                          Color::FromHex(0x181820, 219));
    ok &= canvas.RoundRect(id + 1, card, 0, kTransparent, 1, kHighlight);
    ok &= canvas.Text(id + 2, {static_cast<int16_t>(card.x + 8), 110},
                      id == 32 ? "Offscreen blur" : "Inline blur",
                      kStudioCaptionFont, kGlassText);
  }
  return ok;
}

bool Showcase::BuildShadow(SoftwareRasterizer& rasterizer) {
  constexpr int16_t kWidth = kShadowTile.width;
  constexpr int16_t kHeight = kShadowTile.height;
  std::array<uint32_t, kWidth * kHeight> source{};
  std::array<uint8_t, kWidth * kHeight * 2> scratch{};
  DrawCmd command{};
  DisplayList list(&command, 1);
  Canvas canvas(list, {0, 0, kWidth, kHeight});
  const Surface surface = Surface::FromArgb8888(source.data(), kWidth, kHeight, kWidth);
  constexpr DropShadowParams kShadow{.offset_x = -4, .offset_y = -4, .blur_radius = 5,
                                     .shadow_color = Color::FromHex(0, 134)};
  if (!canvas.RoundRect(1, {8, 12, 60, 44}, 8, palette_.shadow_card) ||
      RenderToSurface(rasterizer, surface, list) != RenderStatus::kOk ||
      shadow_.Create(allocator_, kWidth, kHeight, PixelFormat::kArgb8888,
                     MemoryDomain::kDefault) != RenderStatus::kOk ||
      FilterDropShadow(SurfaceView::FromSurface(surface), shadow_.MutableSurface(), kShadow,
                       {scratch.data(), scratch.size()}) != RenderStatus::kOk) {
    return false;
  }
  shadow_.MarkDirty();
  return true;
}

bool Showcase::DrawShadow(Canvas& canvas) const {
  constexpr char kCopy[] = "A soft lift\nup-left\nof the card.";
  constexpr Rect kCopyBox{250, 185, 54, 34};
  const TextLayoutOptions options{.max_width = kCopyBox.width, .max_lines = 2, .line_spacing = 3};
  DrawIdGen ids;
  TextLayoutResult layout;
  return canvas.RoundRect(60, kShadowTile, 6, palette_.shadow_stage) &&
         canvas.BlitSurface(61, shadow_.View(), {kShadowTile.x, kShadowTile.y},
                            shadow_.Version()) &&
         DrawBitmapTextLayout(canvas, ids, 62, kCopyBox, kCopy, sizeof(kCopy) - 1,
                              kStudioCaptionFont, palette_.text, options, &layout) &&
         layout.line_count == 2 && layout.truncated;
}

bool Showcase::DrawBlendSamples(Canvas& canvas, bool moved) const {
  const int16_t shift = moved ? 8 : 0;
  bool ok = canvas.RoundRect(44, {8, 144, 304, 88}, 8, palette_.surface);
  for (int16_t x : {78, 156, 236}) {
    ok &= canvas.FillRect(100 + x, {x, 153, 1, 69}, palette_.border);
  }
  ok &= canvas.Text(47, {12, 152}, "Additive glow", kStudioCaptionFont, palette_.secondary);
  ok &= canvas.Text(48, {86, 152}, "Alpha8 mask", kStudioCaptionFont, palette_.secondary);
  ok &= canvas.Text(49, {164, 152}, "Blend modes", kStudioCaptionFont, palette_.secondary);
  ok &= canvas.Text(63, {242, 152}, "Drop shadow", kStudioCaptionFont, palette_.secondary);
  constexpr Rect kGlowWell{12, 170, 62, 52};
  ok &= canvas.RoundRect(65, kGlowWell, 6, kGlowStage);
  const ClipGuard glow = canvas.EnterClipScope(kGlowWell);
  ok &= glow.active && canvas.BlitSurface(50, cool_view_, {8, 170}, 0, BlendMode::kAdd);
  ok &= canvas.BlitSurface(51, warm_view_, {static_cast<int16_t>(21 + shift), 178}, 0,
                           BlendMode::kAdd);
  ok &= canvas.BlitSurface(52, cool_view_, {static_cast<int16_t>(33 - shift), 174}, 0,
                           BlendMode::kAdd);
  canvas.ExitClipScope(glow);
  ok &= canvas.RoundRect(64, {84, 170, 68, 52}, 10, palette_.border);
  ok &= canvas.SetAlphaMask(&masks_[moved]) &&
        canvas.BlitSurface(53, sample_view_, {84, 170});
  canvas.ClearAlphaMask();
  ok &= canvas.FillRect(54, {165, 174, 24, 28}, Color::FromHex(0x668daa));
  ok &= canvas.FillRect(55, {201, 174, 24, 28}, Color::FromHex(0x668daa));
  ok &= canvas.BlitSurface(56, swatch_view_, {174, 178}, 0, BlendMode::kMultiply);
  ok &= canvas.BlitSurface(57, swatch_view_, {210, 178}, 0, BlendMode::kScreen);
  ok &= canvas.Text(58, {161, 211}, "Multiply", kStudioCaptionFont, palette_.secondary);
  ok &= canvas.Text(59, {199, 211}, "Screen", kStudioCaptionFont, palette_.secondary);
  return ok && DrawShadow(canvas);
}

bool Showcase::Record(DisplayList& list, bool marker_moved, bool particles_moved) const {
  list.Clear();
  Canvas canvas(list, kScreen);
  return canvas.Text(1, {16, 8}, "Effects studio", kStudioTitleFont, palette_.text) &&
         canvas.Text(2, {16, 30}, "Blur, masks and blends",
                     kStudioCaptionFont, palette_.secondary) &&
         Backdrop(canvas, {}, marker_moved) && DrawGlass(canvas) &&
         DrawBlendSamples(canvas, particles_moved);
}

std::string_view StatusName(RenderStatus status) {
  switch (status) {
    case RenderStatus::kOk:
      return "ok";
    case RenderStatus::kIdle:
      return "idle";
    case RenderStatus::kInvalidConfig:
      return "invalid_config";
    case RenderStatus::kScratchExhausted:
      return "scratch_exhausted";
  }
  return "unknown";
}

bool SaveFrame(const HeadlessBackend& backend, const FrameStats& stats, std::size_t peak,
               std::size_t direct_peak, bool equal, bool reference_equal,
               const std::filesystem::path& directory,
               int number) {
  const auto base = directory / ("frame_0" + std::to_string(number));
  std::ofstream file(base.string() + ".json");
  file << std::boolalpha << "{\"status\":\"" << StatusName(stats.status)
       << "\",\"full_frame\":" << stats.full_frame << ",\"dirty_pixels\":" << stats.dirty_pixels
       << ",\"replayed_pixels\":" << stats.replayed_pixels << ",\"effects_scratch_peak_bytes\":"
       << peak << ",\"direct_effects_scratch_peak_bytes\":" << direct_peak
       << ",\"direct_strip_equal\":" << equal
       << ",\"full_reference_equal\":" << reference_equal << ",\"dirty_rects\":[";
  const std::size_t count = stats.dirty_pixels == 0 ? 0 : backend.LastFrameDirtyRectCount();
  for (std::size_t i = 0; i < count; ++i) {
    const Rect& rect = backend.LastFrameDirtyRects()[i];
    file << (i == 0 ? "" : ",") << "{\"x\":" << rect.x << ",\"y\":" << rect.y
         << ",\"width\":" << rect.width << ",\"height\":" << rect.height << '}';
  }
  file << "]}\n";
  const std::string overlay = base.string() + "_dirty.png";
  const bool saved_overlay = count == 0 ? backend.SavePng(overlay.c_str())
                                        : backend.SaveDirtyOverlayPng(overlay.c_str());
  return file && saved_overlay && backend.SavePng((base.string() + ".png").c_str());
}

}

int main(int argc, char** argv) {
  const std::filesystem::path directory = argc > 1 ? argv[1] : ".";
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  SoftwareRasterizer rasterizer, reference_rasterizer;
  const Palette& palette = argc > 2 && std::string_view(argv[2]) == "--light" ? kLight : kDark;
  Showcase showcase(palette);
  if (error || !showcase.Prepare(rasterizer)) {
    return 1;
  }
  constexpr DisplayCaps kCaps{.width = kScreen.width, .height = kScreen.height,
                              .align_x = 2, .align_y = 2};
  HeadlessBackend direct_backend(kCaps), strip_backend(kCaps);
  std::array<uint16_t, kScreen.Area()> direct{}, reference{};
  const Surface reference_surface{reference.data(), kScreen.width, kScreen.height, kScreen.width};
  alignas(4) std::array<uint8_t, 128 * 1024> reference_scratch{};
  std::array<uint16_t, kScreen.width * kStripHeight> primary{}, secondary{};
  alignas(4) std::array<uint8_t, 64 * 1024> scratch{};
  std::array<DrawCmd, 64> commands{}, direct_history{}, strip_history{};
  DisplayList list(commands.data(), commands.size());
  Compositor direct_compositor(
      direct_backend, rasterizer,
      {.primary_surface = {direct.data(), kScreen.width, kScreen.height, kScreen.width},
       .prev_cmd_storage = direct_history.data(),
       .prev_cmd_capacity = direct_history.size(),
       .clear_color = palette.bg,
       .dirty_config = {.merge_overhead_px = 0},
       .effects_scratch = {scratch.data(), scratch.size()}});
  Compositor strip_compositor(
      strip_backend, rasterizer,
      {.mode = RenderMode::kPartialStrip,
       .primary_surface = {primary.data(), kScreen.width, kStripHeight, kScreen.width},
       .secondary_surface = {secondary.data(), kScreen.width, kStripHeight, kScreen.width},
       .prev_cmd_storage = strip_history.data(),
       .prev_cmd_capacity = strip_history.size(),
       .clear_color = palette.bg,
       .dirty_config = {.merge_overhead_px = 0},
       .effects_scratch = {scratch.data(), scratch.size()}});
  std::array<uint16_t, kRight.height> first_edge{};
  for (int frame = 1; frame <= 4; ++frame) {
    if (!showcase.Record(list, frame >= 2, frame >= 3)) {
      std::cerr << "Could not record frame " << frame << '\n';
      return 1;
    }
    const FrameStats direct_stats = direct_compositor.RenderFrame(list);
    const FrameStats strip_stats = strip_compositor.RenderFrame(list);
    const bool equal = std::equal(direct.begin(), direct.end(), strip_backend.Framebuffer());
    const bool reference_equal =
        RenderToSurface(reference_rasterizer, reference_surface, list, palette.bg, true, nullptr,
                        {reference_scratch.data(), reference_scratch.size()}) ==
            RenderStatus::kOk &&
        direct == reference;
    const auto expected = frame == 4 ? RenderStatus::kIdle : RenderStatus::kOk;
    const auto peak = strip_compositor.LastEffectsScratchPeakBytes();
    const auto direct_peak = direct_compositor.LastEffectsScratchPeakBytes();
    if (!SaveFrame(strip_backend, strip_stats, peak, direct_peak, equal, reference_equal,
                   directory, frame) ||
        !equal || !reference_equal ||
        direct_stats.status != expected || strip_stats.status != expected ||
        strip_stats.full_frame != (frame == 1) || (frame == 4 && strip_stats.dirty_pixels != 0)) {
      std::cerr << "Effects verification failed in frame " << frame << '\n';
      return 1;
    }
    bool edge_changed = false;
    for (int y = 0; y < kRight.height; ++y) {
      const uint16_t pixel = direct[(kRight.y + y) * kScreen.width + kRight.x];
      if (frame == 1) {
        first_edge[y] = pixel;
      }
      edge_changed |= first_edge[y] != pixel;
    }
    if (frame == 2 && !edge_changed) {
      std::cerr << "The marker did not update the inside edge of the inline blur\n";
      return 1;
    }
    if (frame == 3) {
      const Rect* dirty = strip_backend.LastFrameDirtyRects();
      for (std::size_t i = 0; i < strip_backend.LastFrameDirtyRectCount(); ++i) {
        if (!Rect{8, 168, 144, 62}.Contains(dirty[i])) {
          std::cerr << "The particle update escaped its section\n";
          return 1;
        }
      }
    }
    std::cout << "Frame " << frame << ' ' << StatusName(strip_stats.status) << " dirty="
              << strip_stats.dirty_pixels << " scratch=" << peak << '\n';
  }
  return 0;
}
