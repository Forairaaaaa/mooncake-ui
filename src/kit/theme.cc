#include "mooncake_ui/kit/theme.h"

namespace mcui::kit {

Theme DefaultDarkTheme() { return {}; }

Theme DefaultLightTheme() {
  using render::Color;
  return {
      .bg = Color::FromHex(0xefefef),
      .surface = Color::FromHex(0xffffff),
      .surface_pressed = Color::FromHex(0xe7e7e7),
      .accent = Color::FromHex(0x101010),
      .accent_muted = Color::FromHex(0xd6d6d6),
      .border = Color::FromHex(0xe7e7e7),
      .focus_ring = Color::FromHex(0x525252),
      .text_primary = Color::FromHex(0x101010),
      .text_secondary = Color::FromHex(0x6b6b6b),
      .disabled = Color::FromHex(0xadadad),
      .on_accent = Color::FromHex(0xffffff),
      .danger = Color::FromHex(0xdc2626),
      .on_danger = Color::FromHex(0xffffff),
  };
}
}
