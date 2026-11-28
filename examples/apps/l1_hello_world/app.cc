#include "common/example_app.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace mcui::examples {
namespace {

using render::Canvas;
using render::Color;
using render::Point;
using render::Rect;

constexpr int32_t kSubpixelScale = 1000;
constexpr uint32_t kMaxUpdateMs = 100;
constexpr uint32_t kRespawnMs = 360;
constexpr uint32_t kSeed = 0xC0FFEE45;
constexpr auto kBackground = Color::FromHex(0x131A24);
constexpr auto kGreetingText = Color::FromHex(0xB8C4D4);
constexpr std::array kPalette = {
    Color::FromHex(0xF4796B), Color::FromHex(0xF4BA61), Color::FromHex(0xECDD76),
    Color::FromHex(0x70D6AB), Color::FromHex(0x68B5ED), Color::FromHex(0xA58BF1),
};
constexpr const char* kGreetingSingle = "HELLO WORLD";
constexpr const char* kGreetingLine1 = "HELLO";
constexpr const char* kGreetingLine2 = "WORLD";

enum class Shape : uint8_t { kRect, kRoundRect, kCircle, kLine, kCount };

struct Primitive {
  Rect bounds{};
  Shape shape = Shape::kRect;
  std::size_t color_index = 0;
  int32_t x_mpx = 0;
  int32_t y_mpx = 0;
  int32_t vx_px_per_sec = 0;
  int32_t vy_px_per_sec = 0;
};

int TextWidthPx(std::string_view text, uint8_t scale) {
  return text.empty() ? 0 : (static_cast<int>(text.size()) * 6 - 1) * scale;
}

void DrawGreeting(Canvas& canvas, int16_t width, int16_t height) {
  const int max_width = std::max(1, width - 2 * std::max<int>(8, width / 12));
  uint8_t scale = static_cast<uint8_t>(std::clamp<int>(height / 160, 1, 3));
  const bool wrap = TextWidthPx(kGreetingSingle, scale) > max_width;
  if (wrap) {
    while (scale > 1 && TextWidthPx(kGreetingLine1, scale) > max_width) {
      --scale;
    }
  }

  const int16_t center_x = static_cast<int16_t>(width / 2);
  const int16_t line_height = static_cast<int16_t>(7 * scale);
  if (!wrap) {
    const int16_t x = static_cast<int16_t>(center_x - TextWidthPx(kGreetingSingle, scale) / 2);
    const int16_t y = static_cast<int16_t>((height - line_height) / 2);
    canvas.Text(100, {x, y}, kGreetingSingle, scale, kGreetingText);
    return;
  }

  const int16_t line_gap = static_cast<int16_t>(3 * scale);
  const int16_t total_height = static_cast<int16_t>(line_height * 2 + line_gap);
  const int16_t first_y = static_cast<int16_t>((height - total_height) / 2);
  const int16_t second_y = static_cast<int16_t>(first_y + line_height + line_gap);
  const int16_t x1 = static_cast<int16_t>(center_x - TextWidthPx(kGreetingLine1, scale) / 2);
  const int16_t x2 = static_cast<int16_t>(center_x - TextWidthPx(kGreetingLine2, scale) / 2);
  canvas.Text(100, {x1, first_y}, kGreetingLine1, scale, kGreetingText);
  canvas.Text(101, {x2, second_y}, kGreetingLine2, scale, kGreetingText);
}

bool AdvanceAxis(int16_t& pixel, int32_t& pos_mpx, int16_t limit_px, int32_t& velocity_px_per_sec,
                 uint32_t dt_ms) {
  const int32_t limit_mpx = static_cast<int32_t>(limit_px) * kSubpixelScale;
  const int32_t next = pos_mpx + velocity_px_per_sec * static_cast<int32_t>(dt_ms);
  if (next < 0 || next > limit_mpx) {
    velocity_px_per_sec = -velocity_px_per_sec;
  }
  pos_mpx = std::clamp(next, int32_t{0}, limit_mpx);
  const auto next_px = static_cast<int16_t>((pos_mpx + kSubpixelScale / 2) / kSubpixelScale);
  const bool moved = next_px != pixel;
  pixel = next_px;
  return moved;
}

void DrawPrimitive(Canvas& canvas, uint32_t id, const Primitive& primitive) {
  const Rect& bounds = primitive.bounds;
  const Color color = kPalette[primitive.color_index];
  const int16_t shorter_side = std::min(bounds.width, bounds.height);
  switch (primitive.shape) {
    case Shape::kRect:
      canvas.FillRect(id, bounds, color);
      break;
    case Shape::kRoundRect:
      canvas.RoundRect(id, bounds, shorter_side / 4, color);
      break;
    case Shape::kCircle:
      canvas.RoundRect(id, bounds, bounds.width / 2, color);
      break;
    case Shape::kLine: {
      const int inset = std::min(2, (shorter_side - 1) / 2);
      const Point from{static_cast<int16_t>(bounds.x + inset),
                       static_cast<int16_t>(bounds.Bottom() - 1 - inset)};
      const Point to{static_cast<int16_t>(bounds.Right() - 1 - inset),
                     static_cast<int16_t>(bounds.y + inset)};
      canvas.Line(id, from, to, inset == 2 ? 3 : 1, color);
      break;
    }
    case Shape::kCount:
      break;
  }
}

class HelloWorld final : public IExampleApp {
 public:
  const char* Name() const override { return "l1_hello_world"; }

  bool Init(const ExampleHostContext& host) override {
    if (host.caps.width <= 0 || host.caps.height <= 0) {
      return false;
    }
    width_ = host.caps.width;
    height_ = host.caps.height;
    rng_ = kSeed;
    respawn_ms_ = 0;
    for (std::size_t i = 0; i < primitives_.size(); ++i) {
      primitives_[i] = MakePrimitive(static_cast<Shape>(i % static_cast<unsigned>(Shape::kCount)));
    }
    needs_redraw_ = true;
    return true;
  }

  void Update(uint32_t dt_ms, uint32_t) override {
    const uint32_t clamped_dt = std::min(dt_ms, kMaxUpdateMs);
    if (clamped_dt == 0) {
      return;
    }
    for (auto& primitive : primitives_) {
      auto& bounds = primitive.bounds;
      const bool moved_x = AdvanceAxis(bounds.x, primitive.x_mpx,
                                       static_cast<int16_t>(width_ - bounds.width),
                                       primitive.vx_px_per_sec, clamped_dt);
      const bool moved_y = AdvanceAxis(bounds.y, primitive.y_mpx,
                                       static_cast<int16_t>(height_ - bounds.height),
                                       primitive.vy_px_per_sec, clamped_dt);
      needs_redraw_ |= moved_x || moved_y;
    }
    respawn_ms_ += clamped_dt;
    if (respawn_ms_ >= kRespawnMs) {
      respawn_ms_ %= kRespawnMs;
      auto& slot = primitives_[Random() % primitives_.size()];
      const auto shape = static_cast<Shape>(Random() % static_cast<unsigned>(Shape::kCount));
      const auto next = MakePrimitive(shape);
      const Rect& a = slot.bounds;
      const Rect& b = next.bounds;
      needs_redraw_ |= slot.shape != next.shape || slot.color_index != next.color_index ||
                       a.x != b.x || a.y != b.y || a.width != b.width || a.height != b.height;
      slot = next;
    }
  }

  void Render(Canvas& canvas) override {
    canvas.Clear(1, kBackground);
    for (std::size_t i = 0; i < primitives_.size(); ++i) {
      DrawPrimitive(canvas, static_cast<uint32_t>(10 + i), primitives_[i]);
    }
    DrawGreeting(canvas, width_, height_);
    needs_redraw_ = false;
  }

  bool NeedsRedraw() const override { return needs_redraw_; }

 private:
  uint32_t Random() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return rng_;
  }

  int32_t VelocityPxPerSec() {
    const uint32_t bits = Random();
    const int32_t speed = 45 + static_cast<int32_t>((bits >> 1) % 3) * 45;
    return (bits & 1) != 0 ? speed : -speed;
  }

  Primitive MakePrimitive(Shape shape) {
    int16_t width = std::min<int>(width_, 8 + Random() % 33);
    int16_t height = std::min<int>(height_, 8 + Random() % 25);
    if (shape == Shape::kCircle) {
      width = height = std::min(width, height);
    }
    const auto x = static_cast<int16_t>(Random() % (width_ - width + 1));
    const auto y = static_cast<int16_t>(Random() % (height_ - height + 1));
    return {{x, y, width, height},
            shape,
            Random() % kPalette.size(),
            static_cast<int32_t>(x) * kSubpixelScale,
            static_cast<int32_t>(y) * kSubpixelScale,
            VelocityPxPerSec(),
            VelocityPxPerSec()};
  }

  std::array<Primitive, 16> primitives_{};
  int16_t width_ = 0;
  int16_t height_ = 0;
  uint32_t rng_ = kSeed;
  uint32_t respawn_ms_ = 0;
  bool needs_redraw_ = false;
};

}

IExampleApp& GetExampleApp() {
  static HelloWorld app;
  return app;
}

}
