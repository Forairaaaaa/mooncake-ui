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

#if MCUI_RENDER_VECTOR
bool EqualPaint(const Paint& a, const Paint& b) {
  if (a.type != b.type || !Equal(a.color, b.color)) {
    return false;
  }
  switch (a.type) {
    case PaintType::kSolid:
      return true;
    case PaintType::kLinearGradient:
      return (a.shader.linear != nullptr) == (b.shader.linear != nullptr);
    case PaintType::kRadialGradient:
      return (a.shader.radial != nullptr) == (b.shader.radial != nullptr);
    case PaintType::kPattern:
      return (a.shader.pattern != nullptr) == (b.shader.pattern != nullptr);
    case PaintType::kConicGradient:
      return (a.shader.conic != nullptr) == (b.shader.conic != nullptr);
  }
  return false;
}

bool EqualVector(const DrawCmd& a, const DrawCmd& b) {
  const auto& lhs = a.payload.vector_path;
  const auto& rhs = b.payload.vector_path;
  const auto& am = lhs.transform;
  const auto& bm = rhs.transform;
  const auto& as = lhs.stroke;
  const auto& bs = rhs.stroke;
  return lhs.paint_hash == rhs.paint_hash && EqualPaint(lhs.paint, rhs.paint) &&
         lhs.path.verbs == rhs.path.verbs && lhs.path.points == rhs.path.points &&
         lhs.path.verb_count == rhs.path.verb_count &&
         lhs.path.point_count == rhs.path.point_count && am.a == bm.a && am.b == bm.b &&
         am.c == bm.c && am.d == bm.d && am.tx == bm.tx && am.ty == bm.ty && as.width == bs.width &&
         as.miter_limit == bs.miter_limit && as.cap == bs.cap && as.join == bs.join &&
         (as.pattern != nullptr) == (bs.pattern != nullptr) && lhs.fill_rule == rhs.fill_rule &&
         lhs.opacity == rhs.opacity;
}
#endif
}

bool DrawCmdContentEquals(const DrawCmd& a, const DrawCmd& b) {
  if ((a.alpha_mask != nullptr) != (b.alpha_mask != nullptr) ||
      a.alpha_mask_hash != b.alpha_mask_hash) {
    return false;
  }
#if MCUI_RENDER_EFFECTS
  if (a.type == CmdType::kCustomPass) {
    return b.type == a.type && a.z_layer == b.z_layer && a.content_version == b.content_version &&
           Equal(a.bounds, b.bounds) && Equal(a.clip, b.clip) &&
           a.payload.custom_pass.fn == b.payload.custom_pass.fn &&
           a.payload.custom_pass.user_data == b.payload.custom_pass.user_data &&
           a.payload.custom_pass.read_radius == b.payload.custom_pass.read_radius;
  }
#endif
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
      if (!Equal(left.origin, right.origin) || left.scale != right.scale ||
          left.font != right.font || left.is_external != right.is_external) {
        return false;
      }
      if (left.is_external) {
        return left.external.len == right.external.len &&
               left.external.hash_lo == right.external.hash_lo &&
               left.external.hash_hi == right.external.hash_hi;
      }
      const auto length = std::min<std::size_t>(left.text_len, sizeof(left.text));
      return left.text_len == right.text_len &&
             std::memcmp(left.text, right.text, length) == 0;
    }
#if MCUI_RENDER_TTF
    case CmdType::kTtfText: {
      const auto& left = a.payload.ttf_text;
      const auto& right = b.payload.ttf_text;
      return left.font_id == right.font_id && left.font_version == right.font_version &&
             left.size_px_x4 == right.size_px_x4 && Equal(left.origin, right.origin) &&
             left.text_len == right.text_len && left.text_hash == right.text_hash &&
             left.ellipsis_dots == right.ellipsis_dots;
    }
#endif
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
             left.opacity == right.opacity && left.edge_mode == right.edge_mode &&
             lhs.a == rhs.a && lhs.b == rhs.b && lhs.c == rhs.c && lhs.d == rhs.d &&
             lhs.tx == rhs.tx && lhs.ty == rhs.ty;
    }
#if MCUI_RENDER_VECTOR
    case CmdType::kFillPath:
    case CmdType::kStrokePath:
      return EqualVector(a, b);
#endif
#if MCUI_RENDER_EFFECTS
    case CmdType::kCustomPass:
      break;
#endif
  }
  return false;
}

DisplayList::DisplayList(DrawCmd* storage, std::size_t capacity)
    : storage_(storage),
      capacity_(std::min<std::size_t>(capacity, std::numeric_limits<int32_t>::max())) {}

void DisplayList::Clear() { count_ = 0; }

bool DisplayList::Push(const DrawCmd& cmd) {
  return TryPush(cmd) == PushStatus::kOk;
}

PushStatus DisplayList::TryPush(const DrawCmd& cmd) {
  if (storage_ == nullptr || count_ == capacity_) {
    return PushStatus::kFull;
  }
  if (FindById(cmd.id) != nullptr) {
    return PushStatus::kDuplicateId;
  }
  storage_[count_++] = cmd;
  return PushStatus::kOk;
}

void DisplayList::Append(const DrawCmd* commands, std::size_t count) {
  if (count != 0) {
    std::copy_n(commands, count, storage_ + count_);
    count_ += count;
  }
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
