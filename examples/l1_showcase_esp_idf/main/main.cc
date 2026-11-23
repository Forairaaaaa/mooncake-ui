#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <cassert>
#include <cstdio>
#include <memory>

#include "../../l1_showcase/showcase_compare.h"
#include "../../l1_showcase/showcase_runner.h"
#include "m5gfx_backend.h"

namespace {

using namespace mcui::showcase;
using mcui::backend::M5GfxBackend;

constexpr uint32_t kInternal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
constexpr uint32_t kDma = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
constexpr uint32_t kExternal = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
#if defined(CONFIG_SPIRAM) && CONFIG_SPIRAM && defined(CONFIG_MCUI_SHOWCASE_USE_PSRAM_EFFECTS) && \
    CONFIG_MCUI_SHOWCASE_USE_PSRAM_EFFECTS
constexpr StripWorkspace kWorkspace{.rows = 32, .effects_domain = MemoryDomain::kPsramRequired};
#else
constexpr StripWorkspace kWorkspace{};
#endif
static_assert(sizeof(DrawCmd) == kBoardDrawCmdBytes);

uint64_t Now() { return esp_timer_get_time(); }

void YieldBetweenFrames() { vTaskDelay(1); }

class InternalAllocator final : public IAllocator {
 public:
  void* Allocate(const AllocRequest& req) override {
    if (!req.Valid()) return nullptr;
    const auto alignment = std::max(req.alignment, sizeof(void*));
    void* result = nullptr;
#if defined(CONFIG_SPIRAM) && CONFIG_SPIRAM
    if (req.domain == MemoryDomain::kPsramRequired || req.domain == MemoryDomain::kPsramPreferred) {
      result = heap_caps_aligned_alloc(alignment, req.bytes, kExternal);
    }
#endif
    if (result == nullptr && req.domain != MemoryDomain::kPsramRequired) {
      result = heap_caps_aligned_alloc(alignment, req.bytes,
                                       req.domain == MemoryDomain::kDmaSram ? kDma : kInternal);
    }
    Sample();
    return result;
  }

  void Deallocate(void* ptr, const AllocRequest&) override { heap_caps_free(ptr); }

  void Sample() {
    smallest_largest_block_ =
        std::min(smallest_largest_block_, heap_caps_get_largest_free_block(kInternal));
  }

  std::size_t smallest_largest_block() const { return smallest_largest_block_; }

 private:
  std::size_t smallest_largest_block_ = heap_caps_get_largest_free_block(kInternal);
};

class CenteredDisplay final : public IDisplayBackend {
 public:
  CenteredDisplay(M5GFX& device, const ShowcaseViewport& viewport)
      : backend_(device, {.align_x = 2,
                          .align_y = 2,
                          .use_dma = true,
                          .byte_swap_565 = false,
                          .mask = viewport.mask}),
        caps_(CapsFor(viewport)),
        offset_x_(((device.width() - viewport.width) / 2) & ~1),
        offset_y_(((device.height() - viewport.height) / 2) & ~1) {}

  DisplayCaps Caps() const override { return caps_; }
  void BeginFrame(const Rect& area) override { backend_.BeginFrame(Map(area)); }
  void WaitSurfaceReady(const Surface& surface) override { backend_.WaitSurfaceReady(surface); }
  void EndFrame() override { backend_.EndFrame(); }

  void Present(const Rect& area, const Surface& src) override {
    const auto physical = Map(area);
    const bool good = ValidPresent(caps_, area, src) &&
                      ((physical.x | physical.y | physical.width | physical.height) & 1) == 0 &&
                      src.stride_px == area.width && esp_ptr_dma_capable(src.pixels) &&
                      esp_ptr_internal(src.pixels);
    assert(good);
    if (!good) {
      valid_ = false;
      return;
    }
    if (caps_.mask != nullptr) {
      for (int y = 0; y < area.height; ++y) {
        const auto span = caps_.mask->RowSpan(Coord(area.y + y));
        const auto left = std::clamp<int>(span.x_min - area.x, 0, area.width);
        const auto right = std::clamp<int>(span.x_max - area.x, left, area.width);
        auto* row = src.RowPtr(Coord(y));
        std::fill(row, row + left, 0);
        std::fill(row + right, row + area.width, 0);
      }
    }
    backend_.Present(physical, src);
  }

  bool valid() const { return valid_; }

 private:
  Rect Map(Rect area) const {
    return Box(area.x + offset_x_, area.y + offset_y_, area.width, area.height);
  }

  M5GfxBackend<M5GFX> backend_;
  DisplayCaps caps_;
  int offset_x_;
  int offset_y_;
  bool valid_ = true;
};

void Progress(const char* scene, int frame, const char* reason, int, int, uint16_t, uint16_t,
              Rect) {
  std::printf("%s sample %d: %s\n", scene, frame, reason);
}

void PrintReport(const ShowcaseReport& report) {
  std::puts("showcase_report.json");
  WriteReport(stdout, report);
  std::fflush(stdout);
}

void Play(ShowcaseRunner& runner, CenteredDisplay& backend) {
  for (std::size_t page = 0;; page = (page + 1) % kPageCount) {
    if (!runner.StartPreview(runner.GetScene(page), backend)) break;
    for (std::size_t sample = 0; sample < kSampleCount; ++sample) {
      const auto status = runner.StepPreview();
      if ((status != RenderStatus::kOk && status != RenderStatus::kIdle) || !backend.valid()) {
        std::puts("preview render failed");
        return;
      }
      vTaskDelay(pdMS_TO_TICKS(sample + 1 == kSampleCount ? 730 : 135));
    }
  }
  std::puts("preview page allocation failed");
}

bool RunOnDisplay(M5GFX& display, ShowcaseReport& report) {
  const int width =
      CONFIG_MCUI_SHOWCASE_VIEW_WIDTH == 0 ? display.width() & ~1 : CONFIG_MCUI_SHOWCASE_VIEW_WIDTH;
  const int height = CONFIG_MCUI_SHOWCASE_VIEW_HEIGHT == 0 ? display.height() & ~1
                                                           : CONFIG_MCUI_SHOWCASE_VIEW_HEIGHT;
  if (!ValidSize(width, height) || width > display.width() || height > display.height()) {
    std::printf("invalid logical viewport %d x %d for panel %ld x %ld\n", width, height,
                static_cast<long>(display.width()), static_cast<long>(display.height()));
    return false;
  }
#if CONFIG_MCUI_SHOWCASE_ROUND
  constexpr auto shape = ShowcaseMaskShape::kRound;
#else
  constexpr auto shape = ShowcaseMaskShape::kRect;
#endif
  InternalAllocator heap;
  constexpr bool kUsePsram = kWorkspace.effects_domain == MemoryDomain::kPsramRequired;
  const auto limit = !kUsePsram && width == 320 && height == 240 ? kBoardBudget : 0;
  ShowcaseAllocator allocator(heap, limit);
  bool success = true;
  {
    ShowcaseRunner runner(allocator, Now,
                          {.diagnose = Progress, .between_frames = YieldBetweenFrames});
    if (!runner.Init(width, height, shape, MemoryDomain::kDmaSram, false, kWorkspace)) {
      std::puts(kUsePsram ? "PSRAM or internal viewport allocation failed"
                          : "internal viewport allocation failed");
      return false;
    }
    const auto& view = runner.viewport();
    CenteredDisplay backend(display, view);
    report.platform = "esp32";
    report.abi = "xtensa-esp32";
#if CONFIG_COMPILER_OPTIMIZATION_DEBUG
    report.build_type = "Debug";
#else
    report.build_type = "Release";
#endif
    report.clock_source = "esp_timer_get_time";
    report.transfer_mode =
        kUsePsram ? "internal_dma_double_strip_psram_effects" : "internal_dma_double_strip";
    if (kUsePsram) {
      std::printf("PSRAM total %zu B, free %zu B, DMA strip rows %d\n",
                  heap_caps_get_total_size(kExternal), heap_caps_get_free_size(kExternal),
                  kWorkspace.rows);
    }
    report.width = view.width;
    report.height = view.height;
    report.mask_shape = view.mask_shape;
    report.visible_pixels = view.visible_pixels;
    display.fillScreen(0);
    for (std::size_t i = 0; i < kPageCount; ++i) {
      const bool passed =
          runner.Run(runner.GetScene(i), report.scenes[i], ShowcaseMode::kCorrectness, &backend);
      success &= passed;
      ++report.scene_count;
      heap.Sample();
      std::printf("%s %s\n", report.scenes[i].id, passed ? "PASS" : "FAIL");
      vTaskDelay(pdMS_TO_TICKS(120));
    }
    report.free_internal_ram = heap_caps_get_free_size(kInternal);
    report.min_free_ram = heap_caps_get_minimum_free_size(kInternal);
    report.largest_free_block = heap.smallest_largest_block();
    report.stack_high_water_bytes = uxTaskGetStackHighWaterMark(nullptr);
    success &= backend.valid();
    if (width == 320 && height == 240) {
      success &= report.min_free_ram >= 32768 && report.largest_free_block >= 16384 &&
                 report.stack_high_water_bytes >= 3072;
    }
    report.all_gates_passed =
        success && allocator.healthy() && allocator.Stats(Account::kScene).blocks == 0;
    PrintReport(report);
    if (report.all_gates_passed) Play(runner, backend);
    return true;
  }
}

}  // namespace

extern "C" void app_main() {
  M5.begin(M5.config());
  InternalAllocator storage;
  const AllocRequest request{sizeof(ShowcaseReport), alignof(ShowcaseReport)};
  auto* memory = storage.Allocate(request);
  if (memory == nullptr) {
    std::puts("report allocation failed");
    return;
  }
  auto* report = std::construct_at(static_cast<ShowcaseReport*>(memory));
  if (!RunOnDisplay(M5.Display, *report)) PrintReport(*report);
  std::destroy_at(report);
  storage.Deallocate(memory, request);
}
