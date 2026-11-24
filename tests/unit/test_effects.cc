#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>

#include "../../src/render/pixel_encoding.h"
#include "headless_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/effects.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace {

using namespace mcui::render;

#define CHECK(...)                                                         \
  do {                                                                     \
    if (!(__VA_ARGS__)) {                                                  \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                        \
    }                                                                      \
  } while (false)

constexpr PixelFormat kFormats[] = {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped,
                                    PixelFormat::kArgb8888, PixelFormat::kAlpha8};

Color Decode565(Color input) {
  const auto expand = [](int channel, int shift) {
    const int high = channel >> shift;
    return static_cast<uint8_t>((high << shift) | (high >> (8 - 2 * shift)));
  };
  return {expand(input.r, 3), expand(input.g, 2), expand(input.b, 3), 255};
}

uint32_t Pack(Color value) {
  return (uint32_t{value.a} << 24) | (uint32_t{value.r} << 16) | (uint32_t{value.g} << 8) |
         value.b;
}

uint32_t Pack(Color value, PixelFormat format) {
  switch (format) {
    case PixelFormat::kRgb565:
      return value.ToRgb565();
    case PixelFormat::kRgb565Swapped:
      return value.ToRgb565Swapped();
    case PixelFormat::kArgb8888:
      return Pack(value);
    case PixelFormat::kAlpha8:
      return value.a;
  }
  return 0;
}

void SetPixel(const Surface& surface, Point point, uint32_t value) {
  switch (surface.format) {
    case PixelFormat::kRgb565:
    case PixelFormat::kRgb565Swapped:
      surface.RowPtr(point.y)[point.x] = static_cast<uint16_t>(value);
      break;
    case PixelFormat::kArgb8888:
      surface.RowArgb8888(point.y)[point.x] = value;
      break;
    case PixelFormat::kAlpha8:
      surface.RowAlpha8(point.y)[point.x] = static_cast<uint8_t>(value);
      break;
  }
}

uint32_t GetPixel(const Surface& surface, Point point) {
  switch (surface.format) {
    case PixelFormat::kRgb565:
    case PixelFormat::kRgb565Swapped:
      return surface.RowPtr(point.y)[point.x];
    case PixelFormat::kArgb8888:
      return surface.RowArgb8888(point.y)[point.x];
    case PixelFormat::kAlpha8:
      return surface.RowAlpha8(point.y)[point.x];
  }
  return 0;
}

bool Div255MatchesRoundedDivision() {
  for (uint32_t value = 0; value <= 65025; ++value) {
    CHECK(detail::Div255Round(value) == (value + 127) / 255);
  }
  return true;
}

bool ExactBlendChannels() {
  constexpr Color kSrc{42, 131, 100, 157};
  constexpr Color kDst{132, 54, 106, 185};
  const uint32_t source = Pack(kSrc);
  SoftwareRasterizer rasterizer;
  for (const PixelFormat format : kFormats) {
    const bool opaque = BytesPerPixel(format) == 2;
    const Color dst = opaque ? Decode565(kDst) : kDst;
    const auto multiply = [&](int s, int d) {
      return (s * d + s * (255 - dst.a) + d * (255 - kSrc.a) + 127) / 255;
    };
    const auto screen = [](int s, int d) { return s + d - (s * d + 127) / 255; };
    const uint8_t out_alpha = screen(kSrc.a, dst.a);
    const auto apply = [&](auto operation, uint8_t alpha) -> Color {
      return {static_cast<uint8_t>(operation(kSrc.r, dst.r)),
              static_cast<uint8_t>(operation(kSrc.g, dst.g)),
              static_cast<uint8_t>(operation(kSrc.b, dst.b)), alpha};
    };
    const uint8_t masked_alpha = (kSrc.a * dst.a + 127) / 255;
    const Color expected[] = {
        apply([](int s, int d) { return std::min(255, s + d); }, std::min(255, kSrc.a + dst.a)),
        apply(multiply, out_alpha),
        apply(screen, out_alpha),
        apply([&](int, int d) { return (d * kSrc.a + 127) / 255; }, masked_alpha),
        apply([&](int s, int) { return (s * dst.a + 127) / 255; }, masked_alpha),
    };
    alignas(4) uint8_t output[4]{};
    const Surface target = Surface::FromBytes(output, 1, 1, BytesPerPixel(format), format);
    DrawCmd storage[1]{};
    DisplayList list(storage, std::size(storage));
    Canvas canvas(list, {0, 0, 1, 1});
    for (std::size_t i = 0; i < std::size(expected); ++i) {
      const auto mode = static_cast<BlendMode>(i + static_cast<uint8_t>(BlendMode::kAdd));
      list.Clear();
      CHECK(canvas.BlitSurface(1, SurfaceView::FromArgb8888(&source, 1, 1, 1), {}, 0, mode));
      SetPixel(target, {}, Pack(dst, format));
      CHECK(RenderToSurface(rasterizer, target, list, {}, false) == RenderStatus::kOk);
      CHECK(GetPixel(target, {}) == Pack(expected[i], format));
    }
  }
  return true;
}

bool MultiplyClampsNonPremultipliedInputs() {
  constexpr uint32_t kSource = 0x01ff8000;
  uint32_t output = 0x02ffffff;
  const Surface target = Surface::FromArgb8888(&output, 1, 1, 1);
  DrawCmd storage[1]{};
  DisplayList list(storage, std::size(storage));
  Canvas canvas(list, {0, 0, 1, 1});
  SoftwareRasterizer rasterizer;
  CHECK(canvas.BlitSurface(1, SurfaceView::FromArgb8888(&kSource, 1, 1, 1), {}, 0,
                           BlendMode::kMultiply));
  CHECK(RenderToSurface(rasterizer, target, list, {}, false) == RenderStatus::kOk);
  CHECK(output == 0x03fffffe);
  return true;
}

bool MasksWriteZeroCoverage() {
  constexpr Rect kBounds{0, 0, 4, 3};
  uint8_t coverage[]{255, 0};
  uint32_t output[kBounds.Area()]{};
  const Surface target = Surface::FromArgb8888(output, 4, 3, 4);
  DrawCmd storage[1]{};
  DisplayList list(storage, std::size(storage));
  Canvas canvas(list, kBounds);
  SoftwareRasterizer rasterizer;
  for (const BlendMode mode : {BlendMode::kDstIn, BlendMode::kSrcIn}) {
    list.Clear();
    std::fill(std::begin(output), std::end(output), uint32_t{0xff4080c0});
    CHECK(canvas.AlphaMaskTransform(1, SurfaceView::FromAlpha8(coverage, 2, 1, 2),
                                   Matrix2D::Translate(1, 1), Color::FromHex(0xffffff),
                                   SampleMode::kNearest, 0, mode));
    CHECK(RenderToSurface(rasterizer, target, list, {}, false) == RenderStatus::kOk);
    CHECK(GetPixel(target, {1, 1}) == (mode == BlendMode::kDstIn ? 0xff4080c0 : 0xffffffff));
    CHECK(GetPixel(target, {2, 1}) == 0);
    CHECK(GetPixel(target, {3, 1}) == 0xff4080c0);
  }
  const uint16_t red = 0xf800;
  uint16_t green = 0x07e0;
  const Surface rgb{&green, 1, 1, 1};
  list.Clear();
  CHECK(canvas.BlitSurface(1, SurfaceView::FromRgb565(&red, 1, 1, 1), {}, 0, BlendMode::kAdd));
  CHECK(RenderToSurface(rasterizer, rgb, list, {}, false) == RenderStatus::kOk);
  CHECK(green == 0xffe0);
  return true;
}

bool BlurFormatsAndBounds() {
  for (const PixelFormat format : kFormats) {
    alignas(4) std::array<uint8_t, 5 * 3 * 4> data{};
    std::array<uint8_t, 5 * 3 * 4> scratch{};
    const Surface surface = Surface::FromBytes(data.data(), 5, 3, 20, format);
    const Color on{255, 255, 255, 255};
    SetPixel(surface, {2, 1}, Pack(on, format));
    const auto original = data;
    const std::size_t required = StackBlurScratchBytes(5, 3, 1, format);
    CHECK(FilterStackBlur(surface, 0, {}) == RenderStatus::kOk && data == original);
    CHECK(FilterStackBlur(surface, 1, {scratch.data(), required - 1}) ==
          RenderStatus::kScratchExhausted);
    CHECK(data == original);
    CHECK(FilterStackBlur(surface, 1, {scratch.data(), required}) == RenderStatus::kOk);
    const auto gray = [&](uint8_t v) { return Pack(Color{v, v, v, v}, format); };
    CHECK(GetPixel(surface, {2, 1}) == gray(64));
    CHECK(GetPixel(surface, {1, 1}) == gray(32));
    CHECK(GetPixel(surface, {3, 1}) == gray(32));
    CHECK(GetPixel(surface, {2, 0}) == gray(32));
    CHECK(GetPixel(surface, {2, 2}) == gray(32));

    data.fill(0);
    SetPixel(surface, {0, 0}, Pack(on, format));
    CHECK(FilterStackBlur(surface, 1, {scratch.data(), required}) == RenderStatus::kOk);
    CHECK(GetPixel(surface, {0, 0}) == gray(143));
    CHECK(GetPixel(surface, {1, 0}) == gray(48));
  }
  uint8_t single = 241;
  uint8_t scratch = 0;
  const Surface alpha = Surface::FromAlpha8(&single, 1, 1, 1);
  CHECK(FilterStackBlur(alpha, 65535, {&scratch, 1}) == RenderStatus::kOk && single == 241);
  return true;
}

constexpr int16_t kBlurWidth = 13;
constexpr int16_t kBlurHeight = 9;
using BlurImage = std::array<Color, kBlurWidth * kBlurHeight>;

BlurImage BlurReference(const BlurImage& input, int radius, bool horizontal) {
  const int64_t divisor = int64_t{radius + 1} * (radius + 1);
  BlurImage output;
  constexpr uint8_t Color::* kChannels[] = {&Color::r, &Color::g, &Color::b, &Color::a};
  for (int y = 0; y < kBlurHeight; ++y) {
    for (int x = 0; x < kBlurWidth; ++x) {
      for (const auto channel : kChannels) {
        int64_t sum = 0;
        for (int step = -radius; step <= radius; ++step) {
          const int sx = horizontal ? std::clamp(x + step, 0, kBlurWidth - 1) : x;
          const int sy = horizontal ? y : std::clamp(y + step, 0, kBlurHeight - 1);
          sum += int64_t{radius + 1 - std::abs(step)} * (input[sy * kBlurWidth + sx].*channel);
        }
        output[y * kBlurWidth + x].*channel = (sum + divisor / 2) / divisor;
      }
    }
  }
  return output;
}

bool BlurMatchesExactRoundedReferenceAndCrops() {
  constexpr uint8_t kSentinel = 0xa5;
  constexpr int kStride = kBlurWidth * 4 + 4;
  constexpr Rect kInputRect{-8, 13, kBlurWidth, kBlurHeight};
  for (const PixelFormat format : kFormats) {
    BlurImage colors;
    alignas(4) std::array<uint8_t, kStride * kBlurHeight> input{};
    const auto surface = Surface::FromBytes(input.data(), kBlurWidth, kBlurHeight, kStride, format);
    const int bpp = BytesPerPixel(format);
    for (int16_t y = 0; y < kBlurHeight; ++y) {
      for (int16_t x = 0; x < kBlurWidth; ++x) {
        const uint8_t alpha = (x * 83 + y * 53 + 62) % 256;
        const Color color{static_cast<uint8_t>(alpha / 3), alpha,
                          static_cast<uint8_t>(alpha / 2), alpha};
        SetPixel(surface, {x, y}, Pack(color, format));
        colors[y * kBlurWidth + x] = bpp == 2 ? Decode565(color) : color;
      }
    }
    for (const uint16_t radius : {1, 2, 17, 254, 255, 256}) {
      const BlurImage reference = BlurReference(BlurReference(colors, radius, true), radius, false);
      const std::size_t bytes = StackBlurScratchBytes(kBlurWidth, kBlurHeight, radius, format);
      std::array<uint8_t, kBlurWidth * kBlurHeight * 4> work{};
      const EffectsScratch scratch{work.data(), bytes};
      alignas(4) auto full = input;
      const auto full_surface =
          Surface::FromBytes(full.data(), kBlurWidth, kBlurHeight, kStride, format);
      CHECK(FilterStackBlur(full_surface, radius, scratch) == RenderStatus::kOk);
      for (int16_t y = 0; y < kBlurHeight; ++y) {
        for (int16_t x = 0; x < kBlurWidth; ++x) {
          CHECK(GetPixel(full_surface, {x, y}) == Pack(reference[y * kBlurWidth + x], format));
        }
      }
      for (const Rect crop : {Rect{5, 2, 3, 4}, Rect{12, 8, 1, 1}, Rect{0, 0, 1, 9}}) {
        alignas(4) std::array<uint8_t, kStride * kBlurHeight> cropped{};
        cropped.fill(kSentinel);
        work.fill(kSentinel);
        const auto output =
            Surface::FromBytes(cropped.data(), crop.width, crop.height, kStride, format);
        const StackBlurPassParams params{.radius = radius};
        const PixelPassContext ctx{.input = SurfaceView::FromSurface(surface),
                                   .input_rect = kInputRect,
                                   .output = output,
                                   .output_rect = {static_cast<int16_t>(kInputRect.x + crop.x),
                                                   static_cast<int16_t>(kInputRect.y + crop.y),
                                                   crop.width, crop.height},
                                   .scratch = scratch,
                                   .user_data = &params};
        CHECK(EffectsPassStackBlur(ctx) == RenderStatus::kOk);
        for (int16_t y = 0; y < crop.height; ++y) {
          for (int16_t x = 0; x < crop.width; ++x) {
            CHECK(GetPixel(output, {x, y}) ==
                  GetPixel(full_surface, {static_cast<int16_t>(x + crop.x),
                                          static_cast<int16_t>(y + crop.y)}));
          }
          CHECK(output.RowBytes(y)[crop.width * bpp] == kSentinel);
        }
        const auto used = bytes / kBlurWidth * crop.width;
        CHECK(std::all_of(work.begin() + used, work.end(),
                          [](uint8_t value) { return value == kSentinel; }));
      }
    }
  }
  return true;
}

bool MatrixAndNoise() {
  uint32_t pixel = Color::FromRgb(144, 96, 32, 127).ToPremulArgb8888();
  const Surface target = Surface::FromArgb8888(&pixel, 1, 1, 1);
  const uint32_t original = pixel;
  CHECK(FilterColorMatrix(target, ColorMatrix::Identity()) == RenderStatus::kOk);
  CHECK(pixel == original);
  auto matrix = ColorMatrix::Identity();
  matrix.m[2] = std::numeric_limits<float>::quiet_NaN();
  CHECK(FilterColorMatrix(target, matrix) == RenderStatus::kInvalidConfig && pixel == original);
  CHECK(FilterColorMatrix(target, ColorMatrix::BrightnessContrast(0, 0)) == RenderStatus::kOk);
  CHECK(pixel == Color::FromRgb(128, 128, 128, 127).ToPremulArgb8888());
  pixel = Color::FromHex(0xff0000).ToPremulArgb8888();
  CHECK(FilterColorMatrix(target, ColorMatrix::Saturation(0)) == RenderStatus::kOk);
  CHECK(pixel == 0xff363636);
  uint8_t alpha = 200;
  const Surface alpha_surface = Surface::FromAlpha8(&alpha, 1, 1, 1);
  CHECK(FilterColorMatrix(alpha_surface, matrix) == RenderStatus::kInvalidConfig);
  CHECK(FilterNoiseOverlay(alpha_surface, {}, 5) == RenderStatus::kInvalidConfig);

  std::array<uint32_t, 63> whole, tiles, duplicate;
  whole.fill(Color::FromHex(0x806040, 127).ToPremulArgb8888());
  whole[0] = 0;
  tiles = duplicate = whole;
  const Surface full_surface = Surface::FromArgb8888(whole.data(), 9, 7, 9);
  const Surface tile_surface = Surface::FromArgb8888(tiles.data(), 9, 7, 9);
  const Surface duplicate_surface = Surface::FromArgb8888(duplicate.data(), 9, 7, 9);
  constexpr Point kOrigin{-27, 48};
  CHECK(FilterNoiseOverlay(full_surface, kOrigin, 20, 109) == RenderStatus::kOk);
  CHECK(FilterNoiseOverlay(duplicate_surface, kOrigin, 20, 109) == RenderStatus::kOk);
  for (const Rect block : {Rect{0, 0, 4, 7}, Rect{4, 0, 5, 3}, Rect{4, 3, 5, 4}}) {
    CHECK(FilterNoiseOverlay(tile_surface.SubSurface(block),
                             {static_cast<int16_t>(kOrigin.x + block.x),
                              static_cast<int16_t>(kOrigin.y + block.y)}, 20, 109) ==
          RenderStatus::kOk);
  }
  CHECK(whole == tiles && whole == duplicate && whole[0] == 0);
  CHECK(std::adjacent_find(whole.begin() + 1, whole.end(), std::not_equal_to{}) != whole.end());
  return true;
}

bool BlurPassValidateAndCenter() {
  uint8_t input[25]{};
  input[2 * 5 + 2] = 255;
  uint8_t output[9]{};
  uint8_t scratch[25]{};
  const StackBlurPassParams params{.radius = 1};
  PixelPassContext ctx{SurfaceView::FromAlpha8(input, 5, 5, 5), {4, 7, 5, 5},
                       Surface::FromAlpha8(output, 3, 3, 3), {5, 8, 3, 3},
                       {scratch, sizeof(scratch)}, &params, true};
  CHECK(EffectsPassStackBlur(ctx) == RenderStatus::kOk);
  CHECK(std::all_of(std::begin(output), std::end(output), [](uint8_t v) { return v == 0; }));
  ctx.scratch.size_bytes--;
  CHECK(EffectsPassStackBlur(ctx) == RenderStatus::kScratchExhausted);
  ctx.scratch.size_bytes++;
  ctx.validate_only = false;
  CHECK(EffectsPassStackBlur(ctx) == RenderStatus::kOk);
  CHECK(output[4] == 64 && output[0] == 16 && input[12] == 255);
  return true;
}

bool DirtyPropagationAndParameterLifetime() {
  constexpr Rect kScreen{0, 0, 80, 40};
  constexpr DisplayCaps kCaps{.width = kScreen.width, .height = kScreen.height};
  DrawCmd storage[4]{};
  DrawCmd previous[4]{};
  DisplayList list(storage, std::size(storage));
  DisplayList prev(previous, std::size(previous));
  const auto snapshot = [&] {
    prev.Clear();
    for (std::size_t i = 0; i < list.Count(); ++i) {
      if (!prev.Push(list.Data()[i])) {
        return false;
      }
    }
    return true;
  };
  Canvas canvas(list, kScreen);
  DirtyTracker tracker({.merge_overhead_px = 0});
  auto freed_params = std::make_unique<StackBlurPassParams>();
  StackBlurPassParams next_params{.radius = 6};
  StackBlurPassParams first_params{.radius = 5};
  const auto draw = [&](int16_t x, const StackBlurPassParams* params, uint32_t version) {
    list.Clear();
    canvas.SetLayer(3);
    const bool second =
        canvas.CustomPixelPass(3, {23, 5, 25, 20}, EffectsPassStackBlur, params, 6, version,
                               {45, 6, 1, 1});
    canvas.SetLayer(2);
    const bool first = canvas.CustomPixelPass(2, {20, 5, 20, 20}, EffectsPassStackBlur,
                                             &first_params, 5);
    canvas.SetLayer(1);
    return second && first &&
           canvas.FillRect(1, {x, 12, 2, 2}, Color::FromHex(0xffffff));
  };
  CHECK(draw(15, freed_params.get(), 0));
  CHECK(snapshot());
  CHECK(draw(16, freed_params.get(), 0));
  const auto propagated = tracker.Compute(prev, list, kCaps);
  const auto covers = [](const DirtyResult& result, Rect rect) {
    return std::any_of(result.rects, result.rects + result.count,
                       [&](const Rect& dirty) { return dirty.Contains(rect); });
  };
  CHECK(covers(propagated, {20, 12, 1, 1}) && covers(propagated, {28, 12, 1, 1}));
  CHECK(snapshot());
  freed_params.reset();
  CHECK(draw(16, &next_params, 0));
  CHECK(covers(tracker.Compute(prev, list, kCaps), {23, 5, 25, 20}));
  CHECK(snapshot());
  next_params.noise_seed++;
  CHECK(draw(16, &next_params, 1));
  CHECK(covers(tracker.Compute(prev, list, kCaps), {23, 5, 25, 20}));
  return true;
}

bool MissingWorkspacePreservesTargetsAndDirtyState() {
  constexpr Rect kBounds{0, 0, 8, 8};
  constexpr DisplayCaps kCaps{.width = kBounds.width, .height = kBounds.height};
  constexpr uint16_t kOriginal = 0x0730;
  DrawCmd commands[2]{}, history[2]{};
  DisplayList list(commands, std::size(commands));
  Canvas canvas(list, kBounds);
  const StackBlurPassParams params{.radius = 1};
  CHECK(canvas.CustomPixelPass(1, {1, 1, 6, 6}, EffectsPassStackBlur, &params, 1));
  std::array<uint16_t, kBounds.Area()> pixels;
  pixels.fill(kOriginal);
  Surface target{pixels.data(), kBounds.width, kBounds.height, kBounds.width};
  SoftwareRasterizer rasterizer;
  mcui::backend::HeadlessBackend backend(kCaps);
  Compositor compositor(backend, rasterizer,
                        {.primary_surface = target,
                         .prev_cmd_storage = history,
                         .prev_cmd_capacity = std::size(history)});
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kScratchExhausted);
  CHECK(backend.BeginFrameCount() == 0 && backend.PresentCallCount() == 0);
  CHECK(RenderToSurface(rasterizer, target, list) == RenderStatus::kScratchExhausted);
  CHECK(RenderToSurface(rasterizer, target, list, {}, true, nullptr,
                        {pixels.data(), sizeof(pixels)}) == RenderStatus::kInvalidConfig);
  CHECK(std::all_of(pixels.begin(), pixels.end(),
                    [](uint16_t pixel) { return pixel == kOriginal; }));
  CHECK(canvas.Clear(2, Color::FromHex(0xffffff)));
  const FrameStats finished = compositor.RenderFrame(list);
  CHECK(finished.status == RenderStatus::kOk && finished.full_frame);
  CHECK(backend.BeginFrameCount() == 1 && backend.PresentCallCount() == 1);
  return true;
}

class PackedDmaBackend : public mcui::backend::HeadlessBackend {
 public:
  PackedDmaBackend(DisplayCaps caps, uint16_t* primary, uint16_t* secondary)
      : HeadlessBackend(caps), primary_(primary), secondary_(secondary) {}

  void WaitSurfaceReady(const Surface& surface) override {
    valid_ &= ValidSurface(surface) && waiting_ == nullptr;
    waiting_ = surface.BytesData();
  }

  void Present(const Rect& area, const Surface& surface) override {
    valid_ &= ValidSurface(surface) && waiting_ == surface.BytesData() &&
              area.width == surface.width && area.height == surface.height &&
              area.x % Caps().align_x == 0 && area.y % Caps().align_y == 0 &&
              area.width % Caps().align_x == 0 && area.height % Caps().align_y == 0;
    seen_primary_ |= surface.pixels == primary_;
    seen_secondary_ |= surface.pixels == secondary_;
    split_x_ |= area.x != 0;
    split_y_ |= area.y != 0;
    waiting_ = nullptr;
    HeadlessBackend::Present(area, surface);
  }

  bool used_both() const { return seen_primary_ && seen_secondary_; }
  bool split_xy() const { return split_x_ && split_y_; }
  bool healthy() const { return valid_ && waiting_ == nullptr; }
  void set_require_packed(bool require_packed) { require_packed_ = require_packed; }

 private:
  bool ValidSurface(const Surface& surface) const {
    return surface.Valid() &&
           (!require_packed_ || surface.EffectiveStrideBytes() == surface.width * 2) &&
           (surface.pixels == primary_ || surface.pixels == secondary_);
  }

  uint16_t* primary_;
  uint16_t* secondary_;
  const uint8_t* waiting_ = nullptr;
  bool valid_ = true;
  bool seen_primary_ = false;
  bool seen_secondary_ = false;
  bool split_x_ = false;
  bool split_y_ = false;
  bool require_packed_ = true;
};

bool AcrossStripsAndDirtyUpdates() {
  constexpr Rect kScreen{0, 0, 320, 240};
  constexpr DisplayCaps kCaps{.width = kScreen.width, .height = kScreen.height,
                              .align_x = 4, .align_y = 2};
  constexpr Rect kFirst{68, 38, 192, 146};
  constexpr Rect kSecond{73, 53, 202, 142};
  constexpr StackBlurPassParams kBlur1{.radius = 7, .tint = Color::FromHex(0x825228, 41),
                                       .noise_amplitude = 7, .noise_seed = 10};
  constexpr StackBlurPassParams kBlur2{.radius = 6, .tint = Color::FromHex(0x315b90, 35),
                                       .noise_amplitude = 9, .noise_seed = 78};
  constexpr int kStripHeight = 16;
  constexpr int kWideStride = 326;
  constexpr int kSmallStride = 68;

  std::array<uint16_t, kScreen.Area()> direct_pixels{};
  std::array<uint16_t, kWideStride * kStripHeight> wide0{}, wide1{};
  std::array<uint16_t, kSmallStride * kStripHeight> small0{}, small1{};
  mcui::backend::HeadlessBackend direct_backend(kCaps);
  PackedDmaBackend wide_backend(kCaps, wide0.data(), wide1.data());
  PackedDmaBackend small_backend(kCaps, small0.data(), small1.data());
  SoftwareRasterizer rasterizer;

  std::array<DrawCmd, 12> commands{}, direct_history{}, wide_history{}, small_history{};
  alignas(4) std::array<uint8_t, 7 * kScreen.Area()> scratch{};
  CompositorConfig config{.prev_cmd_storage = direct_history.data(),
                          .prev_cmd_capacity = direct_history.size(),
                          .dirty_config = {.merge_overhead_px = 0},
                          .effects_scratch = {scratch.data(), scratch.size()}};
  config.primary_surface = {direct_pixels.data(), kScreen.width, kScreen.height, kScreen.width};
  Compositor direct(direct_backend, rasterizer, config);
  config.mode = RenderMode::kPartialStrip;
  config.primary_surface = {wide0.data(), 320, kStripHeight, kWideStride};
  config.secondary_surface = {wide1.data(), 320, kStripHeight, kWideStride};
  config.prev_cmd_storage = wide_history.data();
  config.effects_scratch.size_bytes = 96 * 1024;
  Compositor wide(wide_backend, rasterizer, config);
  config.primary_surface = {small0.data(), 64, kStripHeight, kSmallStride};
  config.secondary_surface = {small1.data(), 64, kStripHeight, kSmallStride};
  config.prev_cmd_storage = small_history.data();
  config.effects_scratch.size_bytes = 10 * 1024;
  Compositor small(small_backend, rasterizer, config);

  DisplayList list(commands.data(), commands.size());
  Canvas canvas(list, kScreen);
  uint16_t first_edge_before = 0;
  for (int frame = 0; frame < 4; ++frame) {
    list.Clear();
    canvas.SetLayer(5);
    CHECK(canvas.CustomPixelPass(6, kSecond, EffectsPassStackBlur, &kBlur2, 6));
    CHECK(canvas.FillRect(7, {220, 73, 23, 27}, Color::FromHex(0xdad0b0, 191)));
    canvas.SetLayer(3);
    CHECK(canvas.CustomPixelPass(5, kFirst, EffectsPassStackBlur, &kBlur1, 7));
    canvas.SetLayer(0);
    CHECK(canvas.Clear(1, Color::FromHex(0x182231)));
    CHECK(canvas.FillRect(2, {78, 90, 115, 23}, Color::FromHex(0xe18f52)));
    CHECK(canvas.RoundRect(3, {88, 128, 185, 80}, 13, Color::FromHex(0x457bb0), 2,
                           Color::FromHex(0xc9d8e0)));
    CHECK(canvas.FillRect(4, {64, static_cast<int16_t>(frame == 0 ? 77 : 51), 4, 20},
                          Color::FromHex(0xffffff)));
    CHECK(canvas.FillRect(8, {static_cast<int16_t>(frame < 2 ? 12 : 25), 210, 12, 11},
                          Color::FromHex(0x89e6bb)));

    wide_backend.set_require_packed(frame < 2);
    small_backend.set_require_packed(frame < 2);
    const FrameStats a = direct.RenderFrame(list);
    const FrameStats b = wide.RenderFrame(list);
    const FrameStats c = small.RenderFrame(list);
    const auto expected = frame == 3 ? RenderStatus::kIdle : RenderStatus::kOk;
    CHECK(a.status == expected && b.status == expected && c.status == expected);
    CHECK(a.full_frame == (frame == 0) && b.full_frame == a.full_frame &&
          c.full_frame == a.full_frame);
    CHECK(a.dirty_pixels == b.dirty_pixels && a.dirty_pixels == c.dirty_pixels);
    CHECK(std::equal(direct_pixels.begin(), direct_pixels.end(), wide_backend.Framebuffer()));
    CHECK(std::equal(direct_pixels.begin(), direct_pixels.end(), small_backend.Framebuffer()));
    const uint16_t edge = direct_pixels[80 * kScreen.width + kFirst.x];
    if (frame == 0) {
      first_edge_before = edge;
      CHECK(direct.LastEffectsScratchPeakBytes() == scratch.size());
      CHECK(small.LastEffectsScratchPeakBytes() <= config.effects_scratch.size_bytes);
    } else if (frame == 1) {
      CHECK(edge != first_edge_before && c.dirty_pixels > 0);
    } else {
      CHECK(small.LastEffectsScratchPeakBytes() == 0);
    }
  }
  CHECK(wide_backend.healthy() && small_backend.healthy());
  CHECK(wide_backend.used_both() && small_backend.used_both() && small_backend.split_xy());
  return true;
}

class DeferredRasterizer : public IRasterizer {
 public:
  explicit DeferredRasterizer(SoftwareRasterizer& software) : software_(software) {}

  RenderStatus PrepareFrame(const DisplayList& list, const Rect& bounds) override {
    return software_.PrepareFrame(list, bounds);
  }

  void FillRectRaw(const Surface& target, const Point& origin, const Rect& clip, Color color,
                   const IMaskSpanProvider* mask) override {
    Enqueue({target, origin, clip, {.color = color}, mask, true});
  }

  void Draw(const Surface& target, const Point& origin, const Rect& clip, const DrawCmd& cmd,
            const IMaskSpanProvider* mask) override {
    last_draw_target = target;
    last_draw_id = cmd.id;
    Enqueue({target, origin, clip, cmd, mask});
  }

  void FinishSurface(const Surface& target) override {
    ++finish_calls;
    std::size_t remaining = 0;
    for (std::size_t i = 0; i < pending_; ++i) {
      const Work& work = queue_[i];
      const Surface& submitted = work.target;
      if (submitted.BytesData() != target.BytesData() || submitted.width != target.width ||
          submitted.height != target.height ||
          submitted.EffectiveStrideBytes() != target.EffectiveStrideBytes() ||
          submitted.format != target.format) {
        queue_[remaining++] = work;
      } else if (work.raw) {
        software_.FillRectRaw(submitted, work.origin, work.clip, work.cmd.color, work.mask);
      } else {
        software_.Draw(submitted, work.origin, work.clip, work.cmd, work.mask);
      }
    }
    pending_ = remaining;
  }

  std::size_t pending() const { return pending_; }

  Surface last_draw_target{};
  uint32_t last_draw_id = 0;
  int finish_calls = 0;

 private:
  struct Work {
    Surface target;
    Point origin;
    Rect clip;
    DrawCmd cmd;
    const IMaskSpanProvider* mask;
    bool raw = false;
  };

  void Enqueue(const Work& work) {
    if (pending_ == queue_.size()) {
      std::abort();
    }
    queue_[pending_++] = work;
  }

  SoftwareRasterizer& software_;
  std::array<Work, 16> queue_{};
  std::size_t pending_ = 0;
};

constexpr Rect kDeferredBounds{0, 0, 12, 4};
constexpr int16_t kDeferredStride = 15;
constexpr uint8_t kPaddingSentinel = 0xa5;

using DeferredPixels = std::array<uint8_t, kDeferredStride * kDeferredBounds.height>;

Surface DeferredTarget(DeferredPixels& pixels) {
  return Surface::FromAlpha8(pixels.data(), kDeferredBounds.width, kDeferredBounds.height,
                             kDeferredStride);
}

bool HasDeferredPadding(const DeferredPixels& pixels) {
  for (int y = 0; y < kDeferredBounds.height; ++y) {
    const auto row = pixels.begin() + y * kDeferredStride;
    CHECK(std::all_of(row + kDeferredBounds.width, row + kDeferredStride,
                      [](uint8_t pixel) { return pixel == kPaddingSentinel; }));
  }
  return true;
}

struct PartialPassProbe {
  int read_radius = 0;
  int executions = 0;
  bool read_halo = false;
  const uint8_t* last_input = nullptr;
  const uint8_t* last_output_plane = nullptr;
};

RenderStatus PartialNeighborPass(const PixelPassContext& ctx) {
  if (ctx.validate_only) {
    return RenderStatus::kOk;
  }
  auto& probe = *const_cast<PartialPassProbe*>(static_cast<const PartialPassProbe*>(ctx.user_data));
  ++probe.executions;
  const int offset_x = ctx.output_rect.x - ctx.input_rect.x;
  const int offset_y = ctx.output_rect.y - ctx.input_rect.y;
  probe.last_input = ctx.input.RowBytes(0);
  probe.last_output_plane =
      ctx.output.BytesData() - offset_y * ctx.output.EffectiveStrideBytes() - offset_x;
  for (int y = 0; y < ctx.output.height; ++y) {
    const auto* input = ctx.input.RowBytes(y + offset_y);
    auto* output = ctx.output.RowAlpha8(y);
    for (int x = 0; x < ctx.output.width; ++x) {
      if (output[x] != input[offset_x + x]) {
        return RenderStatus::kInvalidConfig;
      }
      if ((ctx.output_rect.x + x + ctx.output_rect.y + y) % 2 == 0) {
        const int neighbor = std::max(0, offset_x + x - probe.read_radius);
        probe.read_halo |= neighbor < offset_x;
        output[x] = 255 - input[neighbor];
      }
    }
  }
  return RenderStatus::kOk;
}

class DeferredRowMask : public IMaskSpanProvider {
 public:
  Span RowSpan(int16_t y) const override {
    return y % 2 == 0 ? Span{1, 11} : Span{2, 10};
  }
};

bool DeferredEffectsFinishBeforePassAndCenter() {
  constexpr Rect kFirstPass{1, 1, 10, 2};
  constexpr Rect kSecondPass{1, 1, 3, 2};
  constexpr Color kClear = Color::FromHex(0, 23);
  constexpr uint32_t kLastDraw = 5;
  DeferredRowMask row_mask;
  const IMaskSpanProvider* masks[] = {nullptr, &row_mask};
  for (const IMaskSpanProvider* mask : masks) {
    DrawCmd commands[5]{};
    DisplayList list(commands, std::size(commands));
    Canvas canvas(list, kDeferredBounds);
    PartialPassProbe first{.read_radius = 1}, second{.read_radius = 1};
    CHECK(canvas.FillRect(1, {2, 0, 4, 4}, Color::FromHex(0, 163)));
    CHECK(canvas.CustomPixelPass(2, kFirstPass, PartialNeighborPass, &first, first.read_radius));
    CHECK(canvas.FillRect(3, {2, 1, 6, 2}, Color::FromHex(0, 96)));
    CHECK(canvas.CustomPixelPass(4, kSecondPass, PartialNeighborPass, &second, second.read_radius));
    CHECK(canvas.FillRect(kLastDraw, kDeferredBounds, Color::FromHex(0, 53)));

    DeferredPixels actual, expected;
    actual.fill(kPaddingSentinel);
    expected = actual;
    std::array<uint8_t, 2 * kDeferredBounds.Area()> full_scratch{};
    std::array<uint8_t, 64> tile_scratch{};
    SoftwareRasterizer software;
    DeferredRasterizer rasterizer(software);
    CHECK(RenderToSurface(software, DeferredTarget(expected), list, kClear, true, mask,
                          {full_scratch.data(), full_scratch.size()}) == RenderStatus::kOk);
    CHECK(first.executions == 1 && second.executions == 1);
    first.executions = second.executions = 0;
    first.read_halo = false;
    CHECK(RenderToSurface(rasterizer, DeferredTarget(actual), list, kClear, true, mask,
                          {tile_scratch.data(), tile_scratch.size()}) == RenderStatus::kOk);
    CHECK(HasDeferredPadding(actual) && actual == expected);
    CHECK(first.executions == 2 && second.executions == 1 && first.read_halo);
    CHECK(rasterizer.last_draw_id == kLastDraw);
    CHECK(rasterizer.last_draw_target.BytesData() ==
          (mask == nullptr ? first.last_output_plane : first.last_input));
    CHECK(rasterizer.last_draw_target.Valid() && first.last_input == tile_scratch.data());
    CHECK(rasterizer.finish_calls == 5 && rasterizer.pending() == 0);
    CHECK((actual[kDeferredStride + 1] == kClear.a) == (mask != nullptr));
  }
  return true;
}

bool DeferredOffscreenPreservesSeedAndFinishesOrdinaryTiles() {
  constexpr Rect kPass{1, 0, 5, kDeferredBounds.height};
  constexpr Point kOrdinaryPixel{10, 1};
  DeferredPixels original;
  original.fill(kPaddingSentinel);
  for (int y = 0; y < kDeferredBounds.height; ++y) {
    for (int x = 0; x < kDeferredBounds.width; ++x) {
      original[y * kDeferredStride + x] = 17 * x + 3 * y + 1;
    }
  }
  for (bool snapshot : {false, true}) {
    DrawCmd commands[2]{};
    DisplayList list(commands, std::size(commands));
    Canvas canvas(list, kDeferredBounds);
    PartialPassProbe probe{.read_radius = snapshot ? 1 : 0};
    CHECK(canvas.CustomPixelPass(1, kPass, PartialNeighborPass, &probe, probe.read_radius));
    CHECK(canvas.FillRect(2, {kOrdinaryPixel.x, kOrdinaryPixel.y, 1, 1}, Color::FromHex(0, 90)));
    auto actual = original;
    auto expected = original;
    std::array<uint8_t, 2 * kDeferredBounds.Area()> full_scratch{};
    std::array<uint8_t, 72> tile_scratch{};
    const std::size_t tile_capacity = snapshot ? tile_scratch.size() : kDeferredBounds.Area();
    SoftwareRasterizer software;
    DeferredRasterizer rasterizer(software);
    CHECK(RenderToSurface(software, DeferredTarget(expected), list, {}, false, nullptr,
                          {full_scratch.data(), full_scratch.size()}) == RenderStatus::kOk);
    CHECK(probe.executions == 1);
    probe.executions = 0;
    CHECK(RenderToSurface(rasterizer, DeferredTarget(actual), list, {}, false, nullptr,
                          {tile_scratch.data(), tile_capacity}) == RenderStatus::kOk);
    CHECK(actual == expected && HasDeferredPadding(actual));
    CHECK(probe.executions >= 1);
    const std::size_t snapshot_bytes = snapshot ? kDeferredBounds.Area() : 0;
    CHECK(probe.last_input == tile_scratch.data() + snapshot_bytes);
    const int ordinary_index = kOrdinaryPixel.y * kDeferredStride + kOrdinaryPixel.x;
    CHECK(rasterizer.last_draw_id == 2 && expected[ordinary_index] != original[ordinary_index]);
    CHECK(rasterizer.last_draw_target.width < kDeferredBounds.width &&
          rasterizer.last_draw_target.ByteSpan().Overlaps(DeferredTarget(actual).ByteSpan()));
    CHECK(rasterizer.pending() == 0);
  }
  return true;
}

struct PassProbe {
  const mcui::backend::HeadlessBackend* backend = nullptr;
  std::size_t required = 0;
  int validations = 0;
  int executions = 0;
  int fail_at = 0;
  RenderStatus rejection = RenderStatus::kOk;
  Size largest_input{};
  int begin_before_validation = 0;
  bool valid_context = true;
};

RenderStatus ProbePass(const PixelPassContext& ctx) {
  auto& probe = *const_cast<PassProbe*>(static_cast<const PassProbe*>(ctx.user_data));
  if (ctx.validate_only) {
    ++probe.validations;
    if (probe.backend != nullptr) {
      probe.begin_before_validation = probe.backend->BeginFrameCount();
    }
    probe.largest_input = {ctx.input_rect.width, ctx.input_rect.height};
    if (probe.rejection != RenderStatus::kOk) {
      return probe.rejection;
    }
    return ctx.scratch.size_bytes < probe.required ? RenderStatus::kScratchExhausted
                                                    : RenderStatus::kOk;
  }
  ++probe.executions;
  probe.valid_context &=
      ctx.input.Valid() && ctx.output.Valid() && ctx.input_rect.Contains(ctx.output_rect) &&
      ctx.output.width == ctx.output_rect.width && ctx.output.height == ctx.output_rect.height &&
      ctx.input_rect.width <= probe.largest_input.width &&
      ctx.input_rect.height <= probe.largest_input.height &&
      !ctx.input.ByteSpan().Overlaps(ctx.output.ByteSpan()) &&
      ctx.scratch.size_bytes >= probe.required;
  if (probe.executions == probe.fail_at) {
    return RenderStatus::kInvalidConfig;
  }
  const int bpp = BytesPerPixel(ctx.input.format);
  const int x = ctx.output_rect.x - ctx.input_rect.x;
  const int y = ctx.output_rect.y - ctx.input_rect.y;
  for (int row = 0; row < ctx.output.height; ++row) {
    std::memcpy(ctx.output.RowBytes(row), ctx.input.RowBytes(y + row) + x * bpp,
                ctx.output.width * bpp);
  }
  return RenderStatus::kOk;
}

bool PreflightAndExecutionFailures() {
  constexpr Rect kScreen{0, 0, 24, 16};
  constexpr Color kFirstColor = Color::FromHex(0xff0000);
  constexpr Color kNextColor = Color::FromHex(0x0000ff);
  const DisplayCaps caps{.width = 24, .height = 16, .align_x = 2, .align_y = 2};
  uint16_t primary[12 * 8]{}, secondary[12 * 8]{};
  PackedDmaBackend backend(caps, primary, secondary);
  SoftwareRasterizer software;
  DeferredRasterizer rasterizer(software);
  DrawCmd storage[4]{}, history[4]{};
  alignas(4) uint8_t workspace[1024]{};
  PassProbe first{.backend = &backend};
  PassProbe last{.backend = &backend, .required = sizeof(workspace)};
  DisplayList list(storage, std::size(storage));
  Canvas canvas(list, kScreen);
  auto record = [&](uint32_t version) {
    list.Clear();
    return canvas.FillRect(3, kScreen, version == 0 ? kFirstColor : kNextColor) &&
           canvas.CustomPixelPass(1, kScreen, ProbePass, &first, 0, version) &&
           canvas.CustomPixelPass(2, kScreen, ProbePass, &last, 0, version);
  };
  CHECK(record(0));
  CompositorConfig config{.mode = RenderMode::kPartialStrip,
                          .primary_surface = {primary, 12, 8, 12},
                          .secondary_surface = {secondary, 12, 8, 12},
                          .prev_cmd_storage = history,
                          .prev_cmd_capacity = std::size(history),
                          .effects_scratch = {workspace, sizeof(workspace)}};
  Compositor compositor(backend, rasterizer, config);
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kScratchExhausted);
  CHECK(backend.BeginFrameCount() == 0 && backend.PresentCallCount() == 0 &&
        backend.EndFrameCount() == 0);
  CHECK(first.validations == 1 && last.validations == 1 &&
        first.executions == 0 && last.executions == 0);
  CHECK(rasterizer.finish_calls == 0 && rasterizer.pending() == 0);
  last.required = 42;
  last.rejection = RenderStatus::kInvalidConfig;
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kInvalidConfig);
  CHECK(backend.BeginFrameCount() == 0 && backend.PresentCallCount() == 0);
  CHECK(rasterizer.finish_calls == 0 && rasterizer.pending() == 0);
  last.rejection = RenderStatus::kOk;
  CHECK(compositor.RenderFrame(list).full_frame);
  CHECK(first.validations == 3 && last.validations == 3 &&
        first.executions == 4 && last.executions == 4);
  CHECK(first.begin_before_validation == 0 && last.begin_before_validation == 0 &&
        first.valid_context && last.valid_context);
  CHECK(backend.BeginFrameCount() == 1 && backend.PresentCallCount() == 4 &&
        backend.EndFrameCount() == 1);
  CHECK(compositor.LastEffectsScratchPeakBytes() == sizeof(workspace));
  CHECK(rasterizer.pending() == 0);

  CHECK(record(1));
  last.fail_at = last.executions + 2;
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kInvalidConfig);
  CHECK(backend.BeginFrameCount() == 2 && backend.PresentCallCount() == 5 &&
        backend.EndFrameCount() == 2);
  CHECK(rasterizer.pending() == 0);
  CHECK(backend.Framebuffer()[0] == kNextColor.ToRgb565());
  CHECK(backend.Framebuffer()[12] == kFirstColor.ToRgb565());
  last.fail_at = 0;
  const auto recovered_frame = compositor.RenderFrame(list);
  CHECK(recovered_frame.status == RenderStatus::kOk && recovered_frame.full_frame);
  CHECK(backend.BeginFrameCount() == 3 && backend.PresentCallCount() == 9 &&
        backend.EndFrameCount() == 3 && backend.healthy());
  CHECK(std::all_of(backend.Framebuffer(), backend.Framebuffer() + kScreen.Area(),
                    [&](uint16_t pixel) { return pixel == kNextColor.ToRgb565(); }));
  const int completed = rasterizer.finish_calls;
  CHECK(compositor.RenderFrame(list).status == RenderStatus::kIdle);
  CHECK(rasterizer.finish_calls == completed && rasterizer.pending() == 0);

  config.effects_scratch.size_bytes = 15;
  PackedDmaBackend smaller_backend(caps, primary, secondary);
  Compositor too_small(smaller_backend, rasterizer, config);
  CHECK(too_small.RenderFrame(list).status == RenderStatus::kScratchExhausted);
  CHECK(smaller_backend.BeginFrameCount() == 0 && smaller_backend.PresentCallCount() == 0);
  config.effects_scratch.size_bytes = sizeof(workspace);
  Compositor recovered(smaller_backend, rasterizer, config);
  CHECK(recovered.RenderFrame(list).full_frame);
  CHECK(smaller_backend.BeginFrameCount() == 1 && smaller_backend.PresentCallCount() == 4);
  return true;
}

bool OffscreenSpatialPassPreservesOriginalSeed() {
  constexpr Rect kBounds{0, 0, 31, 23};
  constexpr int16_t kStride = 35;
  constexpr Rect kLeftHalf{0, 0, 17, kBounds.height};
  const StackBlurPassParams params{.radius = 3};
  std::array<uint8_t, kStride * kBounds.height> original{}, large{}, tiled{}, reference{};
  std::array<uint8_t, kBounds.Area() * 3> scratch{};
  for (std::size_t i = 0; i < original.size(); ++i) {
    original[i] = static_cast<uint8_t>((i * 129) ^ (i / 7));
  }
  large = tiled = reference = original;
  const auto surface = [&](auto& pixels) {
    return Surface::FromAlpha8(pixels.data(), kBounds.width, kBounds.height, kStride);
  };
  const Surface reference_surface = surface(reference);
  CHECK(FilterStackBlur(reference_surface, params.radius, {scratch.data(), scratch.size()}) ==
        RenderStatus::kOk);
  for (int y = 0; y < kBounds.height; ++y) {
    std::copy_n(original.data() + y * kStride + kLeftHalf.width, kStride - kLeftHalf.width,
                reference.data() + y * kStride + kLeftHalf.width);
  }

  DrawCmd storage[2]{};
  DisplayList list(storage, std::size(storage));
  Canvas canvas(list, kBounds);
  CHECK(canvas.CustomPixelPass(1, kLeftHalf, EffectsPassStackBlur, &params, params.radius));
  SoftwareRasterizer rasterizer;
  CHECK(RenderToSurface(rasterizer, surface(large), list, {}, false, nullptr,
                        {scratch.data(), scratch.size()}) == RenderStatus::kOk);
  CHECK(RenderToSurface(rasterizer, surface(tiled), list, {}, false, nullptr,
                        {scratch.data(), 1300}) == RenderStatus::kOk);
  CHECK(large == reference && tiled == reference && reference != original);

  tiled = original;
  CHECK(RenderToSurface(rasterizer, surface(tiled), list, {}, false, nullptr,
                        {scratch.data(), kBounds.Area()}) == RenderStatus::kScratchExhausted);
  CHECK(tiled == original);
  const StackBlurPassParams identity{};
  list.Clear();
  CHECK(canvas.CustomPixelPass(1, kBounds, EffectsPassStackBlur, &identity, 0));
  CHECK(RenderToSurface(rasterizer, surface(tiled), list, {}, false, nullptr,
                        {scratch.data(), 60}) == RenderStatus::kOk);
  CHECK(tiled == original);
  return true;
}

bool GeneralMaskBlendsAndRejectsEffectsAliases() {
  constexpr Rect view{0, 0, 6, 2};
  uint8_t coverage[] = {0, 128, 255};
  const AlphaMaskDesc mask{SurfaceView::FromAlpha8(coverage, 3, 1, 3), {1, 0}};
  uint32_t src[] = {0x80800000, 0x80800000, 0x80800000, 0x80800000, 0x80800000, 0x80800000};
  uint32_t output[view.Area()]{};
  const auto target = Surface::FromArgb8888(output, view.width, view.height, view.width);
  DrawCmd commands[3]{};
  DisplayList list(commands, std::size(commands));
  Canvas canvas(list, view);
  SoftwareRasterizer rasterizer;
  constexpr Color background{0, 0, 255, 128};
  for (const auto blend : {BlendMode::kDstIn, BlendMode::kSrcIn}) {
    list.Clear();
    CHECK(canvas.SetAlphaMask(&mask));
    CHECK(canvas.BlitSurface(1, SurfaceView::FromArgb8888(src, 6, 1, 6), {}, 0, blend));
    CHECK(commands[0].bounds.Contains({0, 0, 6, 1}));
    CHECK(RenderToSurface(rasterizer, target, list, background) == RenderStatus::kOk);
    CHECK(output[0] == 0 && output[1] == 0 && output[4] == 0 && output[5] == 0);
    CHECK(output[2] == (blend == BlendMode::kDstIn ? 0x20000020 : 0x20200000));
    CHECK(output[3] == (blend == BlendMode::kDstIn ? 0x40000040 : 0x40400000));
    CHECK(output[6] == background.ToPremulArgb8888());
  }

  constexpr StackBlurPassParams blur{.radius = 1};
  alignas(AlphaMaskDesc) uint8_t work[512]{};
  for (const bool descriptor_alias : {false, true}) {
    list.Clear();
    AlphaMaskDesc* desc_at_work = reinterpret_cast<AlphaMaskDesc*>(work);
    const AlphaMaskDesc work_mask{SurfaceView::FromAlpha8(work, 3, 1, 3), {1, 0}};
    const auto* active =
        descriptor_alias ? std::construct_at(desc_at_work, mask) : &work_mask;
    CHECK(canvas.SetAlphaMask(active) && canvas.FillRect(1, view, background));
    CHECK(canvas.CustomPixelPass(2, view, EffectsPassStackBlur, &blur, blur.radius));
    CHECK(commands[1].alpha_mask == nullptr);
    CHECK(RenderToSurface(rasterizer, target, list, {}, true, nullptr, {work, sizeof(work)}) ==
          RenderStatus::kInvalidConfig);
  }
  return true;
}

bool DropShadowHonorsOffsetsAndWorkspace() {
  constexpr int16_t width = 3;
  constexpr int16_t height = 2;
  uint8_t alpha[] = {0, 128, 0, 0, 0, 255};
  const auto source = SurfaceView::FromAlpha8(alpha, width, height, width);
  std::array<uint32_t, width * height> pixels;
  const auto target = Surface::FromArgb8888(pixels.data(), width, height, width);
  std::array<uint8_t, 13> workspace{};
  const auto scratch = EffectsScratch{workspace.data() + 1, workspace.size() - 1};
  DropShadowParams params{.offset_x = 1, .offset_y = 1, .shadow_color = {200, 100, 50, 128},
                           .include_source = false};
  CHECK(DropShadowScratchBytes(width, height, 0) == 6 &&
        DropShadowScratchBytes(width, height, 1) == 12 &&
        DropShadowScratchBytes(0, height, 1) == 0 &&
        DropShadowScratchBytes(width, -1, 1) == 0);
  CHECK(FilterDropShadow(source, target, params, {scratch.data, 6}) == RenderStatus::kOk);
  CHECK(pixels == std::array<uint32_t, 6>{0, 0, 0, 0, 0, 0x4032190d});
  params.include_source = true;
  CHECK(FilterDropShadow(source, target, params, scratch) == RenderStatus::kOk);
  CHECK(pixels == std::array<uint32_t, 6>{0, 0x80808080, 0, 0, 0, 0xffffffff});

  params = {.offset_x = -1, .offset_y = -1, .shadow_color = {200, 100, 50, 128},
            .include_source = false};
  CHECK(FilterDropShadow(source, target, params, scratch) == RenderStatus::kOk);
  CHECK(pixels == std::array<uint32_t, 6>{0, 0x80643219, 0, 0, 0, 0});

  uint32_t argb[] = {0, 0x80402010, 0, 0, 0, 0xff624c32};
  const auto argb_src = SurfaceView::FromArgb8888(argb, width, height, width);
  params.include_source = true;
  CHECK(FilterDropShadow(argb_src, target, params, scratch) == RenderStatus::kOk);
  CHECK(pixels == std::array<uint32_t, 6>{0, 0xc072391c, 0, 0, 0, 0xff624c32});

  params = {.offset_x = -1, .offset_y = -1, .blur_radius = 1,
            .shadow_color = Color::FromHex(0xffffff), .include_source = false};
  pixels.fill(0x11223344);
  const auto before = pixels;
  CHECK(FilterDropShadow(source, target, params, {scratch.data, scratch.size_bytes - 1}) ==
        RenderStatus::kScratchExhausted);
  CHECK(pixels == before);
  CHECK(FilterDropShadow(source, target, params, {alpha, std::size(alpha)}) ==
        RenderStatus::kInvalidConfig);
  CHECK(FilterDropShadow(source, target, params, {pixels.data(), sizeof(pixels)}) ==
        RenderStatus::kInvalidConfig);
  CHECK(FilterDropShadow(SurfaceView::FromSurface(target), target, params, scratch) ==
        RenderStatus::kInvalidConfig);
  CHECK(pixels == before);

  CHECK(FilterDropShadow(source, target, params, scratch) == RenderStatus::kOk);
  CHECK(pixels == std::array<uint32_t, 6>{0x30303030, 0x60606060, 0x30303030,
                                         0x10101010, 0x20202020, 0x10101010});
  params.offset_x = std::numeric_limits<int16_t>::min();
  params.offset_y = std::numeric_limits<int16_t>::max();
  CHECK(FilterDropShadow(source, target, params, scratch) == RenderStatus::kOk);
  CHECK(std::all_of(pixels.begin(), pixels.end(), [](uint32_t pixel) { return pixel == 0; }));
  return true;
}

bool DropShadowMatchesDirectAndStrip() {
  constexpr Rect screen{0, 0, 320, 48};
  constexpr int16_t height = 16;
  constexpr int16_t side = 20;
  uint8_t source[side * side]{};
  for (int y = 3; y < side - 3; ++y) {
    std::fill_n(source + y * side + 3, side - 6, 255);
  }
  uint32_t shadow_pixels[side * side]{};
  uint8_t scratch[side * side * 2]{};
  const auto shadow = Surface::FromArgb8888(shadow_pixels, side, side, side);
  CHECK(FilterDropShadow(SurfaceView::FromAlpha8(source, side, side, side), shadow,
                         {.offset_x = -2, .offset_y = -3, .blur_radius = 2},
                         {scratch, sizeof(scratch)}) == RenderStatus::kOk);
  uint16_t direct_pixels[screen.Area()]{}, reference_pixels[screen.Area()]{};
  uint16_t strips[2][screen.width * height]{};
  DrawCmd commands[2]{}, history[2][2]{};
  DisplayList list(commands, 2);
  mcui::backend::HeadlessBackend direct({.width = screen.width, .height = screen.height});
  mcui::backend::HeadlessBackend strip({.width = screen.width, .height = screen.height});
  SoftwareRasterizer rasterizer, reference;
  Compositor a(direct, rasterizer,
               {.primary_surface = {direct_pixels, screen.width, screen.height, screen.width},
                .prev_cmd_storage = history[0], .prev_cmd_capacity = 2});
  Compositor b(strip, rasterizer,
               {.mode = RenderMode::kPartialStrip,
                .primary_surface = {strips[0], screen.width, height, screen.width},
                .secondary_surface = {strips[1], screen.width, height, screen.width},
                .prev_cmd_storage = history[1], .prev_cmd_capacity = 2});
  for (int16_t x : {6, 25, 47}) {
    list.Clear();
    Canvas canvas(list, screen);
    CHECK(canvas.Clear(1, Color::FromHex(0x788898)));
    CHECK(canvas.BlitSurface(2, SurfaceView::FromSurface(shadow), {x, 11}));
    CHECK(a.RenderFrame(list).status == RenderStatus::kOk &&
          b.RenderFrame(list).status == RenderStatus::kOk);
    CHECK(RenderToSurface(reference,
                          {reference_pixels, screen.width, screen.height, screen.width}, list) ==
          RenderStatus::kOk);
    CHECK(std::equal(std::begin(direct_pixels), std::end(direct_pixels), reference_pixels));
    CHECK(std::equal(std::begin(direct_pixels), std::end(direct_pixels), strip.Framebuffer()));
  }
  return true;
}

#if MCUI_RENDER_VECTOR
bool VectorUsesExtensions() {
  const PathVerb verbs[] = {PathVerb::kMoveTo, PathVerb::kLineTo, PathVerb::kLineTo,
                            PathVerb::kClose};
  const PointF points[] = {{0, 0}, {8, 0}, {0, 8}};
  const PathView path{verbs, points, std::size(verbs), std::size(points)};
  DrawCmd storage[1]{};
  DisplayList list(storage, std::size(storage));
  Canvas canvas(list, {0, 0, 8, 8});
  SoftwareRasterizer rasterizer;
  alignas(8) uint8_t workspace[8192]{};
  rasterizer.SetVectorScratch({workspace, sizeof(workspace)});
  uint32_t output[64]{};
  const Surface target = Surface::FromArgb8888(output, 8, 8, 8);
  const uint32_t expected[] = {0xffc0a060, 0xff201808, 0xffa08858};
  const BlendMode modes[] = {BlendMode::kAdd, BlendMode::kMultiply, BlendMode::kScreen,
                             BlendMode::kDstIn};
  for (std::size_t i = 0; i < std::size(modes); ++i) {
    list.Clear();
    CHECK(canvas.FillPath(1, path, Paint::Solid(Color::FromHex(0x806020)), FillRule::kNonZero,
                           Matrix2D::Identity(), 0, modes[i]));
    CHECK(RenderToSurface(rasterizer, target, list, Color::FromHex(0x404040)) == RenderStatus::kOk);
    if (i == 3) {
      CHECK(output[0] == 0xff404040 && output[63] == 0);
    } else {
      CHECK(output[0] == expected[i] && output[63] == 0xff404040);
    }
  }
  return true;
}
#endif

}

bool RunTests() {
  const bool core = Div255MatchesRoundedDivision() && ExactBlendChannels() &&
                    MultiplyClampsNonPremultipliedInputs() && MasksWriteZeroCoverage() &&
                    BlurFormatsAndBounds() && BlurMatchesExactRoundedReferenceAndCrops() &&
                    MatrixAndNoise() && BlurPassValidateAndCenter() &&
                    DirtyPropagationAndParameterLifetime() &&
                    MissingWorkspacePreservesTargetsAndDirtyState() &&
                    DeferredEffectsFinishBeforePassAndCenter() &&
                    DeferredOffscreenPreservesSeedAndFinishesOrdinaryTiles() &&
                    AcrossStripsAndDirtyUpdates() && PreflightAndExecutionFailures() &&
                    OffscreenSpatialPassPreservesOriginalSeed() &&
                    GeneralMaskBlendsAndRejectsEffectsAliases() &&
                    DropShadowHonorsOffsetsAndWorkspace() && DropShadowMatchesDirectAndStrip();
#if MCUI_RENDER_VECTOR
  return core && VectorUsesExtensions();
#else
  return core;
#endif
}
