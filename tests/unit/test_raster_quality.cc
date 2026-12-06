#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <numbers>
#include <vector>

#include "headless_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace {

using mcui::backend::HeadlessBackend;
using namespace mcui::render;

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n';   \
      return false;                                                             \
    }                                                                           \
  } while (false)

constexpr Rect kView{0, 0, 32, 32};
constexpr Color kBlack = Color::FromHex(0x000000);
constexpr Color kWhite = Color::FromHex(0xffffff);
constexpr Color kRed = Color::FromHex(0xff0000);
constexpr uint16_t kBlue565 = 0x001f;
constexpr uint16_t kHalfWhite565 = Color::FromHex(0x808080).ToRgb565();

class ShapeFrame {
 public:
  void Draw(const DrawCmd& cmd) {
    pixels_.fill(kBlack.ToRgb565());
    SoftwareRasterizer rasterizer;
    rasterizer.Draw({pixels_.data(), kView.width, kView.height, kView.width}, {}, kView, cmd,
                    nullptr);
  }

  uint16_t Pixel(int x, int y) const { return pixels_[y * kView.width + x]; }
  const auto& pixels() const { return pixels_; }

 private:
  std::array<uint16_t, kView.Area()> pixels_{};
};

bool AntialiasesLinesAndRoundCaps() {
  DrawCmd commands[2]{};
  DisplayList list(commands, 2);
  Canvas canvas(list, kView);
  CHECK(canvas.Line(1, {4, 5}, {17, 19}, 3, kWhite));
  CHECK(canvas.Line(2, {6, 11}, {20, 11}, 3, kWhite));
  ShapeFrame frame;
  frame.Draw(commands[0]);
  CHECK(std::any_of(frame.pixels().begin(), frame.pixels().end(), [](uint16_t pixel) {
    return pixel > kBlack.ToRgb565() && pixel < kWhite.ToRgb565();
  }));
  frame.Draw(commands[1]);
  CHECK(frame.Pixel(10, 9) == kHalfWhite565);
  CHECK(frame.Pixel(10, 10) == kWhite.ToRgb565());
  CHECK(frame.Pixel(4, 10) > kBlack.ToRgb565() && frame.Pixel(4, 10) < kHalfWhite565);
  CHECK(frame.Pixel(4, 9) == kBlack.ToRgb565());
  return true;
}

bool AntialiasesRoundedCornersAndBorderTransitions() {
  DrawCmd commands[2]{};
  DisplayList list(commands, 2);
  Canvas canvas(list, kView);
  constexpr Rect kBounds{3, 4, 21, 19};
  CHECK(canvas.RoundRect(1, kBounds, 7, kWhite));
  CHECK(canvas.RoundRect(2, kBounds, 7, kWhite, 2, kRed));
  ShapeFrame frame;
  frame.Draw(commands[0]);
  CHECK(frame.Pixel(13, 13) == kWhite.ToRgb565());
  CHECK(std::any_of(frame.pixels().begin(), frame.pixels().end(), [](uint16_t pixel) {
    return pixel > kBlack.ToRgb565() && pixel < kWhite.ToRgb565();
  }));

  frame.Draw(commands[1]);
  CHECK(frame.Pixel(3, 4) == kBlack.ToRgb565());
  CHECK(frame.Pixel(4, 13) == kRed.ToRgb565());
  CHECK(frame.Pixel(5, 13) == kWhite.ToRgb565());
  CHECK(frame.Pixel(13, 13) == kWhite.ToRgb565());
  CHECK(std::any_of(frame.pixels().begin(), frame.pixels().end(), [](uint16_t pixel) {
    return pixel > kBlack.ToRgb565() && pixel < kRed.ToRgb565() && (pixel & 0x07ff) == 0;
  }));
  CHECK(std::any_of(frame.pixels().begin(), frame.pixels().end(), [](uint16_t pixel) {
    return pixel > kRed.ToRgb565() && pixel < kWhite.ToRgb565();
  }));
  return true;
}

bool AntialiasesArcRadiusAndAngularEnds() {
  DrawCmd commands[2]{};
  DisplayList list(commands, 2);
  Canvas canvas(list, kView);
  CHECK(canvas.Arc(1, {16, 16}, 10, 5, 0, 3600, kWhite));
  CHECK(canvas.Arc(2, {16, 16}, 10, 5, 450, 1350, kWhite));
  ShapeFrame frame;
  frame.Draw(commands[0]);
  CHECK(frame.Pixel(3, 15) > kBlack.ToRgb565() && frame.Pixel(3, 15) < kWhite.ToRgb565());
  CHECK(frame.Pixel(23, 23) == kWhite.ToRgb565() && frame.Pixel(8, 23) == kWhite.ToRgb565());
  frame.Draw(commands[1]);
  CHECK(frame.Pixel(23, 23) == kHalfWhite565 && frame.Pixel(8, 23) == kHalfWhite565);
  CHECK(frame.Pixel(16, 25) == kWhite.ToRgb565());
  CHECK(frame.Pixel(8, 8) == kBlack.ToRgb565());
  return true;
}

class IconClip : public IMaskSpanProvider {
 public:
  Span RowSpan(int16_t y) const override {
    if (y == 2) {
      return {1, 11};
    }
    return y == 3 ? Span{3, 9} : Span{};
  }
};

void DrawArcReference(const Surface& target, Rect clip, Point origin, const DrawCmd& cmd,
                      const IMaskSpanProvider* mask) {
  const auto& arc = cmd.payload.arc;
  clip = clip.Intersect(cmd.bounds).Intersect({origin.x, origin.y, target.width, target.height});
  if (cmd.alpha_mask != nullptr) {
    clip = clip.Intersect(cmd.clip);
  }

  constexpr int kFullTurn = 3600;
  constexpr float kPi = std::numbers::pi_v<float>;
  constexpr float kRadiansPerTenthDegree = kPi / 1800.0f;
  const int delta = arc.end_deg_10 - arc.start_deg_10;
  const bool full = std::abs(delta) >= kFullTurn;
  const int sweep = (delta % kFullTurn + kFullTurn) % kFullTurn;
  const int start = (arc.start_deg_10 % kFullTurn + kFullTurn) % kFullTurn;
  const float half_sweep = sweep * (0.5f * kRadiansPerTenthDegree);
  float middle_angle = start * kRadiansPerTenthDegree + half_sweep;
  if (middle_angle > kPi) {
    middle_angle -= 2.0f * kPi;
  }
  const float radius = arc.radius;
  const float half_thickness = arc.thickness * 0.5f;
  const float outer = radius + half_thickness + 0.5f;
  const float inner = std::max(0.0f, radius - half_thickness - 0.5f);
  const auto distance = [&](float x, float y) {
    const float dx = x - arc.center.x;
    const float dy = y - arc.center.y;
    const float distance_squared = dx * dx + dy * dy;
    if (distance_squared < inner * inner || distance_squared > outer * outer) {
      return 0.5f;
    }
    const float r = std::sqrt(distance_squared);
    const float radial_distance = std::abs(r - radius) - half_thickness;
    if (full || radial_distance >= 0.5f) {
      return radial_distance;
    }
    const float angle = std::abs(std::atan2(dy, dx) - middle_angle);
    const float offset = std::min(angle, 2.0f * kPi - angle);
    return std::max(radial_distance, (offset - half_sweep) * r);
  };
  const auto zero_mask = [&](int x, int y) {
    if (cmd.alpha_mask == nullptr) {
      return false;
    }
    const auto& alpha = *cmd.alpha_mask;
    const int sx = x - alpha.origin.x;
    const int sy = y - alpha.origin.y;
    return sx < 0 || sy < 0 || sx >= alpha.mask.width || sy >= alpha.mask.height ||
           alpha.mask.RowBytes(static_cast<int16_t>(sy))[sx] == 0;
  };
  SoftwareRasterizer rasterizer;
  DrawCmd pixel = cmd;
  pixel.type = CmdType::kFillRect;
  for (int y = clip.y; y < clip.y + clip.height; ++y) {
    int first = clip.x;
    int last = clip.x + clip.width;
    if (mask != nullptr) {
      const Span span = mask->RowSpan(static_cast<int16_t>(y));
      first = std::max<int>(first, span.x_min);
      last = std::min<int>(last, span.x_max);
    }
    for (int x = first; x < last; ++x) {
      const float sdf = distance(x + 0.5f, y + 0.5f);
      const int coverage = static_cast<int>(std::clamp(0.5f - sdf, 0.0f, 1.0f) * 255.0f + 0.5f);
      if (coverage == 0 && !zero_mask(x, y)) {
        continue;
      }
      pixel.bounds = {static_cast<int16_t>(x), static_cast<int16_t>(y), 1, 1};
      pixel.color.a = static_cast<uint8_t>((cmd.color.a * coverage + 127) / 255);
      rasterizer.Draw(target, origin, clip, pixel, nullptr);
    }
  }
}

uint16_t Encode(uint16_t pixel, PixelFormat format) {
  return format == PixelFormat::kRgb565 ? pixel
                                       : static_cast<uint16_t>((pixel << 8) | (pixel >> 8));
}

std::array<int, 3> Rgb565Channels(uint16_t pixel) {
  return {pixel >> 11, (pixel >> 5) & 63, pixel & 31};
}

template <typename Pixel, typename DrawReference>
bool RasterMatchesReference(Rect view, Rect clip, const DrawCmd& cmd, PixelFormat format,
                            Pixel background, const IMaskSpanProvider* mask, bool tiled,
                            DrawReference draw_reference, int channel_tolerance = 0) {
  const int stride = view.width + 2;
  std::vector<Pixel> actual(stride * view.height, background);
  auto expected = actual;
  const auto surface = [&](Pixel* pixels) {
    return Surface::FromBytes(pixels, view.width, view.height,
                              stride * static_cast<int>(sizeof(Pixel)), format);
  };
  const Surface target = surface(actual.data());
  const Point origin{view.x, view.y};
  SoftwareRasterizer rasterizer;
  if (tiled) {
    constexpr int kTileWidth = 137;
    constexpr int kStripRows = 31;
    for (int y = 0; y < view.height; y += kStripRows) {
      for (int x = 0; x < view.width; x += kTileWidth) {
        const Rect tile{static_cast<int16_t>(x), static_cast<int16_t>(y),
                        static_cast<int16_t>(std::min(kTileWidth, view.width - x)),
                        static_cast<int16_t>(std::min(kStripRows, view.height - y))};
        rasterizer.Draw(target.SubSurface(tile),
                        {static_cast<int16_t>(origin.x + x), static_cast<int16_t>(origin.y + y)},
                        clip, cmd, mask);
      }
    }
  } else {
    rasterizer.Draw(target, origin, clip, cmd, mask);
  }
  draw_reference(surface(expected.data()), clip, origin, cmd, mask);
  if (channel_tolerance == 0) {
    CHECK(std::memcmp(actual.data(), expected.data(), actual.size() * sizeof(Pixel)) == 0);
    return true;
  }
  if (format != PixelFormat::kRgb565 && format != PixelFormat::kRgb565Swapped) {
    CHECK(false);
  }
  CHECK(channel_tolerance > 0);
  for (int y = 0; y < view.height; ++y) {
    const int row = y * stride;
    for (int x = 0; x < view.width; ++x) {
      const int i = row + x;
      const auto actual_channels = Rgb565Channels(Encode(static_cast<uint16_t>(actual[i]), format));
      const auto expected_channels =
          Rgb565Channels(Encode(static_cast<uint16_t>(expected[i]), format));
      for (std::size_t c = 0; c < actual_channels.size(); ++c) {
        CHECK(std::abs(actual_channels[c] - expected_channels[c]) <= channel_tolerance);
      }
    }
    const int padding = row + view.width;
    CHECK(std::memcmp(actual.data() + padding, expected.data() + padding,
                      (stride - view.width) * sizeof(Pixel)) == 0);
  }
  return true;
}

template <typename Pixel>
bool ArcMatchesReference(Rect view, Rect clip, const DrawCmd& cmd, PixelFormat format,
                         Pixel background, const IMaskSpanProvider* mask = nullptr,
                         bool tiled = false) {
  return RasterMatchesReference(view, clip, cmd, format, background, mask, tiled, DrawArcReference);
}

class RoundScreenClip final : public IMaskSpanProvider {
 public:
  static constexpr int16_t kSize = 466;

  Span RowSpan(int16_t y) const override {
    if (y < 0 || y >= kSize) {
      return {};
    }
    const int dy = 2 * y + 1 - kSize;
    const int extent = static_cast<int>(std::sqrt(kSize * kSize - dy * dy));
    const auto first = static_cast<int16_t>((kSize - extent) / 2);
    return {first, static_cast<int16_t>(kSize - first)};
  }
};

int RoundRectReferenceCoverage(float dx, float dy, float half_width, float half_height,
                               float radius) {
  if (half_width <= 0.0f || half_height <= 0.0f) {
    return 0;
  }
  const float qx = dx - half_width + radius;
  const float qy = dy - half_height + radius;
  const float outside_x = std::max(qx, 0.0f);
  const float outside_y = std::max(qy, 0.0f);
  const float distance = std::sqrt(outside_x * outside_x + outside_y * outside_y) +
                         std::min(std::max(qx, qy), 0.0f) - radius;
  return static_cast<int>(std::clamp(0.5f - distance, 0.0f, 1.0f) * 255.0f + 0.5f);
}

void DrawRoundRectReference(const Surface& target, Rect clip, Point origin, const DrawCmd& cmd,
                            const IMaskSpanProvider* mask) {
  clip = clip.Intersect(cmd.bounds).Intersect({origin.x, origin.y, target.width, target.height});
  if (cmd.alpha_mask != nullptr) {
    clip = clip.Intersect(cmd.clip);
  }
  const auto& shape = cmd.payload.round_rect;
  const int radius =
      std::clamp<int>(shape.radius, 0, std::min(cmd.bounds.width, cmd.bounds.height) / 2);
  const int border = std::max<int>(shape.border_width, 0);
  const float half_width = cmd.bounds.width * 0.5f;
  const float half_height = cmd.bounds.height * 0.5f;
  const Color fill = cmd.color;
  const Color stroke = shape.border_color;
  SoftwareRasterizer rasterizer;
  DrawCmd pixel = cmd;
  pixel.type = CmdType::kFillRect;
  for (int y = clip.y; y < clip.y + clip.height; ++y) {
    int first = clip.x;
    int last = clip.x + clip.width;
    if (mask != nullptr) {
      const Span span = mask->RowSpan(static_cast<int16_t>(y));
      first = std::max<int>(first, span.x_min);
      last = std::min<int>(last, span.x_max);
    }
    const float dy = std::abs(y - cmd.bounds.y + 0.5f - half_height);
    for (int x = first; x < last; ++x) {
      const float dx = std::abs(x - cmd.bounds.x + 0.5f - half_width);
      const int outer = RoundRectReferenceCoverage(dx, dy, half_width, half_height, radius);
      int inner = outer;
      if (border > 0) {
        inner = std::min(outer, RoundRectReferenceCoverage(dx, dy, half_width - border,
                                                          half_height - border,
                                                          std::max(0, radius - border)));
      }
      const int fill_alpha = (fill.a * inner + 127) / 255;
      const int stroke_alpha = (stroke.a * (outer - inner) + 127) / 255;
      const int alpha = fill_alpha + stroke_alpha;
      if (alpha == 0) {
        continue;
      }
      const auto mix = [&](int a, int b) {
        return static_cast<uint8_t>((a * fill_alpha + b * stroke_alpha + alpha / 2) / alpha);
      };
      pixel.bounds = {static_cast<int16_t>(x), static_cast<int16_t>(y), 1, 1};
      pixel.color = {mix(fill.r, stroke.r), mix(fill.g, stroke.g), mix(fill.b, stroke.b),
                     static_cast<uint8_t>(alpha)};
      rasterizer.Draw(target, origin, clip, pixel, nullptr);
    }
  }
}

bool RoundRectScanlinesMatchReference() {
  constexpr Rect kScreen{0, 0, RoundScreenClip::kSize, RoundScreenClip::kSize};
  struct Case {
    Rect view;
    Rect bounds;
    int16_t radius;
    int16_t border = 0;
    uint8_t alpha = 255;
    bool use_mask = false;
    int channel_tolerance = 0;
  };
  constexpr Case kCases[] = {
      {kView, {2, 3, 23, 20}, 0},
      {kView, {3, 2, 22, 21}, 1},
      {kView, {4, 4, 23, 21}, 2},
      {kView, {4, 6, 20, 20}, 10},
      {{-8, -6, 95, 91}, {-18, -12, 75, 68}, 31},
      {{0, 0, 291, 105}, {2, 4, 285, 93}, 46},
      {kScreen, kScreen, kScreen.width / 2, 0, 255, true},
      {{-16416, -32768, 65, 17}, {-32768, -32768, 32767, 32766}, 16383, 0, 255, false, 1},
      {kView, {3, 4, 21, 19}, 7, 3},
      {kView, {3, 4, 22, 19}, 9, 0, 143},
      {kView, {3, 4, 21, 18}, 5, 6, 143},
  };
  const RoundScreenClip mask;
  for (const auto& test : kCases) {
    DrawCmd cmd{};
    DisplayList list(&cmd, 1);
    Canvas canvas(list, test.view);
    CHECK(canvas.RoundRect(1, test.bounds, test.radius, Color::FromHex(0xd9bd56, test.alpha),
                           test.border, Color::FromHex(0xa2276d, 181)));
    constexpr Color kBackground = Color::FromHex(0x4875a6);
    for (const auto format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped}) {
      const uint16_t background = format == PixelFormat::kRgb565 ? kBackground.ToRgb565()
                                                               : kBackground.ToRgb565Swapped();
      for (bool tiled : {false, true}) {
        CHECK(RasterMatchesReference(test.view, test.view, cmd, format, background,
                                     test.use_mask ? &mask : nullptr, tiled,
                                     DrawRoundRectReference, test.channel_tolerance));
      }
    }
  }
  return true;
}

bool OpaqueRoundRectBordersMatchReference() {
  constexpr Rect kTarget{2, 3, 27, 24};
  constexpr Rect kBounds{5, 7, 21, 19};
  constexpr Rect kClips[]{kTarget, {9, 8, 14, 16}, {5, 7, 3, 17}, {13, 23, 5, 3}};
  constexpr Color kFill = Color::FromHex(0xd9bd56);
  constexpr Color kStroke = Color::FromHex(0xa2276d);
  constexpr Color kBackground = Color::FromHex(0x4875a6);
  constexpr int16_t kRadius = 7;
  for (int16_t border : {int16_t{3}, kRadius}) {
    DrawCmd cmd{};
    DisplayList list(&cmd, 1);
    Canvas canvas(list, kTarget);
    CHECK(canvas.RoundRect(1, kBounds, kRadius, kFill, border, kStroke));
    for (auto format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped}) {
      const uint16_t background = format == PixelFormat::kRgb565 ? kBackground.ToRgb565()
                                                               : kBackground.ToRgb565Swapped();
      for (const Rect& clip : kClips) {
        CHECK(RasterMatchesReference(kTarget, clip, cmd, format, background, nullptr, false,
                                     DrawRoundRectReference));
      }
    }
  }
  return true;
}

bool AlphaRoundRectMatchesReference() {
  constexpr Rect kTarget{2, 3, 151, 66};
  constexpr Rect kBounds{5, 6, 145, 60};
  constexpr Rect kClips[]{kTarget, {124, 23, 25, 42}, {5, 8, 1, 48}, {7, 10, 9, 52}};
  constexpr int16_t kRadius = 9;
  constexpr uint8_t kAlphas[]{0, 96, 128, 160, 255};
  constexpr Color kBackground = Color::FromHex(0x4875a6);
  for (const int16_t radius : {int16_t{0}, kRadius}) {
    for (const int16_t border : {int16_t{0}, int16_t{3}, kRadius, int16_t{13}}) {
      for (const uint8_t fill_alpha : kAlphas) {
        for (const uint8_t stroke_alpha : kAlphas) {
          DrawCmd cmd{};
          DisplayList list(&cmd, 1);
          Canvas canvas(list, kTarget);
          CHECK(canvas.RoundRect(1, kBounds, radius, Color::FromHex(0xd9bd56, fill_alpha),
                                 border, Color::FromHex(0xa2276d, stroke_alpha)));
          for (const auto format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped}) {
            const uint16_t background = format == PixelFormat::kRgb565
                                            ? kBackground.ToRgb565()
                                            : kBackground.ToRgb565Swapped();
            for (const Rect& clip : kClips) {
              for (const bool tiled : {false, true}) {
                CHECK(RasterMatchesReference(kTarget, clip, cmd, format, background, nullptr,
                                             tiled, DrawRoundRectReference));
              }
            }
          }
        }
      }
    }
  }
  return true;
}

bool RoundRectNonLegacyPaintMatchesReference() {
  constexpr Rect kBounds{3, 4, 21, 19};
  constexpr int16_t kMaskSize = 16;
  constexpr uint8_t kLevels[]{0, 96, 128, 160, 255};
  std::array<uint8_t, kMaskSize * kMaskSize> alpha;
  for (std::size_t i = 0; i < alpha.size(); ++i) {
    alpha[i] = kLevels[i % std::size(kLevels)];
  }
  const AlphaMaskDesc mask{
      SurfaceView::FromAlpha8(alpha.data(), kMaskSize, kMaskSize, kMaskSize), {5, 6}};
  for (const uint8_t opacity : kLevels) {
    DrawCmd cmd{};
    DisplayList list(&cmd, 1);
    Canvas canvas(list, kView);
    CHECK(canvas.RoundRect(1, kBounds, 7, Color::FromHex(0xd9bd56, opacity), 3,
                           Color::FromHex(0xa2276d, 160)));
    const AlphaMaskDesc* masks[]{nullptr, &mask};
    for (const auto* alpha_mask : masks) {
      cmd.alpha_mask = alpha_mask;
      cmd.dither = false;
      const auto check = [&](PixelFormat format, auto background) {
        return RasterMatchesReference(kView, kView, cmd, format, background, nullptr, false,
                                      DrawRoundRectReference);
      };
      CHECK(check(PixelFormat::kArgb8888, uint32_t{0xba75634a}));
      CHECK(check(PixelFormat::kAlpha8, uint8_t{93}));
      cmd.dither = true;
      CHECK(check(PixelFormat::kRgb565, kBlue565));
      CHECK(check(PixelFormat::kRgb565Swapped, uint16_t{0x1f00}));
      if (alpha_mask != nullptr) {
        cmd.dither = false;
        CHECK(check(PixelFormat::kRgb565, kBlue565));
        CHECK(check(PixelFormat::kRgb565Swapped, uint16_t{0x1f00}));
      }
    }
  }
  return true;
}

bool ArcScanlinesMatchOnRoundScreen() {
  constexpr Rect kScreen{0, 0, RoundScreenClip::kSize, RoundScreenClip::kSize};
  const RoundScreenClip mask;
  const IMaskSpanProvider* masks[]{nullptr, &mask};
  DrawCmd commands[2]{};
  DisplayList list(commands, 2);
  Canvas canvas(list, kScreen);
  CHECK(canvas.Arc(1, {233, 233}, 224, 2, 0, 3600, kWhite));
  CHECK(canvas.Arc(2, {233, 233}, 224, 2, 450, 2250, Color::FromHex(0xdea672, 171)));
  for (const auto& cmd : commands) {
    for (const auto format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped}) {
      for (const auto* span : masks) {
        CHECK(ArcMatchesReference(kScreen, kScreen, cmd, format, kBlue565, span));
        CHECK(ArcMatchesReference(kScreen, kScreen, cmd, format, kBlue565, span, true));
      }
    }
  }
  return true;
}

bool ThickArcScanlinesMatchAcrossSweeps() {
  constexpr Rect kScreen{0, 0, RoundScreenClip::kSize, RoundScreenClip::kSize};
  constexpr Rect kTileView{26, 35, 374, 370};
  constexpr Rect kLocalClip{59, 63, 295, 273};
  constexpr Point kCenter{208, 164};
  constexpr int16_t kSweepAngles[]{0,    1,    2,    450,  900,  1799,
                                   1800, 1801, 2700, 3598, 3599, 3600};
  constexpr int16_t kStartAngles[]{-7200, -900, 900, 1800};
  struct Ring {
    int16_t radius;
    int16_t thickness;
  };
  constexpr Ring kRings[]{{156, 30}, {113, 30}, {70, 30}, {7, 14}, {3, 15}, {0, 1}};
  const RoundScreenClip mask;
  for (const auto& [radius, thickness] : kRings) {
    for (const int16_t start : kStartAngles) {
      for (const int16_t sweep : kSweepAngles) {
        DrawCmd cmd{.type = CmdType::kArc,
                    .bounds = kScreen,
                    .clip = kScreen,
                    .color = kWhite,
                    .payload = {.arc = {kCenter, radius, thickness, start,
                                        static_cast<int16_t>(start + sweep)}}};
        CHECK(ArcMatchesReference(kTileView, kTileView, cmd, PixelFormat::kRgb565, kBlue565));
        cmd.color = Color::FromHex(0xdea672, 171);
        CHECK(ArcMatchesReference(kTileView, kLocalClip, cmd, PixelFormat::kRgb565Swapped,
                                  uint16_t{0x1f00}, &mask, true));
      }
    }
  }
  return true;
}

bool ArcScanlinesMatchAtGeometryLimits() {
  constexpr auto kMaxExtent = std::numeric_limits<int16_t>::max();
  constexpr auto kMinCoord = std::numeric_limits<int16_t>::min();
  const auto check = [&](Rect view, Point center, int16_t radius, int16_t thickness) {
    DrawCmd cmd{.type = CmdType::kArc,
                .bounds = view,
                .color = kWhite,
                .payload = {.arc = {center, radius, thickness, 0, 3600}}};
    CHECK(ArcMatchesReference(view, view, cmd, PixelFormat::kAlpha8, uint8_t{33}));
    cmd.payload.arc.start_deg_10 = 2700;
    cmd.payload.arc.end_deg_10 = 1900;
    CHECK(ArcMatchesReference(view, view, cmd, PixelFormat::kAlpha8, uint8_t{33}));
    return true;
  };
  constexpr int16_t kRadii[]{0, 1, 2, 3};
  constexpr int16_t kThicknesses[]{1, 2, 5, 12};
  for (const int16_t radius : kRadii) {
    for (const int16_t thickness : kThicknesses) {
      CHECK(check(kView, {16, 16}, radius, thickness));
    }
  }
  CHECK(check(kView, {-10, 5}, 15, 3));
  CHECK(check(kView, {32760, 32760}, 30, 2));
  CHECK(check(kView, {32760, 16}, kMaxExtent, 30));
  CHECK(check(kView, {-32760, 16}, kMaxExtent, 30));
  CHECK(check(kView, {32760, 32760}, kMaxExtent, kMaxExtent));
  CHECK(check(kView, {16, -32760}, kMaxExtent, 1));
  CHECK(check({-32768, -32768, 32, 32}, {kMinCoord, kMinCoord}, kMaxExtent, kMaxExtent));
  CHECK(check({32735, 32735, 32, 32}, {32760, 32760}, 12, 2));
  return true;
}

bool ArcScanlinesMatchAcrossPaintModes() {
  constexpr Rect kClip{2, 2, 27, 25};
  constexpr int16_t kMaskWidth = 17;
  constexpr int16_t kMaskHeight = 19;
  constexpr int16_t kMaskStride = 20;
  std::array<uint8_t, kMaskStride * kMaskHeight> alpha{};
  constexpr uint8_t kLevels[]{0, 19, 128, 239, 255};
  for (std::size_t i = 0; i < alpha.size(); ++i) {
    alpha[i] = kLevels[i % std::size(kLevels)];
  }
  const AlphaMaskDesc alpha_mask{
      SurfaceView::FromAlpha8(alpha.data(), kMaskWidth, kMaskHeight, kMaskStride), {4, 2}};
  const IconClip span_mask;
  const IMaskSpanProvider* masks[]{nullptr, &span_mask};
  const AlphaMaskDesc* alpha_masks[]{nullptr, &alpha_mask};
  constexpr BlendMode kModes[]{BlendMode::kSrcOver, BlendMode::kSrc,
#if MCUI_RENDER_EFFECTS
                               BlendMode::kAdd, BlendMode::kMultiply, BlendMode::kScreen,
                               BlendMode::kDstIn, BlendMode::kSrcIn,
#endif
  };
  DrawCmd cmd{.type = CmdType::kArc,
              .bounds = kView,
              .clip = {3, 1, 25, 28},
              .color = Color::FromHex(0xa8f53d, 193),
              .payload = {.arc = {{13, 12}, 10, 9, -900, 2700}}};
  for (const int16_t end : {int16_t{2700}, int16_t{0}, int16_t{1500}, int16_t{-8100}}) {
    cmd.payload.arc.end_deg_10 = end;
    for (const uint8_t opacity : {uint8_t{193}, uint8_t{255}}) {
      cmd.color.a = opacity;
      for (const BlendMode mode : kModes) {
        cmd.blend_mode = mode;
        for (const bool dither : {false, true}) {
          cmd.dither = dither;
          for (const auto* alpha_desc : alpha_masks) {
            cmd.alpha_mask = alpha_desc;
            for (const auto* span : masks) {
              const auto check = [&](PixelFormat format, auto background) {
                return ArcMatchesReference(kView, kClip, cmd, format, background, span);
              };
              CHECK(check(PixelFormat::kRgb565, kBlue565));
              CHECK(check(PixelFormat::kRgb565Swapped, uint16_t{0x1f00}));
              CHECK(check(PixelFormat::kArgb8888, uint32_t{0xba75634a}));
              CHECK(check(PixelFormat::kAlpha8, uint8_t{93}));
            }
          }
        }
      }
    }
  }
  return true;
}

bool PartialArcBoundsContainAntialiasing() {
  static constexpr Rect kScreen{0, 0, 193, 115};
  constexpr int16_t kLimit = std::numeric_limits<int16_t>::max();
  struct Case {
    Point center;
    int16_t radius;
    int16_t thickness;
    int16_t start;
    int16_t end;
    Rect view = kScreen;
  };
  constexpr Case kCases[]{
      {{91, 53}, 42, 3, 0, 900},
      {{91, 53}, 42, 3, -200, 200},
      {{91, 53}, 42, 1, 1800, 0},
      {{91, 53}, 42, 2, 3550, 85},
      {{91, 53}, 42, 2, 900, 900},
      {{91, 53}, 0, 1, 855, 902},
      {{91, 53}, 2, 13, 900, 2700},
      {{-12, 45}, 68, 4, -450, 901},
      {{-16, 47}, 31, 3, 1700, 1900},
      {{16, -32760}, kLimit, 1, 899, 900},
      {{32760, 32760}, 30, 2, -901, 0, {32735, 32735, 32, 32}},
  };
  std::array<uint8_t, kScreen.Area()> alpha{};
  for (std::size_t i = 0; i < alpha.size(); ++i) {
    alpha[i] = static_cast<uint8_t>((i % 5) * 63);
  }
  const AlphaMaskDesc alpha_mask{
      SurfaceView::FromAlpha8(alpha.data(), kScreen.width, kScreen.height, kScreen.width), {2, 3}};
  const RoundScreenClip span_mask;
  for (const auto& test : kCases) {
    for (bool masked : {false, true}) {
      DrawCmd commands[2]{};
      DisplayList list(commands, std::size(commands));
      Canvas canvas(list, test.view);
      CHECK(canvas.SetAlphaMask(masked ? &alpha_mask : nullptr));
      constexpr Color kPaint = Color::FromHex(0xdeb75d, 173);
      CHECK(canvas.Arc(1, test.center, test.radius, test.thickness, test.start, test.end, kPaint));
      CHECK(canvas.Arc(2, test.center, test.radius, test.thickness, 5, -3595, kPaint));
      CHECK(commands[1].bounds.Contains(commands[0].bounds));
      if (&test == &kCases[0]) {
        CHECK(commands[1].bounds.x == 47 && commands[1].bounds.y == 9 &&
              commands[1].bounds.width == 88 && commands[1].bounds.height == 88);
        CHECK(commands[0].bounds.Area() < commands[1].bounds.Area() / 2);
      }
      const auto full_reference = [&](const Surface& target, Rect clip, Point origin,
                                      const DrawCmd& cmd, const IMaskSpanProvider* mask) {
        DrawCmd full = cmd;
        full.bounds = test.view;
        DrawArcReference(target, clip, origin, full, mask);
      };
      const auto* spans = masked ? &span_mask : nullptr;
      for (bool tiled : {false, true}) {
        const auto check = [&](PixelFormat format, auto background) {
          return RasterMatchesReference(test.view, test.view, commands[0], format, background,
                                       spans, tiled, full_reference);
        };
        CHECK(check(PixelFormat::kRgb565, kBlue565));
        CHECK(check(PixelFormat::kRgb565Swapped, uint16_t{0x1f00}));
        CHECK(check(PixelFormat::kArgb8888, uint32_t{0xba75634a}));
        CHECK(check(PixelFormat::kAlpha8, uint8_t{93}));
      }
    }
  }
  return true;
}

bool ColorLerpClampsAndRounds() {
  constexpr auto kMid = Color::Lerp(Color::FromHex(0x3a3a3a, 20),
                                    Color::FromHex(0x53bd65, 121), 0.5f);
  static_assert(kMid.r == 0x47 && kMid.g == 0x7c && kMid.b == 0x50 && kMid.a == 71);
  constexpr Color kFrom{255, 1, 40, 0};
  constexpr Color kTo{0, 20, 38, 255};
  constexpr auto kQuarter = Color::Lerp(kFrom, kTo, 0.25f);
  static_assert(kQuarter.r == 191 && kQuarter.g == 6 && kQuarter.b == 40 && kQuarter.a == 64);
  const auto same = [](Color a, Color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
  };
  constexpr float kInf = std::numeric_limits<float>::infinity();
  for (float t : {-kInf, -2.0f, -0.0f, 0.0f, std::numeric_limits<float>::quiet_NaN()}) {
    CHECK(same(Color::Lerp(kFrom, kTo, t), kFrom));
  }
  for (float t : {1.0f, 2.0f, kInf}) {
    CHECK(same(Color::Lerp(kFrom, kTo, t), kTo));
  }
  return true;
}

uint16_t BlendRgb565Reference(uint16_t dst, Color src) {
  const int r = dst >> 11;
  const int g = (dst >> 5) & 63;
  const int b = dst & 31;
  const auto mix = [&](int front, int back) {
    return (front * src.a + back * (255 - src.a) + 127) / 255;
  };
  return static_cast<uint16_t>(((mix(src.r, (r << 3) | (r >> 2)) >> 3) << 11) |
                               ((mix(src.g, (g << 2) | (g >> 4)) >> 2) << 5) |
                               (mix(src.b, (b << 3) | (b >> 2)) >> 3));
}

bool AlphaFillRectMatchesReference() {
  constexpr Rect kTarget{0, 0, 19, 4};
  constexpr Rect kBounds{2, 0, 15, 4};
  constexpr Rect kClips[]{kTarget, {4, 1, 1, 3}, {5, 0, 0, 4}};
  constexpr int16_t kStride = kTarget.width + 2;
  std::array<uint16_t, kStride * kTarget.height> background;
  for (int x = 0; x < kStride; ++x) {
    background[x] = 0x4875;
    background[kStride + x] = static_cast<uint16_t>(x * 3251);
    background[2 * kStride + x] = x % 2 == 0 ? 0xf21b : 0x04df;
    background[3 * kStride + x] = (x / 3) % 2 == 0 ? 0xf21b : 0x04df;
  }
  SoftwareRasterizer rasterizer;
  for (const auto format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped}) {
    for (int alpha = 0; alpha <= 255; ++alpha) {
      const Color color = Color::FromHex(0xe361af, static_cast<uint8_t>(alpha));
      DrawCmd cmd{};
      DisplayList list(&cmd, 1);
      Canvas canvas(list, kTarget);
      CHECK(canvas.FillRect(1, kBounds, color));
      for (const Rect& clip : kClips) {
        auto actual = background;
        for (auto& pixel : actual) {
          pixel = Encode(pixel, format);
        }
        const Surface surface{actual.data(), kTarget.width, kTarget.height, kStride, format};
        rasterizer.Draw(surface, {}, clip, cmd, nullptr);
        const Rect visible = kBounds.Intersect(clip);
        for (int y = 0; y < kTarget.height; ++y) {
          for (int x = 0; x < kStride; ++x) {
            const int i = y * kStride + x;
            const uint16_t expected = x >= visible.x && x < visible.Right() && y >= visible.y &&
                                              y < visible.Bottom()
                                          ? BlendRgb565Reference(background[i], color)
                                          : background[i];
            CHECK(actual[i] == Encode(expected, format));
          }
        }
      }
    }
  }
  return true;
}

bool RoundRectSrcPreservesZeroAlphaRgb() {
  constexpr Rect kBounds{0, 0, 8, 8};
  DrawCmd cmd{};
  DisplayList list(&cmd, 1);
  Canvas canvas(list, kBounds);
  CHECK(canvas.RoundRect(1, kBounds, 2, Color::FromHex(0xff0000, 0), 1,
                         Color::FromHex(0x0000ff)));
  cmd.blend_mode = BlendMode::kSrc;
  SoftwareRasterizer rasterizer;
  for (const auto format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped}) {
    std::array<uint16_t, kBounds.Area()> pixels{};
    rasterizer.Draw({pixels.data(), kBounds.width, kBounds.height, kBounds.width, format}, {},
                    kBounds, cmd, nullptr);
    CHECK(pixels[4 * kBounds.width + 4] == Encode(kBlue565, format));
  }
  return true;
}

template <std::size_t Width>
bool ChecksIconPixels(const AlphaMaskAsset& asset, Color color,
                      const uint16_t (&expected)[2][Width], PixelFormat format) {
  constexpr Rect kClip{2, 1, 9, 4};
  constexpr int16_t kStride = 11;
  const uint16_t background = Encode(kBlue565, format);
  std::array<uint16_t, kStride * 4> pixels;
  pixels.fill(background);
  DrawCmd cmd{};
  DisplayList list(&cmd, 1);
  Canvas canvas(list, kView);
  canvas.SetClip(kClip);
  CHECK(!canvas.AlphaMask(1, {2, 2}, AlphaMaskAsset{}, color));
  CHECK(list.Count() == 0);
  CHECK(canvas.AlphaMask(1, {2, 2}, asset, color, kClip));
  CHECK(cmd.type == CmdType::kAlphaMask && !cmd.opaque &&
        cmd.payload.alpha_mask.mask_data == asset.data && cmd.dirty_hint.Contains(kClip));

  SoftwareRasterizer rasterizer;
  IconClip mask;
  rasterizer.Draw({pixels.data(), 10, 4, kStride, format}, {1, 1}, kClip, cmd, &mask);
  for (int y = 0; y < 4; ++y) {
    const Span visible = mask.RowSpan(static_cast<int16_t>(y + 1));
    for (int x = 0; x < kStride; ++x) {
      const int sx = x - 1;
      const bool drawn = x + 1 >= visible.x_min && x + 1 < visible.x_max && sx >= 0 &&
                         sx < static_cast<int>(Width);
      const uint16_t wanted = drawn ? Encode(expected[y - 1][sx], format) : background;
      CHECK(pixels[y * kStride + x] == wanted);
    }
  }
  return true;
}

bool BlendsPackedMasksExactly(PixelFormat format) {
  constexpr uint8_t kMask1[]{0x81, 0x80, 0xff, 0x60, 0x00, 0xff};
  constexpr uint16_t kExpected1[2][9]{
      {0xf800, 0x001f, 0x001f, 0x001f, 0x001f, 0x001f, 0x001f, 0xf800, 0xf800},
      {0x001f, 0xf800, 0xf800, 0x001f, 0x001f, 0x001f, 0x001f, 0x001f, 0x001f}};
  constexpr uint8_t kMask4[]{0xf8, 0x02, 0xff, 0xff, 0xf1, 0x4c, 0x0f, 0xff};
  constexpr uint16_t kExpected4[2][5]{{0xffe0, 0x8c4e, 0x001f, 0x211b, 0xffe0},
                                      {0xffe0, 0x109d, 0x4237, 0xce66, 0x001f}};
  constexpr uint8_t kMask8[]{0, 1, 128, 255, 255, 255, 64, 200, 0, 255};
  constexpr uint16_t kExpected8[2][4]{{0x001f, 0x001f, 0x02bf, 0x057f},
                                      {0x057f, 0x015f, 0x045f, 0x001f}};
  return ChecksIconPixels({kMask1, 9, 2, 3, 1}, kRed, kExpected1, format) &&
         ChecksIconPixels({kMask4, 5, 2, 4, 4}, Color::FromHex(0xffff00), kExpected4, format) &&
         ChecksIconPixels({kMask8, 4, 2, 5, 8}, Color::FromHex(0x00ffff, 173), kExpected8, format);
}

bool RejectsInvalidMasksAndComparesPayloadFields() {
  constexpr uint8_t kBytes[4]{255, 128, 64, 0};
  constexpr uint8_t kOtherBytes[4]{255, 128, 64, 0};
  DrawCmd cmd{};
  DisplayList list(&cmd, 1);
  Canvas canvas(list, kView);
  const decltype(cmd.payload.alpha_mask) invalid_masks[]{
      {nullptr, 2, 2, 2, {4, 4}, 8}, {kBytes, 0, 2, 2, {4, 4}, 8},
      {kBytes, 2, -1, 2, {4, 4}, 8}, {kBytes, 2, 2, 2, {4, 4}, 2},
      {kBytes, 9, 1, 1, {4, 4}, 1},  {kBytes, 3, 1, 1, {4, 4}, 4},
      {kBytes, 2, 2, 1, {4, 4}, 8},  {kBytes, 2, 2, -1, {4, 4}, 8}};
  std::array<uint16_t, kView.Area()> pixels;
  pixels.fill(kBlue565);
  SoftwareRasterizer rasterizer;
  const Surface target{pixels.data(), kView.width, kView.height, kView.width};
  for (const auto& mask : invalid_masks) {
    CHECK(!canvas.AlphaMask(1, mask.dst, mask.mask_data, mask.src_w, mask.src_h,
                            mask.src_stride_bytes, mask.bpp, kWhite));
    const DrawCmd raw{.type = CmdType::kAlphaMask,
                      .bounds = kView,
                      .color = kWhite,
                      .payload = {.alpha_mask = mask}};
    rasterizer.Draw(target, {}, kView, raw, nullptr);
  }
  CHECK(list.Count() == 0);
  CHECK(std::all_of(pixels.begin(), pixels.end(),
                    [](uint16_t pixel) { return pixel == kBlue565; }));
  CHECK(canvas.AlphaMask(1, {4, 4}, kBytes, 2, 2, 2, 8, kWhite));
  DrawCmd copy = cmd;
  CHECK(DrawCmdContentEquals(cmd, copy));
  const decltype(cmd.payload.alpha_mask) changed_masks[]{
      {kOtherBytes, 2, 2, 2, {4, 4}, 8}, {kBytes, 1, 2, 2, {4, 4}, 8},
      {kBytes, 2, 1, 2, {4, 4}, 8},      {kBytes, 2, 2, 3, {4, 4}, 8},
      {kBytes, 2, 2, 2, {5, 4}, 8},      {kBytes, 2, 2, 2, {4, 4}, 4}};
  for (const auto& mask : changed_masks) {
    copy.payload.alpha_mask = mask;
    CHECK(!DrawCmdContentEquals(cmd, copy));
  }
  return true;
}

bool RenderModesMatch(PixelFormat format) {
  constexpr Rect kScene{0, 0, 73, 53};
  constexpr int16_t kStripWidth = 32;
  constexpr int16_t kStripHeight = 16;
  constexpr uint8_t kMask[]{255, 128, 32, 0, 128, 255, 0, 32, 32, 0, 255, 128};
  std::array<uint16_t, kScene.Area()> frame{};
  std::array<uint16_t, kStripWidth * kStripHeight> first{};
  std::array<uint16_t, kStripWidth * kStripHeight> second{};
  std::array<DrawCmd, 8> commands{};
  std::array<DrawCmd, 8> direct_history{};
  std::array<DrawCmd, 8> strip_history{};
  DisplayList list(commands.data(), commands.size());
  Canvas canvas(list, kScene);
  CHECK(canvas.Clear(1, Color::FromHex(0x102a40)));
  CHECK(canvas.RoundRect(2, {4, 3, 59, 43}, 13, Color::FromHex(0x65383c, 140), 4, kRed));
  CHECK(canvas.RoundRect(3, {25, 9, 39, 32}, 6, Color::FromHex(0x3aa550), 2, kWhite));
  CHECK(canvas.Line(4, {-3, 6}, {70, 39}, 3, Color::FromHex(0xe66d5e, 180)));
  CHECK(canvas.Arc(5, {40, 24}, 21, 5, 2550, 4450, kWhite));
  canvas.SetLayer(5);
  CHECK(canvas.AlphaMask(6, {30, 15}, kMask, 4, 3, 4, 8, Color::FromHex(0x0026ff, 210)));

  const DisplayCaps caps{.width = kScene.width, .height = kScene.height, .format = format};
  HeadlessBackend direct_backend(caps);
  HeadlessBackend strip_backend(caps);
  SoftwareRasterizer rasterizer;
  Compositor direct(
      direct_backend, rasterizer,
      {.primary_surface = {frame.data(), kScene.width, kScene.height, kScene.width, format},
       .prev_cmd_storage = direct_history.data(),
       .prev_cmd_capacity = direct_history.size()});
  Compositor strip(
      strip_backend, rasterizer,
      {.mode = RenderMode::kPartialStrip,
       .primary_surface = {first.data(), kStripWidth, kStripHeight, kStripWidth, format},
       .secondary_surface = {second.data(), kStripWidth, kStripHeight, kStripWidth, format},
       .prev_cmd_storage = strip_history.data(),
       .prev_cmd_capacity = strip_history.size()});

  CHECK(direct.RenderFrame(list).full_frame && strip.RenderFrame(list).full_frame);
  CHECK(strip_backend.PresentCallCount() == 12);
  CHECK(std::memcmp(direct_backend.Framebuffer(), strip_backend.Framebuffer(),
                    frame.size() * sizeof(uint16_t)) == 0);
  const int changed_pixel = 15 * kScene.width + 30;
  const uint16_t before = direct_backend.Framebuffer()[changed_pixel];
  commands[5].color = Color::FromHex(0xffaa00, 180);
  CHECK(direct.RenderFrame(list).dirty_pixels == 12 && strip.RenderFrame(list).dirty_pixels == 12);
  CHECK(direct_backend.Framebuffer()[changed_pixel] != before);
  CHECK(std::memcmp(direct_backend.Framebuffer(), strip_backend.Framebuffer(),
                    frame.size() * sizeof(uint16_t)) == 0);
  return true;
}

bool MatrixMathRejectsSingularAndNonfiniteValues() {
  constexpr Matrix2D kTranslate = Matrix2D::Translate(3.0f, -2.0f);
  constexpr Matrix2D kMatrix = Matrix2D::Multiply(kTranslate, Matrix2D::Scale(2.0f, 4.0f));
  constexpr PointF kPoint{4.0f, 2.0f};
  constexpr auto kTransformed = kMatrix.TransformPoint(kPoint);
  static_assert(kTransformed.x == 11.0f && kTransformed.y == 6.0f);
  static_assert(Matrix2D::Identity().IsIdentity() && !kMatrix.IsIdentity());
  Matrix2D inverse;
  CHECK(kMatrix.Invert(inverse));
  const PointF original = inverse.TransformPoint(kTransformed);
  CHECK(original.x == kPoint.x && original.y == kPoint.y);

  const auto rotated = Matrix2D::Rotate(std::numbers::pi_v<float> / 2.0f);
  const PointF point = rotated.TransformPoint({3.0f, 0.0f});
  CHECK(std::abs(point.x) < 1e-5f && std::abs(point.y - 3.0f) < 1e-5f);
  const Rect bounds = Matrix2D::Translate(-0.25f, 0.75f).TransformBounds({1, 2, 3, 4});
  CHECK(bounds.x == 0 && bounds.y == 2 && bounds.width == 4 && bounds.height == 5);
  const Rect clamped = Matrix2D::Scale(1e8f, 1.0f).TransformBounds({0, 3, 1, 1});
  CHECK(clamped.x == 0 && clamped.width == std::numeric_limits<int16_t>::max());
  CHECK(!Matrix2D::Scale(0.0f, 1.0f).Invert(inverse));
  CHECK(!Matrix2D::Scale(1e-7f, 1.0f).Invert(inverse));
  CHECK(!Matrix2D::Translate(std::numeric_limits<float>::infinity(), 0.0f).Invert(inverse));
  return true;
}

bool ClearsAndCompositesPremultipliedPixels() {
  constexpr Color kHalfBlue = Color::FromHex(0x0000ff, 128);
  constexpr Color kHalfRed = Color::FromHex(0xff0000, 128);
  static_assert(kHalfRed.ToPremulArgb8888() == 0x80800000);
  static_assert(Color::FromPremulArgb8888(0x80800000).r == 255);
  static_assert(Color::FromPremulArgb8888(0).a == 0);
  uint32_t pixels[2][5];
  for (auto& row : pixels) {
    std::fill_n(row, 5, 0x11223344);
  }
  DrawCmd commands[3]{};
  DisplayList list(commands, 3);
  Canvas canvas(list, {0, 0, 3, 2});
  CHECK(canvas.FillRect(1, {0, 0, 3, 1}, kHalfBlue));
  CHECK(canvas.FillRect(2, {0, 0, 2, 1}, kHalfRed));
  CHECK(canvas.FillRect(3, {1, 0, 1, 1}, Color::FromHex(0xffffff, 0)));
  commands[2].blend_mode = BlendMode::kSrc;
  SoftwareRasterizer rasterizer;
  const Surface target = Surface::FromArgb8888(pixels[0], 3, 2, 5);
  CHECK(RenderToSurface(rasterizer, target, list) == RenderStatus::kOk);
  CHECK(pixels[0][0] == 0xc0800040 && pixels[0][1] == 0 && pixels[0][2] == 0x80000080);
  CHECK(pixels[1][0] == 0 && pixels[1][1] == 0 && pixels[1][2] == 0);
  CHECK(pixels[0][3] == 0x11223344 && pixels[0][4] == 0x11223344);
  CHECK(pixels[1][3] == 0x11223344 && pixels[1][4] == 0x11223344);
  return true;
}

bool RotatesAndTintsAlphaMasks() {
  const uint8_t mask[2][3]{{255, 0, 0xff}, {128, 64, 0xff}};
  const SurfaceView src = SurfaceView::FromAlpha8(mask[0], 2, 2, 3);
  uint32_t rgba[4][6]{};
  uint8_t alpha[4][6]{};
  alpha[3][5] = 123;
  DrawCmd command{};
  DisplayList list(&command, 1);
  Canvas canvas(list, {0, 0, 4, 4});
  constexpr Matrix2D kRotate{0.0f, 1.0f, -1.0f, 0.0f, 3.0f, 1.0f};
  CHECK(canvas.AlphaMaskTransform(1, src, kRotate, Color::FromHex(0x00ff00, 128),
                                  SampleMode::kNearest));
  SoftwareRasterizer rasterizer;
  CHECK(RenderToSurface(rasterizer, Surface::FromArgb8888(rgba[0], 4, 4, 6), list) ==
        RenderStatus::kOk);
  CHECK(rgba[1][2] == 0x80008000 && rgba[1][1] == 0x40004000);
  CHECK(rgba[2][2] == 0 && rgba[2][1] == 0x20002000 && rgba[2][3] == 0);

  CHECK(RenderToSurface(rasterizer, Surface::FromAlpha8(alpha[0], 4, 4, 6), list,
                        Color::FromHex(0, 128)) == RenderStatus::kOk);
  CHECK(alpha[1][2] == 192 && alpha[1][1] == 160 && alpha[2][1] == 144);
  CHECK(alpha[2][2] == 128 && alpha[3][5] == 123);
  return true;
}

bool SamplesTransparentEdgesInPremultipliedSpace() {
  constexpr uint32_t kSource[]{0xffff0000, 0x00000000, 0xffffffff};
  const SurfaceView src = SurfaceView::FromArgb8888(kSource, 2, 1, 3);
  DrawCmd command{};
  DisplayList list(&command, 1);
  Canvas canvas(list, {0, 0, 5, 1});
  constexpr Matrix2D kScale = Matrix2D::Scale(2.0f, 1.0f);
  CHECK(!canvas.BlitTransform(1, src, Matrix2D::Scale(0.0f, 1.0f)));
  CHECK(!canvas.BlitTransform(1, {}, kScale) && list.Count() == 0);
  CHECK(canvas.BlitTransform(1, src, kScale));
  uint32_t result[6]{0, 0, 0, 0, 0, 0x11223344};
  const Surface target = Surface::FromArgb8888(result, 5, 1, 6);
  SoftwareRasterizer rasterizer;
  CHECK(RenderToSurface(rasterizer, target, list) == RenderStatus::kOk);
  CHECK(result[0] == 0xbfbf0000 && result[1] == 0xbfbf0000 && result[2] == 0x40400000);
  CHECK(result[3] == 0 && result[4] == 0 && result[5] == 0x11223344);

  list.Clear();
  CHECK(canvas.BlitTransform(1, src, kScale, SampleMode::kNearest, 0, BlendMode::kSrc, 128));
  CHECK(RenderToSurface(rasterizer, target, list, kWhite) == RenderStatus::kOk);
  CHECK(result[0] == 0x80800000 && result[1] == 0x80800000);
  CHECK(result[2] == 0 && result[3] == 0 && result[4] == 0xffffffff && result[5] == 0x11223344);
  return true;
}

bool AffineWideRowsMatchNarrowReference() {
  constexpr Rect kScreen{0, 0, 161, 45};
  constexpr int16_t kWidth = 17;
  constexpr int16_t kHeight = 11;
  constexpr int16_t kStride = kWidth + 2;
  std::array<uint16_t, kStride * kHeight> rgb{};
  std::array<uint16_t, kStride * kHeight> swapped{};
  std::array<uint32_t, kStride * kHeight> argb{};
  std::array<uint8_t, kStride * kHeight> alpha{};
  constexpr Color kPalette[]{Color::FromHex(0xd26419), Color::FromHex(0x405fed, 132),
                             Color::FromHex(0x293f76, 71), Color::FromHex(0, 0)};
  for (std::size_t i = 0; i < rgb.size(); ++i) {
    const Color color = kPalette[(i / 2 + i / kStride) % std::size(kPalette)];
    rgb[i] = color.ToRgb565();
    swapped[i] = color.ToRgb565Swapped();
    argb[i] = color.ToPremulArgb8888();
    alpha[i] = color.a;
  }
  const SurfaceView sources[]{
      SurfaceView::FromRgb565(rgb.data(), kWidth, kHeight, kStride),
      SurfaceView::FromRgb565(swapped.data(), kWidth, kHeight, kStride,
                             PixelFormat::kRgb565Swapped),
      SurfaceView::FromArgb8888(argb.data(), kWidth, kHeight, kStride),
      SurfaceView::FromAlpha8(alpha.data(), kWidth, kHeight, kStride),
  };
  constexpr float kInf = std::numeric_limits<float>::infinity();
  constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
  constexpr Matrix2D kOverflow{1.0f, -1e37f, 0.0f, 1.0f, 0.5f, 0.5f};
  Matrix2D inverse;
  CHECK(kOverflow.Invert(inverse));
  CHECK(std::isfinite(inverse.TransformPoint({0.5f, 0.5f}).y));
  CHECK(!std::isfinite(inverse.TransformPoint({kScreen.width - 0.5f, 0.5f}).y));
  const Matrix2D transforms[]{
      Matrix2D::Translate(19.5f, 7.0f),
      Matrix2D::Multiply(Matrix2D::Translate(68.5f, 8.25f), Matrix2D::Rotate(0.42f)),
      Matrix2D::Multiply(Matrix2D::Translate(85.0f, 7.5f), Matrix2D::Rotate(-0.64f)),
      {-2.0f, 0.5f, 0.75f, 1.5f, 104.25f, 2.0f},
      {1.0f, 1.0f, 0.0f, 1.0f, 25.0f, 4.5f},
      {-1.0f, 1.0f, 0.0f, -1.0f, 63.0f, 8.5f},
      {1.0f, 0.125f, 3.0f, 1.0f, 108.0f, 1.25f},
      {1e3f, -1e-3f, 0.0f, 1e-3f, -12.25f, 12.5f},
      {1.0f, 0.25f, 0.0f, 1.0f, 10000.0f, 8.0f},
      kOverflow,
      Matrix2D::Scale(1e-8f, 1.0f),
      Matrix2D::Translate(kInf, 0.0f),
      {.b = kNan},
  };
  constexpr BlendMode kBlendModes[]{BlendMode::kSrcOver, BlendMode::kSrc,
#if MCUI_RENDER_EFFECTS
                                    BlendMode::kDstIn, BlendMode::kSrcIn,
#endif
  };
  const auto draw_narrow = [](const Surface& target, Rect clip, Point origin, const DrawCmd& cmd,
                              const IMaskSpanProvider* mask) {
    SoftwareRasterizer rasterizer;
    for (int x = clip.x; x < clip.Right(); x += 31) {
      const Rect narrow{static_cast<int16_t>(x), clip.y,
                        static_cast<int16_t>(std::min(31, clip.Right() - x)), clip.height};
      rasterizer.Draw(target, origin, narrow, cmd, mask);
    }
  };
  DrawCmd cmd{.type = CmdType::kBlitSurface,
              .bounds = kScreen,
              .clip = kScreen,
              .color = Color::FromHex(0xb035ca, 197),
              .payload = {.blit_surface = {}},
              .dither = true};
  auto& blit = cmd.payload.blit_surface;
  for (const auto& src : sources) {
    blit.src = src;
    for (const auto& transform : transforms) {
      blit.transform = transform;
      for (auto sample : {SampleMode::kNearest, SampleMode::kBilinear}) {
        blit.sample_mode = sample;
        for (auto edge : {EdgeMode::kTransparent, EdgeMode::kClamp}) {
          blit.edge_mode = edge;
          for (auto blend : kBlendModes) {
            cmd.blend_mode = blend;
            for (uint8_t opacity : {uint8_t{0}, uint8_t{137}, uint8_t{255}}) {
              blit.opacity = opacity;
              for (bool tiled : {false, true}) {
                const auto check = [&](PixelFormat format, auto background) {
                  return RasterMatchesReference(kScreen, kScreen, cmd, format, background,
                                               nullptr, tiled, draw_narrow);
                };
                CHECK(check(PixelFormat::kRgb565, kBlue565));
                CHECK(check(PixelFormat::kRgb565Swapped, uint16_t{0x1f00}));
                CHECK(check(PixelFormat::kArgb8888, uint32_t{0xba75634a}));
                CHECK(check(PixelFormat::kAlpha8, uint8_t{93}));
              }
            }
          }
        }
      }
    }
  }
  return true;
}

bool ArgbFlatBilinearMatchesReference() {
  constexpr Rect kScreen{0, 0, 12, 7};
  constexpr int16_t kWidth = 9;
  constexpr int16_t kHeight = 4;
  constexpr int16_t kStride = kWidth + 1;
  constexpr uint32_t kFlat[]{0, 0x80402010, 0xff884422};
  std::array<uint32_t, kStride * kHeight> texels{};
  for (int y = 0; y < kHeight; ++y) {
    for (int x = 0; x < kWidth; ++x) {
      texels[y * kStride + x] = kFlat[x / 3];
    }
  }
  texels[3 * kStride + 4] = 0x28181810;
  const auto src = SurfaceView::FromArgb8888(texels.data(), kWidth, kHeight, kStride);
  for (auto edge : {EdgeMode::kTransparent, EdgeMode::kClamp}) {
    DrawCmd cmd{};
    DisplayList list(&cmd, 1);
    Canvas canvas(list, kScreen);
    CHECK(canvas.BlitTransform(1, src, Matrix2D::Translate(0.25f, 0.75f), SampleMode::kBilinear,
                               0, BlendMode::kSrc, 255, false, {}, edge));
    cmd.bounds = kScreen;
    constexpr uint32_t kBackground = 0x9c365544;
    std::array<uint32_t, kScreen.Area()> actual;
    actual.fill(kBackground);
    auto expected = actual;
    const auto read = [&](int x, int y) -> uint32_t {
      if (edge == EdgeMode::kClamp) {
        x = std::clamp(x, 0, kWidth - 1);
        y = std::clamp(y, 0, kHeight - 1);
      }
      return x >= 0 && x < kWidth && y >= 0 && y < kHeight ? texels[y * kStride + x] : 0;
    };
    const float pad = edge == EdgeMode::kTransparent ? 0.5f : 0.0f;
    for (int y = 0; y < kScreen.height; ++y) {
      for (int x = 0; x < kScreen.width; ++x) {
        const float px = x + 0.25f;
        const float py = y - 0.25f;
        if (px < -pad || px >= kWidth + pad || py < -pad || py >= kHeight + pad) {
          continue;
        }
        const uint32_t p00 = read(x - 1, y - 1);
        const uint32_t p10 = read(x, y - 1);
        const uint32_t p01 = read(x - 1, y);
        const uint32_t p11 = read(x, y);
        uint32_t result = 0;
        for (int shift = 0; shift < 32; shift += 8) {
          const auto channel = [shift](uint32_t texel) -> float { return (texel >> shift) & 255; };
          const float top = std::lerp(channel(p00), channel(p10), 0.75f);
          const float bottom = std::lerp(channel(p01), channel(p11), 0.75f);
          const auto value = static_cast<uint32_t>(std::lerp(top, bottom, 0.25f) + 0.5f);
          result |= value << shift;
        }
        expected[y * kScreen.width + x] = result;
      }
    }
    SoftwareRasterizer rasterizer;
    rasterizer.Draw(Surface::FromArgb8888(actual.data(), kScreen.width, kScreen.height,
                                          kScreen.width), {}, kScreen, cmd, nullptr);
    CHECK(actual == expected);
    CHECK(actual[kScreen.width + 1] == kFlat[0] && actual[kScreen.width + 4] == kFlat[1] &&
          actual[kScreen.width + 7] == kFlat[2]);
    CHECK(actual[kScreen.width + 3] != kFlat[0] && actual[kScreen.width + 3] != kFlat[1]);
  }
  return true;
}

bool AxisAlignedRgb565MatchesReference() {
  constexpr Rect kScreen{0, 0, 22, 15};
  constexpr int16_t kWidth = 5;
  constexpr int16_t kHeight = 4;
  constexpr int kSourceStride = kWidth * 2 + 2;
  constexpr int kTargetStride = kScreen.width * 2 + 2;
  constexpr uint16_t kBackground = 0xa259;
  constexpr uint8_t kPadding = 0xac;
  constexpr std::array<uint16_t, kWidth * kHeight> kTexels{
      0x0000, 0xffff, 0x001f, 0xf800, 0x07e0, 0xffff, 0x1234, 0xf800, 0x361c, 0x001f,
      0x07e0, 0x001f, 0xde28, 0x0000, 0xffff, 0xf800, 0x07e0, 0xffff, 0x8b15, 0x1234};
  constexpr Matrix2D kTransform{.a = 3.125f, .d = 2.375f, .tx = 2.1875f, .ty = 1.25f};
  Matrix2D inverse;
  CHECK(kTransform.Invert(inverse));
  const auto texel = [&](int x, int y) { return kTexels[y * kWidth + x]; };
  SoftwareRasterizer rasterizer;
  constexpr PixelFormat kFormats[]{PixelFormat::kRgb565, PixelFormat::kRgb565Swapped};
  for (auto sample : {SampleMode::kNearest, SampleMode::kBilinear}) {
    std::array<uint16_t, kScreen.Area()> native_result{};
    for (auto src_format : kFormats) {
      alignas(uint16_t) std::array<uint8_t, 2 + kSourceStride * kHeight> src_bytes;
      src_bytes.fill(kPadding);
      for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
          const uint16_t pixel = Encode(texel(x, y), src_format);
          std::memcpy(src_bytes.data() + 2 + y * kSourceStride + x * 2, &pixel, sizeof(pixel));
        }
      }
      const SurfaceView src{src_bytes.data() + 2, kWidth, kHeight, kSourceStride, src_format};
      for (auto dst_format : kFormats) {
        DrawCmd cmd{};
        DisplayList list(&cmd, 1);
        Canvas canvas(list, kScreen);
        CHECK(canvas.BlitTransform(1, src, kTransform, sample, 0, BlendMode::kSrc, 255, false,
                                   {}, EdgeMode::kClamp));
        alignas(uint16_t) std::array<uint8_t, 2 + kTargetStride * kScreen.height> bytes;
        bytes.fill(kPadding);
        const uint16_t background = Encode(kBackground, dst_format);
        const auto target = Surface::FromBytes(bytes.data() + 2, kScreen.width, kScreen.height,
                                               kTargetStride, dst_format);
        for (int y = 0; y < kScreen.height; ++y) {
          for (int x = 0; x < kScreen.width; ++x) {
            std::memcpy(target.RowBytes(y) + x * 2, &background, sizeof(background));
          }
        }
        rasterizer.Draw(target, {}, kScreen, cmd, nullptr);
        CHECK(bytes[0] == kPadding && bytes[1] == kPadding);
        for (int y = 0; y < kScreen.height; ++y) {
          const uint8_t* row = target.RowBytes(y);
          CHECK(row[kScreen.width * 2] == kPadding && row[kScreen.width * 2 + 1] == kPadding);
          for (int x = 0; x < kScreen.width; ++x) {
            uint16_t pixel;
            std::memcpy(&pixel, row + x * 2, sizeof(pixel));
            pixel = Encode(pixel, dst_format);
            auto& canonical = native_result[y * kScreen.width + x];
            if (src_format == PixelFormat::kRgb565 && dst_format == PixelFormat::kRgb565) {
              canonical = pixel;
            }
            CHECK(pixel == canonical);
            const PointF p = inverse.TransformPoint({x + 0.5f, y + 0.5f});
            if (p.x < 0 || p.y < 0 || p.x >= kWidth || p.y >= kHeight) {
              CHECK(pixel == kBackground);
              continue;
            }
            if (sample == SampleMode::kNearest) {
              CHECK(pixel == texel(static_cast<int>(p.x), static_cast<int>(p.y)));
              continue;
            }
            const float u = std::clamp(p.x - 0.5f, 0.0f, kWidth - 1.0f);
            const float v = std::clamp(p.y - 0.5f, 0.0f, kHeight - 1.0f);
            const int x0 = static_cast<int>(u);
            const int y0 = static_cast<int>(v);
            const int x1 = std::min(x0 + 1, kWidth - 1);
            const int y1 = std::min(y0 + 1, kHeight - 1);
            const auto c00 = Rgb565Channels(texel(x0, y0));
            const auto c10 = Rgb565Channels(texel(x1, y0));
            const auto c01 = Rgb565Channels(texel(x0, y1));
            const auto c11 = Rgb565Channels(texel(x1, y1));
            const auto actual = Rgb565Channels(pixel);
            for (std::size_t c = 0; c < actual.size(); ++c) {
              const float top = std::lerp<float>(c00[c], c10[c], u - x0);
              const float bottom = std::lerp<float>(c01[c], c11[c], u - x0);
              const long reference = std::lround(std::lerp(top, bottom, v - y0));
              CHECK(std::abs(actual[c] - reference) <= 1);
            }
          }
        }
      }
    }
  }
  return true;
}

bool AxisAlignedRgb565ReplayMatches() {
  constexpr Rect kScreen{0, 0, 85, 79};
  constexpr Rect kDirty{19, 11, 49, 58};
  constexpr int16_t kStripRows = 32;
  constexpr uint16_t kFlat = 0x3cd7;
  constexpr Matrix2D kTransform{.a = 9.75f, .d = 12.125f, .tx = 4.125f, .ty = 3.25f};
  for (auto format : {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped}) {
    constexpr int16_t kWidth = 8;
    constexpr int16_t kHeight = 6;
    std::array<uint16_t, kWidth * kHeight> texels;
    texels.fill(Encode(kFlat, format));
    for (int y = 0; y < kHeight; ++y) {
      for (int x = 4; x < kWidth; ++x) {
        const uint16_t color = (x + 3 * y) % 2 == 0 ? 0xed05 : 0x11fe;
        texels[y * kWidth + x] = Encode(color, format);
      }
    }
    const auto src = SurfaceView::FromRgb565(texels.data(), kWidth, kHeight, kWidth, format);
    for (auto sample : {SampleMode::kNearest, SampleMode::kBilinear}) {
      StaticDisplayList<2> commands;
      Canvas canvas(commands.List(), kScreen);
      CHECK(canvas.Clear(1, kBlack));
      CHECK(canvas.BlitTransform(2, src, kTransform, sample, 0, BlendMode::kSrcOver, 255, false,
                                 {}, EdgeMode::kClamp));
      const DisplayCaps caps{.width = kScreen.width, .height = kScreen.height, .format = format};
      HeadlessBackend direct_backend(caps);
      HeadlessBackend strip_backend(caps);
      SoftwareRasterizer rasterizer;
      std::array<uint16_t, kScreen.Area()> direct_pixels{};
      std::array<uint16_t, kScreen.width * kStripRows> strips[2]{};
      DrawCmd direct_history[2]{};
      DrawCmd strip_history[2]{};
      Compositor direct(direct_backend, rasterizer,
                        {.primary_surface = {direct_pixels.data(), kScreen.width, kScreen.height,
                                             kScreen.width, format},
                         .prev_cmd_storage = direct_history,
                         .prev_cmd_capacity = std::size(direct_history)});
      Compositor strip(strip_backend, rasterizer,
                       {.mode = RenderMode::kPartialStrip,
                        .primary_surface = {strips[0].data(), kScreen.width, kStripRows,
                                            kScreen.width, format},
                        .secondary_surface = {strips[1].data(), kScreen.width, kStripRows,
                                              kScreen.width, format},
                        .prev_cmd_storage = strip_history,
                        .prev_cmd_capacity = std::size(strip_history)});
      CHECK(direct.RenderFrame(commands.List()).full_frame &&
            strip.RenderFrame(commands.List()).full_frame);
      CHECK(strip_backend.PresentCallCount() == 3);
      std::array<uint16_t, kScreen.Area()> full;
      std::copy_n(direct_backend.Framebuffer(), full.size(), full.data());
      CHECK(std::equal(full.begin(), full.end(), strip_backend.Framebuffer()));
      for (int y = 4; y < 74; ++y) {
        for (int x = 5; x < 38; ++x) {
          CHECK(full[y * kScreen.width + x] == Encode(kFlat, format));
        }
      }
      direct.Invalidate(kDirty);
      strip.Invalidate(kDirty);
      CHECK(direct.RenderFrame(commands.List()).dirty_pixels == kDirty.Area());
      CHECK(strip.RenderFrame(commands.List()).dirty_pixels == kDirty.Area());
      CHECK(std::equal(full.begin(), full.end(), direct_backend.Framebuffer()));
      CHECK(std::equal(full.begin(), full.end(), strip_backend.Framebuffer()));
    }
  }
  return true;
}

bool AxisAlignedRgb565ScaleLimits() {
  constexpr Rect kPixel{0, 0, 1, 1};
  constexpr uint16_t kTexels[]{0x0000, 0x1000};
  constexpr uint16_t kFlat[]{0x21f7};
  const auto probe = [&](const SurfaceView& src, const Matrix2D& transform, Rect bounds, Rect clip,
                         uint16_t expected) {
    Matrix2D inverse;
    CHECK(transform.Invert(inverse));
    std::array<uint16_t, 3> pixels;
    pixels.fill(kBlue565);
    const Surface target{pixels.data(), clip.width, 1, 3};
    const DrawCmd cmd{.type = CmdType::kBlitSurface,
                      .bounds = bounds,
                      .clip = bounds,
                      .payload = {.blit_surface = {.src = src,
                                                  .transform = transform,
                                                  .sample_mode = SampleMode::kBilinear,
                                                  .opacity = 255,
                                                  .edge_mode = EdgeMode::kClamp}}};
    SoftwareRasterizer rasterizer;
    rasterizer.Draw(target, {clip.x, clip.y}, clip, cmd, nullptr);
    CHECK(pixels[0] == expected);
    CHECK(pixels[1] == kBlue565 && pixels[2] == kBlue565);
    return true;
  };
  const auto flat = SurfaceView::FromRgb565(kFlat, 1, 1, 1);
  const auto wide = SurfaceView::FromRgb565(kTexels, 2, 1, 2);
  const auto tall = SurfaceView::FromRgb565(kTexels, 1, 2, 1);
  CHECK(probe(flat, Matrix2D::Scale(1.25f, 0.75f), kPixel, kPixel, kFlat[0]));

  constexpr Matrix2D kWithinBounds{.a = 0x1p-19f, .d = 8.0f,
                                    .tx = 0.5f - 0.75f * 0x1p-19f};
  constexpr Rect kTwo{0, 0, 2, 1};
  constexpr Rect kThree{0, 0, 3, 1};
  CHECK(probe(wide, kWithinBounds, kTwo, kTwo, 0x0800));
  CHECK(probe(wide, kWithinBounds, kTwo, kPixel, 0x0800));
  CHECK(probe(wide, kWithinBounds, kThree, kThree, 0));
  CHECK(probe(wide, kWithinBounds, kThree, kPixel, 0));

  constexpr Rect kOffset{4, 0, 1, 1};
  Matrix2D far_anchor = kWithinBounds;
  far_anchor.tx = 4.5f - 0.75f * far_anchor.a;
  CHECK(probe(wide, far_anchor, kOffset, kOffset, 0x0800));
  for (float scale : {0x1p18f, 0x1p-21f}) {
    const float translation = 0.5f - 0.75f * scale;
    CHECK(probe(wide, {.a = scale, .d = 8.0f, .tx = translation}, kPixel, kPixel, 0));
    CHECK(probe(tall, {.a = 8.0f, .d = scale, .ty = translation}, kPixel, kPixel, 0));
  }
  return true;
}

bool AxisAlignedRgb565LargeOffsetMatchesReference() {
  constexpr Rect kScreen{16384, 0, 5, 1};
  constexpr Rect kClip{16385, 0, 1, 1};
  constexpr Matrix2D kTransform{.a = 2.0f + 0x1p-16f, .tx = 16384.0f};
  constexpr uint16_t kTexels[]{0x0000, 0x07e0};
  const auto src = SurfaceView::FromRgb565(kTexels, 2, 1, 2);
  DrawCmd cmd{};
  DisplayList list(&cmd, 1);
  Canvas canvas(list, kScreen);
  CHECK(canvas.BlitTransform(1, src, kTransform, SampleMode::kBilinear, 0, BlendMode::kSrcOver,
                             255, false, {}, EdgeMode::kClamp));
  CHECK(list.Count() == 1);
  std::array<uint16_t, kScreen.Area()> full{};
  uint16_t clipped = kBlue565;
  SoftwareRasterizer rasterizer;
  rasterizer.Draw({full.data(), kScreen.width, 1, kScreen.width}, {kScreen.x, kScreen.y},
                  kScreen, cmd, nullptr);
  rasterizer.Draw({&clipped, 1, 1, 1}, {kClip.x, kClip.y}, kClip, cmd, nullptr);
  CHECK(clipped == full[kClip.x - kScreen.x]);
  Matrix2D inverse;
  CHECK(kTransform.Invert(inverse));
  const auto p = inverse.TransformPoint({kClip.x + 0.5f, kClip.y + 0.5f});
  const long green = std::lround(63 * std::clamp(p.x - 0.5f, 0.0f, 1.0f));
  const auto channels = Rgb565Channels(clipped);
  CHECK(channels[0] == 0 && std::abs(channels[1] - green) <= 1 && channels[2] == 0);
  return true;
}

bool AxisAlignedRgb565WideCommandsFallBack() {
  constexpr int16_t kSrcExtent = 1024;
  constexpr int16_t kDstExtent = 2 * kSrcExtent;
  constexpr float kScale = 2.0f - 0x1p-16f;
  std::array<uint16_t, kSrcExtent> texels{};
  texels[1] = 0x1000;
  SoftwareRasterizer rasterizer;
  for (bool vertical : {false, true}) {
    const Rect view = vertical ? Rect{0, 0, 1, kDstExtent} : Rect{0, 0, kDstExtent, 1};
    const Rect clip = vertical ? Rect{0, 1, 1, 1} : Rect{1, 0, 1, 1};
    const Rect short_view = vertical ? Rect{0, 0, 1, 4} : Rect{0, 0, 4, 1};
    const Size src_size = vertical ? Size{1, kSrcExtent} : Size{kSrcExtent, 1};
    const auto src = SurfaceView::FromRgb565(texels.data(), src_size.width, src_size.height,
                                            src_size.width);
    const auto transform = Matrix2D::Scale(vertical ? 1.0f : kScale, vertical ? kScale : 1.0f);
    DrawCmd cmd{};
    DisplayList list(&cmd, 1);
    Canvas canvas(list, view);
    CHECK(canvas.BlitTransform(1, src, transform, SampleMode::kBilinear, 0, BlendMode::kSrcOver,
                               255, false, {}, EdgeMode::kClamp));
    CHECK(list.Count() == 1 && cmd.bounds.Contains(view));
    std::array<uint16_t, kDstExtent> full;
    full.fill(kBlue565);
    uint16_t clipped = kBlue565;
    const Surface pixel{&clipped, 1, 1, 1};
    rasterizer.Draw({full.data(), view.width, view.height, view.width}, {}, view, cmd, nullptr);
    rasterizer.Draw(pixel, {clip.x, clip.y}, clip, cmd, nullptr);
    CHECK(full[1] == 0 && clipped == full[1]);

    list.Clear();
    Canvas short_canvas(list, short_view);
    CHECK(short_canvas.BlitTransform(1, src, transform, SampleMode::kBilinear, 0,
                                     BlendMode::kSrcOver, 255, false, {}, EdgeMode::kClamp));
    CHECK(list.Count() == 1 && short_view.Contains(cmd.bounds));
    rasterizer.Draw(pixel, {clip.x, clip.y}, clip, cmd, nullptr);
    CHECK(clipped == 0x0800);
  }
  return true;
}

bool DitherIsAnchoredToDeviceCoordinates(PixelFormat format) {
  constexpr Rect kScreen{0, 0, 13, 11};
  constexpr Rect kImage{3, 2, 9, 7};
  constexpr uint32_t kSourcePixel = 0xff7b797b;
  std::array<uint32_t, 10 * kImage.height> image;
  image.fill(kSourcePixel);
  const auto src = SurfaceView::FromArgb8888(image.data(), kImage.width, kImage.height, 10);
  DrawCmd commands[1]{};
  DisplayList list(commands, 1);
  Canvas canvas(list, kScreen);
  CHECK(canvas.BlitSurface(1, src, {kImage.x, kImage.y}, 0, BlendMode::kSrcOver, true));

  constexpr DisplayCaps kCaps{.width = kScreen.width, .height = kScreen.height};
  DisplayCaps caps = kCaps;
  caps.format = format;
  HeadlessBackend direct_backend(caps);
  HeadlessBackend strip_backend(caps);
  SoftwareRasterizer rasterizer;
  uint16_t direct_pixels[15 * kScreen.height]{};
  uint16_t strips[2][4 * 3]{};
  DrawCmd histories[2]{};
  Compositor direct(direct_backend, rasterizer,
                    {.primary_surface = {direct_pixels, kScreen.width, kScreen.height, 15, format},
                     .prev_cmd_storage = histories,
                     .prev_cmd_capacity = 1});
  Compositor strip(strip_backend, rasterizer,
                   {.mode = RenderMode::kPartialStrip,
                    .primary_surface = {strips[0], 4, 3, 4, format},
                    .secondary_surface = {strips[1], 4, 3, 4, format},
                    .prev_cmd_storage = histories + 1,
                    .prev_cmd_capacity = 1});
  CHECK(direct.RenderFrame(list).replayed_pixels == kImage.Area());
  CHECK(strip.RenderFrame(list).replayed_pixels == kImage.Area());
  CHECK(std::equal(direct_backend.Framebuffer(), direct_backend.Framebuffer() + kScreen.Area(),
                   strip_backend.Framebuffer()));
  constexpr int kBayer[4][4]{{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  for (int y = kImage.y; y < kImage.Bottom(); ++y) {
    for (int x = kImage.x; x < kImage.Right(); ++x) {
      const int threshold = kBayer[y % 4][x % 4];
      const uint16_t red_blue = threshold >= 10 ? 16 : 15;
      const uint16_t green = threshold >= 12 ? 31 : 30;
      const uint16_t expected = (red_blue << 11) | (green << 5) | red_blue;
      CHECK(direct_backend.Framebuffer()[y * kScreen.width + x] == Encode(expected, format));
    }
  }
  const Rect moved_dirty{5, 4, 5, 5};
  direct.Invalidate(moved_dirty);
  strip.Invalidate(moved_dirty);
  CHECK(direct.RenderFrame(list).status == RenderStatus::kOk);
  CHECK(strip.RenderFrame(list).status == RenderStatus::kOk);
  CHECK(std::equal(direct_backend.Framebuffer(), direct_backend.Framebuffer() + kScreen.Area(),
                   strip_backend.Framebuffer()));
  return true;
}
}

bool RunTests() {
  return AntialiasesLinesAndRoundCaps() && AntialiasesRoundedCornersAndBorderTransitions() &&
         RoundRectScanlinesMatchReference() && OpaqueRoundRectBordersMatchReference() &&
         AlphaRoundRectMatchesReference() && RoundRectNonLegacyPaintMatchesReference() &&
         RoundRectSrcPreservesZeroAlphaRgb() && AlphaFillRectMatchesReference() &&
         AntialiasesArcRadiusAndAngularEnds() &&
         ArcScanlinesMatchOnRoundScreen() && ThickArcScanlinesMatchAcrossSweeps() &&
         ArcScanlinesMatchAtGeometryLimits() &&
         ArcScanlinesMatchAcrossPaintModes() && PartialArcBoundsContainAntialiasing() &&
         ColorLerpClampsAndRounds() &&
         BlendsPackedMasksExactly(PixelFormat::kRgb565) &&
         BlendsPackedMasksExactly(PixelFormat::kRgb565Swapped) &&
         RejectsInvalidMasksAndComparesPayloadFields() && RenderModesMatch(PixelFormat::kRgb565) &&
         RenderModesMatch(PixelFormat::kRgb565Swapped) &&
         MatrixMathRejectsSingularAndNonfiniteValues() &&
         ClearsAndCompositesPremultipliedPixels() && RotatesAndTintsAlphaMasks() &&
         SamplesTransparentEdgesInPremultipliedSpace() && AffineWideRowsMatchNarrowReference() &&
         ArgbFlatBilinearMatchesReference() && AxisAlignedRgb565MatchesReference() &&
         AxisAlignedRgb565ReplayMatches() && AxisAlignedRgb565ScaleLimits() &&
         AxisAlignedRgb565LargeOffsetMatchesReference() &&
         AxisAlignedRgb565WideCommandsFallBack() &&
         DitherIsAnchoredToDeviceCoordinates(PixelFormat::kRgb565) &&
         DitherIsAnchoredToDeviceCoordinates(PixelFormat::kRgb565Swapped);
}
