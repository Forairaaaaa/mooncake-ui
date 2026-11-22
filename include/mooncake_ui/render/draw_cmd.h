#pragma once

#include <cstdint>

#include "mooncake_ui/render/types.h"

namespace mcui::render {

struct BitmapFont;

enum class CmdType : uint8_t {
  kFillRect = 0,
  kRoundRect = 1,
  kLine = 2,
  kArc = 3,
  kText = 4,
  kBlit = 5,
  kAlphaMask = 6,
};

struct DrawCmd {
  uint32_t id = 0;
  uint8_t z_layer = 0;
  CmdType type = CmdType::kFillRect;
  bool opaque = false;
  Rect bounds{};
  Rect clip{};
  Rect dirty_hint{};
  Color color{};
  union {
    struct {
      int16_t radius;
      int16_t border_width;
      Color border_color;
    } round_rect;
    struct {
      Point p0;
      Point p1;
      int16_t thickness;
    } line;
    struct {
      Point center;
      int16_t radius;
      int16_t thickness;
      int16_t start_deg_10;
      int16_t end_deg_10;
    } arc;
    struct {
      Point origin;
      uint8_t scale;
      uint8_t text_len;
      char text[24];
      const BitmapFont* font = nullptr;
    } text;
    struct {
      const uint16_t* pixels;
      int16_t src_w;
      int16_t src_h;
      int16_t src_stride;
      Point dst;
    } blit;
    struct {
      const uint8_t* mask_data;
      int16_t src_w;
      int16_t src_h;
      int16_t src_stride_bytes;
      Point dst;
      uint8_t bpp;
    } alpha_mask;
  } payload{};
};

bool DrawCmdContentEquals(const DrawCmd& a, const DrawCmd& b);

}
