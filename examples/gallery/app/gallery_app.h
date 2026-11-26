#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "mooncake_ui/core/focus.h"
#include "mooncake_ui/core/gesture.h"
#include "mooncake_ui/core/hit_test.h"
#include "mooncake_ui/core/input.h"
#include "mooncake_ui/core/state_store.h"
#include "mooncake_ui/core/transition.h"
#include "mooncake_ui/kit/builder.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/display_backend.h"
#include "mooncake_ui/render/owned_surface.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"
#include "rounded_rect_mask.h"
#include "spring_layout.h"

namespace mcui::gallery {

struct FrameReport {
  render::RenderStatus status = render::RenderStatus::kIdle;
  render::FrameStats stats{};
  kit::PageDiagnostics diagnostics{};
  int page_index = 0;
  int page_count = 8;
  bool dark_theme = false;
  bool animating = false;
};

class GalleryApp {
 public:
  static constexpr int kPageCount = 8;
  static constexpr int16_t kMinWidth = 160;
  static constexpr int16_t kMinHeight = 160;
  static constexpr int16_t kMaxWidth = 1200;
  static constexpr int16_t kMaxHeight = 900;

  GalleryApp() = default;

  bool Init(render::IDisplayBackend& backend, int16_t width, int16_t height, int16_t corner_radius);
  bool Resize(render::IDisplayBackend& backend, int16_t width, int16_t height,
              int16_t corner_radius);

  void HandleInput(const core::InputEvent& event);
  void SetPage(int index, bool animate = true);
  void SetDarkTheme(bool dark);
  int PageIndex() const;
  bool DarkTheme() const;
  const RoundedRectMask& Mask() const;

  FrameReport TickAndRender(render::IDisplayBackend& backend, uint32_t dt_ms);

 private:
  GalleryApp(GalleryApp&&) = delete;

  static constexpr std::size_t kCommandCapacity = 256;
  static constexpr std::size_t kHitCapacity = 24;
#if MCUI_RENDER_TTF
  static constexpr std::size_t kGlyphCapacity = 128;
  static constexpr int kGlyphCell = 72;
#endif

  kit::Theme MakeTheme() const;
  void RandomizeNumber();
  void ResetInteraction();
  void ClearSnapshots();
  bool Capture(render::OwnedSurface& snapshot);
  bool WantsFrame() const;
  void BuildPage(uint32_t dt_ms, const core::InputEvent* input = nullptr,
                 const core::GestureEvent* gesture = nullptr);
  void DrawControls(const kit::PageContext& context);
  void DrawListPage(const kit::PageContext& context);
  void DrawCanvasPage(const kit::PageContext& context);
  void DrawDots(const kit::PageContext& context);

  render::IDisplayBackend* backend_ = nullptr;
  RoundedRectMask mask_{};
  SpringLayout layout_{};
  render::Rect viewport_{};
  render::StdHeapAllocator allocator_{};
  render::OwnedSurface primary_{};
  render::OwnedSurface from_snapshot_{};
  render::OwnedSurface to_snapshot_{};
  core::SnapshotTransition transition_{};
  uint32_t snapshot_version_ = 0;
  render::SoftwareRasterizer rasterizer_{};
#if MCUI_RENDER_TTF
  render::TtfFont font_{};
  std::array<render::TtfGlyphSlot, kGlyphCapacity> glyph_slots_{};
  std::array<uint8_t, kGlyphCapacity * kGlyphCell * kGlyphCell> glyph_atlas_{};
  alignas(std::max_align_t) std::array<std::byte, 64 * 1024> glyph_scratch_{};
  render::TtfGlyphCache glyph_cache_{glyph_slots_.data(), glyph_slots_.size(), glyph_atlas_.data(),
                                     glyph_atlas_.size(), kGlyphCell, kGlyphCell};
#endif
  std::array<render::DrawCmd, kCommandCapacity> commands_{};
  std::array<render::DrawCmd, kCommandCapacity> prev_commands_{};
  render::DisplayList list_{commands_.data(), commands_.size()};
  std::optional<render::Compositor> compositor_{};

  std::array<core::HitEntry, kHitCapacity> hit_storage_a_{};
  std::array<core::HitEntry, kHitCapacity> hit_storage_b_{};
  core::HitRegistry hits_{hit_storage_a_.data(), hit_storage_a_.size()};
  core::HitRegistry next_hits_{hit_storage_b_.data(), hit_storage_b_.size()};
  std::array<core::WidgetStateSlot, kHitCapacity> slots_{};
  core::UiStateStore state_store_{slots_.data(), slots_.size()};
  core::FocusManager focus_{};
  core::GestureRecognizer gestures_{{}};
  core::WidgetId pointer_owner_ = core::kInvalidWidgetId;
  render::Point pointer_start_{};
  bool vertical_drag_claimed_ = false;
  bool pad_pressed_ = false;

  kit::PageDiagnostics diagnostics_{};
  bool redraw_ = true;
  int page_ = 0;
  int theme_choice_ = 1;
  uint32_t taps_ = 0;
  uint32_t confirmations_ = 0;
  bool enabled_ = false;
  int mode_ = 0;
  float range_ = 46.0f;
  int number_ = 90;
  uint32_t random_state_ = 0x9e3779b9u;
  int frequency_ = 2;
  kit::NumberFlowState number_flow_{};
  kit::RollerState roller_{};
  bool list_sound_ = true;
  bool list_motion_ = false;
  float list_light_ = 65.0f;
  std::size_t list_link_ = 0;
  unsigned list_timer_tests_ = 0;
  char list_light_caption_[8]{};
  char list_timer_caption_[24]{};
  render::Point pad_value_{50, 50};
  char caption_[48]{};
};

}
