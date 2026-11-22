#include "mooncake_ui/render/vector.h"

#if defined(MCUI_RENDER_VECTOR)

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

#include "mooncake_ui/render/canvas.h"

namespace mcui::render {
namespace {

constexpr float kKappa = 0.5522847498f;
constexpr std::size_t kMaxPathCount = std::numeric_limits<uint16_t>::max();

bool Finite(PointF p) { return std::isfinite(p.x) && std::isfinite(p.y); }

bool FinitePoints(const PointF* points, std::size_t count) {
  for (std::size_t i = 0; i < count; ++i) {
    if (!Finite(points[i])) {
      return false;
    }
  }
  return true;
}

int PointsUsed(PathVerb verb) {
  switch (verb) {
    case PathVerb::kMoveTo:
    case PathVerb::kLineTo:
      return 1;
    case PathVerb::kQuadTo:
      return 2;
    case PathVerb::kCubicTo:
      return 3;
    case PathVerb::kClose:
      return 0;
  }
  return -1;
}

class PaintHash {
 public:
  template <typename T>
  void Add(T value) {
    for (uint8_t byte : std::bit_cast<std::array<uint8_t, sizeof(T)>>(value)) {
      value_ = (value_ ^ byte) * 1099511628211ULL;
    }
  }

  void Add(PointF point) {
    Add(point.x);
    Add(point.y);
  }

  void Add(Color color) {
    Add(color.r);
    Add(color.g);
    Add(color.b);
    Add(color.a);
  }

  void Add(const Matrix2D& matrix) {
    Add(matrix.a);
    Add(matrix.b);
    Add(matrix.c);
    Add(matrix.d);
    Add(matrix.tx);
    Add(matrix.ty);
  }

  void Add(const SurfaceView& surface) {
    Add(reinterpret_cast<std::uintptr_t>(surface.data));
    Add(surface.width);
    Add(surface.height);
    Add(surface.stride_bytes);
    Add(surface.format);
  }

  uint64_t value() const { return value_; }

 private:
  uint64_t value_ = 14695981039346656037ULL;
};

template <typename Gradient>
bool HashGradient(const Gradient& gradient, PaintHash& hash) {
  if (gradient.stop_count < 2 || gradient.stop_count > Gradient::kMaxStops ||
      gradient.spread > SpreadMode::kReflect || !gradient.local_transform.IsFinite()) {
    return false;
  }
  hash.Add(gradient.stop_count);
  hash.Add(gradient.spread);
  hash.Add(gradient.local_transform);
  for (int i = 0; i < gradient.stop_count; ++i) {
    const auto& stop = gradient.stops[i];
    if (!std::isfinite(stop.offset)) {
      return false;
    }
    hash.Add(stop.offset);
    hash.Add(stop.color);
  }
  return true;
}

}

bool PathView::Valid() const {
  if (verb_count == 0 || verbs == nullptr || point_count == 0 || points == nullptr ||
      verbs[0] != PathVerb::kMoveTo) {
    return false;
  }
  std::size_t used = 0;
  for (std::size_t i = 0; i < verb_count; ++i) {
    const int count = PointsUsed(verbs[i]);
    if (count < 0 || used + count > point_count) {
      return false;
    }
    used += count;
  }
  return used == point_count && FinitePoints(points, used);
}

RectF PathView::ComputeBounds() const {
  if (Empty() || points == nullptr || point_count == 0) {
    return {};
  }
  RectF bounds{points[0].x, points[0].y, points[0].x, points[0].y};
  for (std::size_t i = 1; i < point_count; ++i) {
    const PointF point = points[i];
    bounds.left = std::min(bounds.left, point.x);
    bounds.top = std::min(bounds.top, point.y);
    bounds.right = std::max(bounds.right, point.x);
    bounds.bottom = std::max(bounds.bottom, point.y);
  }
  return bounds;
}

PathBuilder::PathBuilder(PathVerb* verbs, std::size_t verb_capacity, PointF* points,
                         std::size_t point_capacity)
    : verbs_(verbs),
      verb_capacity_(verbs ? std::min(verb_capacity, kMaxPathCount) : 0),
      points_(points),
      point_capacity_(points ? std::min(point_capacity, kMaxPathCount) : 0) {}

void PathBuilder::Clear() {
  verb_count_ = 0;
  point_count_ = 0;
  overflowed_ = false;
}

bool PathBuilder::Reserve(std::size_t verbs, std::size_t points) {
  if (verbs > verb_capacity_ - verb_count_ || points > point_capacity_ - point_count_) {
    overflowed_ = true;
    return false;
  }
  return true;
}

bool PathBuilder::Append(PathVerb verb, const PointF* points, std::size_t count) {
  return AppendGeometry(&verb, 1, points, count);
}

bool PathBuilder::AppendGeometry(const PathVerb* verbs, std::size_t verb_count,
                                 const PointF* points, std::size_t point_count) {
  if (!FinitePoints(points, point_count) || !Reserve(verb_count, point_count)) {
    return false;
  }
  if (point_count != 0) {
    std::copy_n(points, point_count, points_ + point_count_);
  }
  std::copy_n(verbs, verb_count, verbs_ + verb_count_);
  point_count_ += point_count;
  verb_count_ += verb_count;
  return true;
}

bool PathBuilder::CanContinue() const { return verb_count_ != 0; }

bool PathBuilder::MoveTo(float x, float y) {
  const PointF point{x, y};
  return Append(PathVerb::kMoveTo, &point, 1);
}

bool PathBuilder::LineTo(float x, float y) {
  const PointF point{x, y};
  return CanContinue() && Append(PathVerb::kLineTo, &point, 1);
}

bool PathBuilder::QuadTo(float cx, float cy, float x, float y) {
  const PointF points[] = {{cx, cy}, {x, y}};
  return CanContinue() && Append(PathVerb::kQuadTo, points, 2);
}

bool PathBuilder::CubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y) {
  const PointF points[] = {{c1x, c1y}, {c2x, c2y}, {x, y}};
  return CanContinue() && Append(PathVerb::kCubicTo, points, 3);
}

bool PathBuilder::Close() { return CanContinue() && Append(PathVerb::kClose, nullptr, 0); }

bool PathBuilder::AddRect(float x, float y, float w, float h) {
  if (!(w > 0 && h > 0)) {
    return false;
  }
  const PointF points[] = {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}};
  return AddPolygon(points, std::size(points));
}

bool PathBuilder::AddRoundRect(float x, float y, float w, float h, float rx, float ry) {
  if (!(w > 0 && h > 0) || !Finite({rx, ry}) || !Finite({w, h})) {
    return false;
  }
  rx = std::clamp(rx, 0.0f, w * 0.5f);
  ry = std::clamp(ry, 0.0f, h * 0.5f);
  if (rx == 0 || ry == 0) {
    return AddRect(x, y, w, h);
  }
  const float right = x + w;
  const float bottom = y + h;
  const float dx = rx * (1.0f - kKappa);
  const float dy = ry * (1.0f - kKappa);
  const PointF points[] = {
      {x + rx, y},          {right - rx, y},      {right - dx, y},      {right, y + dy},
      {right, y + ry},      {right, bottom - ry}, {right, bottom - dy}, {right - dx, bottom},
      {right - rx, bottom}, {x + rx, bottom},     {x + dx, bottom},     {x, bottom - dy},
      {x, bottom - ry},     {x, y + ry},          {x, y + dy},          {x + dx, y},
      {x + rx, y},
  };
  constexpr PathVerb verbs[] = {
      PathVerb::kMoveTo,  PathVerb::kLineTo, PathVerb::kCubicTo, PathVerb::kLineTo,
      PathVerb::kCubicTo, PathVerb::kLineTo, PathVerb::kCubicTo, PathVerb::kLineTo,
      PathVerb::kCubicTo, PathVerb::kClose,
  };
  return AppendGeometry(verbs, std::size(verbs), points, std::size(points));
}

bool PathBuilder::AddCircle(float cx, float cy, float r) { return AddEllipse(cx, cy, r, r); }

bool PathBuilder::AddEllipse(float cx, float cy, float rx, float ry) {
  if (!(rx > 0 && ry > 0) || !Finite({rx, ry})) {
    return false;
  }
  const float dx = rx * kKappa;
  const float dy = ry * kKappa;
  const PointF points[] = {
      {cx + rx, cy},      {cx + rx, cy + dy}, {cx + dx, cy + ry}, {cx, cy + ry},
      {cx - dx, cy + ry}, {cx - rx, cy + dy}, {cx - rx, cy},      {cx - rx, cy - dy},
      {cx - dx, cy - ry}, {cx, cy - ry},      {cx + dx, cy - ry}, {cx + rx, cy - dy},
      {cx + rx, cy},
  };
  constexpr PathVerb verbs[] = {
      PathVerb::kMoveTo,  PathVerb::kCubicTo, PathVerb::kCubicTo,
      PathVerb::kCubicTo, PathVerb::kCubicTo, PathVerb::kClose,
  };
  return AppendGeometry(verbs, std::size(verbs), points, std::size(points));
}

bool PathBuilder::AddPolygon(const PointF* pts, std::size_t count, bool close) {
  if (pts == nullptr || count < 2) {
    return false;
  }
  if (count > kMaxPathCount) {
    overflowed_ = true;
    return false;
  }
  if (!Reserve(count + close, count) || !FinitePoints(pts, count)) {
    return false;
  }
  std::memmove(points_ + point_count_, pts, count * sizeof(PointF));
  verbs_[verb_count_++] = PathVerb::kMoveTo;
  std::fill_n(verbs_ + verb_count_, count - 1, PathVerb::kLineTo);
  verb_count_ += count - 1;
  if (close) {
    verbs_[verb_count_++] = PathVerb::kClose;
  }
  point_count_ += count;
  return true;
}

PathView PathBuilder::View() const {
  return {verbs_, points_, static_cast<uint16_t>(verb_count_), static_cast<uint16_t>(point_count_)};
}

bool PathBuilder::Overflowed() const { return overflowed_; }
std::size_t PathBuilder::VerbCount() const { return verb_count_; }
std::size_t PathBuilder::PointCount() const { return point_count_; }

bool Canvas::HashVectorPaint(const Paint& paint, uint64_t& value) {
  PaintHash hash;
  hash.Add(paint.type);
  hash.Add(paint.color);
  switch (paint.type) {
    case PaintType::kSolid:
      break;
    case PaintType::kLinearGradient: {
      const auto* linear = paint.shader.linear;
      if (linear == nullptr || !Finite(linear->p0) || !Finite(linear->p1) ||
          !HashGradient(*linear, hash)) {
        return false;
      }
      hash.Add(linear->p0);
      hash.Add(linear->p1);
      break;
    }
    case PaintType::kRadialGradient: {
      const auto* radial = paint.shader.radial;
      if (radial == nullptr || !Finite(radial->center) || !std::isfinite(radial->radius) ||
          radial->radius < 0 || !HashGradient(*radial, hash)) {
        return false;
      }
      hash.Add(radial->center);
      hash.Add(radial->radius);
      break;
    }
    case PaintType::kPattern: {
      const auto* pattern = paint.shader.pattern;
      if (pattern == nullptr || !pattern->surface.Valid() || !pattern->local_transform.IsFinite() ||
          pattern->tile_x > TileMode::kMirror || pattern->tile_y > TileMode::kMirror ||
          pattern->sample_mode > SampleMode::kBilinear) {
        return false;
      }
      hash.Add(pattern->surface);
      hash.Add(pattern->local_transform);
      hash.Add(pattern->tile_x);
      hash.Add(pattern->tile_y);
      hash.Add(pattern->sample_mode);
      break;
    }
    default:
      return false;
  }
  value = hash.value();
  return true;
}

}

#endif
