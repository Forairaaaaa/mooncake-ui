#pragma once

#include <cstdint>

#include "mooncake_ui/render/font.h"
#include "mooncake_ui/render/types.h"

namespace mcui::kit {

enum class TextRole : uint8_t {
  kTitle = 0,
  kBody = 1,
  kCaption = 2,
};

struct Theme {
  render::Color bg = render::Color::FromHex(0x101614);
  render::Color surface = render::Color::FromHex(0x1b2520);
  render::Color surface_pressed = render::Color::FromHex(0x28362f);
  render::Color accent = render::Color::FromHex(0x75e3b7);
  render::Color accent_muted = render::Color::FromHex(0x2e4c41);
  render::Color border = render::Color::FromHex(0x3a4a42);
  render::Color focus_ring = render::Color::FromHex(0xffbd6c);
  render::Color text_primary = render::Color::FromHex(0xeaf0ec);
  render::Color text_secondary = render::Color::FromHex(0x95a59d);
  render::Color disabled = render::Color::FromHex(0x4c5751);

  const render::BitmapFont* title_font = nullptr;
  const render::BitmapFont* body_font = nullptr;
  uint8_t title_scale = 2;
  uint8_t body_scale = 1;
  uint8_t caption_scale = 1;

  int16_t radius = 6;
  int16_t padding = 10;
  int16_t gap = 8;
  int16_t button_height = 32;
  int16_t slider_height = 28;
  int16_t switch_width = 48;
  int16_t switch_height = 26;
  int16_t progress_height = 10;
  int16_t divider_thickness = 1;
};

Theme DefaultDarkTheme();

}
