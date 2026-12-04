#pragma once

#include <array>
#include <cstdint>
#include <iostream>

#include "mooncake_ui/core/behaviors.h"
#include "mooncake_ui/core/hit_test.h"
#include "mooncake_ui/core/state_store.h"
#include "mooncake_ui/kit/builder.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/display_list.h"
#include "mooncake_ui/render/types.h"

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                             \
    }                                                                           \
  } while (false)

namespace mcui::kit::test_support {

inline constexpr render::Rect kScreen{0, 0, 160, 160};
inline constexpr uint8_t kIconBytes[]{0xff, 0x80};
inline constexpr render::AlphaMaskAsset kIcon{kIconBytes, 3, 1, 2, 4};

inline bool SameRect(const render::Rect& a, const render::Rect& b) {
  return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

inline bool SameColor(render::Color a, render::Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

inline core::ClickableResult UpdateCustomClick(const CustomInteraction& info, bool enabled = true,
                                               uint32_t hold_confirm_ms = 0) {
  return core::UpdateClickable({info.id, info.hit_rect, enabled, hold_confirm_ms}, info.slot,
                               info.input, info.gesture, info.dt_ms, info.focused);
}

struct FrameStorage {
  std::array<render::DrawCmd, 96> commands{};
  render::DisplayList list{commands.data(), commands.size()};
  render::Canvas canvas{list, kScreen};
  std::array<core::HitEntry, 12> entries{};
  core::HitRegistry hits{entries.data(), entries.size()};
  std::array<core::WidgetStateSlot, 12> slots{};
  core::UiStateStore state{slots.data(), slots.size()};
};

}
