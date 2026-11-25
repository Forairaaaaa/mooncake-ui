#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "../shared/studio_fonts.h"
#include "mooncake_ui/kit/builder.h"
#include "mooncake_ui/kit/state_store.h"

namespace mcui::examples::l3_widgets {

using namespace mcui::core;
using namespace mcui::kit;
using namespace mcui::render;

constexpr Rect kScreen{0, 0, 320, 240};
constexpr int16_t kPanelPadding = 16;
constexpr int16_t kGainUnitGap = 5;
constexpr int16_t kGainUnitWidth = 21;
constexpr WidgetId kPresetId = HashId("preset");
constexpr WidgetId kLevelId = HashId("level");
constexpr WidgetId kGainUnitId = HashId("gain-unit");
constexpr WidgetId kGainSignId = HashId("gain-sign");
constexpr uint32_t kSignFadeMs = 120;
constexpr const char* kPresets[]{"Acoustic", "Balanced", "Dialogue", "Music", "Studio"};
constexpr auto kGainDigitsFont = [] {
  auto font = kStudioTitleFont;
  font.line_height = 17;
  font.baseline = 15;
  return font;
}();
constexpr SpringConfig kGainSpring{.stiffness = 256.0f, .damping = 32.0f, .rest_epsilon = 0.025f};

class ShowcasePage {
 public:
  explicit ShowcasePage(Theme theme, bool live_gain = false) : live_gain_(live_gain) {
    SetTheme(theme);
  }

  void SetTheme(Theme theme) {
    theme_ = theme;
    theme_.title_font = &kStudioTitleFont;
    theme_.body_font = &kStudioBodyFont;
    theme_.caption_font = &kStudioCaptionFont;
    theme_.animate_widgets = true;
  }

  void Draw(DisplayList& list, uint32_t dt_ms, const GestureEvent* gesture = nullptr,
            const InputEvent* input = nullptr) {
    list.Clear();
    Canvas canvas(list, kScreen);
    state_.BeginFrame(++frame_);
    hits_.Clear();
    PageBuilder page({.canvas = &canvas,
                      .viewport = kScreen,
                      .next_hits = &hits_,
                      .focus = &focus_,
                      .input = input,
                      .gesture = gesture,
                      .dt_ms = dt_ms,
                      .theme = &theme_,
                      .kit_state = &state_});
    page.ClearBackground();
    page.VStack({.gap = 4, .padding = kPanelPadding}, [&] {
      page.Label({.text = "Audio output", .role = TextRole::kTitle, .height = 22});
      page.Spacer(6);
      page.HStack({.gap = 0, .height = 28}, [&] {
        page.Label({.text = "Gain", .width = 104, .height = 28});
        page.Spacer(8);
        DrawGain(page, canvas, dt_ms);
        page.Spacer(kGainUnitGap);
        page.Label({.id = kGainUnitId,
                    .text = "dB",
                    .role = TextRole::kTitle,
                    .width = kGainUnitWidth,
                    .height = 28,
                    .align = TextAlign::kRight});
      });
      page.Divider();
      page.Spacer(6);
      page.Label({.text = "Listening preset", .height = 18});
      preset_ = page.Roller({.id = kPresetId,
                             .options = kPresets,
                             .option_count = std::size(kPresets),
                             .selected = Binding<int>::FromPointer(&selected_),
                             .item_height = 28,
                             .loop = true,
                             .enabled = enabled_});
      page.Label({.text = "Scroll to choose a preset", .role = TextRole::kCaption, .height = 14});
    });
    drawn_gain_ = gain_;
    level_.animating |= sign_fade_ms_ != 0;
    diagnostics_ = page.Diagnostics();
    state_.PruneStale();
  }

  bool FocusPreset() { return focus_.SetFocus(kPresetId, hits_); }
  void SetGain(double gain) { gain_ = gain; }
  void SetReducedGainMotion(bool reduced) { reduced_gain_motion_ = reduced; }
  void SetPresetEnabled(bool enabled) { enabled_ = enabled; }
  const PageDiagnostics& diagnostics() const { return diagnostics_; }
  const RollerResult& preset() const { return preset_; }
  const NumberFlowResult& level() const { return level_; }

  Point PresetCenter() const {
    const auto rect = hits_.FindById(kPresetId)->bounds;
    return {static_cast<int16_t>(rect.x + rect.width / 2),
            static_cast<int16_t>(rect.y + rect.height / 2)};
  }

 private:
  static int GainSign(double gain) {
    const double displayed = std::round(gain * 10.0);
    return (displayed > 0.0) - (displayed < 0.0);
  }

  void UpdateSignFade(uint32_t dt_ms, int sign, int16_t sign_x) {
    sign_quiet_ms_ += std::min(kSignFadeMs - sign_quiet_ms_, dt_ms);
    const bool relocated = drawn_sign_x_ >= 0 && drawn_sign_x_ != sign_x;
    if (relocated || sign != GainSign(drawn_gain_)) {
      if (sign != 0 && (relocated || sign_quiet_ms_ == kSignFadeMs)) {
        sign_fade_ms_ = kSignFadeMs;
      }
      sign_quiet_ms_ = 0;
    }
    drawn_sign_x_ = sign_x;
    sign_fade_ms_ -= std::min(sign_fade_ms_, dt_ms);
    if (reduced_gain_motion_) {
      sign_fade_ms_ = 0;
    }
  }

  void DrawLiveGain(PageBuilder& page, Canvas& canvas, NumberFlowProps props, uint32_t dt_ms) {
    constexpr int16_t kSignWidth = 11;
    constexpr int16_t kDigitWidth = 11;
    constexpr int16_t kDigitsWidth = 3 * kDigitWidth + 5;
    const StackProps row{.gap = 0, .width = props.width, .height = props.height};
    props.value = std::abs(props.value);
    props.show_plus_sign = false;
    props.width = kDigitsWidth;
    const bool has_tens = std::round(props.value * 10.0) >= 100.0;
    const int16_t sign_x = row.width - kSignWidth - kDigitsWidth + (has_tens ? 0 : kDigitWidth);
    page.ZStack(row, [&] {
      page.HStack(row, [&] {
        page.Spacer(row.width - kDigitsWidth);
        const Rect clip = canvas.Clip();
        if (!has_tens) {
          constexpr int16_t kRight = kScreen.Right() - kPanelPadding - kGainUnitGap - kGainUnitWidth;
          constexpr int16_t kSingleDigitWidth = kDigitsWidth - kDigitWidth;
          canvas.SetClip(clip.Intersect(
              {kRight - kSingleDigitWidth, kScreen.y, kSingleDigitWidth, kScreen.height}));
        }
        level_ = page.NumberFlow(props);
        canvas.SetClip(clip);
      });

      const int sign = GainSign(gain_);
      UpdateSignFade(dt_ms, sign, sign_x);
      auto color = theme_.text_primary;
      const float fade = static_cast<float>(sign_fade_ms_) / kSignFadeMs;
      color.a = static_cast<uint8_t>(std::lround(color.a * (1.0f - fade * fade)));
      page.HStack(row, [&] {
        page.Spacer(sign_x);
        page.Label({.id = kGainSignId,
                    .text = sign < 0   ? "-"
                            : sign > 0 ? "+"
                                       : "",
                    .role = TextRole::kTitle,
                    .color_override = color,
                    .use_color_override = true,
                    .width = kSignWidth,
                    .height = row.height,
                    .align = TextAlign::kRight});
      });
    });
  }

  void DrawGain(PageBuilder& page, Canvas& canvas, uint32_t dt_ms) {
    const auto direction = !live_gain_                               ? NumberFlowDirection::kAuto
                           : std::abs(gain_) < std::abs(drawn_gain_) ? NumberFlowDirection::kDown
                                                                     : NumberFlowDirection::kUp;
    page.WithTheme(
        [](Theme& theme) { theme.title_font = &kGainDigitsFont; },
        [&] {
          const NumberFlowProps props{
              .id = kLevelId,
              .value = gain_,
              .precision = 1,
              .show_plus_sign = true,
              .align = TextAlign::kRight,
              .direction = direction,
              .stagger_ms = live_gain_ ? uint16_t{0} : uint16_t{25},
              .spring = kGainSpring,
              .width = 150,
              .height = 28,
              .motion = reduced_gain_motion_ ? MotionMode::kDisabled : MotionMode::kInherit};
          if (live_gain_) {
            DrawLiveGain(page, canvas, props, dt_ms);
          } else {
            level_ = page.NumberFlow(props);
          }
        });
  }

  Theme theme_;
  KitStateStore state_;
  FocusManager focus_;
  std::array<HitEntry, 8> entries_{};
  HitRegistry hits_{entries_.data(), entries_.size()};
  PageDiagnostics diagnostics_{};
  RollerResult preset_{};
  NumberFlowResult level_{};
  double gain_ = -12.4;
  double drawn_gain_ = gain_;
  uint32_t sign_fade_ms_ = 0;
  uint32_t sign_quiet_ms_ = kSignFadeMs;
  int16_t drawn_sign_x_ = -1;
  int selected_ = 1;
  uint32_t frame_ = 0;
  bool enabled_ = true;
  bool live_gain_;
  bool reduced_gain_motion_ = false;
};

}
