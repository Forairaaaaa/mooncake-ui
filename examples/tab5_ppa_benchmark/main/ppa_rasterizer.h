#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "driver/ppa.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "mooncake_ui/render/allocator.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace tab5 {

enum class PpaPolicy { kStrictExact, kExperimentalApprox };

struct PpaFrameCounters {
  uint32_t raster_fill_ops = 0;
  uint32_t raster_srm_copy_ops = 0;
  uint32_t raster_srm_rotate_ops = 0;
  uint32_t raster_srm_scale_ops = 0;
  uint32_t raster_blend_rgb565_ops = 0;
  uint32_t raster_blend_a8_ops = 0;
  uint32_t display_srm_ops = 0;
  uint32_t sw_fallback_ops = 0;
  uint32_t custom_pass_ops = 0;
  uint32_t finish_calls = 0;
  uint32_t finish_waits = 0;
  uint64_t ppa_submit_us = 0;
  uint64_t ppa_wait_us = 0;
  uint32_t explicit_cache_sync_calls = 0;
  uint64_t explicit_cache_sync_bytes = 0;
  uint64_t explicit_cache_sync_us = 0;
};

struct CacheAlignment {
  std::size_t psram = 0;
  std::size_t sram = 0;

  bool valid() const { return psram != 0 && sram != 0; }
  static CacheAlignment Query(bool inject_failure = false);
};

enum class Owner { kCpu, kDevice };

struct RegisteredAllocation {
  void* alloc_base = nullptr;
  std::size_t alloc_bytes = 0;
  mcui::render::MemoryDomain memory_domain = mcui::render::MemoryDomain::kPsramRequired;
  mcui::render::PixelFormat format = mcui::render::PixelFormat::kRgb565;
  int16_t parent_width = 0;
  int16_t parent_height = 0;
  int32_t parent_stride_bytes = 0;
  bool writable = false;
  Owner owner = Owner::kCpu;
  uint8_t read_borrows = 0;
  uint8_t write_borrows = 0;
  bool needs_m2c = false;
  mcui::render::SurfaceView write_view{};
};

[[noreturn]] void PpaFatalFault(const char* reason);

bool SameView(const mcui::render::SurfaceView& a, const mcui::render::SurfaceView& b);
bool CacheSync(void* base, std::size_t bytes, int flags, PpaFrameCounters& counters);

class PpaSignal {
 public:
  void Init();
  bool Attach(ppa_client_handle_t client);
  void Wait(std::atomic<bool>& completed, PpaFrameCounters& counters, int64_t deadline_us = 0);

 private:
  static bool OnDone(ppa_client_handle_t client, ppa_event_data_t* event, void* user_data);

 public:
  struct Token {
    PpaSignal* signal = nullptr;
    std::atomic<bool> completed{false};
  };

 private:
  StaticSemaphore_t semaphore_storage_{};
  SemaphoreHandle_t semaphore_ = nullptr;
};

class PpaRasterizer final : public mcui::render::IRasterizer {
 public:
  explicit PpaRasterizer(mcui::render::SoftwareRasterizer& software, PpaFrameCounters& counters)
      : software_(software), counters_(counters) {}
  ~PpaRasterizer() override;

  bool Init(CacheAlignment alignment);
  void Disable();
  bool Register(const RegisteredAllocation& allocation);
  const RegisteredAllocation* Inspect(const void* base) const;

  void set_policy(PpaPolicy policy) { policy_ = policy; }
  void set_consume_completions(bool consume) { consume_completions_ = consume; }
  uint32_t queue_high_water() const { return queue_high_water_; }
  uint32_t queue_full_drains() const { return queue_full_drains_; }
  uint32_t matched_finishes() const { return matched_finishes_; }

  mcui::render::RenderStatus PrepareFrame(const mcui::render::DisplayList& list,
                                          const mcui::render::Rect& screen) override;
  void FillRectRaw(const mcui::render::Surface& target, const mcui::render::Point& origin,
                   const mcui::render::Rect& clip, mcui::render::Color color,
                   const mcui::render::IMaskSpanProvider* mask) override;
  void Draw(const mcui::render::Surface& target, const mcui::render::Point& origin,
            const mcui::render::Rect& clip, const mcui::render::DrawCmd& cmd,
            const mcui::render::IMaskSpanProvider* mask) override;
  void FinishSurface(const mcui::render::Surface& target) override;

 private:
  enum class Operation { kFill, kBlend, kSrm };
  struct Block {
    RegisteredAllocation* parent = nullptr;
    mcui::render::Rect rect{};
  };
  struct Transaction {
    PpaSignal::Token token{};
    Block target{};
    Block source{};
    Operation operation = Operation::kFill;
    uint32_t sequence = 0;
  };

  RegisteredAllocation* Find(const void* address);
  Block Locate(const mcui::render::SurfaceView& view);
  bool SafeWindow(const Block& block) const;
  bool ToDevice(RegisteredAllocation& allocation);
  void ToCpu(RegisteredAllocation& allocation);
  void Collect();
  void Drain();
  void Release(Transaction& transaction);
  void RecoverSource(const void* address);
  void RecoverRange(mcui::render::ByteRange range);
  void RecoverSources(const mcui::render::DrawCmd& cmd);

  template <typename Config>
  bool Submit(Operation operation, Config& config, const Block& target, const Block& source,
              const mcui::render::SurfaceView& target_view);

  bool Fill(const Block& target, const mcui::render::SurfaceView& view, mcui::render::Color color);
  bool Srm(const Block& target, const Block& source, const mcui::render::SurfaceView& view,
           ppa_srm_rotation_angle_t angle, float sx, float sy);
  bool Blend(const Block& target, const Block& source, const mcui::render::SurfaceView& view,
             mcui::render::Color color, bool mask);
  bool Dispatch(const Block& target, const mcui::render::SurfaceView& view,
                const mcui::render::Rect& clip, const mcui::render::DrawCmd& cmd);
  bool BlitSurface(const Block& target, const mcui::render::SurfaceView& view,
                   const mcui::render::Rect& clip, const mcui::render::DrawCmd& cmd);

  static constexpr std::size_t kSlots = 4;
  static constexpr int kMinPpaAreaPx = 1024;

  mcui::render::SoftwareRasterizer& software_;
  PpaFrameCounters& counters_;
  CacheAlignment alignment_{};
  std::array<RegisteredAllocation, 16> allocations_{};
  std::array<ppa_client_handle_t, 3> clients_{};
  std::array<std::array<Transaction, kSlots>, 3> transactions_{};
  std::array<std::size_t, 3> pending_{};
  PpaSignal signal_{};
  PpaPolicy policy_ = PpaPolicy::kStrictExact;
  bool consume_completions_ = true;
  bool enabled_ = false;
  uint32_t sequence_ = 0;
  uint32_t queue_high_water_ = 0;
  uint32_t queue_full_drains_ = 0;
  uint32_t matched_finishes_ = 0;
};

}
