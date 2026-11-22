#include "mooncake_ui/render/software_rasterizer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>

#include "mooncake_ui/render/font.h"

namespace mcui::render {
namespace {

constexpr int kGlyphWidth = 5;
constexpr int kGlyphHeight = 7;
constexpr int kGlyphAdvance = 6;
constexpr uint8_t kGlyphs[95][kGlyphHeight] = {
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04},
    {0x0a, 0x0a, 0x0a, 0x00, 0x00, 0x00, 0x00}, {0x0a, 0x1f, 0x0a, 0x0a, 0x1f, 0x0a, 0x00},
    {0x04, 0x0f, 0x14, 0x0e, 0x05, 0x1e, 0x04}, {0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03},
    {0x0c, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0d}, {0x04, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00},
    {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02}, {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08},
    {0x00, 0x15, 0x0e, 0x1f, 0x0e, 0x15, 0x00}, {0x00, 0x04, 0x04, 0x1f, 0x04, 0x04, 0x00},
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x08}, {0x00, 0x00, 0x00, 0x1f, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04}, {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10},
    {0x0e, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0e}, {0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e},
    {0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f}, {0x1e, 0x01, 0x01, 0x0e, 0x01, 0x01, 0x1e},
    {0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02}, {0x1f, 0x10, 0x10, 0x1e, 0x01, 0x11, 0x0e},
    {0x06, 0x08, 0x10, 0x1e, 0x11, 0x11, 0x0e}, {0x1f, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    {0x0e, 0x11, 0x11, 0x0e, 0x11, 0x11, 0x0e}, {0x0e, 0x11, 0x11, 0x0f, 0x01, 0x02, 0x0c},
    {0x00, 0x00, 0x04, 0x00, 0x04, 0x00, 0x00}, {0x00, 0x00, 0x04, 0x00, 0x04, 0x04, 0x08},
    {0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02}, {0x00, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x00},
    {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08}, {0x0e, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04},
    {0x0e, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0e}, {0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11},
    {0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e}, {0x0e, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0e},
    {0x1e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1e}, {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x1f},
    {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x10}, {0x0e, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0f},
    {0x11, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}, {0x0e, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e},
    {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0c}, {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f}, {0x11, 0x1b, 0x15, 0x15, 0x11, 0x11, 0x11},
    {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}, {0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e},
    {0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10, 0x10}, {0x0e, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0d},
    {0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11}, {0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e},
    {0x1f, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e},
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0a, 0x04}, {0x11, 0x11, 0x11, 0x15, 0x15, 0x1b, 0x11},
    {0x11, 0x11, 0x0a, 0x04, 0x0a, 0x11, 0x11}, {0x11, 0x11, 0x0a, 0x04, 0x04, 0x04, 0x04},
    {0x1f, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1f}, {0x0e, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0e},
    {0x10, 0x08, 0x08, 0x04, 0x02, 0x02, 0x01}, {0x0e, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0e},
    {0x04, 0x0a, 0x11, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1f},
    {0x08, 0x04, 0x02, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x0e, 0x01, 0x0f, 0x11, 0x0f},
    {0x10, 0x10, 0x1e, 0x11, 0x11, 0x11, 0x1e}, {0x00, 0x00, 0x0e, 0x11, 0x10, 0x11, 0x0e},
    {0x01, 0x01, 0x0f, 0x11, 0x11, 0x11, 0x0f}, {0x00, 0x00, 0x0e, 0x11, 0x1f, 0x10, 0x0e},
    {0x06, 0x09, 0x08, 0x1c, 0x08, 0x08, 0x08}, {0x00, 0x0f, 0x11, 0x11, 0x0f, 0x01, 0x0e},
    {0x10, 0x10, 0x1e, 0x11, 0x11, 0x11, 0x11}, {0x04, 0x00, 0x0c, 0x04, 0x04, 0x04, 0x0e},
    {0x02, 0x00, 0x06, 0x02, 0x02, 0x12, 0x0c}, {0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12},
    {0x0c, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e}, {0x00, 0x00, 0x1a, 0x15, 0x15, 0x15, 0x15},
    {0x00, 0x00, 0x1e, 0x11, 0x11, 0x11, 0x11}, {0x00, 0x00, 0x0e, 0x11, 0x11, 0x11, 0x0e},
    {0x00, 0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10}, {0x00, 0x0f, 0x11, 0x11, 0x0f, 0x01, 0x01},
    {0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10}, {0x00, 0x00, 0x0f, 0x10, 0x0e, 0x01, 0x1e},
    {0x08, 0x08, 0x1e, 0x08, 0x08, 0x09, 0x06}, {0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0d},
    {0x00, 0x00, 0x11, 0x11, 0x11, 0x0a, 0x04}, {0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0a},
    {0x00, 0x00, 0x11, 0x0a, 0x04, 0x0a, 0x11}, {0x00, 0x11, 0x11, 0x11, 0x0f, 0x01, 0x0e},
    {0x00, 0x00, 0x1f, 0x02, 0x04, 0x08, 0x1f}, {0x03, 0x04, 0x04, 0x08, 0x04, 0x04, 0x03},
    {0x04, 0x04, 0x04, 0x00, 0x04, 0x04, 0x04}, {0x18, 0x04, 0x04, 0x02, 0x04, 0x04, 0x18},
    {0x00, 0x00, 0x09, 0x16, 0x00, 0x00, 0x00},
};

constexpr uint16_t SwapBytes(uint16_t value) {
  return static_cast<uint16_t>((value << 8) | (value >> 8));
}

constexpr Color Decode(uint16_t value) {
  const int r = (value >> 11) & 31;
  const int g = (value >> 5) & 63;
  const int b = value & 31;
  return Color::FromRgb(static_cast<uint8_t>((r << 3) | (r >> 2)),
                        static_cast<uint8_t>((g << 2) | (g >> 4)),
                        static_cast<uint8_t>((b << 3) | (b >> 2)));
}

constexpr uint8_t BlendChannel(int src, int dst, int alpha) {
  return static_cast<uint8_t>((src * alpha + dst * (255 - alpha) + 127) / 255);
}

void PutPixel(uint16_t& pixel, Color color, bool swapped) {
  if (color.a == 0) {
    return;
  }
  if (color.a != 255) {
    const Color dst = Decode(swapped ? SwapBytes(pixel) : pixel);
    color =
        Color::FromRgb(BlendChannel(color.r, dst.r, color.a), BlendChannel(color.g, dst.g, color.a),
                       BlendChannel(color.b, dst.b, color.a));
  }
  pixel = swapped ? color.ToRgb565Swapped() : color.ToRgb565();
}

struct RasterArea {
  const Surface& target;
  Point origin;
  Rect clip;
  const IMaskSpanProvider* mask;

  template <typename DrawRow>
  void VisitRows(const DrawRow& draw_row) const {
    VisitRows(clip.x, clip.y, static_cast<int>(clip.x) + clip.width,
              static_cast<int>(clip.y) + clip.height, draw_row);
  }

  template <typename DrawRow>
  void VisitRows(int left, int top, int right, int bottom, const DrawRow& draw_row) const {
    if (!target.Valid() || clip.Empty()) {
      return;
    }
    left = std::max({left, static_cast<int>(clip.x), static_cast<int>(origin.x)});
    top = std::max({top, static_cast<int>(clip.y), static_cast<int>(origin.y)});
    right = std::min(
        {right, static_cast<int>(clip.x) + clip.width, static_cast<int>(origin.x) + target.width});
    bottom = std::min({bottom, static_cast<int>(clip.y) + clip.height,
                       static_cast<int>(origin.y) + target.height});

    for (int y = top; y < bottom && left < right; ++y) {
      int first = left;
      int last = right;
      if (mask != nullptr) {
        if (y > std::numeric_limits<int16_t>::max()) {
          break;
        }
        const Span span = mask->RowSpan(static_cast<int16_t>(y));
        first = std::max<int>(first, span.x_min);
        last = std::min<int>(last, span.x_max);
      }
      if (first < last) {
        uint16_t* pixels = target.RowPtr(static_cast<int16_t>(y - origin.y)) + (first - origin.x);
        draw_row(pixels, first, last, y);
      }
    }
  }

  bool Swapped() const { return target.format == PixelFormat::kRgb565Swapped; }
};

template <typename CoversPixel>
void DrawShape(const RasterArea& area, Color color, const CoversPixel& covers) {
  if (color.a == 0) {
    return;
  }
  const bool swapped = area.Swapped();
  area.VisitRows([&](uint16_t* pixels, int first, int last, int y) {
    for (int x = first; x < last; ++x) {
      if (covers(x, y)) {
        PutPixel(pixels[x - first], color, swapped);
      }
    }
  });
}

void Fill(const RasterArea& area, Color color) {
  const uint16_t rgb = area.Swapped() ? color.ToRgb565Swapped() : color.ToRgb565();
  area.VisitRows([rgb](uint16_t* pixels, int first, int last, int) {
    std::fill_n(pixels, last - first, rgb);
  });
}

uint8_t Coverage(float distance) {
  return static_cast<uint8_t>(std::clamp(0.5f - distance, 0.0f, 1.0f) * 255.0f + 0.5f);
}

Color WithCoverage(Color color, int coverage) {
  color.a = static_cast<uint8_t>((coverage * color.a + 127) / 255);
  return color;
}

template <typename SignedDistance>
void DrawAntialiasedShape(const RasterArea& area, Color color, const SignedDistance& distance) {
  if (color.a == 0) {
    return;
  }
  const bool swapped = area.Swapped();
  area.VisitRows([&](uint16_t* pixels, int first, int last, int y) {
    const float py = y + 0.5f;
    for (int x = first; x < last; ++x) {
      PutPixel(pixels[x - first], WithCoverage(color, Coverage(distance(x + 0.5f, py))), swapped);
    }
  });
}

struct RoundedRect {
  float half_width;
  float half_height;
  float radius;

  float Distance(float x, float y) const {
    const float dx = x - (half_width - radius);
    const float dy = y - (half_height - radius);
    if (dx > 0.0f && dy > 0.0f) {
      return std::sqrt(dx * dx + dy * dy) - radius;
    }
    return std::max(dx, dy) - radius;
  }
};

Color RoundRectColor(Color fill, Color border, int outer_coverage, int inner_coverage) {
  fill = WithCoverage(fill, inner_coverage);
  border = WithCoverage(border, outer_coverage - inner_coverage);
  if (fill.a == 0) {
    return border;
  }
  if (border.a == 0) {
    return fill;
  }
  const int alpha = fill.a + border.a;
  const auto mix = [&](int fill_channel, int border_channel) {
    return static_cast<uint8_t>(
        (fill_channel * fill.a + border_channel * border.a + alpha / 2) / alpha);
  };
  return Color::FromRgb(mix(fill.r, border.r), mix(fill.g, border.g), mix(fill.b, border.b),
                        static_cast<uint8_t>(alpha));
}

void PaintRow(uint16_t* pixels, int count, Color color, bool swapped) {
  if (color.a == 255) {
    std::fill_n(pixels, count, swapped ? color.ToRgb565Swapped() : color.ToRgb565());
  } else {
    for (int i = 0; i < count; ++i) {
      PutPixel(pixels[i], color, swapped);
    }
  }
}

void DrawRoundRect(const RasterArea& area, const DrawCmd& cmd) {
  const int width = cmd.bounds.width;
  const int height = cmd.bounds.height;
  const auto& shape = cmd.payload.round_rect;
  const int radius = std::clamp<int>(shape.radius, 0, std::min(width, height) / 2);
  const int border = std::max<int>(shape.border_width, 0);
  if (radius == 0 && border == 0 && cmd.color.a == 255) {
    Fill(area, cmd.color);
    return;
  }

  const bool swapped = area.Swapped();
  const RoundedRect outer{width * 0.5f, height * 0.5f, static_cast<float>(radius)};
  const RoundedRect inner{outer.half_width - border, outer.half_height - border,
                          static_cast<float>(std::max(0, radius - border))};
  const bool has_interior = inner.half_width > 0.0f && inner.half_height > 0.0f;
  const float center_x = cmd.bounds.x + outer.half_width;
  const float center_y = cmd.bounds.y + outer.half_height;
  const int middle_inset = std::max(radius, border);

  area.VisitRows([&](uint16_t* pixels, int first, int last, int y) {
    const int row = y - cmd.bounds.y;
    if (cmd.color.a == 255 && has_interior && row >= middle_inset &&
        row < height - middle_inset) {
      const int fill_first = std::clamp(cmd.bounds.x + border, first, last);
      const int fill_last = std::clamp(cmd.bounds.x + width - border, first, last);
      PaintRow(pixels, fill_first - first, shape.border_color, swapped);
      PaintRow(pixels + (fill_first - first), fill_last - fill_first, cmd.color, swapped);
      PaintRow(pixels + (fill_last - first), last - fill_last, shape.border_color, swapped);
      return;
    }

    const float dy = std::abs(y + 0.5f - center_y);
    for (int x = first; x < last; ++x) {
      const float dx = std::abs(x + 0.5f - center_x);
      const int coverage = Coverage(outer.Distance(dx, dy));
      if (coverage == 0) {
        continue;
      }
      if (border == 0) {
        PutPixel(pixels[x - first], WithCoverage(cmd.color, coverage), swapped);
        continue;
      }
      const int inner_coverage = has_interior ? Coverage(inner.Distance(dx, dy)) : 0;
      PutPixel(pixels[x - first], RoundRectColor(cmd.color, shape.border_color, coverage,
                                                std::min(coverage, inner_coverage)), swapped);
    }
  });
}

void DrawLine(const RasterArea& area, const DrawCmd& cmd) {
  const auto& line = cmd.payload.line;
  if (line.thickness <= 0) {
    return;
  }
  const float dx = line.p1.x - line.p0.x;
  const float dy = line.p1.y - line.p0.y;
  const float length_squared = dx * dx + dy * dy;
  const float inverse_length_squared = length_squared == 0.0f ? 0.0f : 1.0f / length_squared;
  const float radius = line.thickness * 0.5f;
  const float outer = radius + 0.5f;
  DrawAntialiasedShape(area, cmd.color, [&](float x, float y) {
    const float px = x - line.p0.x;
    const float py = y - line.p0.y;
    const float t = std::clamp((px * dx + py * dy) * inverse_length_squared, 0.0f, 1.0f);
    const float ex = px - t * dx;
    const float ey = py - t * dy;
    const float distance_squared = ex * ex + ey * ey;
    return distance_squared < outer * outer ? std::sqrt(distance_squared) - radius : 0.5f;
  });
}

void DrawArc(const RasterArea& area, const DrawCmd& cmd) {
  const auto& arc = cmd.payload.arc;
  if (arc.radius < 0 || arc.thickness <= 0) {
    return;
  }
  constexpr int kFullTurn = 3600;
  const int delta = arc.end_deg_10 - arc.start_deg_10;
  const bool full = std::abs(delta) >= kFullTurn;
  const int sweep = (delta % kFullTurn + kFullTurn) % kFullTurn;
  const int start = (arc.start_deg_10 % kFullTurn + kFullTurn) % kFullTurn;
  constexpr float kPi = std::numbers::pi_v<float>;
  constexpr float kRadiansPerTenthDegree = kPi / 1800.0f;
  const float half_sweep = sweep * (0.5f * kRadiansPerTenthDegree);
  float middle_angle = start * kRadiansPerTenthDegree + half_sweep;
  if (middle_angle > kPi) {
    middle_angle -= 2.0f * kPi;
  }
  const float radius = arc.radius;
  const float half_thickness = arc.thickness * 0.5f;
  const float outer = radius + half_thickness + 0.5f;
  const float inner = std::max(0.0f, radius - half_thickness - 0.5f);
  DrawAntialiasedShape(area, cmd.color, [&](float x, float y) {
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
  });
}

void DrawText(const RasterArea& area, const DrawCmd& cmd) {
  const auto& text = cmd.payload.text;
  if (text.scale == 0) {
    return;
  }
  const int length = std::min<int>(text.text_len, sizeof(text.text));
  DrawShape(area, cmd.color, [&](int x, int y) {
    const int dx = x - text.origin.x;
    const int dy = y - text.origin.y;
    if (dx < 0 || dy < 0) {
      return false;
    }
    const int row = dy / text.scale;
    const int column = dx / text.scale;
    const int letter = column / kGlyphAdvance;
    const int bit = column % kGlyphAdvance;
    if (row >= kGlyphHeight || letter >= length || bit >= kGlyphWidth) {
      return false;
    }
    const unsigned char ch = static_cast<unsigned char>(text.text[letter]);
    const uint8_t glyph_row = kGlyphs[(ch >= ' ' && ch <= '~' ? ch : '?') - ' '][row];
    return (glyph_row & (1 << (kGlyphWidth - 1 - bit))) != 0;
  });
}

int MaskCoverage(const uint8_t* row, int x, uint8_t bpp) {
  if (bpp == 8) {
    return row[x];
  }
  if (bpp == 1) {
    return ((row[x / 8] >> (7 - x % 8)) & 1) * 255;
  }
  const int nibble = (row[x / 2] >> (x % 2 == 0 ? 4 : 0)) & 0x0f;
  return (nibble * 255 + 7) / 15;
}

void DrawAlphaMask(const RasterArea& area, const DrawCmd& cmd) {
  const auto& mask = cmd.payload.alpha_mask;
  if (mask.mask_data == nullptr || mask.src_w <= 0 || mask.src_h <= 0 ||
      (mask.bpp != 1 && mask.bpp != 4 && mask.bpp != 8) ||
      mask.src_stride_bytes < (mask.src_w * mask.bpp + 7) / 8 || cmd.color.a == 0) {
    return;
  }
  const bool swapped = area.Swapped();
  area.VisitRows(mask.dst.x, mask.dst.y, mask.dst.x + mask.src_w, mask.dst.y + mask.src_h,
                 [&](uint16_t* pixels, int first, int last, int y) {
                   const auto offset =
                       static_cast<std::size_t>(y - mask.dst.y) * mask.src_stride_bytes;
                   const auto* row = mask.mask_data + offset;
                   for (int x = first; x < last; ++x) {
                     const int coverage = MaskCoverage(row, x - mask.dst.x, mask.bpp);
                     PutPixel(pixels[x - first], WithCoverage(cmd.color, coverage), swapped);
                   }
                 });
}

void DrawBlit(const RasterArea& area, const DrawCmd& cmd) {
  const auto& blit = cmd.payload.blit;
  if (blit.pixels == nullptr || blit.src_w <= 0 || blit.src_h <= 0 ||
      blit.src_stride < blit.src_w || cmd.color.a == 0) {
    return;
  }
  const bool swapped = area.Swapped();
  RasterArea blit_area = area;
  blit_area.clip = area.clip.Intersect({blit.dst.x, blit.dst.y, blit.src_w, blit.src_h});
  blit_area.VisitRows([&](uint16_t* pixels, int first, int last, int y) {
    const auto* src = blit.pixels + static_cast<std::size_t>(y - blit.dst.y) * blit.src_stride +
                      (first - blit.dst.x);
    for (int i = 0; i < last - first; ++i) {
      if (cmd.color.a == 255) {
        pixels[i] = swapped ? SwapBytes(src[i]) : src[i];
      } else {
        Color color = Decode(src[i]);
        color.a = cmd.color.a;
        PutPixel(pixels[i], color, swapped);
      }
    }
  });
}

}

void SoftwareRasterizer::FillRectRaw(const Surface& target, const Point& target_origin,
                                     const Rect& clip_screen, Color color,
                                     const IMaskSpanProvider* mask) {
  Fill({target, target_origin, clip_screen, mask}, color);
}

void SoftwareRasterizer::Draw(const Surface& target, const Point& target_origin,
                              const Rect& clip_screen, const DrawCmd& cmd,
                              const IMaskSpanProvider* mask) {
  const RasterArea area{target, target_origin, clip_screen.Intersect(cmd.bounds), mask};
  if (area.clip.Empty()) {
    return;
  }
  switch (cmd.type) {
    case CmdType::kFillRect:
      if (cmd.color.a == 255) {
        Fill(area, cmd.color);
      } else {
        DrawShape(area, cmd.color, [](int, int) { return true; });
      }
      break;
    case CmdType::kRoundRect:
      DrawRoundRect(area, cmd);
      break;
    case CmdType::kLine:
      DrawLine(area, cmd);
      break;
    case CmdType::kArc:
      DrawArc(area, cmd);
      break;
    case CmdType::kText: {
      const auto& text = cmd.payload.text;
      if (text.font == nullptr) {
        DrawText(area, cmd);
        break;
      }
      const BitmapFont& font = *text.font;
      const auto bpp = static_cast<uint8_t>(font.bpp);
      const bool swapped = area.Swapped();
      const std::size_t length = std::min<std::size_t>(text.text_len, sizeof(text.text));
      const int baseline_y = text.origin.y + font.baseline;
      int pen_x = text.origin.x;
      for (std::size_t cursor = 0; cursor < length;) {
        const auto placement =
            font.PlaceGlyph(DecodeUtf8Next(text.text, length, cursor), pen_x, baseline_y);
        if (placement.glyph == nullptr) {
          continue;
        }
        const Glyph& glyph = *placement.glyph;
        const uint8_t* bitmap = font.bitmap_data + glyph.bitmap_offset;
        area.VisitRows(placement.x, placement.y, placement.x + glyph.width,
                       placement.y + glyph.height,
                       [&](uint16_t* pixels, int first, int last, int y) {
                         const auto* row = bitmap + (y - placement.y) * placement.row_bytes;
                         for (int x = first; x < last; ++x) {
                           const int coverage = MaskCoverage(row, x - placement.x, bpp);
                           PutPixel(pixels[x - first], WithCoverage(cmd.color, coverage), swapped);
                         }
                       });
      }
      break;
    }
    case CmdType::kBlit:
      DrawBlit(area, cmd);
      break;
    case CmdType::kAlphaMask:
      DrawAlphaMask(area, cmd);
      break;
  }
}

}
