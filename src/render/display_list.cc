#include "mooncake_ui/render/display_list.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <type_traits>

namespace mcui::render {
namespace {

constexpr bool Equal(Point a, Point b) { return a.x == b.x && a.y == b.y; }

constexpr bool Equal(const Rect& a, const Rect& b) {
  return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

constexpr bool Equal(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

}

bool DrawCmdContentEquals(const DrawCmd& a, const DrawCmd& b) {
  if (a.type != b.type || a.z_layer != b.z_layer || a.opaque != b.opaque ||
      a.content_version != b.content_version || a.blend_mode != b.blend_mode ||
      a.dither != b.dither || !Equal(a.bounds, b.bounds) || !Equal(a.clip, b.clip) ||
      !Equal(a.color, b.color)) {
    return false;
  }
  switch (a.type) {
    case CmdType::kFillRect:
      return true;
    case CmdType::kRoundRect: {
      const auto& left = a.payload.round_rect;
      const auto& right = b.payload.round_rect;
      return left.radius == right.radius && left.border_width == right.border_width &&
             Equal(left.border_color, right.border_color);
    }
    case CmdType::kLine: {
      const auto& left = a.payload.line;
      const auto& right = b.payload.line;
      return Equal(left.p0, right.p0) && Equal(left.p1, right.p1) &&
             left.thickness == right.thickness;
    }
    case CmdType::kArc: {
      const auto& left = a.payload.arc;
      const auto& right = b.payload.arc;
      return Equal(left.center, right.center) && left.radius == right.radius &&
             left.thickness == right.thickness && left.start_deg_10 == right.start_deg_10 &&
             left.end_deg_10 == right.end_deg_10;
    }
    case CmdType::kText: {
      const auto& left = a.payload.text;
      const auto& right = b.payload.text;
      const auto length = std::min<std::size_t>(left.text_len, sizeof(left.text));
      return Equal(left.origin, right.origin) && left.scale == right.scale &&
             left.text_len == right.text_len && left.font == right.font &&
             std::memcmp(left.text, right.text, length) == 0;
    }
    case CmdType::kBlit: {
      const auto& left = a.payload.blit;
      const auto& right = b.payload.blit;
      return left.pixels == right.pixels && left.src_w == right.src_w &&
             left.src_h == right.src_h && left.src_stride == right.src_stride &&
             Equal(left.dst, right.dst);
    }
    case CmdType::kAlphaMask: {
      const auto& left = a.payload.alpha_mask;
      const auto& right = b.payload.alpha_mask;
      return left.mask_data == right.mask_data && left.src_w == right.src_w &&
             left.src_h == right.src_h && left.src_stride_bytes == right.src_stride_bytes &&
             Equal(left.dst, right.dst) && left.bpp == right.bpp;
    }
    case CmdType::kBlitSurface: {
      const auto& left = a.payload.blit_surface;
      const auto& right = b.payload.blit_surface;
      const Matrix2D& lhs = left.transform;
      const Matrix2D& rhs = right.transform;
      return left.src.data == right.src.data && left.src.width == right.src.width &&
             left.src.height == right.src.height &&
             left.src.stride_bytes == right.src.stride_bytes &&
             left.src.format == right.src.format && left.sample_mode == right.sample_mode &&
             left.opacity == right.opacity && lhs.a == rhs.a && lhs.b == rhs.b && lhs.c == rhs.c &&
             lhs.d == rhs.d && lhs.tx == rhs.tx && lhs.ty == rhs.ty;
    }
  }
  return false;
}

DisplayList::DisplayList(DrawCmd* storage, std::size_t capacity)
    : storage_(storage),
      capacity_(std::min<std::size_t>(capacity, std::numeric_limits<int32_t>::max())) {}

void DisplayList::Clear() { count_ = 0; }

bool DisplayList::Push(const DrawCmd& cmd) {
  if (storage_ == nullptr || count_ == capacity_ || FindById(cmd.id) != nullptr) {
    return false;
  }
  storage_[count_++] = cmd;
  return true;
}

std::size_t DisplayList::Count() const { return count_; }
std::size_t DisplayList::Capacity() const { return capacity_; }
const DrawCmd* DisplayList::Data() const { return storage_; }
DrawCmd* DisplayList::MutableData() { return storage_; }

const DrawCmd* DisplayList::FindById(uint32_t id) const {
  const int32_t index = FindIndexById(id);
  return index < 0 ? nullptr : storage_ + index;
}

int32_t DisplayList::FindIndexById(uint32_t id) const {
  for (std::size_t i = 0; i < count_; ++i) {
    if (storage_[i].id == id) {
      return static_cast<int32_t>(i);
    }
  }
  return -1;
}

bool DisplayList::CopyFrom(const DisplayList& source) {
  static_assert(std::is_trivially_copyable_v<DrawCmd>);
  if (storage_ == nullptr || source.count_ > capacity_) {
    Clear();
    return false;
  }
  if (source.count_ != 0) {
    std::memmove(storage_, source.storage_, source.count_ * sizeof(DrawCmd));
  }
  count_ = source.count_;
  return true;
}

}
