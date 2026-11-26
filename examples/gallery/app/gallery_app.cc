#include "gallery_app.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "gallery_icons.h"
#if MCUI_RENDER_TTF
#include "inter_tight_ttf.h"
#endif

namespace mcui::gallery {
namespace {

using core::Binding;
using core::GestureType;
using core::InputEventType;
using core::KeyCode;
using core::WidgetId;
using kit::TextRole;
using render::Rect;
using render::RenderStatus;

constexpr std::array kTitles{"Overview", "Buttons", "Toggles", "Range",
                             "NumberFlow", "Roller", "List", "Canvas"};
static_assert(kTitles.size() == GalleryApp::kPageCount);
constexpr std::array kThemes{"Dark", "Light"};
constexpr std::array kThemeNames{"Studio Graphite", "Studio Paper"};
constexpr std::array kModes{"Auto", "Eco", "Boost"};
constexpr std::array kFrequencies{"15 Hz", "30 Hz", "60 Hz", "120 Hz", "Auto"};
constexpr std::array kLinkModes{"Auto", "Wi-Fi", "BLE"};
constexpr int kListPage = 6;
constexpr int kCanvasPage = 7;
constexpr int16_t kListIconSize = 16;
constexpr int16_t kCompactSwitchWidth = 32;
constexpr int16_t kCompactSwitchHeight = 18;

template <const render::AlphaMaskAsset& Source>
constexpr auto ListIconPixels() {
  static_assert(Source.width == 20 && Source.height == 20 && Source.bpp == 4);
  std::array<uint8_t, kListIconSize * kListIconSize / 2> pixels{};
  // A destination pixel covers five units on each axis, while a source pixel covers four.
  for (int y = 0; y < kListIconSize; ++y) {
    const int top = y * 5 / 4;
    const int upper = 4 - y * 5 % 4;
    for (int x = 0; x < kListIconSize; ++x) {
      const int left = x * 5 / 4;
      const int leading = 4 - x * 5 % 4;
      const auto alpha = [](int col, int row) {
        return (Source.data[row * Source.stride_bytes + col / 2] >> (col % 2 ? 0 : 4)) & 15;
      };
      const int a = alpha(left, top) * leading + alpha(left + 1, top) * (5 - leading);
      const int b = alpha(left, top + 1) * leading + alpha(left + 1, top + 1) * (5 - leading);
      const int coverage = (a * upper + b * (5 - upper) + 12) / 25;
      pixels[(y * kListIconSize + x) / 2] |= static_cast<uint8_t>(coverage << (x % 2 ? 0 : 4));
    }
  }
  return pixels;
}

template <const render::AlphaMaskAsset& Source>
constexpr auto kListIconPixels = ListIconPixels<Source>();

template <const render::AlphaMaskAsset& Source>
constexpr render::AlphaMaskAsset kListIcon{
    kListIconPixels<Source>.data(), kListIconSize, kListIconSize, kListIconSize / 2, 4};

enum Widget : WidgetId {
  kTitle = 8,
  kThemeCaption,
  kThemeControl,
  kPrimaryButton,
  kSecondaryButton,
  kHold,
  kButtonCaption,
  kSwitch,
  kModeControl,
  kSlider,
  kModeCaption,
  kRangeArc,
  kRangeBar,
  kSubtraction,
  kRandom,
  kAddition,
  kRoller,
  kNumber,
  kRangeCaption,
  kFrequencyCaption,
  kListScroll,
  kListCard,
  kListDivider,
  kPadCard,
  kPad,
  kPadBadge,
  kPadCaption,
  kDotBase = 40,
  kListSound = 56,
  kListLightSlider,
  kListLink,
  kListMotion,
  kListTimer,
};

class PagePainter {
 public:
  PagePainter(const kit::PageContext& context, kit::PageDiagnostics& diagnostics)
      : context_(context), diagnostics_(diagnostics) {}

  template <typename Draw>
  void At(const Rect& box, Draw draw) const {
    auto context = context_;
    context.viewport = box;
    kit::PageBuilder page(context);
    draw(page);
    const auto& result = page.Diagnostics();
    diagnostics_.dropped_cmds += result.dropped_cmds;
    diagnostics_.dropped_hits += result.dropped_hits;
    diagnostics_.dropped_slots += result.dropped_slots;
  }

  void Label(const Rect& box, WidgetId id, const char* text, TextRole role) const {
    At(box, [&](kit::PageBuilder& page) {
      page.Label({.id = id, .text = text, .role = role, .height = box.height,
                  .align = render::TextAlign::kCenter});
    });
  }

 private:
  const kit::PageContext& context_;
  kit::PageDiagnostics& diagnostics_;
};

Rect Row(const Rect& body, int y, int height) {
  return Box(body.x, y, body.width, height);
}

void ListTitle(kit::PageBuilder& page, const char* title, const render::AlphaMaskAsset& icon,
               int16_t width, int16_t height, int16_t gap) {
  page.HStack({.gap = gap, .width = width, .height = height}, [&] {
    page.Icon({.asset = &icon, .width = kListIconSize, .height = height});
    page.Label({.text = title, .height = height});
  });
}

int ListViewportHeight(int limit, int card_height, const std::array<int, 5>& row_ends, int gap,
                       int divider_end) {
  if (card_height <= limit) {
    return card_height;
  }
  for (auto end = row_ends.rbegin(); end != row_ends.rend(); ++end) {
    if (*end > limit || *end == divider_end) {
      continue;
    }
    const int top_max = std::min(limit, *end + gap);
    // Match this break at the top with a gap measured back from the end of the card.
    for (const int lower_break : row_ends) {
      const int bottom_max = card_height - lower_break;
      const int first = std::max(*end, bottom_max - gap);
      const int last = std::min(top_max, bottom_max);
      if (first <= last) {
        return (first + last) / 2;
      }
    }
    return (*end + top_max) / 2;
  }
  return limit;
}

void DrawCompactListSwitch(render::Canvas& canvas, WidgetId id, const Rect& rect,
                           const kit::SwitchProps&, const core::ToggleableResult& state,
                           const kit::Theme& theme, void* data) {
  auto& diagnostics = *static_cast<kit::PageDiagnostics*>(data);
  const auto track = CenterBox(rect, kCompactSwitchWidth, kCompactSwitchHeight);
  const bool dark = theme.bg.r < theme.text_primary.r;
  const auto shade = [&](render::Color off, render::Color on) {
    const auto blend = [&](uint8_t start, uint8_t end) {
      return static_cast<uint8_t>(std::lround(std::lerp(start, end, state.visual_position)));
    };
    return render::Color{blend(off.r, on.r), blend(off.g, on.g), blend(off.b, on.b)};
  };
  const auto off_track = state.pressed ? theme.surface_pressed : theme.accent_muted;
  const auto off_thumb = dark ? theme.text_secondary : theme.surface;
  const auto track_color = shade(off_track, theme.accent);
  const auto thumb_color = shade(off_thumb, theme.on_accent);
  constexpr int kInset = 3;
  constexpr int kThumb = kCompactSwitchHeight - 2 * kInset;
  const int travel = kCompactSwitchWidth - kCompactSwitchHeight;
  const int shift = static_cast<int>(std::lround(travel * state.visual_position));
  const auto thumb = Box(track.x + kInset + shift, track.y + kInset, kThumb, kThumb);
  const bool outline = !dark && state.visual_position < 1.0f;
  diagnostics.dropped_cmds += !canvas.RoundRect(kit::SubDrawId(id, 0), track,
                                                kCompactSwitchHeight / 2, track_color);
  diagnostics.dropped_cmds += !canvas.RoundRect(kit::SubDrawId(id, 1), thumb, kThumb / 2,
                                                thumb_color, outline ? 1 : 0,
                                                shade(theme.border, thumb_color));
  if (state.focused) {
    diagnostics.dropped_cmds += !canvas.RoundRect(kit::SubDrawId(id, 2), track,
                                                  kCompactSwitchHeight / 2,
                                                  render::Color::FromHex(0, 0), 1,
                                                  theme.focus_ring);
  }
}

int16_t PadPercent(int pos, int start, int extent) {
  return static_cast<int16_t>(std::clamp((pos - start) * 100 / std::max(1, extent - 1), 0, 100));
}

void DrawPad(render::Canvas& canvas, const Rect& panel, const Rect& track, int diameter,
             render::Point value, bool pressed, const kit::Theme& theme,
             kit::PageDiagnostics& diagnostics) {
  const render::Point center{static_cast<int16_t>(track.x + track.width / 2),
                             static_cast<int16_t>(track.y + track.height / 2)};
  const render::Point tip{static_cast<int16_t>(track.x + (track.width - 1) * value.x / 100),
                          static_cast<int16_t>(track.y + (track.height - 1) * value.y / 100)};
  const auto marker = Box(tip.x - diameter / 2, tip.y - diameter / 2, diameter, diameter);
  const int guide_radius = ScaleExtent(std::min(track.width, track.height), 0.21f, 4, 38);
  diagnostics.dropped_cmds += !canvas.RoundRect(kit::SubDrawId(kPad, 0), panel, theme.radius,
                                                theme.bg, 1, theme.border);
  diagnostics.dropped_cmds += !canvas.Line(kit::SubDrawId(kPad, 1), {track.x, center.y},
                                           {static_cast<int16_t>(track.Right() - 1), center.y},
                                           1, theme.border);
  diagnostics.dropped_cmds += !canvas.Line(kit::SubDrawId(kPad, 2), {center.x, track.y},
                                           {center.x, static_cast<int16_t>(track.Bottom() - 1)},
                                           1, theme.border);
  diagnostics.dropped_cmds += !canvas.Arc(kit::SubDrawId(kPad, 3), center,
                                          static_cast<int16_t>(guide_radius), 1, 0, 3600,
                                          theme.border);
  if (tip.x != center.x || tip.y != center.y) {
    diagnostics.dropped_cmds += !canvas.Line(kit::SubDrawId(kPad, 4), center, tip, 1,
                                             theme.text_secondary);
  }
  diagnostics.dropped_cmds += !canvas.RoundRect(kit::SubDrawId(kPad, 5), marker,
                                                static_cast<int16_t>(diameter / 2),
                                                pressed ? theme.accent : theme.surface,
                                                1, theme.text_primary);
}

void DrawRangeSlider(render::Canvas& canvas, WidgetId id, const Rect& rect,
                     const kit::SliderProps&, const core::RangeResult& state,
                     const kit::Theme& theme, void* data) {
  auto& diagnostics = *static_cast<kit::PageDiagnostics*>(data);
  const int diameter = ScaleExtent(std::min(rect.width, rect.height), 0.53f, 14, 40);
  const int thickness = ScaleExtent(rect.height, 0.16f, 4, 12);
  const int travel = rect.width - diameter;
  const int offset = static_cast<int>(std::lround(travel * state.normalized));
  const auto track = CenterBox(rect, travel + 1, thickness);
  const auto fill = Box(track.x, track.y, offset + 1, thickness);
  const auto thumb = Box(rect.x + offset, rect.y + (rect.height - diameter) / 2,
                         diameter, diameter);
  const bool dark = theme.bg.r < theme.text_primary.r;
  const auto stroke = state.dragging ? theme.accent : theme.text_secondary;
  diagnostics.dropped_cmds += !canvas.RoundRect(kit::SubDrawId(id, 0), track, thickness / 2,
                                                theme.accent_muted);
  diagnostics.dropped_cmds += !canvas.RoundRect(kit::SubDrawId(id, 1), fill, thickness / 2,
                                                theme.accent);
  diagnostics.dropped_cmds += !canvas.RoundRect(
      kit::SubDrawId(id, 2), thumb, diameter / 2, dark ? theme.text_primary : theme.surface,
      !dark || state.dragging ? std::max(1, diameter / 16) : 0, stroke);
  if (state.focused) {
    diagnostics.dropped_cmds += !canvas.RoundRect(kit::SubDrawId(id, 3), rect, theme.radius,
                                                  render::Color::FromHex(0, 0), 1,
                                                  theme.focus_ring);
  }
}

bool IsPointer(InputEventType type) {
  return type == InputEventType::kPointerDown || type == InputEventType::kPointerMove ||
         type == InputEventType::kPointerUp;
}

int SwipeDirection(const core::GestureEvent* swipe, render::Point start, render::Point end,
                   int viewport_width) {
  if (swipe != nullptr) {
    if (swipe->direction == core::SwipeDirection::kLeft) {
      return 1;
    }
    if (swipe->direction == core::SwipeDirection::kRight) {
      return -1;
    }
  }
  const int dx = end.x - start.x;
  const int dy = end.y - start.y;
  const int horizontal = std::abs(dx);
  return horizontal >= std::max(24.0f, viewport_width * 0.12f) &&
                 horizontal > std::abs(dy) * 1.35f
             ? (dx < 0 ? 1 : -1)
             : 0;
}

}  // namespace

bool GalleryApp::Init(render::IDisplayBackend& backend, int16_t width, int16_t height,
                      int16_t corner_radius) {
  return Resize(backend, width, height, corner_radius);
}

bool GalleryApp::Resize(render::IDisplayBackend& backend, int16_t width, int16_t height,
                        int16_t corner_radius) {
  const auto caps = backend.Caps();
  if (width < kMinWidth || width > kMaxWidth || height < kMinHeight || height > kMaxHeight ||
      caps.width != width || caps.height != height || caps.mask != &mask_ ||
      render::BytesPerPixel(caps.format) == 0) {
    return false;
  }
  const int row_bytes = width * render::BytesPerPixel(caps.format);
  auto storage = primary_.MutableSurface();
  int capacity_bytes = storage.EffectiveStrideBytes() * storage.height;
  if (capacity_bytes < row_bytes * height &&
      primary_.Create(allocator_, width, height, caps.format) == RenderStatus::kOk) {
    storage = primary_.MutableSurface();
    capacity_bytes = storage.EffectiveStrideBytes() * storage.height;
  }
  // A failed growth can still redraw the new viewport in strips using the existing allocation.
  const int rows = std::min<int>(height, capacity_bytes / row_bytes);
  if (rows < std::max<int>(1, caps.align_y)) {
    return false;
  }
  const auto surface = render::Surface::FromBytes(storage.BytesData(), width,
                                                   static_cast<int16_t>(rows), row_bytes,
                                                   caps.format);
  const bool first = backend_ == nullptr;
#if MCUI_RENDER_TTF
  if (first && font_.Init(kInterTightTtf, sizeof(kInterTightTtf), 1)) {
    rasterizer_.SetTtfCache(&glyph_cache_, {glyph_scratch_.data(), glyph_scratch_.size()});
  }
#endif
  ClearSnapshots();
  backend_ = &backend;
  viewport_ = {0, 0, width, height};
  ResetInteraction();
  mask_.Configure(width, height, corner_radius);
  layout_.Configure(width, height, mask_.CornerRadius(), first);
  const auto mode = rows == height ? render::RenderMode::kDirectBuffer
                                   : render::RenderMode::kPartialStrip;
  compositor_.emplace(backend, rasterizer_,
                      render::CompositorConfig{.mode = mode, .primary_surface = surface,
                                               .prev_cmd_storage = prev_commands_.data(),
                                               .prev_cmd_capacity = prev_commands_.size()});
  compositor_->InvalidateAll();
  redraw_ = true;
  return true;
}

void GalleryApp::ResetInteraction() {
  gestures_ = core::GestureRecognizer({viewport_.width, viewport_.height});
  pointer_owner_ = core::kInvalidWidgetId;
  vertical_drag_claimed_ = false;
  pad_pressed_ = false;
  hits_.Clear();
  next_hits_.Clear();
  focus_.ClearFocus();
  state_store_.Clear();
  if (roller_.dragging) {
    roller_ = {};
  }
}

void GalleryApp::ClearSnapshots() {
  transition_.Cancel();
  from_snapshot_.Destroy();
  to_snapshot_.Destroy();
}

kit::Theme GalleryApp::MakeTheme() const {
  auto theme = DarkTheme() ? kit::DefaultDarkTheme() : kit::DefaultLightTheme();
  theme.animate_widgets = true;
  const int short_side = std::min(layout_.Safe().width, layout_.Safe().height);
  theme.padding = static_cast<int16_t>(ScaleExtent(short_side, 0.035f, 4, 28));
  theme.radius = static_cast<int16_t>(ScaleExtent(short_side, 0.036f, 5, 24));
  if (short_side < 128) {
    theme.title_scale = 1;
  }
#if MCUI_RENDER_TTF
  if (font_.Valid()) {
    theme.title_ttf = theme.body_ttf = theme.caption_ttf = &font_;
    const auto quantized = [short_side](double fraction, int minimum, int maximum) {
      return std::clamp(static_cast<int>(std::lround(short_side * fraction / 2)) * 2,
                        minimum, maximum);
    };
    theme.title_ttf_size = quantized(0.085, 16, 58);
    theme.body_ttf_size = quantized(0.056, 12, 40);
    theme.caption_ttf_size = quantized(0.042, 10, 28);
  }
#endif
  return theme;
}

void GalleryApp::RandomizeNumber() {
  random_state_ ^= random_state_ << 13;
  random_state_ ^= random_state_ >> 17;
  random_state_ ^= random_state_ << 5;
  constexpr int kMax = 9990;
  constexpr int kCount = 2 * kMax + 1;
  const int shift = 1000 + static_cast<int>(random_state_ % (kCount - 2000));
  number_ = (number_ + kMax + shift) % kCount - kMax;
}

bool GalleryApp::Capture(render::OwnedSurface& snapshot) {
  if (snapshot.Create(allocator_, viewport_.width, viewport_.height,
                      render::PixelFormat::kRgb565) != RenderStatus::kOk) {
    return false;
  }
  BuildPage(0);
  return snapshot.RenderTo(rasterizer_, list_) == RenderStatus::kOk;
}

void GalleryApp::SetPage(int index, bool animate) {
  const int next = std::clamp(index, 0, kPageCount - 1);
  if (next == page_) {
    return;
  }
  const auto direction = next > page_ ? core::TransitionKind::kSlideLeft
                                      : core::TransitionKind::kSlideRight;
  ClearSnapshots();
  const bool captured = animate && compositor_ && Capture(from_snapshot_);
  page_ = next;
  ResetInteraction();
  if (captured && Capture(to_snapshot_)) {
    ++snapshot_version_;
    transition_.Start({.kind = direction,
                       .spring = {.stiffness = 260.0f, .damping = 32.0f},
                       .sample = render::SampleMode::kNearest});
  } else {
    ClearSnapshots();
  }
  redraw_ = true;
}

void GalleryApp::SetDarkTheme(bool dark) {
  if (dark != DarkTheme()) {
    theme_choice_ = dark ? 0 : 1;
    ClearSnapshots();
    redraw_ = true;
  }
}

int GalleryApp::PageIndex() const { return page_; }
bool GalleryApp::DarkTheme() const { return theme_choice_ == 0; }
const RoundedRectMask& GalleryApp::Mask() const { return mask_; }

void GalleryApp::HandleInput(const core::InputEvent& event) {
  if (!compositor_) {
    return;
  }
  if (event.type == InputEventType::kKeyDown &&
      (event.key == KeyCode::kLeft || event.key == KeyCode::kRight)) {
    SetPage(page_ + (event.key == KeyCode::kRight ? 1 : -1));
    return;
  }
  if (transition_.Active()) {
    return;
  }
  if (hits_.Count() == 0) {
    BuildPage(0);
  }
  std::array<core::GestureEvent, 2> received{};
  const core::GestureEvent* gesture = nullptr;
  if (IsPointer(event.type)) {
    if (event.type == InputEventType::kPointerDown) {
      const auto span = mask_.RowSpan(event.pos.y);
      if (event.pos.x < span.x_min || event.pos.x >= span.x_max) {
        return;
      }
      pointer_start_ = event.pos;
      pointer_owner_ = hits_.HitTest(event.pos);
      vertical_drag_claimed_ = false;
      if (page_ == kListPage) {
        focus_.ClearFocus();
        if (pointer_owner_ == kListLightSlider) {
          if (auto* slot = state_store_.Find(kListScroll)) {
            auto& scroll = slot->scroll;
            scroll.offset = std::clamp(scroll.offset, scroll.min_offset, scroll.max_offset);
            scroll.velocity = 0.0f;
            scroll.dragging = false;
            scroll.active = false;
          }
        }
      } else {
        focus_.SetFocus(pointer_owner_, hits_);
      }
    } else if (!gestures_.IsPointerDown()) {
      return;
    }
    const auto count = gestures_.ProcessPointer(event, received.data(), received.size());
    if (count != 0) {
      gesture = &received.front();
      if (pointer_owner_ == kListLightSlider && gesture->type == GestureType::kDragStart &&
          std::abs(gesture->delta.y) >= std::abs(gesture->delta.x)) {
        // The slider already owns the press. Keep the scroll view from claiming this drag.
        gesture = nullptr;
      }
    }
    if (event.type == InputEventType::kPointerUp) {
      const auto* swipe = count == 2 ? &received[1] : nullptr;
      const int step = SwipeDirection(swipe, pointer_start_, event.pos, viewport_.width);
      const bool widget_drag = pointer_owner_ == kSlider || pointer_owner_ == kListLightSlider ||
                               pointer_owner_ == kPad || vertical_drag_claimed_;
      if (step != 0 && !widget_drag) {
        if (page_ + step >= 0 && page_ + step < kPageCount) {
          SetPage(page_ + step);
        } else {
          ResetInteraction();
          redraw_ = true;
        }
        return;
      }
      if (gesture != nullptr && gesture->type == GestureType::kTap &&
          pointer_owner_ >= kDotBase && pointer_owner_ < kDotBase + kPageCount &&
          hits_.HitTest(event.pos) == pointer_owner_) {
        SetPage(static_cast<int>(pointer_owner_ - kDotBase));
        pointer_owner_ = core::kInvalidWidgetId;
        return;
      }
    }
  } else if (page_ == kListPage && event.type == InputEventType::kEncoderDelta) {
    if (auto* slot = state_store_.Find(kListScroll); slot && !gestures_.IsPointerDown()) {
      focus_.ClearFocus();
      const auto step = std::clamp(layout_.Content().height * 0.22f, 20.0f, 76.0f);
      slot->scroll.BeginDrag();
      slot->scroll.DragBy(event.encoder_delta * step);
      slot->scroll.EndDrag(0.0f);
    }
  } else if (page_ == 5 && (event.type == InputEventType::kEncoderDelta ||
                            event.key == KeyCode::kUp || event.key == KeyCode::kDown)) {
    focus_.SetFocus(kRoller, hits_);
  } else if (event.type == InputEventType::kKeyDown && event.key == KeyCode::kUp) {
    focus_.MovePrev(hits_);
  } else if (event.type == InputEventType::kKeyDown && event.key == KeyCode::kDown) {
    focus_.MoveNext(hits_);
  }
  BuildPage(0, &event, gesture);
  if (event.type == InputEventType::kPointerMove) {
    const auto* list = state_store_.Find(kListScroll);
    vertical_drag_claimed_ |= (list != nullptr && list->scroll.dragging) ||
                              (pointer_owner_ == kRoller && roller_.dragging);
  } else if (event.type == InputEventType::kPointerUp) {
    pointer_owner_ = core::kInvalidWidgetId;
  }
  redraw_ = true;
}

bool GalleryApp::WantsFrame() const {
  const auto* hold = state_store_.Find(kHold);
  return layout_.Active() || transition_.Active() || state_store_.HasActiveAnimations() ||
         (hold != nullptr && hold->pressed && !hold->hold_confirmed) ||
         (page_ == 4 && number_flow_.IsActive()) || (page_ == 5 && roller_.IsActive());
}

FrameReport GalleryApp::TickAndRender(render::IDisplayBackend& backend, uint32_t dt_ms) {
  render::FrameStats stats{.status = RenderStatus::kIdle};
  if (!compositor_ || &backend != backend_) {
    stats.status = RenderStatus::kInvalidConfig;
  } else if (redraw_ || WantsFrame()) {
    layout_.Step(dt_ms);
    state_store_.StepAll(dt_ms, MakeTheme().motion_spring);
    transition_.Step(dt_ms);

    bool composed = false;
    if (transition_.Active()) {
      list_.Clear();
      render::Canvas canvas(list_, viewport_);
      composed = canvas.Clear(1, MakeTheme().bg) &&
                 transition_.Compose(canvas, 2, viewport_, from_snapshot_.View(),
                                     to_snapshot_.View(), snapshot_version_, snapshot_version_);
    }
    if (!composed) {
      BuildPage(dt_ms);
    }
    stats = compositor_->RenderFrame(list_);
    redraw_ = stats.status != RenderStatus::kOk && stats.status != RenderStatus::kIdle;
    if (!composed) {
      ClearSnapshots();
    }
  }
  return {.status = stats.status, .stats = stats, .diagnostics = diagnostics_, .page_index = page_,
          .page_count = kPageCount, .dark_theme = DarkTheme(), .animating = WantsFrame()};
}

void GalleryApp::BuildPage(uint32_t dt_ms, const core::InputEvent* input,
                           const core::GestureEvent* gesture) {
  list_.Clear();
  next_hits_.Clear();
  render::Canvas canvas(list_, viewport_);
  const auto theme = MakeTheme();
  diagnostics_ = {};
  diagnostics_.dropped_cmds += !canvas.Clear(1, theme.bg);
  const kit::PageContext context{.canvas = &canvas,
                                 .viewport = layout_.Content(),
                                 .state_store = &state_store_,
                                 .prev_hits = &hits_,
                                 .next_hits = &next_hits_,
                                 .focus = &focus_,
                                 .input = input,
                                 .gesture = gesture,
                                 .dt_ms = dt_ms,
                                 .theme = &theme};
  const PagePainter paint(context, diagnostics_);
  paint.Label(layout_.Title(), kTitle, kTitles[page_], TextRole::kTitle);
  DrawControls(context);
  DrawDots(context);
  std::swap(hits_, next_hits_);
}

void GalleryApp::DrawControls(const kit::PageContext& context) {
  const PagePainter paint(context, diagnostics_);
  const auto body = context.viewport;
  const int space = std::min(body.width, body.height);
  const int gap = ScaleExtent(space, 0.042f, 3, 24);
  const int caption = ScaleExtent(space, 0.15f, 12, 40);
  const int control = ScaleExtent(space, 0.33f, 25, 96);

  switch (page_) {
    case 0: {
      const auto stack = CenterBox(body, body.width, caption + gap + control);
      paint.Label(Row(stack, stack.y, caption), kThemeCaption, kThemeNames[theme_choice_],
                  TextRole::kCaption);
      paint.At(Row(stack, stack.y + caption + gap, control), [&](kit::PageBuilder& page) {
        page.SegmentedControl({.id = kThemeControl, .options = kThemes.data(),
                               .option_count = kThemes.size(),
                               .selected = Binding<int>::FromPointer(&theme_choice_),
                               .height = static_cast<int16_t>(control)});
      });
      break;
    }
    case 1: {
      const auto stack = CenterBox(body, body.width, 2 * control + 2 * gap + caption);
      const int half = (stack.width - gap) / 2;
      const auto button = [&](const Rect& area, WidgetId id, const char* label,
                              kit::ButtonVariant variant, uint32_t hold_ms = 0) {
        paint.At(area, [&](kit::PageBuilder& page) {
          const auto result = page.Button({.id = id, .label = label, .hold_confirm_ms = hold_ms,
                                          .height = area.height, .variant = variant});
          taps_ += result.clicked;
          confirmations_ += result.confirmed;
        });
      };
      button(Box(stack.x, stack.y, half, control), kPrimaryButton, "Primary",
             kit::ButtonVariant::kPrimary);
      button(Box(stack.Right() - half, stack.y, half, control), kSecondaryButton, "Second",
             kit::ButtonVariant::kSecondary);
      button(Row(stack, stack.y + control + gap, control), kHold, "Hold to confirm",
             kit::ButtonVariant::kSecondary, 600);
      std::snprintf(caption_, sizeof(caption_), "Tap %u  Hold %u", taps_, confirmations_);
      paint.Label(Row(stack, stack.Bottom() - caption, caption), kButtonCaption, caption_,
                  TextRole::kCaption);
      break;
    }
    case 2: {
      const int switch_height = ScaleExtent(space, 0.22f, 22, 72);
      const int switch_width = std::min<int>(body.width, switch_height * 7 / 4);
      const auto stack = CenterBox(body, body.width, switch_height + control + caption + 2 * gap);
      const auto upper = CenterBox(Row(stack, stack.y, switch_height), switch_width, switch_height);
      paint.At(upper, [&](kit::PageBuilder& page) {
        page.Switch({.id = kSwitch, .value = Binding<bool>::FromPointer(&enabled_),
                     .width = upper.width, .height = upper.height});
      });
      paint.At(Row(stack, upper.Bottom() + gap, control), [&](kit::PageBuilder& page) {
        page.SegmentedControl({.id = kModeControl, .options = kModes.data(),
                               .option_count = kModes.size(),
                               .selected = Binding<int>::FromPointer(&mode_),
                               .height = static_cast<int16_t>(control)});
      });
      std::snprintf(caption_, sizeof(caption_), "%s / %s", enabled_ ? "On" : "Off", kModes[mode_]);
      paint.Label(Row(stack, stack.Bottom() - caption, caption), kModeCaption, caption_,
                  TextRole::kCaption);
      break;
    }
    case 3: {
      const int arc = ScaleExtent(space, 0.43f, 32, 216);
      const int slider = ScaleExtent(space, 0.27f, 22, 84);
      const int bar = ScaleExtent(space, 0.066f, 5, 20);
      const auto stack = CenterBox(body, body.width, arc + slider + bar + 2 * gap);
      paint.At(Row(stack, stack.y + arc + gap, slider), [&](kit::PageBuilder& page) {
        page.WithStyles({.draw_slider = DrawRangeSlider, .user_data = &diagnostics_}, [&] {
          page.Slider({.id = kSlider, .value = Binding<float>::FromPointer(&range_), .step = 1,
                       .height = static_cast<int16_t>(slider)});
        });
      });
      const float progress = range_ / 100;
      const auto gauge = CenterBox(Row(stack, stack.y, arc), arc, arc);
      paint.At(gauge, [&](kit::PageBuilder& page) {
        page.ProgressArc({.id = kRangeArc, .value = progress, .size = gauge.width,
                          .thickness = static_cast<int16_t>(ScaleExtent(arc, 0.10f, 3, 18)),
                          .motion = kit::MotionMode::kDisabled});
      });
      std::snprintf(caption_, sizeof(caption_), "%d", static_cast<int>(range_));
      paint.Label(gauge, kRangeCaption, caption_, TextRole::kCaption);
      paint.At(Row(stack, stack.Bottom() - bar, bar), [&](kit::PageBuilder& page) {
        page.ProgressBar({.id = kRangeBar, .value = progress, .height = static_cast<int16_t>(bar),
                          .motion = kit::MotionMode::kDisabled});
      });
      break;
    }
    case 4: {
      const int display = ScaleExtent(space, 0.42f, 28, 152);
      const auto stack = CenterBox(body, body.width, display + gap + control);
      const int y = stack.Bottom() - control;
      const int side = (stack.width - 2 * gap) / 4;
      const bool narrow = viewport_.width < 180;
      const auto adjust = [&](const Rect& area, WidgetId id, const char* label) {
        paint.At(area, [&](kit::PageBuilder& page) {
          page.WithTheme([&](kit::Theme& theme) {
            theme.padding = std::min<int16_t>(theme.padding, area.width / 10);
          }, [&] {
            const auto variant = id == kRandom ? kit::ButtonVariant::kPrimary
                                               : kit::ButtonVariant::kSecondary;
            if (page.Button({.id = id, .label = label, .height = area.height, .variant = variant})
                    .clicked) {
              if (id == kRandom) {
                RandomizeNumber();
              } else {
                number_ = std::clamp(number_ + (id == kAddition ? 10 : -10), -9990, 9990);
              }
            }
          });
        });
      };
      adjust(Box(stack.x, y, side, control), kSubtraction, narrow ? "-" : "-10");
      adjust(Box(stack.x + side + gap, y, stack.width - 2 * (side + gap), control),
             kRandom, narrow ? "Rnd" : "Random");
      adjust(Box(stack.Right() - side, y, side, control), kAddition, narrow ? "+" : "+10");
      const auto value = Row(stack, stack.y, display);
      paint.At(value, [&](kit::PageBuilder& page) {
        page.NumberFlow({.id = kNumber, .value = static_cast<double>(number_),
                         .align = render::TextAlign::kCenter, .stagger_ms = 18,
                         .spring = {.stiffness = 320.0f, .damping = 34.0f, .rest_epsilon = 0.01f},
                         .state = &number_flow_,
                         .height = value.height});
      });
      break;
    }
    case 5: {
      const int item = ScaleExtent(space, 0.19f, 14, 68);
      const auto stack = CenterBox(body, body.width, 3 * item + gap + caption);
      const int width = ScaleExtent(body.width, 0.66f, 76, 392);
      const auto picker = CenterBox(Row(stack, stack.y, 3 * item), width, 3 * item);
      paint.At(picker, [&](kit::PageBuilder& page) {
        page.Roller({.id = kRoller, .options = kFrequencies.data(),
                     .option_count = kFrequencies.size(),
                     .selected = Binding<int>::FromPointer(&frequency_), .state = &roller_,
                     .item_height = static_cast<int16_t>(item), .loop = true,
                     .height = picker.height});
      });
      paint.Label(Row(stack, stack.Bottom() - caption, caption), kFrequencyCaption,
                  kFrequencies[frequency_], TextRole::kCaption);
      break;
    }
    case kListPage:
      DrawListPage(context);
      break;
    case kCanvasPage:
      DrawCanvasPage(context);
      break;
  }
}

void GalleryApp::DrawListPage(const kit::PageContext& context) {
  const auto body = context.viewport;
  const int width = ScaleExtent(body.width, 0.90f, 110, 600);
  const int viewport_limit = std::min<int>(body.height, width * 5 / 4);
  const auto& theme = *context.theme;
  int title_size = 7 * theme.body_scale;
  int caption_size = 7 * theme.caption_scale;
#if MCUI_RENDER_TTF
  if (theme.body_ttf != nullptr) {
    title_size = static_cast<int>(std::ceil(theme.body_ttf_size * 1.25f));
    caption_size = static_cast<int>(std::ceil(theme.caption_ttf_size * 1.25f));
  }
#endif
  const auto title_height = static_cast<int16_t>(std::max<int>(kListIconSize + 2, title_size + 2));
  const auto caption_height = static_cast<int16_t>(std::max(10, caption_size + 2));
  const auto row = static_cast<int16_t>(
      std::max(ScaleExtent(viewport_limit, 0.21f, 40, 110), title_height + caption_height + 8));
  const auto pad = static_cast<int16_t>(ScaleExtent(width, 0.048f, 7, 28));
  const auto gap = static_cast<int16_t>(ScaleExtent(width, 0.028f, 6, 18));
  const int row_width = width - 2 * pad;
  const auto inset = static_cast<int16_t>(ScaleExtent(row_width, 0.020f, 3, 10));
  const auto content_width = static_cast<int16_t>(row_width - 2 * inset);
  const bool compact = width < 180;
  const auto switch_width = static_cast<int16_t>(
      ScaleExtent(content_width, 0.14f, kCompactSwitchWidth, 82));
  const auto switch_height = static_cast<int16_t>(switch_width * 4 / 7);
  const auto button_width = static_cast<int16_t>(
      std::max(ScaleExtent(content_width, 0.18f, 34, 104), title_size * 2 + 8));
  const auto button_height = static_cast<int16_t>(std::max<int>(switch_height, title_height + 6));
  const auto slider_height = static_cast<int16_t>(ScaleExtent(row, 0.58f, 24, 60));
  const auto light_height = static_cast<int16_t>(title_height + slider_height + inset);
  const int16_t divider = width >= 400 ? 2 : 1;
  const int sound_end = pad + row;
  const int light_end = sound_end + gap + light_height;
  const int link_end = light_end + gap + row;
  const int divider_end = link_end + gap + divider;
  const int motion_end = divider_end + gap + row;
  const auto card_height = static_cast<int16_t>(motion_end + gap + row + pad);
  const std::array row_ends{sound_end, light_end, link_end, divider_end, motion_end};
  const auto view = CenterBox(
      body, width, ListViewportHeight(viewport_limit, card_height, row_ends, gap, divider_end));
  const bool show_subtitles = content_width >= 220;

  const PagePainter paint(context, diagnostics_);
  paint.At(view, [&](kit::PageBuilder& page) {
    page.WithTheme([&](kit::Theme& list_theme) { list_theme.padding = inset; }, [&] {
      page.ScrollView({.id = kListScroll, .gap = 0, .height = view.height}, [&] {
        page.Card({.id = kListCard, .gap = gap, .padding = pad, .height = card_height}, [&] {
          const auto setting = [&](const char* title, const render::AlphaMaskAsset& icon,
                                   const char* subtitle, int16_t control_width,
                                   int16_t control_height, auto draw_control) {
            const auto heading_width = static_cast<int16_t>(content_width - inset - control_width);
            const int heading_height = title_height + (subtitle ? caption_height + 2 : 0);
            page.HStack({.gap = 0, .height = row}, [&] {
              page.Spacer(inset);
              page.VStack({.gap = 0, .width = heading_width, .height = row}, [&] {
                page.Spacer(static_cast<int16_t>((row - heading_height) / 2));
                ListTitle(page, title, icon, heading_width, title_height, inset);
                if (subtitle != nullptr) {
                  page.Spacer(2);
                  page.HStack({.gap = 0, .height = caption_height}, [&] {
                    const int16_t text_inset = kListIconSize + inset;
                    page.Spacer(text_inset);
                    page.Label({.text = subtitle, .role = TextRole::kCaption,
                                .width = static_cast<int16_t>(heading_width - text_inset),
                                .height = caption_height});
                  });
                }
              });
              page.Spacer(inset);
              page.VStack({.gap = 0, .width = control_width, .height = row}, [&] {
                page.Spacer(static_cast<int16_t>((row - control_height) / 2));
                draw_control();
              });
            });
          };
          const auto toggle = [&](WidgetId id, const char* title,
                                  const render::AlphaMaskAsset& icon, const char* subtitle,
                                  bool& value) {
            const auto hit_height = compact ? row : switch_height;
            setting(title, icon, show_subtitles ? subtitle : nullptr, switch_width, hit_height,
                    [&] {
                      const auto draw_switch = [&] {
                        page.Switch({.id = id, .value = Binding<bool>::FromPointer(&value),
                                     .width = switch_width, .height = hit_height});
                      };
                      if (compact) {
                        page.WithStyles({.draw_switch = DrawCompactListSwitch,
                                         .user_data = &diagnostics_}, draw_switch);
                      } else {
                        draw_switch();
                      }
                    });
          };

          toggle(kListSound, "Sound", kListIcon<icons::kSound>, "Audio output", list_sound_);

          page.VStack({.gap = inset, .height = light_height}, [&] {
            page.HStack({.gap = 0, .height = title_height}, [&] {
              const auto value_width = static_cast<int16_t>(std::max(26, caption_size * 3));
              page.Spacer(inset);
              ListTitle(page, "Light", kListIcon<icons::kLight>, content_width - value_width,
                        title_height, inset);
              std::snprintf(list_light_caption_, sizeof(list_light_caption_), "%d%%",
                            static_cast<int>(list_light_));
              page.Label({.text = list_light_caption_, .role = TextRole::kCaption,
                          .width = value_width, .height = title_height,
                          .align = render::TextAlign::kRight});
            });
            page.HStack({.gap = 0, .height = slider_height}, [&] {
              page.Spacer(inset);
              page.WithStyles({.draw_slider = DrawRangeSlider, .user_data = &diagnostics_}, [&] {
                page.Slider({.id = kListLightSlider,
                             .value = Binding<float>::FromPointer(&list_light_),
                             .step = 1, .width = content_width, .height = slider_height});
              });
            });
          });

          const auto link = page.ListItem({.id = kListLink, .title = "Link",
                                          .trailing_text = kLinkModes[list_link_],
                                          .icon = &kListIcon<icons::kLink>, .show_chevron = true,
                                          .height = row});
          if (link.clicked) {
            list_link_ = (list_link_ + 1) % kLinkModes.size();
          }

          page.Divider({.id = kListDivider, .thickness = divider});

          toggle(kListMotion, "Motion", kListIcon<icons::kMotion>, "Haptic feedback", list_motion_);

          const char* timer_status = "Idle";
          if (list_timer_tests_ != 0) {
            std::snprintf(list_timer_caption_, sizeof(list_timer_caption_),
                          show_subtitles ? "Test %u passed" : "#%u", list_timer_tests_);
            timer_status = list_timer_caption_;
          }
          setting("Timer", kListIcon<icons::kTimer>, timer_status, button_width, button_height,
                  [&] {
                    const auto test = page.Button({.id = kListTimer, .label = "Test",
                                                   .width = button_width, .height = button_height});
                    if (test.clicked) {
                      list_timer_tests_ = list_timer_tests_ % 99 + 1;
                    }
                  });
        });
      });
    });
  });
}

void GalleryApp::DrawCanvasPage(const kit::PageContext& context) {
  const auto body = context.viewport;
  const auto card = CenterBox(body, ScaleExtent(body.width, 0.90f, 110, 660),
                              ScaleExtent(body.height, 0.90f, 73, 440));
  const int space = std::min(card.width, card.height);
  const auto pad = static_cast<int16_t>(ScaleExtent(space, 0.055f, 4, 18));
  const auto gap = static_cast<int16_t>(ScaleExtent(space, 0.045f, 3, 14));
  const auto footer = static_cast<int16_t>(ScaleExtent(space, 0.17f, 20, 56));
  const auto panel_height = static_cast<int16_t>(card.height - 2 * pad - gap - footer);
  const auto& theme = *context.theme;
  const PagePainter paint(context, diagnostics_);
  paint.At(card, [&](kit::PageBuilder& page) {
    page.Card({.id = kPadCard, .gap = gap, .padding = pad}, [&] {
      page.CustomInteractive({.id = kPad, .focusable = false, .needs_slot = false,
                              .height = panel_height},
                             [&](render::Canvas* canvas, const kit::CustomInteraction& pad_input) {
        const auto panel = pad_input.rect;
        const int diameter = ScaleExtent(std::min(panel.width, panel.height), 0.13f, 8, 30);
        const int inset = diameter / 2 + 4;
        const auto track = Box(panel.x + inset, panel.y + inset, panel.width - 2 * inset,
                               panel.height - 2 * inset);
        if (pad_input.input != nullptr && pointer_owner_ == kPad &&
            IsPointer(pad_input.input->type)) {
          const auto& event = *pad_input.input;
          pad_value_ = {PadPercent(event.pos.x, track.x, track.width),
                        PadPercent(event.pos.y, track.y, track.height)};
          pad_pressed_ = event.type != InputEventType::kPointerUp;
        }
        if (canvas != nullptr) {
          DrawPad(*canvas, panel, track, diameter, pad_value_, pad_pressed_, theme, diagnostics_);
        }
      });
      page.HStack({.gap = gap, .height = footer}, [&] {
        page.Icon({.id = kPadBadge, .asset = &icons::kMotion,
                   .color_override = theme.text_secondary, .use_color_override = true,
                   .width = icons::kMotion.width, .height = footer});
        std::snprintf(caption_, sizeof(caption_), "X%03d Y%03d", pad_value_.x, pad_value_.y);
        page.Label({.id = kPadCaption, .text = caption_, .role = TextRole::kCaption,
                    .height = footer});
      });
    });
  });
}

void GalleryApp::DrawDots(const kit::PageContext& context) {
  const PagePainter paint(context, diagnostics_);
  const auto area = layout_.Dots();
  const int pitch = ScaleExtent(area.width, 0.08f, 8, 12);
  const auto strip = CenterBox(area, pitch * kPageCount, area.height);
  const int diameter = ScaleExtent(area.height, 0.38f, 3, 5);
  const int hit_top = std::max<int>(layout_.Content().Bottom(), area.y - 12);
  for (int i = 0; i < kPageCount; ++i) {
    const auto cell = Box(strip.x + i * pitch, strip.y, pitch, strip.height);
    const auto target = Box(cell.x, hit_top, pitch, cell.Bottom() - hit_top);
    const WidgetId id = kDotBase + i;
    paint.At(target, [&](kit::PageBuilder& page) {
      page.CustomInteractive({.id = id, .focusable = false, .needs_slot = false},
                             [&](render::Canvas* canvas, const kit::CustomInteraction&) {
        if (canvas != nullptr) {
          const auto dot = CenterBox(cell, diameter, diameter);
          const auto color = i == page_ ? context.theme->accent : context.theme->disabled;
          diagnostics_.dropped_cmds += !canvas->RoundRect(id, dot, (diameter + 1) / 2, color);
        }
      });
    });
  }
}

}  // namespace mcui::gallery
