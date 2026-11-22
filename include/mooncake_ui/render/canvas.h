#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/display_list.h"
#include "mooncake_ui/render/font.h"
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
};

class Canvas {
 public:
  static constexpr std::size_t kMaxClipStackDepth = 8;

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

 private:
  struct ClipScope {
    Rect bounds;
    Rect previous;
  };

  const Rect& ClipBounds() const;
  DrawCmd MakeCommand(uint32_t id, CmdType type, const Rect& bounds, Color color,
                      const Rect& dirty_hint) const;
  Rect GeometryBounds(int left, int top, int right, int bottom) const;

  DisplayList& list_;
  Rect viewport_;
  Rect clip_;
  ClipScope clip_stack_[kMaxClipStackDepth]{};
  std::size_t clip_depth_ = 0;
  std::size_t min_clip_depth_ = 0;
  uint8_t z_layer_ = 0;
};

}
