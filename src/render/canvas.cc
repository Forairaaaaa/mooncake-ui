#include "mooncake_ui/render/canvas.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>

#include "ttf_internal.h"

namespace mcui::render {
#if defined(MCUI_RENDER_VECTOR)
namespace detail {
bool HashStrokePattern(const StrokePattern& pattern, uint64_t& value);
}
#endif

namespace {

constexpr bool ValidBlend(BlendMode blend) {
#if defined(MCUI_RENDER_EFFECTS)
  return blend <= BlendMode::kSrcIn;
#else
  return blend <= BlendMode::kSrc;
#endif
}

SurfaceView SubSurfaceView(const SurfaceView& src, const Rect& rect) {
  const uint8_t* pixels = src.RowBytes(rect.y) + int32_t{rect.x} * BytesPerPixel(src.format);
  return {pixels, rect.width, rect.height, src.stride_bytes, src.format};
}

std::array<int32_t, 4> SliceEdges(int32_t origin, int32_t size, int32_t first, int32_t last) {
  if (size < first + last) {
    first = size * first / (first + last);
    last = size - first;
  }
  return {origin, origin + first, origin + size - last, origin + size};
}

auto CopyText(Point origin, const char* str, uint8_t scale, const BitmapFont* font) {
  decltype(DrawCmd{}.payload.text) text{
      .origin = origin, .scale = scale, .text_len = 0, .text = {}, .font = font};
  while (text.text_len < sizeof(text.text) && str[text.text_len] != '\0') {
    text.text[text.text_len] = str[text.text_len];
    ++text.text_len;
  }
  return text;
}

}

Canvas::Canvas(DisplayList& list, const Rect& viewport)
    : list_(list), viewport_(viewport), clip_(viewport) {}

void Canvas::SetLayer(uint8_t z_layer) { z_layer_ = z_layer; }
uint8_t Canvas::Layer() const { return z_layer_; }
void Canvas::SetClip(const Rect& clip) { clip_ = ClipBounds().Intersect(clip); }
void Canvas::ResetClip() { clip_ = ClipBounds(); }
Rect Canvas::Clip() const { return clip_; }

const Rect& Canvas::ClipBounds() const {
  return clip_depth_ == 0 ? viewport_ : clip_stack_[clip_depth_ - 1].bounds;
}

bool Canvas::PushClip(const Rect& clip) {
  if (clip_depth_ == kMaxClipStackDepth) {
    return false;
  }
  const Rect bounds = clip_.Intersect(clip);
  clip_stack_[clip_depth_++] = {bounds, clip_};
  clip_ = bounds;
  return true;
}

bool Canvas::PopClip() {
  if (clip_depth_ <= min_clip_depth_) {
    return false;
  }
  clip_ = clip_stack_[--clip_depth_].previous;
  return true;
}

ClipGuard Canvas::EnterClipScope(const Rect& clip) {
  ClipGuard guard{clip_depth_, min_clip_depth_, clip_, z_layer_};
  guard.active = PushClip(clip);
  if (guard.active) {
    guard.saved_transform_depth = transform_depth_;
    guard.saved_min_transform_depth = min_transform_depth_;
    guard.saved_transform = transform_;
    guard.saved_quality = quality_;
#if defined(MCUI_RENDER_VECTOR)
    guard.saved_alpha_mask = alpha_mask_;
    guard.saved_alpha_mask_origin = alpha_mask_origin_;
    guard.saved_alpha_mask_version = alpha_mask_version_;
#endif
    min_clip_depth_ = clip_depth_;
    min_transform_depth_ = transform_depth_;
  }
  return guard;
}

void Canvas::ExitClipScope(const ClipGuard& guard) {
  if (!guard.active) {
    return;
  }
  clip_depth_ = guard.saved_depth;
  min_clip_depth_ = guard.saved_min_depth;
  clip_ = guard.saved_clip;
  z_layer_ = guard.saved_layer;
  transform_depth_ = guard.saved_transform_depth;
  min_transform_depth_ = guard.saved_min_transform_depth;
  transform_ = guard.saved_transform;
  quality_ = guard.saved_quality;
#if defined(MCUI_RENDER_VECTOR)
  alpha_mask_ = guard.saved_alpha_mask;
  alpha_mask_origin_ = guard.saved_alpha_mask_origin;
  alpha_mask_version_ = guard.saved_alpha_mask_version;
#endif
}

bool Canvas::PushTransform(const Matrix2D& matrix) {
  if (transform_depth_ == kMaxTransformStackDepth) {
    return false;
  }
  const Matrix2D combined = Matrix2D::Multiply(transform_, matrix);
  if (!combined.IsFinite()) {
    return false;
  }
  transform_stack_[transform_depth_++] = transform_;
  transform_ = combined;
  return true;
}

bool Canvas::PopTransform() {
  if (transform_depth_ <= min_transform_depth_) {
    return false;
  }
  transform_ = transform_stack_[--transform_depth_];
  return true;
}

Matrix2D Canvas::Transform() const { return transform_; }
void Canvas::SetQuality(QualityHint quality) { quality_ = quality; }
QualityHint Canvas::Quality() const { return quality_; }

DrawCmd Canvas::MakeCommand(uint32_t id, CmdType type, const Rect& bounds, Color color,
                            const Rect& dirty_hint) const {
  return {.id = id,
          .z_layer = z_layer_,
          .type = type,
          .bounds = bounds,
          .clip = clip_,
          .dirty_hint = dirty_hint,
          .color = color};
}

Rect Canvas::GeometryBounds(int left, int top, int right, int bottom) const {
  constexpr int kMin = std::numeric_limits<int16_t>::min();
  constexpr int kMax = std::numeric_limits<int16_t>::max();
  if (left < kMin || top < kMin || right - left > kMax || bottom - top > kMax) {
    left = std::max<int>(left, viewport_.x);
    top = std::max<int>(top, viewport_.y);
    right = std::min(right, static_cast<int>(viewport_.x) + viewport_.width);
    bottom = std::min(bottom, static_cast<int>(viewport_.y) + viewport_.height);
  }
  if (left >= right || top >= bottom || left > kMax || top > kMax) {
    return {};
  }
  return {static_cast<int16_t>(left), static_cast<int16_t>(top), static_cast<int16_t>(right - left),
          static_cast<int16_t>(bottom - top)};
}

bool Canvas::Clear(uint32_t id, Color color) { return FillRect(id, viewport_, color); }

bool Canvas::FillRect(uint32_t id, const Rect& rect, Color color, const Rect& dirty_hint) {
  DrawCmd cmd = MakeCommand(id, CmdType::kFillRect, rect, color, dirty_hint);
  cmd.opaque = color.a == 255;
  return !rect.Empty() && list_.Push(cmd);
}

bool Canvas::RoundRect(uint32_t id, const Rect& rect, int16_t radius, Color fill_color,
                       int16_t border_width, Color border_color, const Rect& dirty_hint) {
  DrawCmd cmd = MakeCommand(id, CmdType::kRoundRect, rect, fill_color, dirty_hint);
  cmd.opaque = radius <= 0 && fill_color.a == 255 && (border_width <= 0 || border_color.a == 255);
  std::construct_at(&cmd.payload.round_rect,
                    decltype(cmd.payload.round_rect){radius, border_width, border_color});
  return !rect.Empty() && list_.Push(cmd);
}

bool Canvas::Line(uint32_t id, Point p0, Point p1, int16_t thickness, Color color,
                  const Rect& dirty_hint) {
  if (thickness <= 0) {
    return false;
  }
  const int leading_pad = (thickness + 1) / 2;
  const int trailing_pad = thickness / 2 + 1;
  const Rect bounds = GeometryBounds(std::min(p0.x, p1.x) - leading_pad,
                                     std::min(p0.y, p1.y) - leading_pad,
                                     std::max(p0.x, p1.x) + trailing_pad,
                                     std::max(p0.y, p1.y) + trailing_pad);
  DrawCmd cmd = MakeCommand(id, CmdType::kLine, bounds, color, dirty_hint);
  std::construct_at(&cmd.payload.line, decltype(cmd.payload.line){p0, p1, thickness});
  return !bounds.Empty() && list_.Push(cmd);
}

bool Canvas::Arc(uint32_t id, Point center, int16_t radius, int16_t thickness, int16_t start_deg_10,
                 int16_t end_deg_10, Color color, const Rect& dirty_hint) {
  if (radius < 0 || thickness <= 0) {
    return false;
  }
  const int leading_extent = radius + (thickness + 1) / 2;
  const int trailing_extent = radius + thickness / 2 + 1;
  const Rect bounds = GeometryBounds(center.x - leading_extent, center.y - leading_extent,
                                     center.x + trailing_extent, center.y + trailing_extent);
  DrawCmd cmd = MakeCommand(id, CmdType::kArc, bounds, color, dirty_hint);
  std::construct_at(&cmd.payload.arc,
                    decltype(cmd.payload.arc){center, radius, thickness, start_deg_10, end_deg_10});
  return !bounds.Empty() && list_.Push(cmd);
}

bool Canvas::Text(uint32_t id, Point origin, const char* str, uint8_t scale, Color color,
                  const Rect& dirty_hint) {
  if (str == nullptr || scale == 0) {
    return false;
  }
  const auto text = CopyText(origin, str, scale, nullptr);
  if (text.text_len == 0) {
    return false;
  }
  const Rect bounds = GeometryBounds(origin.x, origin.y, origin.x + (text.text_len * 6 - 1) * scale,
                                     origin.y + 7 * scale);
  DrawCmd cmd = MakeCommand(id, CmdType::kText, bounds, color, dirty_hint);
  std::construct_at(&cmd.payload.text, text);
  return !bounds.Empty() && list_.Push(cmd);
}

bool Canvas::Text(uint32_t id, Point origin, const char* str, const BitmapFont& font, Color color,
                  const Rect& dirty_hint) {
  if (str == nullptr) {
    return false;
  }
  const auto text = CopyText(origin, str, 1, &font);

  int pen_x = origin.x;
  const int baseline_y = origin.y + font.baseline;
  int left = std::numeric_limits<int>::max();
  int top = left;
  int right = std::numeric_limits<int>::min();
  int bottom = right;
  for (std::size_t cursor = 0; cursor < text.text_len;) {
    const auto placement =
        font.PlaceGlyph(DecodeUtf8Next(text.text, text.text_len, cursor), pen_x, baseline_y);
    if (placement.glyph != nullptr) {
      left = std::min(left, placement.x);
      top = std::min(top, placement.y);
      right = std::max(right, placement.x + placement.glyph->width);
      bottom = std::max(bottom, placement.y + placement.glyph->height);
    }
  }
  if (left >= right) {
    return false;
  }
  const Rect bounds = GeometryBounds(left, top, right, bottom);
  DrawCmd cmd = MakeCommand(id, CmdType::kText, bounds, color, dirty_hint);
  std::construct_at(&cmd.payload.text, text);
  return !bounds.Empty() && list_.Push(cmd);
}

#if defined(MCUI_RENDER_TTF)
bool Canvas::TextTtf(uint32_t id, Point origin, const char* utf8, const TtfFont& font,
                     float size_px, Color color, uint32_t content_version, BlendMode blend,
                     bool dither, const Rect& dirty_hint) {
  if (utf8 == nullptr || !font.Valid() || !std::isfinite(size_px) || size_px <= 0 ||
      !ValidBlend(blend)) {
    return false;
  }
  const auto length = std::strlen(utf8);
  if (length == 0) {
    return true;
  }
  const auto quantized =
      static_cast<uint16_t>(std::lround(std::clamp(size_px * 4.0f, 1.0f, 65535.0f)));
  detail::TtfGlyphRun run(font, utf8, length, quantized * 0.25f, origin);
  detail::TtfPlacement glyph;
  int left = std::numeric_limits<int>::max();
  int top = left;
  int right = std::numeric_limits<int>::min();
  int bottom = right;
  while (run.Next(glyph)) {
    if (glyph.width > 0 && glyph.height > 0) {
      left = std::min(left, glyph.x);
      top = std::min(top, glyph.y);
      right = std::max(right, glyph.x + glyph.width);
      bottom = std::max(bottom, glyph.y + glyph.height);
    }
  }
  if (left >= right || top >= bottom) {
    return true;
  }
  const Rect bounds = GeometryBounds(left, top, right, bottom);
  if (bounds.Empty()) {
    return true;
  }
  uint64_t hash = 14695981039346656037ull;
  for (std::size_t i = 0; i < length; ++i) {
    hash = (hash ^ static_cast<uint8_t>(utf8[i])) * 1099511628211ull;
  }
  DrawCmd cmd = MakeCommand(id, CmdType::kTtfText, bounds, color, dirty_hint);
  cmd.content_version = content_version;
  cmd.blend_mode = blend;
  cmd.dither = dither;
  std::construct_at(&cmd.payload.ttf_text,
                    decltype(cmd.payload.ttf_text){&font, utf8, length, hash, font.FontId(),
                                                   font.FontVersion(), origin, quantized});
  return list_.Push(cmd);
}
#endif

bool Canvas::Blit(uint32_t id, Point dst, const uint16_t* pixels, int16_t src_w, int16_t src_h,
                  int16_t src_stride, bool opaque, const Rect& dirty_hint) {
  if (pixels == nullptr || src_w <= 0 || src_h <= 0 || src_stride < src_w) {
    return false;
  }
  const Rect bounds{dst.x, dst.y, src_w, src_h};
  DrawCmd cmd = MakeCommand(id, CmdType::kBlit, bounds, {}, dirty_hint);
  cmd.opaque = opaque;
  std::construct_at(&cmd.payload.blit,
                    decltype(cmd.payload.blit){pixels, src_w, src_h, src_stride, dst});
  return list_.Push(cmd);
}

bool Canvas::AlphaMask(uint32_t id, Point dst, const uint8_t* mask_data, int16_t src_w,
                       int16_t src_h, int16_t src_stride_bytes, uint8_t bpp, Color color,
                       const Rect& dirty_hint) {
  if (mask_data == nullptr || src_w <= 0 || src_h <= 0 || (bpp != 1 && bpp != 4 && bpp != 8) ||
      src_stride_bytes < (src_w * bpp + 7) / 8) {
    return false;
  }
  const Rect bounds{dst.x, dst.y, src_w, src_h};
  DrawCmd cmd = MakeCommand(id, CmdType::kAlphaMask, bounds, color, dirty_hint);
  std::construct_at(
      &cmd.payload.alpha_mask,
      decltype(cmd.payload.alpha_mask){mask_data, src_w, src_h, src_stride_bytes, dst, bpp});
  return list_.Push(cmd);
}

bool Canvas::AlphaMask(uint32_t id, Point dst, const AlphaMaskAsset& asset, Color color,
                       const Rect& dirty_hint) {
  return asset.data != nullptr &&
         AlphaMask(id, dst, asset.data, asset.width, asset.height, asset.stride_bytes, asset.bpp,
                   color, dirty_hint);
}

bool Canvas::BlitSurface(uint32_t id, const SurfaceView& src, Point dst, uint32_t content_version,
                         BlendMode blend, bool dither, const Rect& dirty_hint) {
  const SampleMode sample =
      quality_ == QualityHint::kFast ? SampleMode::kNearest : SampleMode::kBilinear;
  return BlitTransform(id, src, Matrix2D::Translate(dst.x, dst.y), sample, content_version, blend,
                       255, dither, dirty_hint);
}

bool Canvas::BlitSubSurface(uint32_t id, const SurfaceView& src, const Rect& src_rect, Point dst,
                            uint32_t content_version, BlendMode blend, bool dither,
                            const Rect& dirty_hint) {
  return src.Valid() && Rect{0, 0, src.width, src.height}.Contains(src_rect) &&
         BlitSurface(id, SubSurfaceView(src, src_rect), dst, content_version, blend, dither,
                     dirty_hint);
}

bool Canvas::BlitNineSlice(uint32_t id_base, const SurfaceView& src, const Rect& src_rect,
                          const NineSliceInsets& insets, const Rect& dst_rect, SampleMode sample,
                          uint32_t content_version, BlendMode blend, uint8_t opacity, bool dither) {
  if (!src.Valid() || !Rect{0, 0, src.width, src.height}.Contains(src_rect) || dst_rect.Empty() ||
      insets.left < 0 || insets.top < 0 || insets.right < 0 || insets.bottom < 0 ||
      int32_t{insets.left} + insets.right > src_rect.width ||
      int32_t{insets.top} + insets.bottom > src_rect.height ||
      id_base > std::numeric_limits<uint32_t>::max() - 8 || !ValidBlend(blend) ||
      sample > SampleMode::kBilinear) {
    return false;
  }

  const auto src_x = SliceEdges(src_rect.x, src_rect.width, insets.left, insets.right);
  const auto src_y = SliceEdges(src_rect.y, src_rect.height, insets.top, insets.bottom);
  const auto dst_x = SliceEdges(dst_rect.x, dst_rect.width, insets.left, insets.right);
  const auto dst_y = SliceEdges(dst_rect.y, dst_rect.height, insets.top, insets.bottom);
  std::array<DrawCmd, 9> commands{};
  std::size_t visible_count = 0;
  for (uint32_t cell = 0; cell < commands.size(); ++cell) {
    const uint32_t col = cell % 3;
    const uint32_t row = cell / 3;
    const Rect cell_src{static_cast<int16_t>(src_x[col]), static_cast<int16_t>(src_y[row]),
                        static_cast<int16_t>(src_x[col + 1] - src_x[col]),
                        static_cast<int16_t>(src_y[row + 1] - src_y[row])};
    const int32_t width = dst_x[col + 1] - dst_x[col];
    const int32_t height = dst_y[row + 1] - dst_y[row];
    if (cell_src.Empty() || width == 0 || height == 0) {
      continue;
    }
    const Matrix2D cell_local{.a = static_cast<float>(width) / cell_src.width,
                              .d = static_cast<float>(height) / cell_src.height,
                              .tx = static_cast<float>(dst_x[col]),
                              .ty = static_cast<float>(dst_y[row])};
    const Matrix2D combined = Matrix2D::Multiply(transform_, cell_local);
    Matrix2D inverse;
    if (!combined.Invert(inverse)) {
      return false;
    }
    if (opacity == 0) {
      continue;
    }
    DrawCmd cmd = MakeCommand(id_base + cell, CmdType::kBlitSurface, {}, Color::FromHex(0xffffff),
                              {});
    cmd.content_version = content_version;
    cmd.blend_mode = blend;
    cmd.dither = dither;
    SetSurfaceGeometry(cmd, SubSurfaceView(src, cell_src), combined, sample, opacity,
                       EdgeMode::kClamp);
    if (!cmd.bounds.Intersect(Clip()).Empty()) {
      commands[visible_count++] = cmd;
    }
  }
  if (visible_count == 0) {
    return true;
  }
  if (list_.Data() == nullptr || visible_count > list_.Capacity() - list_.Count()) {
    return false;
  }
  for (std::size_t i = 0; i < visible_count; ++i) {
    if (list_.FindById(commands[i].id) != nullptr) {
      return false;
    }
  }
  list_.Append(commands.data(), visible_count);
  return true;
}

bool Canvas::BlitTransform(uint32_t id, const SurfaceView& src, const Matrix2D& local_transform,
                           SampleMode sample, uint32_t content_version, BlendMode blend,
                           uint8_t opacity, bool dither, const Rect& dirty_hint,
                           EdgeMode edge_mode) {
  DrawCmd cmd = MakeCommand(id, CmdType::kBlitSurface, {}, Color::FromHex(0xffffff), dirty_hint);
  cmd.content_version = content_version;
  cmd.blend_mode = blend;
  cmd.dither = dither;
  return PushSurfaceCommand(cmd, src, local_transform, sample, opacity, edge_mode);
}

bool Canvas::AlphaMaskTransform(uint32_t id, const SurfaceView& alpha8_src,
                                const Matrix2D& local_transform, Color color, SampleMode sample,
                                uint32_t content_version, BlendMode blend, bool dither,
                                const Rect& dirty_hint) {
  if (alpha8_src.format != PixelFormat::kAlpha8) {
    return false;
  }
  DrawCmd cmd = MakeCommand(id, CmdType::kBlitSurface, {}, color, dirty_hint);
  cmd.content_version = content_version;
  cmd.blend_mode = blend;
  cmd.dither = dither;
  return PushSurfaceCommand(cmd, alpha8_src, local_transform, sample, 255,
                            EdgeMode::kTransparent);
}

#if defined(MCUI_RENDER_EFFECTS)
bool Canvas::CustomPixelPass(uint32_t id, const Rect& rect, PixelPassFn fn, const void* user_data,
                            uint16_t read_radius, uint32_t content_version,
                            const Rect& dirty_hint) {
  if (fn == nullptr) {
    return false;
  }
  const Rect clip = ClipBounds().Intersect(clip_);
  if (rect.Empty() || clip.Empty()) {
    return true;
  }
  const Rect bounds = detail::AffineBounds(
      transform_, {static_cast<float>(rect.x), static_cast<float>(rect.y)},
      {static_cast<float>(rect.x + rect.width), static_cast<float>(rect.y + rect.height)},
      {static_cast<float>(clip.x), static_cast<float>(clip.y)},
      {static_cast<float>(clip.x + clip.width), static_cast<float>(clip.y + clip.height)});
  if (bounds.Empty()) {
    return true;
  }
  DrawCmd cmd = MakeCommand(id, CmdType::kCustomPass, bounds, {}, dirty_hint);
  cmd.content_version = content_version;
  cmd.payload.custom_pass = {fn, user_data, read_radius};
  return list_.Push(cmd);
}
#endif

#if defined(MCUI_RENDER_VECTOR)
namespace {

Rect VectorBounds(RectF bounds, const Matrix2D& matrix, float outset, Rect clip) {
  if (clip.Empty()) {
    return {};
  }
  const float x0 = bounds.left - outset;
  const float x1 = bounds.right + outset;
  const float y0 = bounds.top - outset;
  const float y1 = bounds.bottom + outset;
  const auto range = [](float factor, float min, float max) {
    return factor == 0 ? std::pair{0.0f, 0.0f} : std::minmax({factor * min, factor * max});
  };
  const auto axis = [&](float a, float b, float translation, int start, int end) {
    const auto [lo_x, hi_x] = range(a, x0, x1);
    const auto [lo_y, hi_y] = range(b, y0, y1);
    const float first = floorf(lo_x + lo_y + translation) - 1;
    const float last = ceilf(hi_x + hi_y + translation) + 1;
    if (std::isnan(first) || std::isnan(last)) {
      return std::pair{start, end};
    }
    const auto clamp = [&](float value) {
      return static_cast<int>(
          std::clamp(value, static_cast<float>(start), static_cast<float>(end)));
    };
    return std::pair{clamp(first), clamp(last)};
  };
  const auto [left, right] = axis(matrix.a, matrix.c, matrix.tx, clip.x, clip.x + clip.width);
  const auto [top, bottom] = axis(matrix.b, matrix.d, matrix.ty, clip.y, clip.y + clip.height);
  if (left >= right || top >= bottom || left > std::numeric_limits<int16_t>::max() ||
      top > std::numeric_limits<int16_t>::max()) {
    return {};
  }
  return {static_cast<int16_t>(left), static_cast<int16_t>(top), static_cast<int16_t>(right - left),
          static_cast<int16_t>(bottom - top)};
}

}

bool Canvas::SetAlphaMask(const SurfaceView& alpha8_mask, Point origin, uint32_t mask_version) {
  if (alpha8_mask.format != PixelFormat::kAlpha8 || !alpha8_mask.Valid()) {
    return false;
  }
  alpha_mask_ = alpha8_mask;
  alpha_mask_origin_ = origin;
  alpha_mask_version_ = mask_version;
  return true;
}

void Canvas::ClearAlphaMask() {
  alpha_mask_ = {};
  alpha_mask_origin_ = {};
  alpha_mask_version_ = 0;
}

bool Canvas::FillPath(uint32_t id, const PathView& path, const Paint& paint, FillRule fill_rule,
                      const Matrix2D& local_transform, uint32_t content_version, BlendMode blend,
                      uint8_t opacity, bool dither, const Rect& dirty_hint) {
  if (fill_rule > FillRule::kEvenOdd) {
    return false;
  }
  DrawCmd cmd = MakeCommand(id, CmdType::kFillPath, {}, {}, dirty_hint);
  cmd.content_version = content_version;
  cmd.blend_mode = blend;
  cmd.dither = dither;
  return PushPathCommand(cmd, path, paint, {}, fill_rule, local_transform, opacity);
}

bool Canvas::StrokePath(uint32_t id, const PathView& path, const Paint& paint,
                        const StrokeStyle& stroke, const Matrix2D& local_transform,
                        uint32_t content_version, BlendMode blend, uint8_t opacity, bool dither,
                        const Rect& dirty_hint) {
  if (!std::isfinite(stroke.width) || stroke.width <= 0 || !std::isfinite(stroke.miter_limit) ||
      stroke.miter_limit < 1 || stroke.cap > LineCap::kSquare || stroke.join > LineJoin::kBevel) {
    return false;
  }
  DrawCmd cmd = MakeCommand(id, CmdType::kStrokePath, {}, {}, dirty_hint);
  cmd.content_version = content_version;
  cmd.blend_mode = blend;
  cmd.dither = dither;
  return PushPathCommand(cmd, path, paint, stroke, FillRule::kNonZero, local_transform, opacity);
}

bool Canvas::PushPathCommand(DrawCmd cmd, const PathView& path, const Paint& paint,
                             const StrokeStyle& stroke, FillRule fill_rule,
                             const Matrix2D& local_transform, uint8_t opacity) {
  const Matrix2D transform = Matrix2D::Multiply(transform_, local_transform);
  uint64_t paint_hash = 0;
  if (!transform.IsFinite() || !path.Valid() || !HashVectorPaint(paint, paint_hash) ||
      !ValidBlend(cmd.blend_mode)) {
    return false;
  }
  if (stroke.pattern != nullptr) {
    if (!detail::HashStrokePattern(*stroke.pattern, paint_hash)) {
      return false;
    }
    if (stroke.pattern->trim_start == stroke.pattern->trim_end) {
      return true;
    }
  }
  Matrix2D inverse;
  bool skip_transparent = true;
#if defined(MCUI_RENDER_EFFECTS)
  skip_transparent = cmd.blend_mode != BlendMode::kDstIn && cmd.blend_mode != BlendMode::kSrcIn;
#endif
  if ((opacity == 0 && skip_transparent) || !transform.Invert(inverse)) {
    return true;
  }

  float outset = 0;
  if (cmd.type == CmdType::kStrokePath) {
    const float join_extent = stroke.join == LineJoin::kMiter ? stroke.miter_limit : 1.42f;
    const float cap_extent = stroke.cap == LineCap::kSquare ? 1.42f : 1.0f;
    outset = stroke.width * 0.5f * std::max(join_extent, cap_extent);
  }
  Rect clip = ClipBounds().Intersect(cmd.clip);
  if (alpha_mask_.data != nullptr) {
    clip = clip.Intersect(
        {alpha_mask_origin_.x, alpha_mask_origin_.y, alpha_mask_.width, alpha_mask_.height});
  }
  cmd.bounds = VectorBounds(path.ComputeBounds(), transform, outset, clip);
  if (cmd.bounds.Empty()) {
    return true;
  }
  std::construct_at(&cmd.payload.vector_path,
                    decltype(cmd.payload.vector_path){path, paint, stroke, transform, alpha_mask_,
                                                      alpha_mask_origin_, alpha_mask_version_,
                                                      paint_hash, fill_rule, opacity});
  return list_.Push(cmd);
}
#endif

bool Canvas::PushSurfaceCommand(DrawCmd cmd, const SurfaceView& src,
                                const Matrix2D& local_transform, SampleMode sample,
                                uint8_t opacity, EdgeMode edge_mode) {
#if defined(MCUI_RENDER_EFFECTS)
  if (!ValidBlend(cmd.blend_mode)) {
    return false;
  }
#endif
  if (!src.Valid()) {
    return false;
  }
  const Matrix2D combined =
      transform_.IsIdentity() ? local_transform : Matrix2D::Multiply(transform_, local_transform);
  Matrix2D inverse;
  if (!detail::IsIntegerTranslation(combined) && !combined.Invert(inverse)) {
    return false;
  }
  SetSurfaceGeometry(cmd, src, combined, sample, opacity, edge_mode);
  return list_.Push(cmd);
}

void Canvas::SetSurfaceGeometry(DrawCmd& cmd, const SurfaceView& src, const Matrix2D& combined,
                                SampleMode sample, uint8_t opacity, EdgeMode edge_mode) const {
  constexpr float kMin = std::numeric_limits<int16_t>::min();
  constexpr float kMax = std::numeric_limits<int16_t>::max();
  const bool translated = detail::IsIntegerTranslation(combined);
  if (translated && combined.tx >= kMin && combined.tx <= kMax && combined.ty >= kMin &&
      combined.ty <= kMax) {
    cmd.bounds = {static_cast<int16_t>(combined.tx), static_cast<int16_t>(combined.ty), src.width,
                  src.height};
  } else {
    const float padding =
        !translated && sample == SampleMode::kBilinear && edge_mode == EdgeMode::kTransparent
            ? 0.5f
            : 0.0f;
    cmd.bounds = detail::AffineBounds(
        combined, {-padding, -padding}, {src.width + padding, src.height + padding},
        {static_cast<float>(viewport_.x), static_cast<float>(viewport_.y)},
        {static_cast<float>(viewport_.x + viewport_.width),
         static_cast<float>(viewport_.y + viewport_.height)});
  }
  cmd.opaque = translated && opacity == 255 && BytesPerPixel(src.format) == 2;
  std::construct_at(&cmd.payload.blit_surface,
                    decltype(cmd.payload.blit_surface){src, combined, sample, opacity, edge_mode});
}
}
