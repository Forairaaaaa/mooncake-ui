// Thanks to Raphael Salaja for the interactive "Opening an App" reference.
// https://www.raphaelsalaja.com/work/apple#opening-an-app
// Motion and continuous corners adapted from @web-kits/springboard (MIT, see NOTICE).
// For card deformation on ESP32-P4 hardware, see https://github.com/m5stack/M5Tab5-UserDemo

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <utility>

#include "common/example_app.h"
#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace mcui::examples {
namespace {

using core::InputEventType;
using core::KeyCode;
using core::SpringState;
using render::Canvas;
using render::Color;
using render::Point;
using render::PointF;
using render::SampleMode;
using render::Surface;
using render::SurfaceView;

constexpr std::array kColors{Color::FromHex(0x60a5fa), Color::FromHex(0x53b881),
                             Color::FromHex(0xdb8e31), Color::FromHex(0xdd78a0),
                             Color::FromHex(0x9490f7), Color::FromHex(0xe5767b)};
constexpr int kDockStart = 16;
constexpr int kIconCount = 20;
constexpr int kNone = -1;
constexpr float kIconRadius = 0.26f;

float Smooth(float t) {
  t = std::clamp(t, 0.f, 1.f);
  return t * t * (3 - 2 * t);
}

struct Icon {
  float x, y, side;
};

struct Home {
  float width, height, radius, scale, first_y, step_y, dock_y;

  bool Layout(const render::DisplayCaps& caps) {
    width = caps.width;
    height = caps.height;
    if (width <= 0 || height <= 0) return false;
    scale = std::min(width / 402, height / 520);
    first_y = std::min(122.33f * scale, height * 0.14f);
    step_y = std::min(100.2f * scale, height * 0.17f);
    dock_y = height - 68.67f * scale;
    radius = 0;
    if (caps.mask) {
      // Invert the rounded viewport's first pixel-center scanline.
      const float inset = caps.mask->RowSpan(0).x_min;
      radius = std::min(std::ceil(inset + 0.5f + std::sqrt(inset)), std::min(width, height) / 2);
      const auto span = caps.mask->RowSpan(static_cast<int16_t>(dock_y + 32 * scale));
      scale = std::min(scale, (span.x_max - span.x_min) / 346.0f);
    }
    return scale * 64 >= 2;
  }

  Icon At(int index, float zoom = 1) const {
    const bool dock = index >= kDockStart;
    const float dx = (index % 4 - 1.5f) * (dock ? 94 : 92.55f) + (dock ? 3 : 0);
    const float y = dock ? dock_y : first_y + (index / 4) * step_y;
    return {width / 2 + dx * scale * zoom, std::lerp(height / 2, y, zoom), 64 * scale * zoom};
  }

  int Hit(Point pos, float zoom) const {
    for (int i = 0; i < kIconCount; ++i) {
      const Icon icon = At(i, zoom);
      const float inner = (0.5f - kIconRadius) * icon.side;
      const float dx = std::max(0.f, std::abs(pos.x + 0.5f - icon.x) - inner);
      const float dy = std::max(0.f, std::abs(pos.y + 0.5f - icon.y) - inner);
      const float radius = kIconRadius * icon.side;
      if (dx * dx + dy * dy <= radius * radius) return i;
    }
    return kNone;
  }
};

// A continuous corner runs further along each straight edge than a circular arc.
PointF Corner(float t, float radius, float width, float height) {
  if (radius <= 0) return {};
  const float across = std::min(1.528665f, width / (2 * radius));
  const float down = std::min(1.528665f, height / (2 * radius));
  const auto cubic = [](float t, float a, float b, float c, float d) {
    const float u = 1 - t;
    return u * u * (u * a + 3 * t * b) + t * t * (3 * u * c + t * d);
  };
  if (t >= 1 && t <= 2) {
    const auto middle = [&](float s) {
      return radius * cubic(s, 0.631494f, 0.372824f, 0.16906f, 0.0749114f);
    };
    return {middle(t - 1), middle(2 - t)};
  }
  const float reach = t < 1 ? across : down;
  const float u = t < 1 ? t : 3 - t;
  const float a = radius * cubic(u, reach, 0.96f + 0.24305f * (reach - 1),
                                 0.82f + 0.091566f * (reach - 1), 0.631494f);
  const float b = radius * 0.0749114f * u * u * u;
  return t < 1 ? PointF{a, b} : PointF{b, a};
}

// Blur two small silhouettes once per radius, independent of viewport size and icon count.
template <int Width, int Height>
class SoftMask {
 public:
  static constexpr int kPad = 18;
  static constexpr int kWidth = Width + 2 * kPad;
  static constexpr int kHeight = Height + 2 * kPad;
  using Plane = std::array<uint8_t, kWidth * kHeight>;

  void Init(float radius) {
    for (int y = 0; y < Height; ++y) {
      const float depth = std::min(y, Height - y - 1) + 0.5f;
      float lo = 0, hi = 3;
      for (int i = 0; i < 14; ++i) {
        const float mid = (lo + hi) / 2;
        if (Corner(mid, radius, Width, Height).y < depth)
          lo = mid;
        else
          hi = mid;
      }
      const float inset = Corner(hi, radius, Width, Height).x;
      for (int x = 0; x < Width; ++x) {
        const float edge = std::min(x + 1, Width - x) - inset;
        source_[(y + kPad) * kWidth + x + kPad] = std::round(255 * std::clamp(edge, 0.f, 1.f));
      }
    }
  }

  void Focus(float depth, render::EffectsScratch scratch) {
    const int level = std::lround(depth * 16 * 32);
    if (level == level_) return;
    level_ = level;
    const int radius = level / 32;
    const int fraction = level % 32;
    const auto& a = Filter(radius, scratch);
    const auto& b = Filter(radius + 1, scratch);
    for (std::size_t i = 0; i < pixels_.size(); ++i) {
      pixels_[i] = (a[i] * (32 - fraction) + b[i] * fraction + 16) / 32;
    }
  }

  void Draw(Canvas& canvas, uint32_t id, float x, float y, float scale, Color color) const {
    const auto mask = SurfaceView::FromAlpha8(pixels_.data(), kWidth, kHeight, kWidth);
    canvas.AlphaMaskTransform(
        id, mask,
        {.a = scale, .d = scale, .tx = x - scale * kWidth / 2, .ty = y - scale * kHeight / 2},
        color, SampleMode::kBilinear, level_ + 1);
  }

 private:
  const Plane& Filter(int radius, render::EffectsScratch scratch) {
    if (radius == 0) return source_;
    const int slot = radius % 2;
    auto& plane = filtered_[slot];
    if (radii_[slot] != radius) {
      plane = source_;
      auto surface = Surface::FromAlpha8(plane.data(), kWidth, kHeight, kWidth);
      if (render::FilterStackBlur(surface, radius, scratch) != render::RenderStatus::kOk)
        return source_;
      radii_[slot] = radius;
    }
    return plane;
  }

  Plane source_{}, pixels_{};
  std::array<Plane, 2> filtered_{};
  std::array<int, 2> radii_{};
  int level_ = -1;
};

// Exact critically damped step. A reversal carries both position and velocity across frames.
void Advance(SpringState& spring, float dt, float response) {
  if (!spring.active || dt <= 0) return;
  const float omega = 2 * std::numbers::pi_v<float> / response;
  const float decay = std::exp(-omega * dt);
  const float offset = spring.value - spring.target;
  const float shift = (spring.velocity + omega * offset) * dt;
  spring.value = spring.target + (offset + shift) * decay;
  spring.velocity = (spring.velocity - omega * shift) * decay;
  if (std::abs(spring.value - spring.target) < 0.0001f && std::abs(spring.velocity) < 0.002f)
    spring.SnapTo(spring.target);
}

struct Motion {
  SpringState layout, radius;
  std::array<SpringState, 3> rows{};
  float reset_after = 0;

  void Snap(bool open, const Home& home) {
    layout.SnapTo(open);
    for (auto& row : rows) row.SnapTo(open);
    radius.SnapTo(open ? home.radius / home.width : kIconRadius);
    reset_after = 0;
  }

  void Target(bool open, const Home& home) {
    layout.SetTarget(open);
    for (auto& row : rows) row.SetTarget(open);
    // Two taps before the next frame can cancel without ever leaving the endpoint.
    if (!layout.active) {
      reset_after = 0;
      radius.SetTarget(open ? home.radius / home.width : kIconRadius);
      return;
    }
    radius.SetTarget(0.5f * std::min(1.f, home.height / home.width));
    reset_after = open ? 0.010f : 0.120f;
  }

  bool Moving() const {
    return layout.active || reset_after > 0 || radius.active ||
           std::any_of(rows.begin(), rows.end(), [](const auto& row) { return row.active; });
  }

  void Step(float dt, const Home& home, Icon icon) {
    const bool open = layout.target > 0;
    const float response = open ? 0.24f : 0.336f;
    Advance(layout, dt, response);
    const float dy = icon.y / home.height - 0.5f;
    const float spread = (open ? 1 : -1) * (dy < 0 ? 0.75f * dy : dy);
    Advance(rows[0], dt, response * (1 - spread));
    Advance(rows[1], dt, response * (1 + (std::sqrt(2.f) - 1) * (dy < 0 ? -spread : spread)));
    Advance(rows[2], dt, response * (1 + spread));

    // Split the step at the corner retarget, even on a slow frame.
    if (reset_after > 0) {
      const float lead = std::min(dt, reset_after);
      Advance(radius, lead, response);
      reset_after -= lead;
      dt -= lead;
      if (reset_after == 0) radius.SetTarget(open ? home.radius / home.width : kIconRadius);
    }
    Advance(radius, dt, response);
  }
};

struct Row {
  float x, y, width;
};

struct Grid {
  std::array<Row, 3> rows;
  float layer_height;

  Grid(const Home& home, Icon icon, const Motion& motion) {
    const float p = motion.layout.value;
    const float start = icon.side / home.width;
    const float scale = std::lerp(start, 1.f, p);
    layer_height = std::lerp(home.width, home.height, p);
    const float cx = std::lerp(icon.x, home.width / 2, p);
    const float cy = std::lerp(icon.y, home.height / 2, p);
    // Each row is affine in x. Its two edges encode all three control points.
    const float grid = std::lerp(start / 0.4f, 1.f, p);
    const float offset = (home.width + icon.side) / 2 - icon.x;
    const float mid = std::lerp(0.4f, 1.f, motion.rows[1].value);
    const float center = cx + offset * (0.4f * (grid - scale) + scale * (mid - 1));
    for (int i = 0; i < 3; ++i) {
      const float extent = std::lerp(0.4f, 1.f, motion.rows[i].value);
      const float width = home.width * grid * extent;
      rows[i] = {center + offset * grid * (extent - mid) - width / 2,
                 cy + (i - 1) * layer_height * grid * extent / 2, width};
    }
  }

  Row At(float t) const {
    // Uniform cubic B-spline with reflected endpoints.
    const float z = 2 * std::min(t, 1 - t);
    const float weight = z * (1 - z * z / 3);
    const auto sample = [&](float Row::* field) {
      const float a = rows[0].*field, b = rows[1].*field, c = rows[2].*field;
      return std::lerp(a, c, t) + weight * (b - (a + c) / 2);
    };
    return {sample(&Row::x), sample(&Row::y), sample(&Row::width)};
  }
};

constexpr int kCornerSteps = 15;
constexpr int kBands = 2 * kCornerSteps + 18;
constexpr auto kIndices = [] {
  std::array<uint16_t, kBands * 18 + 12> indices{};
  int next = 0;
  for (int row = 0; row < kBands; ++row) {
    for (int col = 0; col < 3; ++col) {
      const int i = row * 4 + col;
      for (int v : {i, i + 1, i + 4, i + 4, i + 1, i + 5}) indices[next++] = v;
    }
  }
  // Close the feather across the horizontal edges between the two corner arcs.
  for (int i : {0, kBands * 4}) {
    for (int v : {0, 1, 2, 0, 2, 3}) indices[next++] = i + v;
  }
  return indices;
}();

class Card {
 public:
  void InvalidateBounds() { edges_ = {}; }

  bool Prepare(Color color) {
    InvalidateBounds();
    // Only the footer needs texels. Clamped sampling extends its solid top row over the page.
    render::StaticDisplayList<3> list;
    Canvas canvas(list.List(), {0, 0, kWidth, kHeight});
    for (int i = 0; i < 3; ++i) {
      const render::Rect bar{32, static_cast<int16_t>(39 + i * 22),
                             static_cast<int16_t>(i == 1 ? 118 : 192), 10};
      canvas.RoundRect(i + 1, bar, 5, Color::FromHex(0xffffff, 128));
    }
    render::SoftwareRasterizer rasterizer;
    const auto surface = Surface::FromArgb8888(pixels_.data(), kWidth, kHeight, kWidth);
    ++version_;
    return render::RenderToSurface(rasterizer, surface, list.List(), color) ==
           render::RenderStatus::kOk;
  }

  void Draw(Canvas& canvas, const Home& home, float zoom) {
    const float p = motion.layout.value;
    const float dock = Smooth(p / 0.22f);
    const Icon icon = home.At(index, std::lerp(zoom, 1.f, dock));
    const Grid grid(home, icon, motion);
    const float width = home.width;
    const float height = grid.layer_height;
    const float radius = std::clamp(motion.radius.value * width, 0.f, std::min(width, height) / 2);
    const float short_side = std::min(width, home.height);
    const float coverage = Smooth((p - 0.89f) / 0.11f);
    const bool phone = home.width == 402 && home.height == 874 && home.radius == 62;
    const float mask = phone ? 0.f : coverage;
    const float reach = std::lerp(std::min(1.528665f * radius, height / 2), radius, mask);
    const float crop = std::max(0.4f * short_side, (home.height - width) / 2) * (1 - p);
    for (int i = 0; i <= kBands; ++i) {
      const int end = std::min(i, kBands - i);
      float inset = 0;
      float layer_y = 0;
      if (end < kCornerSteps) {
        const float t = static_cast<float>(end) / kCornerSteps;
        const PointF corner = Corner(3 * t, radius, width, height);
        const float angle = t * std::numbers::pi_v<float> / 2;
        // Only the phone preset keeps the continuous curve all the way to the display edge.
        inset = std::lerp(corner.x, radius * (1 - std::sin(angle)), mask);
        layer_y = std::lerp(corner.y, radius * (1 - std::cos(angle)), mask);
        if (i > kBands / 2) layer_y = height - layer_y;
      } else {
        const float t = (i - kCornerSteps) / static_cast<float>(kBands - 2 * kCornerSteps);
        layer_y = std::lerp(reach, height - reach, t);
      }
      const Row row = grid.At(layer_y / height);
      const float x = inset / width * row.width;
      const float v = kHeight - kWidth * ((height - layer_y + crop) / short_side);
      const float u = kWidth * inset / width;
      edges_[i] = {row.x + x, row.y, row.width - 2 * x};
      vertices_[4 * i + 1] = {row.x + x, row.y, 1, u, v};
      vertices_[4 * i + 2] = {row.x + row.width - x, row.y, 1, kWidth - u, v};
    }
    Feather(coverage);
    const auto src = SurfaceView::FromArgb8888(pixels_.data(), kWidth, kHeight, kWidth);
    canvas.BlitMesh(32 + index, src,
                    {vertices_.data(), kIndices.data(), kVertexCount, kIndices.size()},
                    SampleMode::kBilinear, version_);
  }

  bool Contains(Point pos) const {
    const float x = pos.x + 0.5f, y = pos.y + 0.5f;
    if (y < edges_.front().y || y >= edges_.back().y) return false;
    for (int i = 1; i <= kBands; ++i) {
      const Row a = edges_[i - 1], b = edges_[i];
      if (b.y <= y) continue;
      const float t = (y - a.y) / (b.y - a.y);
      const float left = std::lerp(a.x, b.x, t);
      return x >= left && x < left + std::lerp(a.width, b.width, t);
    }
    return false;
  }

  int index = kNone;
  Motion motion{};

 private:
  void Feather(float mask) {
    for (int i = 0; i <= kBands; ++i) {
      const Row a = edges_[std::max(i - 1, 0)], b = edges_[std::min(i + 1, kBands)];
      for (int side = 0; side < 2; ++side) {
        auto& inner = vertices_[4 * i + 1 + side];
        auto& outer = vertices_[4 * i + 3 * side];
        outer = inner;
        outer.color.a = 0;
        const float dx = b.x - a.x + side * (b.width - a.width);
        const float dy = b.y - a.y;
        const float length = std::max(0.001f, std::hypot(dx, dy));
        const float sign = side == 0 ? -1.f : 1.f;
        const float nx = sign * dy / length, ny = -sign * dx / length;
        outer.x += (0.6f + mask) * nx;
        outer.y += (0.6f + mask) * ny;
        inner.x -= (0.6f - mask) * nx;
        inner.y -= (0.6f - mask) * ny;
      }
    }
  }

  static constexpr int kVertexCount = 4 * (kBands + 1);
  static constexpr int kWidth = 256;
  static constexpr int kHeight = 128;
  std::array<uint32_t, kWidth * kHeight> pixels_{};
  std::array<render::MeshVertex, kVertexCount> vertices_{};
  std::array<Row, kBands + 1> edges_{};
  uint32_t version_ = 0;
};

class Desktop {
 public:
  void Init() {
    icons_.Init(kIconRadius * 64);
    dock_.Init(40);
    scale_.SnapTo(0);
    focus_.SnapTo(0);
  }

  void Target(bool open, bool instant) {
    if (instant) {
      scale_.SnapTo(open);
      focus_.SnapTo(open);
    } else {
      scale_.SetTarget(open);
      focus_.SetTarget(open);
    }
  }

  bool Step(uint32_t dt_ms) {
    if (!scale_.active && !focus_.active) return false;
    constexpr float omega = 2 * std::numbers::pi_v<float> / 0.7f;
    scale_.Step(dt_ms, {omega * omega, 1.76f * omega, 0.002f});
    Advance(focus_, dt_ms * 0.001f, focus_.target > 0 ? 0.34f : 0.4f);
    return true;
  }

  float Zoom() const { return 1 - 0.12f * scale_.value; }

  void Draw(Canvas& canvas, const Home& home, uint32_t hidden) {
    const float depth = Smooth(focus_.value);
    const render::EffectsScratch scratch{scratch_.data(), scratch_.size()};
    dock_.Focus(depth, scratch);
    icons_.Focus(depth, scratch);
    const float zoom = Zoom();
    const float scale = home.scale * zoom;
    canvas.Clear(1, Color::FromHex(0xffffff));
    dock_.Draw(canvas, 2, home.width / 2, home.At(kDockStart, zoom).y, scale,
               Color::FromHex(0xf0f0f0));
    for (int i = 0; i < kIconCount; ++i) {
      if (hidden & (1u << i)) continue;
      const auto icon = home.At(i, zoom);
      Color color = kColors[i % kColors.size()];
      color.a = std::round(255 - 36 * depth);
      icons_.Draw(canvas, 3 + i, icon.x, icon.y, scale, color);
    }
  }

 private:
  SpringState scale_{}, focus_{};
  SoftMask<64, 64> icons_;
  SoftMask<378, 96> dock_;
  SoftMask<378, 96>::Plane scratch_{};
};

class AppOpening final : public IExampleApp {
 public:
  const char* Name() const override { return "l1_app_opening"; }

  bool Init(const ExampleHostContext& host) override {
    count_ = 0;
    reduced_ = false;
    desktop_.Init();
    return Resize(host);
  }

  bool Resize(const ExampleHostContext& host) override {
    Home next{};
    if (!next.Layout(host.caps)) return false;
    home_ = next;
    for (int i = 0; i < count_; ++i) {
      stack_[i]->InvalidateBounds();
      auto& motion = stack_[i]->motion;
      if (!motion.Moving())
        motion.Snap(motion.layout.target > 0, home_);
      else if (motion.reset_after == 0 && motion.layout.target > 0)
        motion.radius.SetTarget(home_.radius / home_.width);
    }
    pressed_ = kNone;
    redraw_ = true;
    return true;
  }

  void OnInput(const core::InputEvent& event) override {
    if (event.key == KeyCode::kUser0) {
      reduced_ = event.type == InputEventType::kKeyDown;
      if (reduced_) Settle();
    } else if (event.key == KeyCode::kUser1) {
      pressed_ = kNone;
    } else if (event.type == InputEventType::kKeyDown) {
      pressed_ = kNone;
      if (event.key == KeyCode::kSelect)
        Toggle(count_ ? stack_[count_ - 1]->index : kDockStart + 1);
      if (event.key == KeyCode::kBack && Open()) Toggle(stack_[count_ - 1]->index);
    } else if (event.type == InputEventType::kPointerDown) {
      down_ = event.pos;
      pressed_ = Hit(down_);
    } else if (pressed_ != kNone && (event.type == InputEventType::kPointerMove ||
                                     event.type == InputEventType::kPointerUp)) {
      const float slop = std::max(5.f, home_.scale * 16);
      if (std::abs(event.pos.x - down_.x) > slop || std::abs(event.pos.y - down_.y) > slop) {
        pressed_ = kNone;
      } else if (event.type == InputEventType::kPointerUp) {
        Toggle(std::exchange(pressed_, kNone));
      }
    }
  }

  void Update(uint32_t dt_ms, uint32_t) override {
    redraw_ |= desktop_.Step(dt_ms);
    for (int i = count_ - 1; i >= 0; --i) {
      Card& card = *stack_[i];
      auto& motion = card.motion;
      if (motion.Moving()) {
        motion.Step(dt_ms * 0.001f, home_, home_.At(card.index));
        redraw_ = true;
      }
      if (!motion.Moving() && motion.layout.target == 0) {
        std::rotate(stack_.begin() + i, stack_.begin() + i + 1, stack_.begin() + count_);
        --count_;
      }
    }
  }

  bool NeedsRedraw() const override { return redraw_; }

  void Render(Canvas& canvas) override {
    uint32_t hidden = 0;
    for (int i = 0; i < count_; ++i) hidden |= 1u << stack_[i]->index;
    int first = 0;
    if (Open() && !stack_[count_ - 1]->motion.Moving()) {
      first = count_ - 1;
      canvas.Clear(1, kColors[stack_[first]->index % kColors.size()]);
    } else {
      desktop_.Draw(canvas, home_, hidden);
    }
    for (int i = first; i < count_; ++i) stack_[i]->Draw(canvas, home_, desktop_.Zoom());
    redraw_ = false;
  }

 private:
  bool Open() const { return count_ && stack_[count_ - 1]->motion.layout.target > 0; }

  int Hit(Point pos) const {
    for (int i = count_ - 1; i >= 0; --i) {
      if (stack_[i]->Contains(pos)) return stack_[i]->index;
    }
    const int icon = home_.Hit(pos, desktop_.Zoom());
    if (icon != kNone) return icon;
    if (count_ && (Open() || stack_[count_ - 1]->motion.layout.value > 0.02f))
      return stack_[count_ - 1]->index;
    return kNone;
  }

  void Settle() {
    if (Open()) {
      std::swap(stack_[0], stack_[count_ - 1]);
      count_ = 1;
      stack_[0]->motion.Snap(true, home_);
    } else {
      count_ = 0;
    }
    desktop_.Target(Open(), true);
    pressed_ = kNone;
    redraw_ = true;
  }

  void Toggle(int icon) {
    if (Open() && stack_[count_ - 1]->index == icon) {
      stack_[count_ - 1]->motion.Target(false, home_);
    } else {
      int slot = 0;
      while (slot < count_ && stack_[slot]->index != icon) ++slot;
      if (slot == count_) {
        if (count_ == kCapacity) {
          slot = 0;
          for (int i = 1; i < count_ - 1; ++i) {
            if (stack_[i]->motion.layout.value < stack_[slot]->motion.layout.value) slot = i;
          }
        }
        Card& card = *stack_[slot];
        if (!card.Prepare(kColors[icon % kColors.size()])) return;
        card.index = icon;
        card.motion.Snap(false, home_);
      }
      if (Open()) stack_[count_ - 1]->motion.Target(false, home_);
      if (slot == count_) ++count_;
      std::rotate(stack_.begin() + slot, stack_.begin() + slot + 1, stack_.begin() + count_);
      stack_[count_ - 1]->motion.Target(true, home_);
    }
    if (reduced_)
      Settle();
    else
      desktop_.Target(Open(), false);
    redraw_ = true;
  }

  static constexpr int kCapacity = 4;
  Home home_{};
  Desktop desktop_{};
  std::array<Card, kCapacity> cards_{};
  std::array<Card*, kCapacity> stack_{&cards_[0], &cards_[1], &cards_[2], &cards_[3]};
  int count_ = 0;
  Point down_{};
  int pressed_ = kNone;
  bool reduced_ = false;
  bool redraw_ = true;
};

}  // namespace

IExampleApp& MCUI_EXAMPLE_ENTRY_FN() {
  static AppOpening app;
  return app;
}

}  // namespace mcui::examples
