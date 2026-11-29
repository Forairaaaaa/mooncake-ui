#pragma once

#include "mooncake_ui/kit/builder.h"

namespace mcui::examples::l3_settings {

inline constexpr int16_t kRowInset = 8;
inline constexpr int16_t kSwitchReserve = 56;

const kit::StyleHooks& SettingsStyles();
const kit::StyleHooks& BackStyles();

void DrawSettingLabels(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                       const kit::ListItemProps& props, const kit::Theme& theme, int right);
render::Color DestructiveColor(const kit::Theme& theme);

}  // namespace mcui::examples::l3_settings
