#include "common/example_app.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace mcui::examples {
namespace {

using render::Canvas;
using render::Color;
using render::Point;
using render::Rect;

constexpr uint32_t kStepMs = 40;
constexpr uint32_t kMaxUpdateMs = 240;
constexpr uint32_t kRespawnSteps = 9;
constexpr uint32_t kSeed = 0xC0FFEE45;
constexpr auto kBackground = Color::FromHex(0x131A24);
constexpr auto kText = Color::FromHex(0xEDF4FF);
constexpr std::array kPalette = {
    Color::FromHex(0xF4796B), Color::FromHex(0xF4BA61), Color::FromHex(0xECDD76),
    Color::FromHex(0x70D6AB), Color::FromHex(0x68B5ED), Color::FromHex(0xA58BF1),
};

enum class Shape : uint8_t { kRect, kRoundRect, kCircle, kLine, kCount };

struct Primitive {
  Rect bounds{};
  Shape shape = Shape::kRect;
  std::size_t color_index = 0;
  int dx = 0;
  int dy = 0;
};

bool AdvanceAxis(int16_t& position, int limit, int& velocity) {
  const int next = position + velocity;
  if (next < 0 || next > limit) {
    velocity = -velocity;
  }
  const int clamped = std::clamp(next, 0, limit);
  const bool moved = clamped != position;
  position = static_cast<int16_t>(clamped);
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
    elapsed_ms_ = 0;
    steps_ = 0;
    for (std::size_t i = 0; i < primitives_.size(); ++i) {
      primitives_[i] = MakePrimitive(static_cast<Shape>(i % static_cast<unsigned>(Shape::kCount)));
    }
    needs_redraw_ = true;
    return true;
  }

  void Update(uint32_t dt_ms, uint32_t) override {
    elapsed_ms_ += std::min(dt_ms, kMaxUpdateMs);
    while (elapsed_ms_ >= kStepMs) {
      elapsed_ms_ -= kStepMs;
      Step();
    }
  }

  void Render(Canvas& canvas) override {
    canvas.Clear(1, kBackground);
    for (std::size_t i = 0; i < primitives_.size(); ++i) {
      DrawPrimitive(canvas, static_cast<uint32_t>(10 + i), primitives_[i]);
    }
    canvas.Text(100, {7, 7}, "MCUI L1", 1, kText);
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

  int Velocity() {
    const uint32_t bits = Random();
    const int speed = 1 + static_cast<int>((bits >> 1) % 3);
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
    return {{x, y, width, height}, shape, Random() % kPalette.size(), Velocity(), Velocity()};
  }

  void Step() {
    for (auto& primitive : primitives_) {
      auto& bounds = primitive.bounds;
      const bool moved_x = AdvanceAxis(bounds.x, width_ - bounds.width, primitive.dx);
      const bool moved_y = AdvanceAxis(bounds.y, height_ - bounds.height, primitive.dy);
      needs_redraw_ |= moved_x || moved_y;
    }
    if (++steps_ == kRespawnSteps) {
      steps_ = 0;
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

  std::array<Primitive, 16> primitives_{};
  int16_t width_ = 0;
  int16_t height_ = 0;
  uint32_t rng_ = kSeed;
  uint32_t elapsed_ms_ = 0;
  uint32_t steps_ = 0;
  bool needs_redraw_ = false;
};

}

IExampleApp& GetExampleApp() {
  static HelloWorld app;
  return app;
}

}
