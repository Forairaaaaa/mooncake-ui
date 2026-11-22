#include "mooncake_ui/render/canvas.h"

#include <algorithm>
#include <limits>
#include <memory>

namespace mcui::render {
namespace {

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

bool Canvas::BlitTransform(uint32_t id, const SurfaceView& src, const Matrix2D& local_transform,
                           SampleMode sample, uint32_t content_version, BlendMode blend,
                           uint8_t opacity, bool dither, const Rect& dirty_hint) {
  DrawCmd cmd = MakeCommand(id, CmdType::kBlitSurface, {}, Color::FromHex(0xffffff), dirty_hint);
  cmd.content_version = content_version;
  cmd.blend_mode = blend;
  cmd.dither = dither;
  return PushSurfaceCommand(cmd, src, local_transform, sample, opacity);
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
  return PushSurfaceCommand(cmd, alpha8_src, local_transform, sample, 255);
}

bool Canvas::PushSurfaceCommand(DrawCmd cmd, const SurfaceView& src,
                                const Matrix2D& local_transform, SampleMode sample,
                                uint8_t opacity) {
  if (!src.Valid()) {
    return false;
  }
  const Matrix2D combined =
      transform_.IsIdentity() ? local_transform : Matrix2D::Multiply(transform_, local_transform);
  constexpr float kMin = std::numeric_limits<int16_t>::min();
  constexpr float kMax = std::numeric_limits<int16_t>::max();
  const bool translated = detail::IsIntegerTranslation(combined);
  if (translated && combined.tx >= kMin && combined.tx <= kMax && combined.ty >= kMin &&
      combined.ty <= kMax) {
    cmd.bounds = {static_cast<int16_t>(combined.tx), static_cast<int16_t>(combined.ty), src.width,
                  src.height};
  } else {
    Matrix2D inverse;
    if (!translated && !combined.Invert(inverse)) {
      return false;
    }
    const float padding = !translated && sample == SampleMode::kBilinear ? 0.5f : 0.0f;
    cmd.bounds = detail::AffineBounds(
        combined, {-padding, -padding}, {src.width + padding, src.height + padding},
        {static_cast<float>(viewport_.x), static_cast<float>(viewport_.y)},
        {static_cast<float>(viewport_.x + viewport_.width),
         static_cast<float>(viewport_.y + viewport_.height)});
  }
  cmd.opaque = translated && opacity == 255 && BytesPerPixel(src.format) == 2;
  std::construct_at(&cmd.payload.blit_surface,
                    decltype(cmd.payload.blit_surface){src, combined, sample, opacity});
  return list_.Push(cmd);
}
}
