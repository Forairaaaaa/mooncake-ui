#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "showcase_types.h"

namespace mcui::showcase {

using Clock = uint64_t (*)();

constexpr DisplayCaps CapsFor(const ShowcaseViewport& vp) {
  return {.width = vp.width, .height = vp.height, .align_x = 2, .align_y = 2, .mask = vp.mask};
}

inline Surface RgbSurface(uint16_t* data, int16_t width, int16_t height) {
  return {data, width, height, width};
}

inline bool ValidPresent(const DisplayCaps& caps, const Rect& area, const Surface& src) {
  return Rect{0, 0, caps.width, caps.height}.Contains(area) && src.Valid() &&
         src.width == area.width && src.height == area.height && src.format == caps.format &&
         (area.x | area.y | area.width | area.height) % 2 == 0;
}

class ShowcaseBackend final : public IDisplayBackend {
 public:
  bool Init(ShowcaseAllocator::Domain& allocator, const ShowcaseViewport& viewport,
            bool hold_pixels = true) {
    caps_ = CapsFor(viewport);
    const auto area = static_cast<std::size_t>(viewport.bounds().Area());
    return (!hold_pixels || pixels_.Init(allocator, area)) && rects_.Init(allocator, area / 4);
  }

  DisplayCaps Caps() const override { return caps_; }
  void BeginFrame(const Rect&) override { count_ = 0; }

  void Present(const Rect& area, const Surface& src) override {
    if (!ValidPresent(caps_, area, src) || count_ == rects_.size()) {
      valid_ = false;
      return;
    }
    rects_[count_++] = area;
    if (pixels_.data() == nullptr) {
      return;
    }
    for (int y = area.y; y < area.Bottom(); ++y) {
      const Span span =
          caps_.mask == nullptr ? Span{0, caps_.width} : caps_.mask->RowSpan(Coord(y));
      const int left = std::max(span.x_min, area.x);
      const int right = std::min(span.x_max, area.Right());
      if (left < right) {
        std::memcpy(pixels_.data() + y * caps_.width + left,
                    src.RowBytes(Coord(y - area.y)) + (left - area.x) * 2,
                    (right - left) * sizeof(uint16_t));
      }
    }
  }

  const uint16_t* pixels() const { return pixels_.data(); }
  const Rect* rects() const { return rects_.data(); }
  std::size_t rect_count() const { return count_; }
  bool valid() const { return valid_; }

 private:
  DisplayCaps caps_{};
  ShowcaseBuffer<uint16_t> pixels_;
  ShowcaseBuffer<Rect> rects_;
  std::size_t count_ = 0;
  bool valid_ = true;
};

struct BackendFrame {
  uint32_t begins = 0;
  uint32_t presents = 0;
  uint32_t ends = 0;
  uint32_t transfer_pixels = 0;
  uint32_t visible_pixels = 0;
  uint64_t present_wait = 0;
  uint64_t end_wait = 0;
  uint64_t scheduler_wait = 0;
};

class ObservedBackend final : public IDisplayBackend {
 public:
  ObservedBackend(IDisplayBackend& backend, Clock clock) : backend_(backend), clock_(clock) {}

  void Reset() { frame_ = {}; }
  const BackendFrame& frame() const { return frame_; }
  void SetTiming(bool enabled) { timing_ = enabled; }
  void SetYield(void (*yield)()) {
    yield_ = yield;
    last_yield_ = yield_ == nullptr ? 0 : clock_();
  }
  DisplayCaps Caps() const override { return backend_.Caps(); }

  void BeginFrame(const Rect& area) override {
    ++frame_.begins;
    backend_.BeginFrame(area);
  }

  void WaitSurfaceReady(const Surface& surface) override {
    if (yield_ != nullptr) {
      const auto now = clock_();
      if (now - last_yield_ >= 100000) {
        yield_();
        last_yield_ = clock_();
        frame_.scheduler_wait += last_yield_ - now;
      }
    }
    const uint64_t start = Now();
    backend_.WaitSurfaceReady(surface);
    frame_.present_wait += Now() - start;
  }

  void Present(const Rect& area, const Surface& src) override {
    ++frame_.presents;
    frame_.transfer_pixels += area.Area();
    const auto caps = Caps();
    if (caps.mask == nullptr) {
      frame_.visible_pixels += area.Area();
    } else {
      for (int y = area.y; y < area.Bottom(); ++y) {
        const auto span = caps.mask->RowSpan(Coord(y));
        frame_.visible_pixels +=
            std::max<int>(0, std::min(span.x_max, area.Right()) - std::max(span.x_min, area.x));
      }
    }
    const uint64_t start = Now();
    backend_.Present(area, src);
    frame_.present_wait += Now() - start;
  }

  void EndFrame() override {
    ++frame_.ends;
    const uint64_t start = Now();
    backend_.EndFrame();
    frame_.end_wait += Now() - start;
  }

 private:
  uint64_t Now() const { return timing_ ? clock_() : 0; }

  IDisplayBackend& backend_;
  Clock clock_;
  BackendFrame frame_{};
  bool timing_ = true;
  void (*yield_)() = nullptr;
  uint64_t last_yield_ = 0;
};

class TimingRasterizerProxy final : public IRasterizer {
 public:
  TimingRasterizerProxy(SoftwareRasterizer& rasterizer, Clock clock)
      : rasterizer_(rasterizer), clock_(clock) {}

  void Reset(bool timing) {
    prepare_us_ = 0;
    timing_ = timing;
  }

  uint64_t prepare_us() const { return prepare_us_; }

  RenderStatus PrepareFrame(const DisplayList& list, const Rect& viewport) override {
    const uint64_t start = timing_ ? clock_() : 0;
    const RenderStatus status = rasterizer_.PrepareFrame(list, viewport);
    prepare_us_ += timing_ ? clock_() - start : 0;
    return status;
  }

  void FillRectRaw(const Surface& target, const Point& origin, const Rect& clip, Color color,
                   const IMaskSpanProvider* mask) override {
    rasterizer_.FillRectRaw(target, origin, clip, color, mask);
  }

  void Draw(const Surface& target, const Point& origin, const Rect& clip, const DrawCmd& cmd,
            const IMaskSpanProvider* mask) override {
    rasterizer_.Draw(target, origin, clip, cmd, mask);
  }

 private:
  SoftwareRasterizer& rasterizer_;
  Clock clock_;
  uint64_t prepare_us_ = 0;
  bool timing_ = false;
};

inline uint64_t HashVisible(const ShowcaseViewport& viewport, const uint16_t* pixels) {
  uint64_t hash = kFnvBasis;
  for (int y = 0; y < viewport.height; ++y) {
    const auto span = viewport.RowSpan(Coord(y));
    for (int x = span.x_min; x < span.x_max; ++x) {
      HashBytes(hash, pixels[y * viewport.width + x], 2);
    }
  }
  return hash;
}

}  // namespace mcui::showcase
