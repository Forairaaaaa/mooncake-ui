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

int64_t Squared(int value) { return static_cast<int64_t>(value) * value; }

bool InRoundedRect(int x, int y, int width, int height, int radius) {
  if (x < 0 || y < 0 || x >= width || y >= height) {
    return false;
  }
  radius = std::clamp(radius, 0, std::min(width, height) / 2);
  const int dx = std::max({0, 2 * (radius - x) - 1, 2 * (x - width + radius) + 1});
  const int dy = std::max({0, 2 * (radius - y) - 1, 2 * (y - height + radius) + 1});
  return Squared(dx) + Squared(dy) <= Squared(2 * radius);
}

void DrawRoundRect(const RasterArea& area, const DrawCmd& cmd) {
  const int width = cmd.bounds.width;
  const int height = cmd.bounds.height;
  const auto& shape = cmd.payload.round_rect;
  const int radius = std::clamp<int>(shape.radius, 0, std::min(width, height) / 2);
  const int border = std::max<int>(shape.border_width, 0);
  const bool swapped = area.Swapped();

  area.VisitRows([&](uint16_t* pixels, int first, int last, int y) {
    const int dy = y - cmd.bounds.y;
    for (int x = first; x < last; ++x) {
      const int dx = x - cmd.bounds.x;
      if (InRoundedRect(dx, dy, width, height, radius)) {
        const bool inside_border =
            border != 0 && !InRoundedRect(dx - border, dy - border, width - 2 * border,
                                          height - 2 * border, radius - border);
        PutPixel(pixels[x - first], inside_border ? shape.border_color : cmd.color, swapped);
      }
    }
  });
}

void DrawLine(const RasterArea& area, const DrawCmd& cmd) {
  const auto& line = cmd.payload.line;
  if (line.thickness <= 0) {
    return;
  }
  const double dx = line.p1.x - line.p0.x;
  const double dy = line.p1.y - line.p0.y;
  const double length_squared = dx * dx + dy * dy;
  const double radius_squared = Squared(line.thickness) / 4.0;
  DrawShape(area, cmd.color, [&](int x, int y) {
    const double px = x - line.p0.x;
    const double py = y - line.p0.y;
    const double t =
        length_squared == 0 ? 0 : std::clamp((px * dx + py * dy) / length_squared, 0.0, 1.0);
    const double ex = px - t * dx;
    const double ey = py - t * dy;
    return ex * ex + ey * ey <= radius_squared;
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
  const int64_t outer = Squared(2 * arc.radius + arc.thickness);
  const int64_t inner = Squared(std::max(0, 2 * arc.radius - arc.thickness));
  DrawShape(area, cmd.color, [&](int x, int y) {
    const int dx = x - arc.center.x;
    const int dy = y - arc.center.y;
    const int64_t distance = 4 * (Squared(dx) + Squared(dy));
    if (distance < inner || distance > outer) {
      return false;
    }
    if (full || distance == 0) {
      return true;
    }
    constexpr double kAngleTolerance = 1e-8;
    const double angle = std::atan2(dy, dx) * (1800.0 / std::numbers::pi);
    const double offset = std::fmod(angle - start + 2 * kFullTurn, kFullTurn);
    return offset <= sweep + kAngleTolerance || offset >= kFullTurn - kAngleTolerance;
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

int GlyphCoverage(const uint8_t* row, int x, bool one_bit) {
  if (one_bit) {
    return ((row[x / 8] >> (7 - x % 8)) & 1) * 255;
  }
  const int nibble = (row[x / 2] >> (x % 2 == 0 ? 4 : 0)) & 0x0f;
  return (nibble * 255 + 7) / 15;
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
      const bool one_bit = font.bpp == FontBpp::k1Bit;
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
                           const int coverage = GlyphCoverage(row, x - placement.x, one_bit);
                           Color color = cmd.color;
                           color.a = static_cast<uint8_t>((coverage * color.a + 127) / 255);
                           PutPixel(pixels[x - first], color, swapped);
                         }
                       });
      }
      break;
    }
    case CmdType::kBlit:
      DrawBlit(area, cmd);
      break;
  }
}

}
