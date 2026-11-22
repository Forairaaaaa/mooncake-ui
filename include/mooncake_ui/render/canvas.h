#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/display_list.h"
#include "mooncake_ui/render/font.h"
#include "mooncake_ui/render/matrix.h"
#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

struct AlphaMaskAsset {
  const uint8_t* data = nullptr;
  int16_t width = 0;
  int16_t height = 0;
  int16_t stride_bytes = 0;
  uint8_t bpp = 4;
};

struct ClipGuard {
  std::size_t saved_depth = 0;
  std::size_t saved_min_depth = 0;
  Rect saved_clip{};
  uint8_t saved_layer = 0;
  bool active = false;
  std::size_t saved_transform_depth = 0;
  std::size_t saved_min_transform_depth = 0;
  Matrix2D saved_transform{};
  QualityHint saved_quality = QualityHint::kSmooth;
};

class Canvas {
 public:
  static constexpr std::size_t kMaxClipStackDepth = 8;
  static constexpr std::size_t kMaxTransformStackDepth = 8;

  Canvas(DisplayList& list, const Rect& viewport);

  void SetLayer(uint8_t z_layer);
  uint8_t Layer() const;
  void SetClip(const Rect& clip);
  void ResetClip();
  Rect Clip() const;
  bool PushClip(const Rect& clip);
  bool PopClip();
  ClipGuard EnterClipScope(const Rect& clip);
  void ExitClipScope(const ClipGuard& guard);
  bool PushTransform(const Matrix2D& matrix);
  bool PopTransform();
  Matrix2D Transform() const;
  void SetQuality(QualityHint quality);
  QualityHint Quality() const;

  bool Clear(uint32_t id, Color color);
  bool FillRect(uint32_t id, const Rect& rect, Color color, const Rect& dirty_hint = {});
  bool RoundRect(uint32_t id, const Rect& rect, int16_t radius, Color fill_color,
                 int16_t border_width = 0, Color border_color = {}, const Rect& dirty_hint = {});
  bool Line(uint32_t id, Point p0, Point p1, int16_t thickness, Color color,
            const Rect& dirty_hint = {});
  bool Arc(uint32_t id, Point center, int16_t radius, int16_t thickness, int16_t start_deg_10,
           int16_t end_deg_10, Color color, const Rect& dirty_hint = {});
  bool Text(uint32_t id, Point origin, const char* str, uint8_t scale, Color color,
            const Rect& dirty_hint = {});
  bool Text(uint32_t id, Point origin, const char* str, const BitmapFont& font, Color color,
            const Rect& dirty_hint = {});
  bool Blit(uint32_t id, Point dst, const uint16_t* pixels, int16_t src_w, int16_t src_h,
            int16_t src_stride, bool opaque = true, const Rect& dirty_hint = {});
  bool AlphaMask(uint32_t id, Point dst, const uint8_t* mask_data, int16_t src_w, int16_t src_h,
                 int16_t src_stride_bytes, uint8_t bpp, Color color, const Rect& dirty_hint = {});
  bool AlphaMask(uint32_t id, Point dst, const AlphaMaskAsset& asset, Color color,
                 const Rect& dirty_hint = {});
  bool BlitSurface(uint32_t id, const SurfaceView& src, Point dst, uint32_t content_version = 0,
                   BlendMode blend = BlendMode::kSrcOver, bool dither = false,
                   const Rect& dirty_hint = {});
  bool BlitTransform(uint32_t id, const SurfaceView& src, const Matrix2D& local_transform,
                     SampleMode sample = SampleMode::kBilinear, uint32_t content_version = 0,
                     BlendMode blend = BlendMode::kSrcOver, uint8_t opacity = 255,
                     bool dither = false, const Rect& dirty_hint = {});
  bool AlphaMaskTransform(uint32_t id, const SurfaceView& alpha8_src,
                          const Matrix2D& local_transform, Color color,
                          SampleMode sample = SampleMode::kBilinear, uint32_t content_version = 0,
                          BlendMode blend = BlendMode::kSrcOver, bool dither = false,
                          const Rect& dirty_hint = {});

 private:
  struct ClipScope {
    Rect bounds;
    Rect previous;
  };

  const Rect& ClipBounds() const;
  DrawCmd MakeCommand(uint32_t id, CmdType type, const Rect& bounds, Color color,
                      const Rect& dirty_hint) const;
  Rect GeometryBounds(int left, int top, int right, int bottom) const;
  bool PushSurfaceCommand(DrawCmd cmd, const SurfaceView& src, const Matrix2D& local_transform,
                          SampleMode sample, uint8_t opacity);

  DisplayList& list_;
  Rect viewport_;
  Rect clip_;
  ClipScope clip_stack_[kMaxClipStackDepth]{};
  std::size_t clip_depth_ = 0;
  std::size_t min_clip_depth_ = 0;
  uint8_t z_layer_ = 0;
  Matrix2D transform_{};
  Matrix2D transform_stack_[kMaxTransformStackDepth]{};
  std::size_t transform_depth_ = 0;
  std::size_t min_transform_depth_ = 0;
  QualityHint quality_ = QualityHint::kSmooth;
};

}
