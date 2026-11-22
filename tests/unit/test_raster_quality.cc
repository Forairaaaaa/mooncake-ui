#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <numbers>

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

uint16_t Encode(uint16_t pixel, PixelFormat format) {
  return format == PixelFormat::kRgb565 ? pixel
                                       : static_cast<uint16_t>((pixel << 8) | (pixel >> 8));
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
         AntialiasesArcRadiusAndAngularEnds() && BlendsPackedMasksExactly(PixelFormat::kRgb565) &&
         BlendsPackedMasksExactly(PixelFormat::kRgb565Swapped) &&
         RejectsInvalidMasksAndComparesPayloadFields() && RenderModesMatch(PixelFormat::kRgb565) &&
         RenderModesMatch(PixelFormat::kRgb565Swapped) &&
         MatrixMathRejectsSingularAndNonfiniteValues() &&
         ClearsAndCompositesPremultipliedPixels() && RotatesAndTintsAlphaMasks() &&
         SamplesTransparentEdgesInPremultipliedSpace() &&
         DitherIsAnchoredToDeviceCoordinates(PixelFormat::kRgb565) &&
         DitherIsAnchoredToDeviceCoordinates(PixelFormat::kRgb565Swapped);
}
