#pragma once

#include <cstdint>

#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/render/font.h"
#include "mooncake_ui/render/types.h"

namespace mcui::kit {

enum class TextRole : uint8_t {
  kTitle = 0,
  kBody = 1,
  kCaption = 2,
};

struct Theme {
  render::Color bg = render::Color::FromHex(0x101010);
  render::Color surface = render::Color::FromHex(0x181818);
  render::Color surface_pressed = render::Color::FromHex(0x282828);
  render::Color accent = render::Color::FromHex(0xe8e8e8);
  render::Color accent_muted = render::Color::FromHex(0x303030);
  render::Color border = render::Color::FromHex(0x282828);
  render::Color focus_ring = render::Color::FromHex(0x787878);
  render::Color text_primary = render::Color::FromHex(0xe8e8e8);
  render::Color text_secondary = render::Color::FromHex(0x888888);
  render::Color disabled = render::Color::FromHex(0x505050);

  const render::BitmapFont* title_font = nullptr;
  const render::BitmapFont* body_font = nullptr;
  uint8_t title_scale = 2;
  uint8_t body_scale = 1;
  uint8_t caption_scale = 1;

  int16_t radius = 8;
  int16_t padding = 10;
  int16_t gap = 8;
  int16_t button_height = 34;
  int16_t slider_height = 28;
  int16_t switch_width = 42;
  int16_t switch_height = 24;
  int16_t progress_height = 6;
  int16_t divider_thickness = 1;

  render::Color on_accent = render::Color::FromHex(0x101010);
  const render::BitmapFont* caption_font = nullptr;
  bool animate_widgets = false;
  core::SpringConfig motion_spring{};
};

Theme DefaultDarkTheme();
Theme DefaultLightTheme();
}
