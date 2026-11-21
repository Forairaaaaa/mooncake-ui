#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

namespace mcui::render {

enum class PixelFormat : uint8_t {
  kRgb565 = 0,
  kRgb565Swapped = 1,
};

struct Point {
  int16_t x = 0;
  int16_t y = 0;
};

struct Size {
  int16_t width = 0;
  int16_t height = 0;
};

struct Rect {
  int16_t x = 0;
  int16_t y = 0;
  int16_t width = 0;
  int16_t height = 0;

  constexpr bool Empty() const { return width <= 0 || height <= 0; }
  constexpr int16_t Right() const { return Narrow(static_cast<int>(x) + width); }
  constexpr int16_t Bottom() const { return Narrow(static_cast<int>(y) + height); }
  constexpr int32_t Area() const { return Empty() ? 0 : static_cast<int32_t>(width) * height; }

  constexpr bool Intersects(const Rect& other) const {
    return !Empty() && !other.Empty() && x < other.EndX() && other.x < EndX() && y < other.EndY() &&
           other.y < EndY();
  }

  constexpr bool TouchesOrIntersects(const Rect& other) const {
    return !Empty() && !other.Empty() && x <= other.EndX() && other.x <= EndX() &&
           y <= other.EndY() && other.y <= EndY();
  }

  constexpr bool Contains(const Rect& other) const {
    return !Empty() && !other.Empty() && x <= other.x && y <= other.y && EndX() >= other.EndX() &&
           EndY() >= other.EndY();
  }

  constexpr Rect Intersect(const Rect& other) const {
    if (!Intersects(other)) {
      return {};
    }
    return FromEdges(std::max(x, other.x), std::max(y, other.y), std::min(EndX(), other.EndX()),
                     std::min(EndY(), other.EndY()));
  }

  constexpr Rect Union(const Rect& other) const {
    if (Empty()) {
      return other.Empty() ? Rect{} : other;
    }
    if (other.Empty()) {
      return *this;
    }
    return FromEdges(std::min(x, other.x), std::min(y, other.y), std::max(EndX(), other.EndX()),
                     std::max(EndY(), other.EndY()));
  }

  constexpr Rect AlignTo(uint8_t align_x, uint8_t align_y, const Rect& bounds) const {
    if (Empty() || bounds.Empty()) {
      return {};
    }
    const int step_x = align_x == 0 ? 1 : align_x;
    const int step_y = align_y == 0 ? 1 : align_y;
    return FromEdges(std::max<int>(FloorTo(x, step_x), bounds.x),
                     std::max<int>(FloorTo(y, step_y), bounds.y),
                     std::min(CeilTo(EndX(), step_x), bounds.EndX()),
                     std::min(CeilTo(EndY(), step_y), bounds.EndY()));
  }

 private:
  constexpr int EndX() const { return static_cast<int>(x) + width; }
  constexpr int EndY() const { return static_cast<int>(y) + height; }

  static constexpr int16_t Narrow(int value) {
    return static_cast<int16_t>(std::clamp<int>(value, std::numeric_limits<int16_t>::min(),
                                                std::numeric_limits<int16_t>::max()));
  }

  static constexpr Rect FromEdges(int left, int top, int right, int bottom) {
    return left >= right || top >= bottom
               ? Rect{}
               : Rect{Narrow(left), Narrow(top), Narrow(right - left), Narrow(bottom - top)};
  }

  static constexpr int FloorTo(int value, int step) {
    const int remainder = value % step;
    return value - remainder - (remainder < 0 ? step : 0);
  }

  static constexpr int CeilTo(int value, int step) { return -FloorTo(-value, step); }
};

struct Color {
  uint8_t r = 0;
  uint8_t g = 0;
  uint8_t b = 0;
  uint8_t a = 255;

  constexpr uint16_t ToRgb565() const {
    return static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
  }

  constexpr uint16_t ToRgb565Swapped() const {
    const uint16_t value = ToRgb565();
    return static_cast<uint16_t>((value << 8) | (value >> 8));
  }

  static constexpr Color FromRgb(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return {r, g, b, a};
  }

  static constexpr Color FromHex(uint32_t rgb, uint8_t a = 255) {
    return {static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8),
            static_cast<uint8_t>(rgb), a};
  }
};

struct Span {
  int16_t x_min = 0;
  int16_t x_max = 0;

  constexpr bool Empty() const { return x_min >= x_max; }
};

class IMaskSpanProvider {
 public:
  virtual ~IMaskSpanProvider() = default;
  virtual Span RowSpan(int16_t y) const = 0;
};

struct DisplayCaps {
  int16_t width = 0;
  int16_t height = 0;
  uint8_t align_x = 1;
  uint8_t align_y = 1;
  PixelFormat format = PixelFormat::kRgb565;
  const IMaskSpanProvider* mask = nullptr;
};

}
