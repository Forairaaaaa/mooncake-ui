#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <string_view>

#include "mooncake_ui/render/allocator.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace mcui::showcase {

using namespace mcui::render;

inline constexpr std::size_t kPageCount = 3;
inline constexpr std::size_t kAnimatedFrames = 12;
inline constexpr std::size_t kSampleCount = kAnimatedFrames + 1;
inline constexpr std::size_t kBoardBudget = 184320;
inline constexpr std::size_t kBoardWorkspaceBudget = 126976;
inline constexpr std::size_t kBoardDrawCmdBytes = 144;
inline constexpr std::size_t kCommandCapacity = 128;
inline constexpr int16_t kStripRows = 16;
inline constexpr std::string_view kAssetScriptVersion = "2.0.0";
inline constexpr std::array<const char*, kPageCount> kPageIds{
    "minimal_clock", "pop_print_poster", "frosted_weather"};

enum class ShowcaseMaskShape : uint8_t { kRect = 0, kRound = 1 };
enum class ShowcaseMode : uint8_t { kCorrectness = 0, kPerf = 1 };
enum class Account : uint8_t { kViewport, kScene, kHost };

constexpr bool ValidSize(int width, int height) {
  return width >= 160 && width <= 1024 && height >= 160 && height <= 1024 && width % 2 == 0 &&
         height % 2 == 0;
}

constexpr int16_t Coord(int value) { return static_cast<int16_t>(value); }

struct AllocationStats {
  std::size_t bytes = 0;
  std::size_t blocks = 0;
  std::size_t board_bytes = 0;

  bool operator==(const AllocationStats&) const = default;
};

class ShowcaseAllocator {
 public:
  class Domain final : public IAllocator {
   public:
    Domain(ShowcaseAllocator& allocator, Account account) : owner_(allocator), account_(account) {}

    void* Allocate(const AllocRequest& request) override {
      return owner_.Allocate(account_, request, request.bytes);
    }

    void* AllocateBoardSized(const AllocRequest& request, std::size_t board_bytes) {
      return owner_.Allocate(account_, request, board_bytes);
    }

    void Deallocate(void* pointer, const AllocRequest&) override {
      owner_.Deallocate(account_, pointer);
    }

   private:
    ShowcaseAllocator& owner_;
    Account account_;
  };

  explicit ShowcaseAllocator(IAllocator& backing, std::size_t limit = 0)
      : backing_(backing), limit_(limit) {}

  ShowcaseAllocator(const ShowcaseAllocator&) = delete;
  ShowcaseAllocator& operator=(const ShowcaseAllocator&) = delete;

  const AllocationStats& Stats(Account account) const { return stats_[Index(account)]; }
  std::size_t attempts() const { return attempts_; }
  std::size_t scene_attempts() const { return scene_attempts_; }
  std::size_t strip_peak() const { return strip_peak_; }
  std::size_t scene_peak() const { return scene_peak_; }
  std::size_t scene_max_alloc() const { return scene_max_alloc_; }
  bool healthy() const { return healthy_; }
  void FailNextViewportAllocation() { fail_next_viewport_ = true; }

  void BeginScene(std::size_t fail_at = 0) {
    scene_attempts_ = 0;
    fail_at_ = fail_at;
    scene_peak_ = Stats(Account::kScene).bytes;
    scene_max_alloc_ = 0;
    strip_peak_ = StripBytes();
  }

  bool Empty() const {
    return healthy_ && std::all_of(stats_.begin(), stats_.end(), [](const AllocationStats& stats) {
             return stats == AllocationStats{};
           });
  }

  Domain viewport{*this, Account::kViewport};
  Domain scene{*this, Account::kScene};
  Domain host{*this, Account::kHost};

 private:
  struct Entry {
    void* pointer = nullptr;
    AllocRequest request{};
    std::size_t board_bytes = 0;
    Account account = Account::kViewport;
  };

  static constexpr std::size_t Index(Account account) { return static_cast<std::size_t>(account); }

  std::size_t StripBytes() const {
    return Stats(Account::kViewport).board_bytes + Stats(Account::kScene).board_bytes;
  }

  void* Allocate(Account account, const AllocRequest& request, std::size_t board_bytes) {
    ++attempts_;
    if (account == Account::kViewport && fail_next_viewport_) {
      fail_next_viewport_ = false;
      return nullptr;
    }
    if (account == Account::kScene && ++scene_attempts_ == fail_at_) {
      return nullptr;
    }
    if (!request.Valid() || (account != Account::kHost && limit_ != 0 &&
                             (StripBytes() > limit_ || board_bytes > limit_ - StripBytes()))) {
      return nullptr;
    }
    const auto free = std::find_if(entries_.begin(), entries_.end(),
                                   [](const Entry& entry) { return entry.pointer == nullptr; });
    if (free == entries_.end()) {
      return nullptr;
    }
    void* pointer = backing_.Allocate(request);
    if (pointer == nullptr) {
      return nullptr;
    }
    *free = {pointer, request, board_bytes, account};
    auto& stats = stats_[Index(account)];
    ++stats.blocks;
    stats.bytes += request.bytes;
    stats.board_bytes += board_bytes;
    strip_peak_ = std::max(strip_peak_, StripBytes());
    if (account == Account::kScene) {
      scene_peak_ = std::max(scene_peak_, stats.bytes);
      scene_max_alloc_ = std::max(scene_max_alloc_, request.bytes);
    }
    return pointer;
  }

  void Deallocate(Account account, void* pointer) {
    if (pointer == nullptr) {
      return;
    }
    const auto entry = std::find_if(entries_.begin(), entries_.end(), [pointer](const Entry& item) {
      return item.pointer == pointer;
    });
    if (entry == entries_.end() || entry->account != account) {
      healthy_ = false;
      return;
    }
    auto& stats = stats_[Index(account)];
    --stats.blocks;
    stats.bytes -= entry->request.bytes;
    stats.board_bytes -= entry->board_bytes;
    backing_.Deallocate(pointer, entry->request);
    *entry = {};
  }

  IAllocator& backing_;
  std::size_t limit_;
  std::array<Entry, 48> entries_{};
  std::array<AllocationStats, 3> stats_{};
  std::size_t attempts_ = 0;
  std::size_t scene_attempts_ = 0;
  std::size_t fail_at_ = 0;
  std::size_t strip_peak_ = 0;
  std::size_t scene_peak_ = 0;
  std::size_t scene_max_alloc_ = 0;
  bool healthy_ = true;
  bool fail_next_viewport_ = false;
};

template <typename T>
class ShowcaseBuffer {
 public:
  ShowcaseBuffer() = default;
  ~ShowcaseBuffer() { Release(); }
  ShowcaseBuffer(const ShowcaseBuffer&) = delete;
  ShowcaseBuffer& operator=(const ShowcaseBuffer&) = delete;

  bool Init(ShowcaseAllocator::Domain& allocator, std::size_t count,
            MemoryDomain domain = MemoryDomain::kDefault, std::size_t alignment = alignof(T),
            std::size_t board_element_bytes = sizeof(T)) {
    Release();
    std::size_t bytes = 0;
    std::size_t board_bytes = 0;
    if (!CheckedMulSize(count, sizeof(T), bytes) ||
        !CheckedMulSize(count, board_element_bytes, board_bytes)) {
      return false;
    }
    request_ = {bytes, std::max(alignment, alignof(T)), domain};
    auto* raw = allocator.AllocateBoardSized(request_, board_bytes);
    if (raw == nullptr) {
      return false;
    }
    data_ = ::new (raw) T[count]{};
    allocator_ = &allocator;
    size_ = count;
    return true;
  }

  void Release() {
    if (allocator_ != nullptr) {
      allocator_->Deallocate(data_, request_);
      allocator_ = nullptr;
      data_ = nullptr;
      size_ = 0;
    }
  }

  T* data() const { return data_; }
  std::size_t size() const { return size_; }
  T& operator[](std::size_t index) const { return data_[index]; }

 private:
  static_assert(std::is_trivially_destructible_v<T>);
  ShowcaseAllocator::Domain* allocator_ = nullptr;
  AllocRequest request_{};
  T* data_ = nullptr;
  std::size_t size_ = 0;
};

class CircleMaskProvider final : public IMaskSpanProvider {
 public:
  bool Init(ShowcaseAllocator::Domain& allocator, int width, int height) {
    Release();
    if (!ValidSize(width, height) || !rows_.Init(allocator, height)) {
      return false;
    }
    const int64_t diameter = std::min(width, height);
    for (int y = 0; y < height; ++y) {
      const int64_t dy = 2 * int64_t{y} + 1 - height;
      const int64_t remaining = diameter * diameter - dy * dy;
      int left = 0;
      int right = width / 2;
      while (left < right) {
        const int middle = left + (right - left) / 2;
        const int64_t dx = 2 * int64_t{middle} + 1 - width;
        if (dx * dx <= remaining) {
          right = middle;
        } else {
          left = middle + 1;
        }
      }
      if (left < width / 2) {
        rows_[y] = {Coord(left), Coord(width - left)};
        visible_pixels_ += width - 2 * left;
      }
    }
    return true;
  }

  void Release() {
    rows_.Release();
    visible_pixels_ = 0;
  }

  Span RowSpan(int16_t y) const override {
    return y >= 0 && static_cast<std::size_t>(y) < rows_.size() ? rows_[y] : Span{};
  }

  uint32_t visible_pixels() const { return visible_pixels_; }

 private:
  ShowcaseBuffer<Span> rows_;
  uint32_t visible_pixels_ = 0;
};

struct ShowcaseViewport {
  int16_t width = 320;
  int16_t height = 240;
  ShowcaseMaskShape mask_shape = ShowcaseMaskShape::kRect;
  float scale = 1.0f;
  uint32_t visible_pixels = 76800;
  const IMaskSpanProvider* mask = nullptr;

  Rect bounds() const { return {0, 0, width, height}; }
  bool round() const { return mask_shape == ShowcaseMaskShape::kRound; }
  Span RowSpan(int16_t y) const { return mask == nullptr ? Span{0, width} : mask->RowSpan(y); }
};

inline bool InitViewport(ShowcaseAllocator& allocator, int width, int height,
                         ShowcaseMaskShape shape, CircleMaskProvider& circle,
                         ShowcaseViewport& result) {
  if (!ValidSize(width, height)) {
    return false;
  }
  const float scale = height / 240.0f;
  result = {.width = Coord(width), .height = Coord(height), .mask_shape = shape, .scale = scale};
  if (shape == ShowcaseMaskShape::kRound) {
    if (!circle.Init(allocator.viewport, width, height)) {
      return false;
    }
    result.visible_pixels = circle.visible_pixels();
    result.mask = &circle;
  } else {
    result.visible_pixels = static_cast<uint32_t>(width * height);
  }
  return true;
}

enum class Gate : uint8_t { kNotRun, kPass, kFail };
enum class HashStatus : uint8_t { kNotRun, kRecorded };

struct Sample {
  uint32_t sample_index = 0;
  uint32_t logical_frame = 0;
  bool is_idle = false;
  bool has_hash = false;
  uint64_t hash = 0;
};

struct IdleCheck {
  RenderStatus status = RenderStatus::kInvalidConfig;
  uint32_t dirty_rect_count = 0;
  uint32_t dirty_pixels = 0;
  uint32_t replayed_pixels = 0;
  uint32_t backend_begin_delta = 0;
  uint32_t backend_present_delta = 0;
  uint32_t backend_end_delta = 0;

  bool Passed() const {
    return status == RenderStatus::kIdle && dirty_rect_count == 0 && dirty_pixels == 0 &&
           replayed_pixels == 0 && backend_begin_delta == 0 && backend_present_delta == 0 &&
           backend_end_delta == 0;
  }
};

struct Gates {
  Gate direct_strip_equal = Gate::kNotRun;
  Gate fullframe_ref_equal = Gate::kNotRun;
  Gate independent_assertions = Gate::kNotRun;
  Gate motion_bounds_verified = Gate::kNotRun;
  Gate idle_frame_verified = Gate::kNotRun;
  std::size_t showcase_hot_path_allocs = 0;
  std::size_t global_hot_path_allocs = 0;
  std::size_t live_allocs_after_exit = 0;
};

struct Timing {
  double enter_total = 0;
  double enter_decode = 0;
  double enter_filter = 0;
  double cold_frame_total = 0;
  double idle_frame_total = 0;
  double record_avg = 0;
  double prepare_avg = 0;
  double render_frame_wall_avg = 0;
  double backend_wait_avg = 0;
  double render_us = 0;
  double present_wait_us = 0;
  double end_frame_wait_us = 0;
  double scheduler_wait_us = 0;
  double total_p50 = 0;
  double total_p95 = 0;
  double total_max = 0;
  uint32_t sample_count = 0;
};

struct Peaks {
  std::size_t enter_peak_bytes = 0;
  std::size_t steady_bytes = 0;
  std::size_t max_single_alloc_bytes = 0;
  std::size_t arena_bytes = 0;
  std::size_t vector_scratch_bytes = 0;
  std::size_t effects_scratch_bytes = 0;
  std::size_t ttf_atlas_bytes = 0;
  std::size_t ttf_slot_meta_bytes = 0;
  std::size_t ttf_scratch_bytes = 0;
  std::size_t ttf_used_slots = 0;
  std::size_t ttf_evictions = 0;
  std::size_t viewport_bytes = 0;
  std::size_t viewport_board_bytes = 0;
  std::size_t strip_peak_board_bytes = 0;
  std::size_t host_verification_bytes = 0;
};

struct PageMetrics {
  const char* id = "";
  uint32_t animated_frames = kAnimatedFrames;
  bool idle_frame_included = false;
  HashStatus pixel_hashes_status = HashStatus::kNotRun;
  bool has_scene_hash = false;
  uint64_t scene_pixel_hash_fnv64 = 0;
  std::array<Sample, kSampleCount> samples{};
  std::size_t sequence_size = 0;
  IdleCheck idle_check{};
  IdleCheck direct_idle_check{};
  bool has_direct_idle = false;
  Gates gates{};
  Timing timing{};
  double dirty_transfer_ratio_avg = 0;
  double dirty_visible_ratio_avg = 0;
  double replayed_pixels_avg = 0;
  double culled_cmds_avg = 0;
  Peaks peaks{};
};

struct ShowcaseReport {
  uint32_t schema_version = 2;
  const char* asset_script_version = kAssetScriptVersion.data();
  const char* platform = "";
  const char* abi = "";
  const char* build_type = "";
  const char* timing_path = "partial_strip";
  const char* clock_source = "";
  ShowcaseMode mode = ShowcaseMode::kCorrectness;
  int16_t width = 0;
  int16_t height = 0;
  ShowcaseMaskShape mask_shape = ShowcaseMaskShape::kRect;
  uint32_t visible_pixels = 0;
  std::size_t sizeof_draw_cmd = sizeof(DrawCmd);
  const char* scene_selection = "all";
  bool all_gates_passed = false;
  std::array<PageMetrics, kPageCount> scenes{};
  std::size_t scene_count = 0;
  const char* transfer_mode = "";
  std::size_t free_internal_ram = 0;
  std::size_t min_free_ram = 0;
  std::size_t largest_free_block = 0;
  std::size_t stack_high_water_bytes = 0;
};

class IShowcasePage {
 public:
  virtual ~IShowcasePage() = default;
  virtual const char* Id() const = 0;
  virtual const char* Title() const = 0;
  virtual bool Enter(IAllocator& scene_alloc, SoftwareRasterizer& rasterizer,
                     const ShowcaseViewport& viewport) = 0;
  virtual void Exit() = 0;
  virtual bool RecordFrame(DisplayList& list, FrameArena& arena, uint32_t frame_index,
                           const ShowcaseViewport& viewport) = 0;
};

constexpr uint64_t kFnvBasis = 0xcbf29ce484222325ULL;

constexpr void HashBytes(uint64_t& hash, uint64_t value, unsigned count) {
  for (unsigned i = 0; i < count; ++i) {
    hash = (hash ^ (value & 0xff)) * 0x100000001b3ULL;
    value >>= 8;
  }
}

inline uint64_t HashSamples(const PageMetrics& scene) {
  uint64_t hash = kFnvBasis;
  for (std::size_t i = 0; i < scene.sequence_size; ++i) {
    HashBytes(hash, scene.samples[i].sample_index, 4);
    HashBytes(hash, scene.samples[i].hash, 8);
  }
  return hash;
}

}  // namespace mcui::showcase
