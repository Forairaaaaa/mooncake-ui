#include "mooncake_ui/render/effects.h"

#if defined(MCUI_RENDER_EFFECTS)

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include "mooncake_ui/render/allocator.h"

#include "pixel_encoding.h"

namespace mcui::render {
namespace {

using detail::ScaleChannel;

constexpr uint16_t SwapBytes(uint16_t value) {
  return static_cast<uint16_t>((value << 8) | (value >> 8));
}

template <typename T>
T Load(const uint8_t* data) {
  T value;
  std::memcpy(&value, data, sizeof(value));
  return value;
}

template <typename T>
void Store(uint8_t* data, T value) {
  std::memcpy(data, &value, sizeof(value));
}

Color ReadColor(const uint8_t* data, PixelFormat format) {
  switch (format) {
    case PixelFormat::kRgb565:
    case PixelFormat::kRgb565Swapped: {
      const uint16_t raw = Load<uint16_t>(data);
      const uint16_t value = format == PixelFormat::kRgb565Swapped ? SwapBytes(raw) : raw;
      const int r = (value >> 11) & 31;
      const int g = (value >> 5) & 63;
      const int b = value & 31;
      return {static_cast<uint8_t>((r << 3) | (r >> 2)),
              static_cast<uint8_t>((g << 2) | (g >> 4)),
              static_cast<uint8_t>((b << 3) | (b >> 2)), 255};
    }
    case PixelFormat::kArgb8888: {
      const uint32_t value = Load<uint32_t>(data);
      return {static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8),
              static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 24)};
    }
    case PixelFormat::kAlpha8:
      return {0, 0, 0, *data};
  }
  return {};
}

void WriteColor(uint8_t* data, PixelFormat format, Color color) {
  switch (format) {
    case PixelFormat::kRgb565:
      Store(data, color.ToRgb565());
      break;
    case PixelFormat::kRgb565Swapped:
      Store(data, color.ToRgb565Swapped());
      break;
    case PixelFormat::kArgb8888:
      Store(data, (uint32_t{color.a} << 24) | (uint32_t{color.r} << 16) |
                      (uint32_t{color.g} << 8) | color.b);
      break;
    case PixelFormat::kAlpha8:
      *data = color.a;
      break;
  }
}

int BlurChannels(PixelFormat format) {
  return BytesPerPixel(format) == 2 ? 3 : BytesPerPixel(format);
}

ByteRange ScratchRange(EffectsScratch scratch, std::size_t used_bytes) {
  const auto base = reinterpret_cast<std::uintptr_t>(scratch.data);
  if (!scratch.Valid() || used_bytes > std::numeric_limits<std::uintptr_t>::max() - base) {
    return {};
  }
  return {base, base + used_bytes};
}

template <typename Read, typename Write>
void BlurLine(int length, int radius, int first, int count, const Read& read, const Write& write) {
  const auto sample = [&](int i) { return int64_t{read(std::clamp(i, 0, length - 1))}; };
  const int64_t reach = radius + 1;
  const int64_t divisor = reach * reach;
  const int64_t leading = sample(0);
  int64_t trailing_sum = leading * reach;
  int64_t leading_sum = 0;
  int64_t weighted = leading * reach * (reach + 1) / 2;
  const int unique = std::min(radius, length - 1);
  for (int i = 1; i <= unique; ++i) {
    const int64_t value = sample(i);
    weighted += value * (reach - i);
    leading_sum += value;
  }
  const int64_t tail = reach - unique;
  const int64_t last = sample(unique + 1);
  weighted += last * tail * (tail - 1) / 2;
  leading_sum += last * tail;

  for (int i = 0; i < first + count; ++i) {
    if (i >= first) {
      write(i - first, static_cast<uint8_t>((weighted + divisor / 2) / divisor));
    }
    weighted += leading_sum - trailing_sum;
    trailing_sum += sample(i + 1) - sample(i - radius);
    leading_sum += sample(i + radius + 2) - sample(i + 1);
  }
}

void WriteBlurChannel(uint8_t* pixel, PixelFormat format, int channel, uint8_t value) {
  if (format == PixelFormat::kAlpha8) {
    *pixel = value;
  } else if (format == PixelFormat::kArgb8888) {
    constexpr int kShift[] = {16, 8, 0, 24};
    const uint32_t previous = channel == 0 ? 0 : Load<uint32_t>(pixel);
    Store(pixel, previous | (uint32_t{value} << kShift[channel]));
  } else {
    constexpr int kShift[] = {11, 5, 0};
    const bool swapped = format == PixelFormat::kRgb565Swapped;
    const uint16_t raw = channel == 0 ? 0 : Load<uint16_t>(pixel);
    const uint16_t previous = swapped ? SwapBytes(raw) : raw;
    const uint16_t packed = previous | ((value >> (channel == 1 ? 2 : 3)) << kShift[channel]);
    Store(pixel, swapped ? SwapBytes(packed) : packed);
  }
}

void Blur(const SurfaceView& input, const Surface& output, Point output_offset, int radius,
          uint8_t* workspace) {
  const int bpp = BytesPerPixel(input.format);
  const int channels = BlurChannels(input.format);
  const std::size_t stride = static_cast<std::size_t>(input.width) * channels;
  for (int y = 0; y < input.height; ++y) {
    const uint8_t* row = input.RowBytes(y);
    uint8_t* horizontal = workspace + y * stride;
    for (int channel = 0; channel < channels; ++channel) {
      BlurLine(
          input.width, radius, 0, input.width,
          [&](int x) {
            const Color pixel = ReadColor(row + x * bpp, input.format);
            const uint8_t values[] = {pixel.r, pixel.g, pixel.b, pixel.a};
            return values[channels == 1 ? 3 : channel];
          },
          [&](int x, uint8_t value) { horizontal[x * channels + channel] = value; });
    }
  }
  for (int x = 0; x < output.width; ++x) {
    for (int channel = 0; channel < channels; ++channel) {
      const uint8_t* column = workspace + (x + output_offset.x) * channels + channel;
      uint8_t* destination = output.BytesData() + x * bpp;
      const std::size_t output_stride = output.EffectiveStrideBytes();
      BlurLine(
          input.height, radius, output_offset.y, output.height,
          [&](int y) { return column[y * stride]; },
          [&](int y, uint8_t value) {
            WriteBlurChannel(destination + y * output_stride, output.format, channel, value);
          });
    }
  }
}

uint32_t NoiseHash(int x, int y, uint32_t seed) {
  uint32_t value = seed ^ (static_cast<uint32_t>(x) * 0x9e3779b9u) ^
                   (static_cast<uint32_t>(y) * 0x85ebca6bu);
  value = (value ^ (value >> 16)) * 0x85ebca6bu;
  value = (value ^ (value >> 13)) * 0xc2b2ae35u;
  return value ^ (value >> 16);
}

template <typename Transform>
void TransformPixels(const Surface& surface, const Transform& transform) {
  const int bpp = BytesPerPixel(surface.format);
  for (int y = 0; y < surface.height; ++y) {
    uint8_t* row = surface.RowBytes(y);
    for (int x = 0; x < surface.width; ++x) {
      uint8_t* pixel = row + x * bpp;
      WriteColor(pixel, surface.format, transform(ReadColor(pixel, surface.format), x, y));
    }
  }
}

}

namespace detail {

Color BlendEffects(Color src, Color dst, BlendMode blend) {
  const auto union_alpha = [&] {
    return static_cast<uint8_t>(src.a + dst.a - ScaleChannel(src.a, dst.a));
  };
  const auto mix = [&](int s, int d) -> uint8_t {
    switch (blend) {
      case BlendMode::kAdd:
        return static_cast<uint8_t>(std::min(255, s + d));
      case BlendMode::kMultiply:
        return static_cast<uint8_t>(
            (s * d + s * (255 - dst.a) + d * (255 - src.a) + 127) / 255);
      case BlendMode::kScreen:
        return static_cast<uint8_t>(s + d - ScaleChannel(s, d));
      case BlendMode::kDstIn:
        return ScaleChannel(d, src.a);
      case BlendMode::kSrcIn:
        return ScaleChannel(s, dst.a);
      case BlendMode::kSrcOver:
      case BlendMode::kSrc:
        return static_cast<uint8_t>(s);
    }
    return 0;
  };
  const uint8_t a = blend == BlendMode::kMultiply || blend == BlendMode::kScreen
                        ? union_alpha()
                        : mix(src.a, dst.a);
  return {mix(src.r, dst.r), mix(src.g, dst.g), mix(src.b, dst.b), a};
}

}

ColorMatrix ColorMatrix::BrightnessContrast(float brightness, float contrast) {
  ColorMatrix matrix;
  for (int i = 0; i < 3; ++i) {
    matrix.m[i * 6] = contrast;
    matrix.m[i * 5 + 4] = 128.0f - 128.0f * contrast + brightness * 255.0f;
  }
  return matrix;
}

ColorMatrix ColorMatrix::Saturation(float saturation) {
  ColorMatrix matrix;
  constexpr float kLuma[] = {0.2126f, 0.7152f, 0.0722f};
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 3; ++col) {
      matrix.m[row * 5 + col] = (1.0f - saturation) * kLuma[col];
    }
    matrix.m[row * 6] += saturation;
  }
  return matrix;
}

std::size_t StackBlurScratchBytes(int16_t width, int16_t height, uint16_t radius,
                                  PixelFormat format) {
  if (width <= 0 || height <= 0 || radius == 0) {
    return 0;
  }
  return static_cast<std::size_t>(width) * height * BlurChannels(format);
}

RenderStatus FilterStackBlur(const Surface& surface, uint16_t radius, EffectsScratch scratch) {
  if (!surface.Valid()) {
    return RenderStatus::kInvalidConfig;
  }
  if (radius == 0) {
    return RenderStatus::kOk;
  }
  const std::size_t needed = StackBlurScratchBytes(surface.width, surface.height, radius,
                                                   surface.format);
  if (!scratch.Valid() || scratch.size_bytes < needed) {
    return RenderStatus::kScratchExhausted;
  }
  const ByteRange memory = ScratchRange(scratch, needed);
  if (memory.Empty() || memory.Overlaps(surface.ByteSpan())) {
    return RenderStatus::kInvalidConfig;
  }
  Blur(SurfaceView::FromSurface(surface), surface, {}, radius, static_cast<uint8_t*>(scratch.data));
  return RenderStatus::kOk;
}

std::size_t DropShadowScratchBytes(int16_t width, int16_t height, uint16_t blur_radius) {
  if (width <= 0 || height <= 0) {
    return 0;
  }
  std::size_t plane_bytes;
  std::size_t total;
  const auto blur_bytes = StackBlurScratchBytes(width, height, blur_radius, PixelFormat::kAlpha8);
  return CheckedMulSize(width, height, plane_bytes) &&
                 CheckedAddSize(plane_bytes, blur_bytes, total)
             ? total
             : 0;
}

RenderStatus FilterDropShadow(const SurfaceView& src, const Surface& dst,
                              const DropShadowParams& params, EffectsScratch scratch) {
  const ByteRange input = src.ByteSpan();
  const ByteRange output = dst.ByteSpan();
  const ByteRange workspace = ScratchRange(scratch, scratch.size_bytes);
  if (input.Empty() || output.Empty() ||
      (src.format != PixelFormat::kAlpha8 && src.format != PixelFormat::kArgb8888) ||
      dst.format != PixelFormat::kArgb8888 || src.width != dst.width || src.height != dst.height ||
      input.Overlaps(output) || workspace.Overlaps(input) || workspace.Overlaps(output) ||
      (scratch.size_bytes != 0 && workspace.Empty())) {
    return RenderStatus::kInvalidConfig;
  }
  const auto needed = DropShadowScratchBytes(src.width, src.height, params.blur_radius);
  if (needed == 0) {
    return RenderStatus::kInvalidConfig;
  }
  if (scratch.size_bytes < needed) {
    return RenderStatus::kScratchExhausted;
  }

  const bool alpha_only = src.format == PixelFormat::kAlpha8;
  const int bpp = BytesPerPixel(src.format);
  auto* memory = static_cast<uint8_t*>(scratch.data);
  const Surface shadow = Surface::FromAlpha8(memory, src.width, src.height, src.width);
  for (int y = 0; y < src.height; ++y) {
    const int sy = y - params.offset_y;
    const uint8_t* row = sy >= 0 && sy < src.height ? src.RowBytes(sy) : nullptr;
    uint8_t* plane = shadow.RowAlpha8(y);
    for (int x = 0; x < src.width; ++x) {
      const int sx = x - params.offset_x;
      plane[x] = row == nullptr || sx < 0 || sx >= src.width
                     ? 0
                     : ReadColor(row + sx * bpp, src.format).a;
    }
  }
  if (params.blur_radius != 0) {
    const std::size_t plane_bytes = static_cast<std::size_t>(src.width) * src.height;
    const auto status = FilterStackBlur(
        shadow, params.blur_radius, {memory + plane_bytes, needed - plane_bytes});
    if (status != RenderStatus::kOk) {
      return status;
    }
  }
  for (int y = 0; y < src.height; ++y) {
    auto* dst_row = dst.RowBytes(y);
    const auto* src_row = src.RowBytes(y);
    const auto* plane = shadow.RowAlpha8(y);
    for (int x = 0; x < src.width; ++x) {
      Color tint = params.shadow_color;
      tint.a = ScaleChannel(tint.a, plane[x]);
      uint32_t pixel = tint.ToPremulArgb8888();
      if (params.include_source) {
        Color foreground = ReadColor(src_row + x * bpp, src.format);
        if (alpha_only) {
          foreground.r = foreground.g = foreground.b = foreground.a;
        }
        const auto over = [inverse = 255 - foreground.a](int source, int underlying) {
          return static_cast<uint8_t>(source + ScaleChannel(underlying & 255, inverse));
        };
        pixel = (uint32_t{over(foreground.a, pixel >> 24)} << 24) |
                (uint32_t{over(foreground.r, pixel >> 16)} << 16) |
                (uint32_t{over(foreground.g, pixel >> 8)} << 8) | over(foreground.b, pixel);
      }
      Store(dst_row + x * 4, pixel);
    }
  }
  return RenderStatus::kOk;
}

RenderStatus FilterColorMatrix(const Surface& surface, const ColorMatrix& matrix) {
  if (!surface.Valid() || surface.format == PixelFormat::kAlpha8) {
    return RenderStatus::kInvalidConfig;
  }
  for (float coefficient : matrix.m) {
    if (!std::isfinite(coefficient)) {
      return RenderStatus::kInvalidConfig;
    }
  }
  const bool argb = surface.format == PixelFormat::kArgb8888;
  TransformPixels(surface, [&](Color pixel, int, int) {
    if (argb) {
      const auto straight = [a = pixel.a](int value) -> uint8_t {
        return a == 0 ? 0 : static_cast<uint8_t>(std::min(255, (value * 255 + a / 2) / a));
      };
      pixel = {straight(pixel.r), straight(pixel.g), straight(pixel.b), pixel.a};
    }
    const int channels[] = {pixel.r, pixel.g, pixel.b, pixel.a, 1};
    const auto apply = [&](int row) {
      float result = matrix.m[row * 5 + 4];
      for (int col = 0; col < 4; ++col) {
        result += matrix.m[row * 5 + col] * channels[col];
      }
      if (!std::isfinite(result)) {
        double precise = matrix.m[row * 5 + 4];
        for (int col = 0; col < 4; ++col) {
          precise += static_cast<double>(matrix.m[row * 5 + col]) * channels[col];
        }
        result = static_cast<float>(std::clamp(precise, 0.0, 255.0));
      }
      return static_cast<uint8_t>(std::clamp(result, 0.0f, 255.0f) + 0.5f);
    };
    const uint8_t a = apply(3);
    const uint8_t r = apply(0);
    const uint8_t g = apply(1);
    const uint8_t b = apply(2);
    return argb ? Color{ScaleChannel(r, a), ScaleChannel(g, a), ScaleChannel(b, a), a}
                : Color{r, g, b, a};
  });
  return RenderStatus::kOk;
}

RenderStatus FilterNoiseOverlay(const Surface& surface, Point screen_origin, uint8_t amplitude,
                                uint32_t seed) {
  if (!surface.Valid() || surface.format == PixelFormat::kAlpha8) {
    return RenderStatus::kInvalidConfig;
  }
  if (amplitude == 0) {
    return RenderStatus::kOk;
  }
  const int range = 2 * amplitude + 1;
  TransformPixels(surface, [&](Color pixel, int x, int y) {
    const uint32_t noise = NoiseHash(screen_origin.x + x, screen_origin.y + y, seed);
    const int delta = (static_cast<int>(noise % range) - amplitude) * pixel.a / 255;
    const auto add = [&](int channel) {
      return static_cast<uint8_t>(std::clamp(channel + delta, 0, static_cast<int>(pixel.a)));
    };
    return Color{add(pixel.r), add(pixel.g), add(pixel.b), pixel.a};
  });
  return RenderStatus::kOk;
}

RenderStatus EffectsPassStackBlur(const PixelPassContext& ctx) {
  const auto* params = static_cast<const StackBlurPassParams*>(ctx.user_data);
  const int bpp = BytesPerPixel(ctx.input.format);
  if (params == nullptr || bpp == 0 || ctx.input.format != ctx.output.format ||
      !ctx.input_rect.Contains(ctx.output_rect) ||
      (ctx.input.format == PixelFormat::kAlpha8 && params->noise_amplitude != 0)) {
    return RenderStatus::kInvalidConfig;
  }
  const std::size_t needed = StackBlurScratchBytes(ctx.input_rect.width, ctx.input_rect.height,
                                                   params->radius, ctx.input.format);
  if (needed != 0 && (!ctx.scratch.Valid() || ctx.scratch.size_bytes < needed)) {
    return RenderStatus::kScratchExhausted;
  }
  if (ctx.validate_only) {
    return RenderStatus::kOk;
  }
  const ByteRange input = ctx.input.ByteSpan();
  const ByteRange output = ctx.output.ByteSpan();
  const ByteRange memory = ScratchRange(ctx.scratch, needed);
  if (input.Empty() || output.Empty() || input.Overlaps(output) ||
      ctx.input.width != ctx.input_rect.width || ctx.input.height != ctx.input_rect.height ||
      ctx.output.width != ctx.output_rect.width || ctx.output.height != ctx.output_rect.height ||
      (needed != 0 && (memory.Empty() || memory.Overlaps(input) || memory.Overlaps(output)))) {
    return RenderStatus::kInvalidConfig;
  }
  const Point offset{static_cast<int16_t>(ctx.output_rect.x - ctx.input_rect.x),
                     static_cast<int16_t>(ctx.output_rect.y - ctx.input_rect.y)};
  if (params->radius == 0) {
    for (int y = 0; y < ctx.output.height; ++y) {
      std::memcpy(ctx.output.RowBytes(y), ctx.input.RowBytes(y + offset.y) + offset.x * bpp,
                  static_cast<std::size_t>(ctx.output.width) * bpp);
    }
  } else {
    Blur(ctx.input, ctx.output, offset, params->radius, static_cast<uint8_t*>(ctx.scratch.data));
  }
  if (params->tint.a != 0) {
    const Color tint = params->tint;
    const int inverse = 255 - tint.a;
    TransformPixels(ctx.output, [&](Color pixel, int, int) {
      const auto over = [&](int source, int destination) {
        return static_cast<uint8_t>(ScaleChannel(source, tint.a) +
                                    ScaleChannel(destination, inverse));
      };
      return Color{over(tint.r, pixel.r), over(tint.g, pixel.g), over(tint.b, pixel.b),
                   static_cast<uint8_t>(tint.a + ScaleChannel(pixel.a, inverse))};
    });
  }
  if (params->noise_amplitude != 0) {
    return FilterNoiseOverlay(ctx.output, {ctx.output_rect.x, ctx.output_rect.y},
                              params->noise_amplitude, params->noise_seed);
  }
  return RenderStatus::kOk;
}

}

#endif
