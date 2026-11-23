#pragma once

#include "showcase_backend.h"

namespace mcui::showcase {

class WasmShowcaseBackend final : public IDisplayBackend {
 public:
  bool Init(ShowcaseAllocator& allocator, const ShowcaseViewport& v, bool inject_oom = false) {
    caps_ = CapsFor(v);
    if (inject_oom) allocator.FailNextViewportAllocation();
    const auto count = static_cast<std::size_t>(v.bounds().Area());
    if (!rgba_.Init(allocator.viewport, count * 4) || !dirty_.Init(allocator.viewport, count / 4)) {
      rgba_.Release();
      dirty_.Release();
      return false;
    }
    for (std::size_t i = 0; i < count; ++i) rgba_[i * 4 + 3] = 255;
    return true;
  }

  DisplayCaps Caps() const override { return caps_; }
  void BeginFrame(const Rect&) override { count_ = 0; }

  void Present(const Rect& area, const Surface& src) override {
    if (!ValidPresent(caps_, area, src) || count_ == dirty_.size()) {
      valid_ = false;
      return;
    }
    dirty_[count_++] = area;
    for (int y = area.y; y < area.Bottom(); ++y) {
      const Span active =
          caps_.mask == nullptr ? Span{0, caps_.width} : caps_.mask->RowSpan(Coord(y));
      const uint16_t* in = src.RowPtr(Coord(y - area.y));
      for (int x = std::max<int>(active.x_min, area.x);
           x < std::min<int>(active.x_max, area.Right()); ++x) {
        const uint16_t px = in[x - area.x];
        const uint8_t r = (px >> 11) & 31;
        const uint8_t g = (px >> 5) & 63;
        const uint8_t b = px & 31;
        const auto offset = 4 * (y * caps_.width + x);
        rgba_[offset] = (r << 3) | (r >> 2);
        rgba_[offset + 1] = (g << 2) | (g >> 4);
        rgba_[offset + 2] = (b << 3) | (b >> 2);
      }
    }
  }

  const uint8_t* rgba() const { return rgba_.data(); }
  std::size_t rgba_bytes() const { return rgba_.size(); }
  const Rect* dirty() const { return dirty_.data(); }
  std::size_t dirty_count() const { return count_; }
  bool valid() const { return valid_; }

 private:
  DisplayCaps caps_{};
  ShowcaseBuffer<uint8_t> rgba_;
  ShowcaseBuffer<Rect> dirty_;
  std::size_t count_ = 0;
  bool valid_ = true;
};

}  // namespace mcui::showcase
