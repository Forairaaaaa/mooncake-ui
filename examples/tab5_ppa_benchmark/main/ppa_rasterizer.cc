#include "ppa_rasterizer.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <type_traits>

#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_private/esp_cache_private.h"
#include "esp_timer.h"

#include "mooncake_ui/render/font.h"

namespace tab5 {
namespace {

using namespace mcui::render;

constexpr int64_t kTimeoutUs = 1000000;
constexpr int kMaxPictureDimension = 4095;

ByteRange AllocationRange(const RegisteredAllocation& allocation) {
  const auto begin = reinterpret_cast<uintptr_t>(allocation.alloc_base);
  return {begin, begin + allocation.alloc_bytes};
}

Rect Offset(const Rect& rect, int dx, int dy) {
  return {static_cast<int16_t>(rect.x + dx), static_cast<int16_t>(rect.y + dy), rect.width,
          rect.height};
}

bool EqualRect(const Rect& a, const Rect& b) {
  return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

bool Integer(float value) { return std::isfinite(value) && value == std::trunc(value); }

bool RotationAndScale(const Matrix2D& m, ppa_srm_rotation_angle_t& angle, float& sx, float& sy) {
  if (!m.IsFinite() || !Integer(m.tx) || !Integer(m.ty) || m.a * m.d - m.b * m.c <= 0) {
    return false;
  }
  if (m.b == 0 && m.c == 0) {
    angle = m.a > 0 ? PPA_SRM_ROTATION_ANGLE_0 : PPA_SRM_ROTATION_ANGLE_180;
    sx = std::abs(m.a);
    sy = std::abs(m.d);
  } else if (m.a == 0 && m.d == 0) {
    angle = m.b < 0 ? PPA_SRM_ROTATION_ANGLE_90 : PPA_SRM_ROTATION_ANGLE_270;
    sx = std::abs(m.b);
    sy = std::abs(m.c);
  } else {
    return false;
  }
  return sx > 0 && sy > 0 && sx < 256 && sy < 256 && Integer(sx * 16) && Integer(sy * 16);
}

bool ExactBounds(const Matrix2D& m, const Rect& rect, Rect& result) {
  const PointF a = m.TransformPoint({static_cast<float>(rect.x), static_cast<float>(rect.y)});
  const PointF b =
      m.TransformPoint({static_cast<float>(rect.Right()), static_cast<float>(rect.Bottom())});
  const float left = std::min(a.x, b.x);
  const float top = std::min(a.y, b.y);
  const float right = std::max(a.x, b.x);
  const float bottom = std::max(a.y, b.y);
  constexpr float kMin = std::numeric_limits<int16_t>::min();
  constexpr float kMax = std::numeric_limits<int16_t>::max();
  if (!Integer(left) || !Integer(top) || !Integer(right) || !Integer(bottom) || left < kMin ||
      top < kMin || right > kMax || bottom > kMax || right - left > kMax || bottom - top > kMax) {
    return false;
  }
  result = {static_cast<int16_t>(left), static_cast<int16_t>(top),
            static_cast<int16_t>(right - left), static_cast<int16_t>(bottom - top)};
  return !result.Empty();
}

ppa_in_pic_blk_config_t InPicture(const RegisteredAllocation& parent, const Rect& block) {
  ppa_in_pic_blk_config_t config{};
  config.buffer = parent.alloc_base;
  config.pic_w = parent.parent_stride_bytes / BytesPerPixel(parent.format);
  config.pic_h = parent.parent_height;
  config.block_w = block.width;
  config.block_h = block.height;
  config.block_offset_x = block.x;
  config.block_offset_y = block.y;
  return config;
}

ppa_out_pic_blk_config_t OutPicture(const RegisteredAllocation& parent, const Rect& block) {
  ppa_out_pic_blk_config_t config{};
  config.buffer = parent.alloc_base;
  config.buffer_size = parent.alloc_bytes;
  config.pic_w = parent.parent_stride_bytes / BytesPerPixel(parent.format);
  config.pic_h = parent.parent_height;
  config.block_offset_x = block.x;
  config.block_offset_y = block.y;
  return config;
}

}

using namespace mcui::render;

CacheAlignment CacheAlignment::Query(bool inject_failure) {
  CacheAlignment alignment;
  if (inject_failure || esp_cache_get_alignment(MALLOC_CAP_SPIRAM, &alignment.psram) != ESP_OK ||
      esp_cache_get_alignment(MALLOC_CAP_INTERNAL, &alignment.sram) != ESP_OK ||
      !std::has_single_bit(alignment.psram) || !std::has_single_bit(alignment.sram) ||
      alignment.psram < 16 || alignment.sram < 16) {
    return {};
  }
  return alignment;
}

[[noreturn]] void PpaFatalFault(const char* reason) {
  ESP_LOGE("tab5_ppa", "PPA_FATAL: %s", reason);
  std::abort();
}

bool SameView(const SurfaceView& a, const SurfaceView& b) {
  return a.data == b.data && a.width == b.width && a.height == b.height &&
         a.stride_bytes == b.stride_bytes && a.format == b.format;
}

bool CacheSync(void* base, std::size_t bytes, int flags, PpaFrameCounters& counters) {
  const int64_t start = esp_timer_get_time();
  const esp_err_t result = esp_cache_msync(base, bytes, flags);
  ++counters.explicit_cache_sync_calls;
  counters.explicit_cache_sync_bytes += bytes;
  counters.explicit_cache_sync_us += esp_timer_get_time() - start;
  return result == ESP_OK;
}

void PpaSignal::Init() { semaphore_ = xSemaphoreCreateBinaryStatic(&semaphore_storage_); }

bool PpaSignal::Attach(ppa_client_handle_t client) {
  ppa_event_callbacks_t callbacks{};
  callbacks.on_trans_done = OnDone;
  return semaphore_ != nullptr && ppa_client_register_event_callbacks(client, &callbacks) == ESP_OK;
}

bool PpaSignal::OnDone(ppa_client_handle_t, ppa_event_data_t*, void* user_data) {
  auto& token = *static_cast<Token*>(user_data);
  const SemaphoreHandle_t semaphore = token.signal->semaphore_;
  token.completed.store(true, std::memory_order_release);
  BaseType_t wake = pdFALSE;
  xSemaphoreGiveFromISR(semaphore, &wake);
  return wake == pdTRUE;
}

void PpaSignal::Wait(std::atomic<bool>& completed, PpaFrameCounters& counters,
                     int64_t deadline_us) {
  const int64_t start = esp_timer_get_time();
  const int64_t deadline = deadline_us == 0 ? start + kTimeoutUs : deadline_us;
  while (!completed.load(std::memory_order_acquire)) {
    const int64_t remaining = deadline - esp_timer_get_time();
    if (remaining <= 0) {
      PpaFatalFault("PPA completion timeout");
    }
    xSemaphoreTake(semaphore_, pdMS_TO_TICKS((remaining + 999) / 1000));
  }
  counters.ppa_wait_us += esp_timer_get_time() - start;
}

PpaRasterizer::~PpaRasterizer() { Disable(); }

bool PpaRasterizer::Init(CacheAlignment alignment) {
  if (!alignment.valid()) {
    return false;
  }
  alignment_ = alignment;
  signal_.Init();
  constexpr ppa_operation_t kOperations[] = {PPA_OPERATION_FILL, PPA_OPERATION_BLEND,
                                             PPA_OPERATION_SRM};
  for (std::size_t i = 0; i < clients_.size(); ++i) {
    ppa_client_config_t config{};
    config.oper_type = kOperations[i];
    config.max_pending_trans_num = kSlots;
    config.data_burst_length = PPA_DATA_BURST_LENGTH_128;
    if (ppa_register_client(&config, &clients_[i]) != ESP_OK || !signal_.Attach(clients_[i])) {
      Disable();
      return false;
    }
  }
  enabled_ = true;
  return true;
}

void PpaRasterizer::Disable() {
  Drain();
  for (auto& allocation : allocations_) {
    ToCpu(allocation);
    allocation = {};
  }
  for (auto& client : clients_) {
    if (client != nullptr) {
      if (ppa_unregister_client(client) != ESP_OK) {
        PpaFatalFault("failed to release an idle raster client");
      }
      client = nullptr;
    }
  }
  enabled_ = false;
}

bool PpaRasterizer::Register(const RegisteredAllocation& allocation) {
  const auto base = reinterpret_cast<uintptr_t>(allocation.alloc_base);
  const bool external = allocation.memory_domain == MemoryDomain::kPsramRequired;
  const auto line = external ? alignment_.psram : std::max(alignment_.psram, alignment_.sram);
  const int bpp = BytesPerPixel(allocation.format);
  std::size_t picture_bytes = 0;
  if (!enabled_ || base == 0 || base % line != 0 || allocation.alloc_bytes % line != 0 ||
      allocation.alloc_bytes > std::numeric_limits<uintptr_t>::max() - base ||
      (allocation.format != PixelFormat::kRgb565 && allocation.format != PixelFormat::kAlpha8) ||
      allocation.parent_width <= 0 || allocation.parent_height <= 0 ||
      allocation.parent_height > kMaxPictureDimension ||
      allocation.parent_stride_bytes < allocation.parent_width * bpp ||
      allocation.parent_stride_bytes % bpp != 0 ||
      allocation.parent_stride_bytes / bpp > kMaxPictureDimension ||
      !CheckedMulSize(allocation.parent_stride_bytes, allocation.parent_height, picture_bytes) ||
      picture_bytes > allocation.alloc_bytes) {
    return false;
  }
  const auto last = reinterpret_cast<const void*>(base + allocation.alloc_bytes - 1);
  if (external ? !esp_ptr_external_ram(allocation.alloc_base) || !esp_ptr_external_ram(last)
               : allocation.memory_domain != MemoryDomain::kDmaSram ||
                     !esp_ptr_internal(allocation.alloc_base) || !esp_ptr_internal(last)) {
    return false;
  }
  RegisteredAllocation* slot = nullptr;
  for (auto& entry : allocations_) {
    if (entry.alloc_base == nullptr && slot == nullptr) {
      slot = &entry;
    } else if (AllocationRange(entry).Overlaps(AllocationRange(allocation))) {
      return false;
    }
  }
  if (slot == nullptr) {
    return false;
  }
  if (!allocation.writable && !CacheSync(allocation.alloc_base, allocation.alloc_bytes,
                                         ESP_CACHE_MSYNC_FLAG_DIR_C2M, counters_)) {
    return false;
  }
  *slot = allocation;
  slot->owner = Owner::kCpu;
  slot->read_borrows = 0;
  slot->write_borrows = 0;
  slot->needs_m2c = false;
  slot->write_view = {};
  return true;
}

const RegisteredAllocation* PpaRasterizer::Inspect(const void* base) const {
  const auto it = std::find_if(allocations_.begin(), allocations_.end(),
                               [base](const auto& entry) { return entry.alloc_base == base; });
  return base != nullptr && it != allocations_.end() ? &*it : nullptr;
}

RegisteredAllocation* PpaRasterizer::Find(const void* address) {
  const auto value = reinterpret_cast<uintptr_t>(address);
  for (auto& parent : allocations_) {
    const ByteRange range = AllocationRange(parent);
    if (range.begin <= value && value < range.end) {
      return &parent;
    }
  }
  return nullptr;
}

PpaRasterizer::Block PpaRasterizer::Locate(const SurfaceView& view) {
  auto* parent = Find(view.data);
  if (parent == nullptr || !view.Valid() || view.format != parent->format ||
      view.stride_bytes != parent->parent_stride_bytes) {
    return {};
  }
  const auto offset = reinterpret_cast<uintptr_t>(view.data) - AllocationRange(*parent).begin;
  const auto bpp = BytesPerPixel(view.format);
  const auto y = offset / view.stride_bytes;
  const auto horizontal = offset % view.stride_bytes;
  const auto x = horizontal / bpp;
  if (horizontal % bpp != 0 || x + view.width > parent->parent_width ||
      y + view.height > parent->parent_height) {
    return {};
  }
  return {parent, {static_cast<int16_t>(x), static_cast<int16_t>(y), view.width, view.height}};
}

bool PpaRasterizer::SafeWindow(const Block& block) const {
  if (block.parent == nullptr) {
    return false;
  }
  const auto& p = *block.parent;
  if (!Rect{0, 0, p.parent_width, p.parent_height}.Contains(block.rect)) {
    return false;
  }
  const std::size_t stride = p.parent_stride_bytes;
  const std::size_t end = stride * (block.rect.y + block.rect.height);
  const std::size_t alignment = alignment_.psram;
  std::size_t rounded_end = 0;
  return CheckedAddSize(end, alignment - 1, rounded_end) &&
         (rounded_end & ~(alignment - 1)) <= p.alloc_bytes;
}

bool PpaRasterizer::ToDevice(RegisteredAllocation& allocation) {
  if (allocation.owner == Owner::kDevice) {
    return true;
  }
  if (allocation.writable && !CacheSync(allocation.alloc_base, allocation.alloc_bytes,
                                        ESP_CACHE_MSYNC_FLAG_DIR_C2M, counters_)) {
    return false;
  }
  allocation.owner = Owner::kDevice;
  return true;
}

void PpaRasterizer::ToCpu(RegisteredAllocation& allocation) {
  if (allocation.read_borrows != 0 || allocation.write_borrows != 0) {
    Drain();
  }
  if (allocation.needs_m2c && !CacheSync(allocation.alloc_base, allocation.alloc_bytes,
                                         ESP_CACHE_MSYNC_FLAG_DIR_M2C, counters_)) {
    PpaFatalFault("raster cache M2C failed");
  }
  allocation.needs_m2c = false;
  allocation.owner = Owner::kCpu;
  allocation.write_view = {};
}

void PpaRasterizer::Release(Transaction& transaction) {
  auto& target = *transaction.target.parent;
  --target.write_borrows;
  if (transaction.operation == Operation::kBlend) {
    --target.read_borrows;
  }
  if (auto* source = transaction.source.parent; source != nullptr) {
    --source->read_borrows;
    if (source->read_borrows == 0 && source->write_borrows == 0 && !source->needs_m2c) {
      source->owner = Owner::kCpu;
    }
  }
  transaction.target = {};
  transaction.source = {};
  --pending_[static_cast<std::size_t>(transaction.operation)];
}

void PpaRasterizer::Collect() {
  for (auto& client : transactions_) {
    for (auto& transaction : client) {
      if (transaction.target.parent != nullptr &&
          transaction.token.completed.load(std::memory_order_acquire)) {
        Release(transaction);
      }
    }
  }
}

void PpaRasterizer::Drain() {
  const int64_t deadline = esp_timer_get_time() + kTimeoutUs;
  for (auto& client : transactions_) {
    for (auto& transaction : client) {
      if (transaction.target.parent != nullptr) {
        signal_.Wait(transaction.token.completed, counters_, deadline);
        Release(transaction);
      }
    }
  }
}

template <typename Config>
bool PpaRasterizer::Submit(Operation operation, Config& config, const Block& target,
                           const Block& source, const SurfaceView& target_view) {
  if (!SafeWindow(target) || (source.parent != nullptr && !SafeWindow(source))) {
    return false;
  }
  auto& dst = *target.parent;
  auto* src = source.parent;
  const std::size_t index = static_cast<std::size_t>(operation);
  if (consume_completions_) {
    Collect();
  }
  if (pending_[index] == kSlots) {
    ++queue_full_drains_;
    Drain();
  }
  if (dst.needs_m2c && !SameView(dst.write_view, target_view)) {
    ToCpu(dst);
  }
  const bool sr_engine = operation == Operation::kSrm;
  bool conflict = (src != nullptr && src->write_borrows != 0) ||
                  (operation == Operation::kBlend && dst.write_borrows != 0) ||
                  dst.read_borrows != 0;
  for (const auto& client : transactions_) {
    for (const auto& txn : client) {
      if (txn.target.parent == nullptr) {
        continue;
      }
      conflict |= (txn.operation == Operation::kSrm) != sr_engine ||
                  (txn.target.parent == &dst && txn.target.rect.y < target.rect.Bottom() &&
                   target.rect.y < txn.target.rect.Bottom());
    }
  }
  if (conflict) {
    Drain();
  }
  if (src != nullptr && !ToDevice(*src)) {
    return false;
  }
  if (!ToDevice(dst)) {
    if (src != nullptr && src->read_borrows == 0 && !src->needs_m2c) {
      ToCpu(*src);
    }
    return false;
  }

  auto& slots = transactions_[index];
  auto& transaction = *std::find_if(slots.begin(), slots.end(), [](const Transaction& txn) {
    return txn.target.parent == nullptr;
  });
  const bool old_needs_m2c = dst.needs_m2c;
  const SurfaceView old_view = dst.write_view;
  dst.needs_m2c = true;
  dst.write_view = target_view;
  ++dst.write_borrows;
  if (operation == Operation::kBlend) {
    ++dst.read_borrows;
  }
  if (src != nullptr) {
    ++src->read_borrows;
  }
  transaction.target = target;
  transaction.source = source;
  transaction.operation = operation;
  transaction.sequence = ++sequence_;
  transaction.token.signal = &signal_;
  transaction.token.completed.store(false, std::memory_order_relaxed);
  ++pending_[index];

  config.mode = PPA_TRANS_MODE_NON_BLOCKING;
  config.user_data = &transaction.token;
  const int64_t start = esp_timer_get_time();
  esp_err_t result;
  if constexpr (std::is_same_v<Config, ppa_fill_oper_config_t>) {
    result = ppa_do_fill(clients_[index], &config);
  } else if constexpr (std::is_same_v<Config, ppa_blend_oper_config_t>) {
    result = ppa_do_blend(clients_[index], &config);
  } else {
    result = ppa_do_scale_rotate_mirror(clients_[index], &config);
  }
  counters_.ppa_submit_us += esp_timer_get_time() - start;
  if (result == ESP_ERR_INVALID_ARG) {
    --sequence_;
    dst.needs_m2c = old_needs_m2c;
    dst.write_view = old_view;
    Release(transaction);
    if (dst.write_borrows == 0 && dst.read_borrows == 0 && !dst.needs_m2c) {
      ToCpu(dst);
    }
    return false;
  }
  if (result != ESP_OK) {
    PpaFatalFault("PPA submission failed without a safe rollback");
  }
  queue_high_water_ = std::max(queue_high_water_, static_cast<uint32_t>(pending_[index]));
  return true;
}

bool PpaRasterizer::Fill(const Block& target, const SurfaceView& view, Color color) {
  ppa_fill_oper_config_t config{};
  config.out = OutPicture(*target.parent, target.rect);
  config.out.fill_cm = PPA_FILL_COLOR_MODE_RGB565;
  config.fill_block_w = target.rect.width;
  config.fill_block_h = target.rect.height;
  config.fill_argb_color.b = color.b;
  config.fill_argb_color.g = color.g;
  config.fill_argb_color.r = color.r;
  config.fill_argb_color.a = 255;
  if (!Submit(Operation::kFill, config, target, {}, view)) {
    return false;
  }
  ++counters_.raster_fill_ops;
  return true;
}

bool PpaRasterizer::Srm(const Block& target, const Block& source, const SurfaceView& view,
                        ppa_srm_rotation_angle_t angle, float sx, float sy) {
  ppa_srm_oper_config_t config{};
  config.in = InPicture(*source.parent, source.rect);
  config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  config.out = OutPicture(*target.parent, target.rect);
  config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  config.rotation_angle = angle;
  config.scale_x = sx;
  config.scale_y = sy;
  if (!Submit(Operation::kSrm, config, target, source, view)) {
    return false;
  }
  if (sx != 1 || sy != 1) {
    ++counters_.raster_srm_scale_ops;
  } else if (angle == PPA_SRM_ROTATION_ANGLE_0) {
    ++counters_.raster_srm_copy_ops;
  } else {
    ++counters_.raster_srm_rotate_ops;
  }
  return true;
}

bool PpaRasterizer::Blend(const Block& target, const Block& source, const SurfaceView& view,
                          Color color, bool mask) {
  ppa_blend_oper_config_t config{};
  config.in_bg = InPicture(*target.parent, target.rect);
  config.in_bg.blend_cm = PPA_BLEND_COLOR_MODE_RGB565;
  config.in_fg = InPicture(*source.parent, source.rect);
  config.in_fg.blend_cm = mask ? PPA_BLEND_COLOR_MODE_A8 : PPA_BLEND_COLOR_MODE_RGB565;
  config.out = OutPicture(*target.parent, target.rect);
  config.out.blend_cm = PPA_BLEND_COLOR_MODE_RGB565;
  if (!mask) {
    config.fg_alpha_update_mode = PPA_ALPHA_FIX_VALUE;
    config.fg_alpha_fix_val = color.a;
  } else {
    config.fg_fix_rgb_val.b = color.b;
    config.fg_fix_rgb_val.g = color.g;
    config.fg_fix_rgb_val.r = color.r;
    if (color.a < 255) {
      config.fg_alpha_update_mode = PPA_ALPHA_SCALE;
      config.fg_alpha_scale_ratio = static_cast<float>(color.a) / 255;
    }
  }
  if (!Submit(Operation::kBlend, config, target, source, view)) {
    return false;
  }
  ++(mask ? counters_.raster_blend_a8_ops : counters_.raster_blend_rgb565_ops);
  return true;
}

bool PpaRasterizer::BlitSurface(const Block& target, const SurfaceView& view, const Rect& clip,
                                const DrawCmd& cmd) {
  const auto& blit = cmd.payload.blit_surface;
  if (blit.src.format != PixelFormat::kRgb565) {
    return false;
  }
  Block source = Locate(blit.src);
  if (source.parent == nullptr || source.parent == target.parent) {
    return false;
  }
  ppa_srm_rotation_angle_t angle;
  float sx = 0;
  float sy = 0;
  Matrix2D inverse;
  if (!RotationAndScale(blit.transform, angle, sx, sy) || !blit.transform.Invert(inverse)) {
    return false;
  }
  const bool approximate = policy_ == PpaPolicy::kExperimentalApprox;
  const Rect source_bounds{0, 0, blit.src.width, blit.src.height};
  if (sx == 1 && sy == 1) {
    Rect local;
    if (blit.transform.a * blit.transform.d - blit.transform.b * blit.transform.c != 1 ||
        !ExactBounds(inverse, clip, local) || !source_bounds.Contains(local)) {
      return false;
    }
    source.rect = Offset(local, source.rect.x, source.rect.y);
    if (blit.opacity == 255) {
      return Srm(target, source, view, angle, sx, sy);
    }
    if (approximate && blit.opacity > 0 && angle == PPA_SRM_ROTATION_ANGLE_0 &&
        cmd.blend_mode == BlendMode::kSrcOver) {
      Color color{};
      color.a = blit.opacity;
      return Blend(target, source, view, color, false);
    }
    return false;
  }

  Rect transformed;
  if (!approximate || blit.opacity != 255 || blit.sample_mode != SampleMode::kBilinear ||
      blit.edge_mode != EdgeMode::kClamp || !Integer(blit.src.width * sx) ||
      !Integer(blit.src.height * sy) || !ExactBounds(blit.transform, source_bounds, transformed) ||
      !EqualRect(transformed, clip)) {
    return false;
  }
  return Srm(target, source, view, angle, sx, sy);
}

bool PpaRasterizer::Dispatch(const Block& target, const SurfaceView& view, const Rect& clip,
                             const DrawCmd& cmd) {
  if (cmd.type == CmdType::kFillRect) {
    return cmd.color.a == 255 && Fill(target, view, cmd.color);
  }
  if (cmd.type == CmdType::kBlitSurface) {
    return BlitSurface(target, view, clip, cmd);
  }

  SurfaceView source_view;
  Point dst;
  if (cmd.type == CmdType::kBlit && cmd.color.a == 255) {
    const auto& blit = cmd.payload.blit;
    source_view = SurfaceView::FromRgb565(blit.pixels, blit.src_w, blit.src_h, blit.src_stride);
    dst = blit.dst;
  } else if (cmd.type == CmdType::kAlphaMask && policy_ == PpaPolicy::kExperimentalApprox &&
             cmd.blend_mode == BlendMode::kSrcOver && cmd.payload.alpha_mask.bpp == 8) {
    if (cmd.color.a == 0) {
      return true;
    }
    const auto& mask = cmd.payload.alpha_mask;
    source_view =
        SurfaceView::FromAlpha8(mask.mask_data, mask.src_w, mask.src_h, mask.src_stride_bytes);
    dst = mask.dst;
  } else {
    return false;
  }
  Block source = Locate(source_view);
  if (source.parent == nullptr || source.parent == target.parent ||
      !Rect{dst.x, dst.y, source_view.width, source_view.height}.Contains(clip)) {
    return false;
  }
  source.rect = Offset(clip, source.rect.x - dst.x, source.rect.y - dst.y);
  if (cmd.type == CmdType::kBlit) {
    return Srm(target, source, view, PPA_SRM_ROTATION_ANGLE_0, 1, 1);
  }
  return Blend(target, source, view, cmd.color, true);
}

void PpaRasterizer::RecoverSource(const void* address) {
  if (auto* parent = Find(address); parent != nullptr && parent->owner == Owner::kDevice) {
    ToCpu(*parent);
  }
}

void PpaRasterizer::RecoverRange(ByteRange range) {
  for (auto& parent : allocations_) {
    if (parent.owner == Owner::kDevice && range.Overlaps(AllocationRange(parent))) {
      ToCpu(parent);
    }
  }
}

void PpaRasterizer::RecoverSources(const DrawCmd& cmd) {
  if (cmd.alpha_mask != nullptr) {
    RecoverSource(cmd.alpha_mask);
    RecoverRange(cmd.alpha_mask->mask.ByteSpan());
  }
  switch (cmd.type) {
    case CmdType::kBlit: {
      const auto& blit = cmd.payload.blit;
      RecoverRange(
          SurfaceView::FromRgb565(blit.pixels, blit.src_w, blit.src_h, blit.src_stride).ByteSpan());
      break;
    }
    case CmdType::kBlitSurface:
      RecoverRange(cmd.payload.blit_surface.src.ByteSpan());
      break;
    case CmdType::kAlphaMask: {
      const auto& mask = cmd.payload.alpha_mask;
      if (mask.src_w > 0 && (mask.bpp == 1 || mask.bpp == 4 || mask.bpp == 8)) {
        const auto row_bytes = static_cast<int16_t>((mask.src_w * mask.bpp + 7) / 8);
        RecoverRange(
            SurfaceView::FromAlpha8(mask.mask_data, row_bytes, mask.src_h, mask.src_stride_bytes)
                .ByteSpan());
      }
      break;
    }
    case CmdType::kText: {
      if (const auto* font = cmd.payload.text.font; font != nullptr) {
        RecoverSource(font);
        RecoverSource(font->glyphs);
        RecoverSource(font->bitmap_data);
      }
      break;
    }
    case CmdType::kFillPath:
    case CmdType::kStrokePath: {
      const auto& vector = cmd.payload.vector_path;
      RecoverSource(vector.path.verbs);
      RecoverSource(vector.path.points);
      if (cmd.type == CmdType::kStrokePath) {
        RecoverSource(vector.stroke.pattern);
      }
      const auto& paint = vector.paint;
      switch (paint.type) {
        case PaintType::kLinearGradient:
          RecoverSource(paint.shader.linear);
          break;
        case PaintType::kRadialGradient:
          RecoverSource(paint.shader.radial);
          break;
        case PaintType::kConicGradient:
          RecoverSource(paint.shader.conic);
          break;
        case PaintType::kPattern:
          if (paint.shader.pattern != nullptr) {
            RecoverSource(paint.shader.pattern);
            RecoverRange(paint.shader.pattern->surface.ByteSpan());
          }
          break;
        case PaintType::kSolid:
          break;
      }
      break;
    }
    default:
      break;
  }
}

RenderStatus PpaRasterizer::PrepareFrame(const DisplayList& list, const Rect& screen) {
  return software_.PrepareFrame(list, screen);
}

void PpaRasterizer::FillRectRaw(const Surface& target, const Point& origin, const Rect& clip,
                                Color color, const IMaskSpanProvider* mask) {
  if (enabled_ && target.format == PixelFormat::kRgb565 && mask == nullptr) {
    const Rect screen = clip.Intersect({origin.x, origin.y, target.width, target.height});
    if (screen.Empty()) {
      return;
    }
    const auto view = SurfaceView::FromSurface(target);
    Block block = Locate(view);
    if (block.parent != nullptr && block.parent->writable && screen.Area() >= kMinPpaAreaPx) {
      block.rect = Offset(screen, block.rect.x - origin.x, block.rect.y - origin.y);
      if (Fill(block, view, color)) {
        return;
      }
    }
  }
  FinishSurface(target);
  RecoverRange(target.ByteSpan());
  ++counters_.sw_fallback_ops;
  software_.FillRectRaw(target, origin, clip, color, mask);
}

void PpaRasterizer::Draw(const Surface& target, const Point& origin, const Rect& clip,
                         const DrawCmd& cmd, const IMaskSpanProvider* mask) {
  if (enabled_ && target.format == PixelFormat::kRgb565 && mask == nullptr &&
      cmd.alpha_mask == nullptr && !cmd.dither &&
      (cmd.blend_mode == BlendMode::kSrcOver || cmd.blend_mode == BlendMode::kSrc)) {
    const Rect sw_clip =
        clip.Intersect(cmd.bounds).Intersect({origin.x, origin.y, target.width, target.height});
    if (sw_clip.Empty()) {
      return;
    }
    const Rect screen = sw_clip.Intersect(cmd.clip);
    const auto view = SurfaceView::FromSurface(target);
    Block block = Locate(view);
    // Direct Draw callers can supply a clip wider than cmd.clip. In that case SW defines the
    // result.
    if (block.parent != nullptr && block.parent->writable && screen.Area() >= kMinPpaAreaPx &&
        EqualRect(screen, sw_clip)) {
      block.rect = Offset(screen, block.rect.x - origin.x, block.rect.y - origin.y);
      if (Dispatch(block, view, screen, cmd)) {
        return;
      }
    }
  }
  FinishSurface(target);
  RecoverRange(target.ByteSpan());
  RecoverSources(cmd);
  ++counters_.sw_fallback_ops;
  software_.Draw(target, origin, clip, cmd, mask);
}

void PpaRasterizer::FinishSurface(const Surface& target) {
  ++counters_.finish_calls;
  auto* parent = Find(target.BytesData());
  if (parent == nullptr || !parent->needs_m2c ||
      !SameView(parent->write_view, SurfaceView::FromSurface(target))) {
    return;
  }
  ++matched_finishes_;
  if (parent->read_borrows != 0 || parent->write_borrows != 0) {
    ++counters_.finish_waits;
  }
  ToCpu(*parent);
}

}
