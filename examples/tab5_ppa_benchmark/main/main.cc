#include <algorithm>
#include <array>
#include <atomic>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include <optional>

#include <M5Unified.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "../../shared/studio_fonts.h"
#include "benchmark_scenes.h"

namespace {

using namespace mcui::render;
using namespace tab5;

constexpr const char* kPass = "PASS";
constexpr const char* kFail = "FAIL";
constexpr const char* kSkip = "SKIP";
constexpr const char* kDegraded = "DEGRADED";
constexpr std::size_t kEffectsBytes = 2 * 1024 * 1024;
constexpr int16_t kOffscreenWidth = 256;
constexpr int16_t kOffscreenHeight = 128;

static_assert(std::atomic<uint32_t>::is_always_lock_free);
std::atomic<bool> observing_heap{false};
std::atomic<uint32_t> allocation_calls{0};
std::atomic<uint32_t> free_calls{0};

void BeginObservation() {
  allocation_calls.store(0, std::memory_order_relaxed);
  free_calls.store(0, std::memory_order_relaxed);
  observing_heap.store(true, std::memory_order_release);
}

unsigned EndObservation() {
  observing_heap.store(false, std::memory_order_release);
  return allocation_calls.load(std::memory_order_relaxed);
}

bool HeapPositiveControl() {
  BeginObservation();
  void* ptr = heap_caps_malloc(48, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (ptr != nullptr) {
    heap_caps_free(ptr);
  }
  const unsigned allocations = EndObservation();
  const unsigned frees = free_calls.exchange(0, std::memory_order_relaxed);
  allocation_calls.store(0, std::memory_order_relaxed);
  return ptr != nullptr && allocations >= 1 && frees >= 1;
}

SelfCheck Check(const char* name, bool result, const char* reason) {
  return {name, result ? kPass : kFail, result ? nullptr : reason};
}

class ReferenceBackend final : public IDisplayBackend {
 public:
  DisplayCaps Caps() const override {
    return {kScreen.width, kScreen.height, 1, 1, PixelFormat::kRgb565, nullptr};
  }

  void Present(const Rect&, const Surface&) override {}
};

struct FrameRun {
  FrameStats stats{};
  uint64_t total_us = 0;
  uint64_t present_us = 0;
  unsigned hot_alloc_count = 0;

  uint64_t render_us() const { return total_us - std::min(total_us, present_us); }
};

struct Pipeline {
  std::array<DrawCmd, kMaxCommands> history{};
  std::optional<Compositor> compositor;

  void Reset(IDisplayBackend& backend, IRasterizer& rasterizer, const Surface& surface,
             EffectsScratch scratch) {
    compositor.emplace(backend, rasterizer,
                       CompositorConfig{.primary_surface = surface,
                                        .prev_cmd_storage = history.data(),
                                        .prev_cmd_capacity = history.size(),
                                        .effects_scratch = scratch});
  }

  FrameStats Render(const DisplayList& list, Refresh refresh) {
    if (refresh == Refresh::kFull) {
      compositor->InvalidateAll();
    }
    return compositor->RenderFrame(list);
  }
};

struct Samples {
  std::array<uint64_t, kTimedFrames> render{};
  std::array<uint64_t, kTimedFrames> present{};
  std::array<uint64_t, kTimedFrames> total{};
  std::array<uint64_t, kTimedFrames> dirty_pixels{};
  unsigned count = 0;

  void Add(const FrameRun& frame) {
    render[count] = frame.render_us();
    present[count] = frame.present_us;
    total[count] = frame.total_us;
    dirty_pixels[count] = frame.stats.dirty_pixels;
    ++count;
  }

  void Sort() {
    std::sort(render.begin(), render.begin() + count);
    std::sort(present.begin(), present.begin() + count);
    std::sort(total.begin(), total.begin() + count);
    std::sort(dirty_pixels.begin(), dirty_pixels.begin() + count);
  }
};

struct Record {
  Record() = default;
  Record(SceneConfig scene_config, Refresh refresh_mode)
      : config(scene_config), refresh(refresh_mode) {}

  SceneConfig config{};
  Refresh refresh{};
  Difference difference{};
  Samples sw{};
  Samples ppa{};
  PpaFrameCounters ops{};
  unsigned verified = 0;
  unsigned hot_alloc_count = 0;
  const char* failure = nullptr;
};

struct Verification {
  Difference difference{};
  unsigned count = 0;
  const char* failure = nullptr;
};

void AddCounters(PpaFrameCounters& sum, const PpaFrameCounters& value) {
  sum.raster_fill_ops += value.raster_fill_ops;
  sum.raster_srm_copy_ops += value.raster_srm_copy_ops;
  sum.raster_srm_rotate_ops += value.raster_srm_rotate_ops;
  sum.raster_srm_scale_ops += value.raster_srm_scale_ops;
  sum.raster_blend_rgb565_ops += value.raster_blend_rgb565_ops;
  sum.raster_blend_a8_ops += value.raster_blend_a8_ops;
  sum.display_srm_ops += value.display_srm_ops;
  sum.sw_fallback_ops += value.sw_fallback_ops;
  sum.custom_pass_ops += value.custom_pass_ops;
  sum.finish_calls += value.finish_calls;
  sum.finish_waits += value.finish_waits;
  sum.ppa_submit_us += value.ppa_submit_us;
  sum.ppa_wait_us += value.ppa_wait_us;
  sum.explicit_cache_sync_calls += value.explicit_cache_sync_calls;
  sum.explicit_cache_sync_bytes += value.explicit_cache_sync_bytes;
  sum.explicit_cache_sync_us += value.explicit_cache_sync_us;
}

const char* OpFailure(const Record& record, bool display_fast) {
  const auto& ops = record.ops;
  if (display_fast && ops.display_srm_ops == 0) {
    return "display SRM did not run";
  }
  const bool approx = record.config.policy == PpaPolicy::kExperimentalApprox;
  switch (record.config.scene) {
    case Scene::kFillHeavy:
      return ops.raster_fill_ops == 0 ? "missing Fill acceleration" : nullptr;
    case Scene::kBlitBlend:
      if (ops.raster_srm_copy_ops == 0) {
        return "missing SRM copy acceleration";
      }
      return approx && (ops.raster_blend_rgb565_ops == 0 || ops.raster_blend_a8_ops == 0)
                 ? "missing RGB565 or A8 Blend acceleration"
                 : nullptr;
    case Scene::kSrmTransform:
      if (ops.raster_srm_rotate_ops == 0) {
        return "missing SRM rotation acceleration";
      }
      return approx && ops.raster_srm_scale_ops == 0 ? "missing SRM scale acceleration" : nullptr;
    case Scene::kMixedUiEffects:
      if (record.refresh == Refresh::kFull) {
        return ops.custom_pass_ops == 0 ? "missing full-refresh Effects pass" : nullptr;
      }
      return ops.raster_fill_ops == 0 || ops.custom_pass_ops != 0
                 ? "dirty refresh did not bypass Effects and dispatch Fill"
                 : nullptr;
  }
  return nullptr;
}

bool VerifyOutsideDirty(const Surface& actual, const Surface& previous,
                        const Tab5DsiBackend& display) {
  if (display.regions_overflowed()) {
    return false;
  }
  for (int y = 0; y < actual.height; ++y) {
    const auto* row = actual.RowPtr(y);
    const auto* old = previous.RowPtr(y);
    if (std::memcmp(row, old, actual.width * 2) == 0) {
      continue;
    }
    for (int x = 0; x < actual.width; ++x) {
      if (row[x] == old[x]) {
        continue;
      }
      const auto first = display.regions().begin();
      const auto last = first + display.region_count();
      if (std::none_of(first, last, [=](const Rect& rect) {
            return rect.x <= x && x < rect.Right() && rect.y <= y && y < rect.Bottom();
          })) {
        return false;
      }
    }
  }
  return true;
}

void Remember(const Surface& source, const Surface& snapshot) {
  std::memcpy(snapshot.BytesData(), source.BytesData(), std::size_t{kScreen.Area()} * 2);
}

class Benchmark {
 public:
  Benchmark()
      : rasterizer_(software_, counters_),
        backend_(M5.Display, counters_),
        list_(commands_.data(), commands_.size()) {}

  void Init(bool internal_display_initialized);
  void Run();
  void Interact();

 private:
  FrameRun Frame(Pipeline& pipeline, const Buffer& buffer, Scene scene, Refresh refresh,
                 bool observe);
  Verification Verify(SceneConfig config);
  Record Measure(SceneConfig config, Refresh refresh, const Verification& verify);
  void VerifyDisplays();
  void PrintReport(const std::array<Record, 12>& records, const OffscreenChecks& checks);

  CacheAlignment alignment_{};
  bool accelerated_ = false;
  bool internal_display_initialized_ = false;
  SoftwareRasterizer software_{};
  PpaFrameCounters counters_{};
  PpaRasterizer rasterizer_;
  Tab5DsiBackend backend_;
  ReferenceBackend reference_backend_{};
  Assets assets_{};
  Buffer primary_{};
  Buffer software_canvas_{};
  Buffer full_canvas_{};
  Buffer previous_ppa_{};
  Buffer previous_sw_{};
  Buffer a_{};
  Buffer b_{};
  Buffer padded_{};
  EffectsScratch scratch_{};
  std::array<DrawCmd, kMaxCommands> commands_{};
  DisplayList list_;
  Pipeline sw_pipeline_{};
  Pipeline ppa_pipeline_{};
  Pipeline full_pipeline_{};
  std::array<Record, 12> records_{};
  SelfCheck hooks_{"heap_hooks_positive_control", kSkip};
  SelfCheck display_srm_{"display_srm_mapping", kSkip};
  SelfCheck display_fallback_{"display_m5gfx_fallback", kSkip};
  SelfCheck alignment_failure_{"cache_alignment_failure", kSkip};
  SelfCheck frames_{"independent_full_reference", kSkip};
};

void Benchmark::Init(bool internal_display_initialized) {
  internal_display_initialized_ = internal_display_initialized;
  alignment_ = CacheAlignment::Query();
  accelerated_ = rasterizer_.Init(alignment_);
  const bool display_fast =
      backend_.Init(accelerated_ ? alignment_ : CacheAlignment{}, internal_display_initialized_);
  if (!accelerated_ || !display_fast) {
    accelerated_ = false;
    rasterizer_.Disable();
    alignment_ = {};
  }

  if (!primary_.Allocate(alignment_, kScreen.width, kScreen.height)) {
    PpaFatalFault("PSRAM allocation failed for the primary canvas");
  }
  if (!software_canvas_.Allocate(alignment_, kScreen.width, kScreen.height) ||
      !full_canvas_.Allocate(alignment_, kScreen.width, kScreen.height) ||
      !previous_ppa_.Allocate(alignment_, kScreen.width, kScreen.height) ||
      !previous_sw_.Allocate(alignment_, kScreen.width, kScreen.height) ||
      !a_.Allocate(alignment_, kOffscreenWidth, kOffscreenHeight) ||
      !b_.Allocate(alignment_, kOffscreenWidth, kOffscreenHeight) ||
      !padded_.Allocate(alignment_, kOffscreenWidth, kOffscreenHeight, PixelFormat::kRgb565, 264,
                        256) ||
      !assets_.Init(alignment_)) {
    PpaFatalFault("PSRAM allocation failed for benchmark reference data");
  }
  const auto line = alignment_.valid() ? alignment_.psram : 16;
  scratch_ = {heap_caps_aligned_alloc(line, kEffectsBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT),
              kEffectsBytes};
  if (!scratch_.Valid()) {
    PpaFatalFault("PSRAM allocation failed for Effects scratch");
  }
  if (accelerated_ &&
      (!primary_.Register(rasterizer_, true) || !software_canvas_.Register(rasterizer_, true) ||
       !full_canvas_.Register(rasterizer_, true) || !a_.Register(rasterizer_, true) ||
       !b_.Register(rasterizer_, true) || !padded_.Register(rasterizer_, true) ||
       !assets_.Register(rasterizer_))) {
    PpaFatalFault("benchmark allocation registration failed");
  }
  hooks_ = Check(hooks_.name, HeapPositiveControl(), "allocation and free hooks did not fire");
  std::printf("[tab5] Init complete: %s, heap hooks %s\n",
              accelerated_ ? "PPA" : "software fallback", hooks_.status);
  std::fflush(stdout);
}

FrameRun Benchmark::Frame(Pipeline& pipeline, const Buffer& buffer, Scene scene, Refresh refresh,
                          bool observe) {
  counters_ = {};
  backend_.Bind(buffer.surface, buffer.size);
  if (observe) {
    BeginObservation();
  }
  const int64_t start = esp_timer_get_time();
  const FrameStats stats = pipeline.Render(list_, refresh);
  const uint64_t total_us = esp_timer_get_time() - start;
  const auto hot = observe ? EndObservation() : 0;
  const auto present = stats.status != RenderStatus::kIdle ? backend_.present_us() : 0;
  if (scene == Scene::kMixedUiEffects && stats.status == RenderStatus::kOk) {
    // This scene has one pass and no foreground command that occludes its region.
    for (std::size_t i = 0; i < backend_.region_count(); ++i) {
      counters_.custom_pass_ops += backend_.regions()[i].Intersects(kBlurArea);
    }
  }
  return {stats, total_us, present, hot};
}

Verification Benchmark::Verify(SceneConfig config) {
  Verification result;
  rasterizer_.set_policy(config.policy);
  sw_pipeline_.Reset(backend_, software_, software_canvas_.surface, scratch_);
  ppa_pipeline_.Reset(backend_, rasterizer_, primary_.surface, scratch_);
  full_pipeline_.Reset(reference_backend_, software_, full_canvas_.surface, scratch_);
  const unsigned threshold = config.policy == PpaPolicy::kStrictExact ? 0
                             : config.scene == Scene::kBlitBlend      ? 1
                                                                      : 2;
  for (unsigned i = 0; i < kVerifyFrames; ++i) {
    const Refresh refresh = i == 0 ? Refresh::kFull : Refresh::kDirty;
    if (!BuildScene(list_, assets_, config, i)) {
      result.failure = "display list capacity or scene recording failed";
      break;
    }
    const auto full = full_pipeline_.Render(list_, Refresh::kFull);
    vTaskDelay(1);
    if (full.status != RenderStatus::kOk) {
      result.failure = "independent full-refresh reference failed to render";
      break;
    }
    const auto sw = Frame(sw_pipeline_, software_canvas_, config.scene, refresh, false);
    vTaskDelay(1);
    Difference sw_diff;
    sw_diff.Compare(software_canvas_.surface, full_canvas_.surface, i, 0);
    if (sw.stats.status != RenderStatus::kOk || sw_diff.mismatched_pixels != 0 ||
        (i != 0 && !VerifyOutsideDirty(software_canvas_.surface, previous_sw_.surface, backend_))) {
      result.failure = "software incremental reference diverged from full refresh or dirty bounds";
      break;
    }
    Remember(software_canvas_.surface, previous_sw_.surface);

    if (accelerated_) {
      const auto ppa = Frame(ppa_pipeline_, primary_, config.scene, refresh, false);
      vTaskDelay(1);
      if (ppa.stats.status != RenderStatus::kOk ||
          (i != 0 && !VerifyOutsideDirty(primary_.surface, previous_ppa_.surface, backend_))) {
        result.failure = "PPA incremental frame failed or changed pixels outside dirty bounds";
        break;
      }
      result.difference.Compare(primary_.surface, full_canvas_.surface, i, threshold);
      Remember(primary_.surface, previous_ppa_.surface);
    }
    ++result.count;
    vTaskDelay(1);
  }
  if (result.failure == nullptr && result.difference.over_threshold_pixels != 0) {
    result.failure = "RGB565 pixel difference exceeded the policy threshold";
  }
  return result;
}

Record Benchmark::Measure(SceneConfig config, Refresh refresh, const Verification& verify) {
  Record record(config, refresh);
  record.verified = verify.count;
  record.difference = verify.difference;
  record.failure = verify.failure;
  rasterizer_.set_policy(config.policy);
  sw_pipeline_.Reset(backend_, software_, software_canvas_.surface, scratch_);
  ppa_pipeline_.Reset(backend_, rasterizer_, primary_.surface, scratch_);
  for (unsigned i = 0; i < kWarmupFrames + kTimedFrames; ++i) {
    if (!BuildScene(list_, assets_, config, i)) {
      if (record.failure == nullptr) {
        record.failure = "display list capacity or scene recording failed";
      }
      break;
    }
    const bool timed = i >= kWarmupFrames;
    const auto sw = Frame(sw_pipeline_, software_canvas_, config.scene, refresh, timed);
    FrameRun ppa{};
    if (accelerated_) {
      vTaskDelay(1);
      ppa = Frame(ppa_pipeline_, primary_, config.scene, refresh, timed);
    }
    if (sw.stats.status != RenderStatus::kOk ||
        (accelerated_ && ppa.stats.status != RenderStatus::kOk)) {
      if (record.failure == nullptr) {
        record.failure = "benchmark received an idle or failed frame";
      }
      break;
    }
    if (timed) {
      record.sw.Add(sw);
      record.hot_alloc_count += sw.hot_alloc_count + ppa.hot_alloc_count;
      if (accelerated_) {
        record.ppa.Add(ppa);
        AddCounters(record.ops, counters_);
      }
    }
    vTaskDelay(1);
  }
  record.sw.Sort();
  record.ppa.Sort();
  if (record.failure == nullptr && record.hot_alloc_count != 0) {
    record.failure = "heap allocation observed during a measured frame";
  }
  if (record.failure == nullptr && accelerated_) {
    record.failure = OpFailure(record, backend_.fast());
  }
  return record;
}

void Benchmark::VerifyDisplays() {
  constexpr Rect kNarrow{101, 283, 7, 131};
  constexpr std::array<Point, 4> kCorners{{
      {0, 0},
      {kScreen.width - 1, 0},
      {0, kScreen.height - 1},
      {kScreen.width - 1, kScreen.height - 1},
  }};
  constexpr std::array<Color, 4> kColors{{
      Color::FromHex(0xf82018),
      Color::FromHex(0x30e858),
      Color::FromHex(0x2050e8),
      Color::FromHex(0xe89040),
  }};
  constexpr auto kBase = Color::FromHex(0x183858);
  constexpr auto kNarrowColor = Color::FromHex(0xd0a028);
  const auto& canvas = software_canvas_.surface;
  const auto paint = [&](IRasterizer& raster, const Surface& target) {
    raster.FillRectRaw(target, {}, kScreen, kBase, nullptr);
    for (std::size_t i = 0; i < kCorners.size(); ++i) {
      const auto corner = kCorners[i];
      const int16_t x = corner.x == 0 ? 0 : corner.x - 31;
      const int16_t y = corner.y == 0 ? 0 : corner.y - 31;
      raster.FillRectRaw(target, {}, {x, y, 32, 32}, kColors[i], nullptr);
    }
    raster.FinishSurface(target);
  };
  const auto present = [&](Tab5DsiBackend& output, IRasterizer& raster, const Buffer& buffer) {
    const Surface& surface = buffer.surface;
    output.Bind(surface, buffer.size);
    output.BeginFrame(kScreen);
    output.Present(kScreen, surface.SubSurface(kScreen));
    raster.FillRectRaw(surface, {}, kNarrow, kNarrowColor, nullptr);
    raster.FinishSurface(surface);
    output.Present(kNarrow, surface.SubSurface(kNarrow));
    output.EndFrame();
  };
  const auto read_public = [&]() {
    M5.Display.waitDisplay();
    for (std::size_t i = 0; i < kCorners.size(); ++i) {
      const auto p = kCorners[i];
      if (M5.Display.readPixel(p.x, p.y) != kColors[i].ToRgb565()) {
        return false;
      }
    }
    return M5.Display.readPixel(kNarrow.x, kNarrow.y) == kNarrowColor.ToRgb565() &&
           M5.Display.readPixel(kNarrow.x - 1, kNarrow.y) == kBase.ToRgb565() &&
           M5.Display.readPixel(kNarrow.Right(), kNarrow.y) == kBase.ToRgb565();
  };

  if (accelerated_) {
    counters_ = {};
    paint(software_, canvas);
    present(backend_, software_, software_canvas_);
    display_srm_ =
        Check(display_srm_.name, counters_.display_srm_ops == 2 && backend_.VerifyReadback(canvas),
              "display SRM mapping or neighbouring pixels differ");
  }
  backend_.ForceFallback(true);
  if (internal_display_initialized_ && M5.Display.width() == kScreen.width &&
      M5.Display.height() == kScreen.height) {
    counters_ = {};
    paint(software_, canvas);
    present(backend_, software_, software_canvas_);
    display_fallback_ = Check(display_fallback_.name,
                              counters_.display_srm_ops == 0 &&
                                  (accelerated_ ? backend_.VerifyReadback(canvas) : read_public()),
                              "forced M5GFX fallback produced incorrect corners or narrow block");
  }

  PpaFrameCounters injected_counters;
  PpaRasterizer injected(software_, injected_counters);
  Tab5DsiBackend injected_display(M5.Display, injected_counters);
  const auto bad_alignment = CacheAlignment::Query(true);
  Buffer natural;
  const bool disabled = !bad_alignment.valid() && !injected.Init(bad_alignment) &&
                        !injected_display.Init(bad_alignment, internal_display_initialized_);
  const bool allocated = natural.Allocate(bad_alignment, kScreen.width, kScreen.height);
  bool verified = disabled && allocated;
  if (internal_display_initialized_ && allocated && M5.Display.width() == kScreen.width &&
      M5.Display.height() == kScreen.height) {
    paint(injected, natural.surface);
    present(injected_display, injected, natural);
    verified &= accelerated_ ? backend_.VerifyReadback(natural.surface) : read_public();
  }
  alignment_failure_ = Check(
      alignment_failure_.name,
      verified && !injected_display.fast() && injected_counters.raster_srm_copy_ops == 0 &&
          injected_counters.raster_srm_rotate_ops == 0 &&
          injected_counters.raster_srm_scale_ops == 0 && injected_counters.display_srm_ops == 0 &&
          injected_counters.explicit_cache_sync_calls == 0,
      "failed cache alignment query did not select 16-byte PSRAM and software display");
  backend_.ForceFallback(false);
}

const char* RecordStatus(const Record& record, bool accelerated) {
  return record.failure != nullptr ? kFail : accelerated ? kPass : kSkip;
}

void JsonText(const char* text) {
  if (text == nullptr) {
    std::fputs("null", stdout);
  } else {
    std::printf("\"%s\"", text);
  }
}

void JsonNumber(bool measured, uint64_t value) {
  if (measured) {
    std::printf("%" PRIu64, value);
  } else {
    std::fputs("null", stdout);
  }
}

void PrintRecord(const Record& record, bool accelerated) {
  constexpr std::size_t kP50 = 14;
  constexpr std::size_t kP95 = 28;
  const bool sw_measured = record.sw.count == kTimedFrames;
  const bool ppa_measured = record.ppa.count == kTimedFrames;
  const auto& d = record.difference;
  const bool verified = accelerated && record.verified != 0;
  std::printf(
      "{\"scene\":\"%s\",\"policy\":\"%s\",\"refresh_mode\":\"%s\","
      "\"experimental_approx\":%s,\"status\":\"%s\","
      "\"valid_frames\":%u,\"verify_frames\":%u,\"sw_render_p50_us\":",
      Name(record.config.scene), Name(record.config.policy), Name(record.refresh),
      record.config.policy == PpaPolicy::kExperimentalApprox ? "true" : "false",
      RecordStatus(record, accelerated), record.ppa.count, record.verified);
  JsonNumber(sw_measured, record.sw.render[kP50]);
  std::fputs(",\"ppa_render_p50_us\":", stdout);
  JsonNumber(ppa_measured, record.ppa.render[kP50]);
  std::fputs(",\"ppa_render_p95_us\":", stdout);
  JsonNumber(ppa_measured, record.ppa.render[kP95]);
  std::fputs(",\"present_p50_us\":", stdout);
  JsonNumber(ppa_measured, record.ppa.present[kP50]);
  std::fputs(",\"fps\":", stdout);
  if (ppa_measured && record.ppa.total[kP50] != 0) {
    std::printf("%.2f", 1e6 / record.ppa.total[kP50]);
  } else {
    std::fputs("null", stdout);
  }
  std::fputs(",\"speedup_x\":", stdout);
  if (sw_measured && ppa_measured && record.ppa.render[kP50] != 0) {
    std::printf("%.3f", double{1} * record.sw.render[kP50] / record.ppa.render[kP50]);
  } else {
    std::fputs("null", stdout);
  }
  std::fputs(",\"dirty_pixels_p50\":", stdout);
  JsonNumber(ppa_measured, record.ppa.dirty_pixels[kP50]);
  std::fputs(",\"hot_alloc_count\":", stdout);
  JsonNumber(record.sw.count != 0, record.hot_alloc_count);
  std::fputs(",\"mismatched_pixels\":", stdout);
  JsonNumber(verified, d.mismatched_pixels);
  std::fputs(",\"max_r5_diff\":", stdout);
  JsonNumber(verified, d.max_r5_diff);
  std::fputs(",\"max_g6_diff\":", stdout);
  JsonNumber(verified, d.max_g6_diff);
  std::fputs(",\"max_b5_diff\":", stdout);
  JsonNumber(verified, d.max_b5_diff);
  std::fputs(",\"over_threshold_pixels\":", stdout);
  JsonNumber(verified, d.over_threshold_pixels);
  std::fputs(",\"first_mismatch\":", stdout);
  if (d.first_frame < 0) {
    std::fputs("null", stdout);
  } else {
    std::printf("[%d,%d,%d]", d.first_frame, d.first_x, d.first_y);
  }

  const auto& o = record.ops;
  std::fputs(",\"ops\":{", stdout);
  const auto op = [&](const char* name, uint32_t count, bool first = false) {
    std::printf("%s\"%s\":", first ? "" : ",", name);
    JsonNumber(record.ppa.count != 0, count);
  };
  op("fill", o.raster_fill_ops, true);
  op("srm_copy", o.raster_srm_copy_ops);
  op("srm_rotate", o.raster_srm_rotate_ops);
  op("srm_scale", o.raster_srm_scale_ops);
  op("blend_rgb565", o.raster_blend_rgb565_ops);
  op("blend_a8", o.raster_blend_a8_ops);
  op("display_srm", o.display_srm_ops);
  op("sw_fallback", o.sw_fallback_ops);
  op("custom_pass", o.custom_pass_ops);
  std::fputs("},\"first_failure_reason\":", stdout);
  JsonText(record.failure);
  std::fputc('}', stdout);
}

void Benchmark::PrintReport(const std::array<Record, 12>& records, const OffscreenChecks& checks) {
  const std::array<SelfCheck, 13> all{{
      hooks_,
      checks.effects_to_ppa,
      checks.source_borrow,
      checks.offscreen_4,
      checks.offscreen_5,
      checks.padding,
      checks.srm,
      checks.ordering,
      checks.queue,
      display_srm_,
      display_fallback_,
      alignment_failure_,
      frames_,
  }};
  const char* failure = nullptr;
  for (const auto& check : all) {
    if (failure == nullptr && check.reason != nullptr && std::strcmp(check.status, kFail) == 0) {
      failure = check.reason;
    }
    std::printf("%-28s %s\n", check.name, check.status);
  }
  std::puts("scene              refresh policy                status sw_us   ppa_us  mismatches");
  for (const auto& record : records) {
    if (failure == nullptr && record.failure != nullptr) {
      failure = record.failure;
    }
    std::printf("%-18s %-7s %-21s %-6s %7" PRIu64 " %7" PRIu64 " %10" PRIu64,
                Name(record.config.scene), Name(record.refresh), Name(record.config.policy),
                RecordStatus(record, accelerated_), record.sw.render[14], record.ppa.render[14],
                record.difference.mismatched_pixels);
    std::printf(" experimental_approx: %s\n",
                record.config.policy == PpaPolicy::kExperimentalApprox ? "true" : "false");
    if (record.ppa.count != 0) {
      const auto& ops = record.ops;
      std::printf("  finish=%" PRIu32 " waits=%" PRIu32 " submit_us=%" PRIu64 " wait_us=%" PRIu64
                  " cache_sync=%" PRIu32 " cache_bytes=%" PRIu64 " cache_us=%" PRIu64 "\n",
                  ops.finish_calls, ops.finish_waits, ops.ppa_submit_us, ops.ppa_wait_us,
                  ops.explicit_cache_sync_calls, ops.explicit_cache_sync_bytes,
                  ops.explicit_cache_sync_us);
    }
  }

  const char* status = failure != nullptr ? kFail : accelerated_ ? kPass : kDegraded;
  const auto board_id = M5.Display.getBoard();
  const char* board = board_id == m5::board_t::board_M5Tab5    ? "M5Tab5"
                      : board_id == m5::board_t::board_M5Tab5X ? "M5Tab5X"
                                                               : "unknown";
  std::printf(
      "{\"status\":\"%s\",\"board\":\"%s\",\"m5unified_version\":\"0.2.29\","
      "\"m5gfx_version\":\"0.3.0\",\"cache_line_bytes\":",
      status, board);
  JsonNumber(alignment_.valid(), alignment_.psram);
  std::printf(
      ",\"display_backend\":\"%s\",\"psram_free_bytes\":%zu,"
      "\"internal_ram_free_bytes\":%zu,\"self_checks\":{",
      backend_.fast() ? "ppa_srm" : "m5gfx_fallback", heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
      heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  bool first = true;
  for (const auto& check : all) {
    std::printf("%s\"%s\":{\"status\":\"%s\",\"first_failure_reason\":", first ? "" : ",",
                check.name, check.status);
    JsonText(check.reason);
    std::fputc('}', stdout);
    first = false;
  }
  std::fputs("},\"first_failure_reason\":", stdout);
  JsonText(failure);
  std::fputs(",\"records\":[", stdout);
  first = true;
  for (const auto& record : records) {
    if (!first) {
      std::fputc(',', stdout);
    }
    PrintRecord(record, accelerated_);
    first = false;
  }
  std::puts("]}");
  std::fflush(stdout);
}

void Benchmark::Run() {
  counters_ = {};
  OffscreenChecks offscreen;
  if (accelerated_) {
    offscreen = RunOffscreenChecks(rasterizer_, software_, counters_, assets_, a_.surface,
                                   b_.surface, padded_, full_canvas_.surface, scratch_);
  }
  std::printf("[tab5] Offscreen checks: %s\n", accelerated_ ? "complete" : "SKIP");
  std::fflush(stdout);
  VerifyDisplays();
  std::printf("[tab5] Display checks: SRM %s, M5GFX %s, alignment fallback %s\n",
              display_srm_.status, display_fallback_.status, alignment_failure_.status);
  std::fflush(stdout);

  const char* verification_failure = nullptr;
  std::size_t next = 0;
  for (SceneConfig config : kConfigurations) {
    const Verification verify = Verify(config);
    std::printf("[tab5] Verify %s %s: %s\n", Name(config.scene), Name(config.policy),
                verify.failure == nullptr ? kPass : kFail);
    std::fflush(stdout);
    if (verification_failure == nullptr && verify.failure != nullptr) {
      verification_failure = verify.failure;
    }
    for (const Refresh refresh : {Refresh::kFull, Refresh::kDirty}) {
      auto& record = records_[next++];
      record = Measure(config, refresh, verify);
      std::printf("[tab5] Measure %s %s %s: %s\n", Name(config.scene), Name(config.policy),
                  Name(refresh), RecordStatus(record, accelerated_));
      std::fflush(stdout);
    }
  }
  frames_ = Check(frames_.name, verification_failure == nullptr, verification_failure);
  PrintReport(records_, offscreen);
}

constexpr std::array<Rect, 6> kButtons{{
    {20, 92, 110, 44},
    {138, 92, 134, 44},
    {280, 92, 148, 44},
    {452, 92, 146, 44},
    {606, 92, 116, 44},
    {1108, 92, 152, 44},
}};

bool DrawHud(Canvas& canvas, bool accelerated, RunMode mode, Scene scene, Refresh refresh,
             const FrameRun& last, const PpaFrameCounters& ops) {
  constexpr Color kSurface = Color::FromHex(0x181818);
  constexpr Color kButton = Color::FromHex(0x282828);
  constexpr Color kSelected = Color::FromHex(0xe8e8e8);
  constexpr Color kSelectedText = Color::FromHex(0x101010);
  constexpr Color kText = Color::FromHex(0xe8e8e8);
  constexpr Color kSecondary = Color::FromHex(0xa8a8a8);
  constexpr Color kDisabled = Color::FromHex(0x686868);
  constexpr const char* kSceneLabels[] = {"Fill heavy", "Blit and blend", "SRM transforms",
                                          "Mixed UI effects"};
  constexpr const char* kModeLabels[] = {"SW", "PPA-Strict", "PPA-Approx"};
  const char* labels[] = {kModeLabels[0],
                          kModeLabels[1],
                          kModeLabels[2],
                          "Next scene",
                          refresh == Refresh::kFull ? "Full" : "Dirty",
                          "Rerun benchmark"};

  canvas.SetLayer(7);
  if (!canvas.FillRect(100, {0, 0, kScreen.width, 152}, kSurface) ||
      !canvas.Text(101, {20, 17}, kSceneLabels[static_cast<unsigned>(scene)], kStudioTitleFont,
                   kText)) {
    return false;
  }
  const auto raster_ops = ops.raster_fill_ops + ops.raster_srm_copy_ops +
                          ops.raster_srm_rotate_ops + ops.raster_srm_scale_ops +
                          ops.raster_blend_rgb565_ops + ops.raster_blend_a8_ops;
  const auto draws = raster_ops + ops.sw_fallback_ops;
  const auto fraction = draws == 0 ? 0 : 100 * raster_ops / draws;
  const auto fps = last.total_us == 0 ? 0 : 1000000 / last.total_us;
  char render[24]{};
  char present[24]{};
  char share[24]{};
  std::snprintf(render, sizeof(render), "%u us render", static_cast<unsigned>(last.render_us()));
  std::snprintf(present, sizeof(present), "%u us present", static_cast<unsigned>(last.present_us));
  std::snprintf(share, sizeof(share), "%u FPS   %u%% PPA", static_cast<unsigned>(fps),
                static_cast<unsigned>(fraction));
  if (!canvas.Text(102, {20, 53},
                   mode == RunMode::kApprox ? "Experimental approx"
                   : accelerated            ? kModeLabels[static_cast<unsigned>(mode)]
                                            : "Software only",
                   kStudioBodyFont, kSecondary) ||
      !canvas.Text(103, {656, 29}, render, kStudioBodyFont, kText) ||
      !canvas.Text(104, {840, 29}, present, kStudioBodyFont, kText) ||
      !canvas.Text(105, {1036, 29}, share, kStudioBodyFont, kText)) {
    return false;
  }
  for (unsigned i = 0; i < kButtons.size(); ++i) {
    const Rect rect = kButtons[i];
    const bool selected = i == static_cast<unsigned>(mode);
    const bool disabled = !accelerated && (i == 1 || i == 2);
    const auto radius = static_cast<int16_t>(rect.height / 2);
    if (!canvas.RoundRect(106 + 2 * i, rect, radius, selected ? kSelected : kButton) ||
        !canvas.Text(107 + 2 * i,
                     {static_cast<int16_t>(rect.x + 16), static_cast<int16_t>(rect.y + 12)},
                     labels[i], kStudioBodyFont,
                     disabled   ? kDisabled
                     : selected ? kSelectedText
                                : kText)) {
      return false;
    }
  }
  return true;
}

void Benchmark::Interact() {
  RunMode mode = accelerated_ ? RunMode::kStrict : RunMode::kSoftware;
  Scene scene = Scene::kFillHeavy;
  Refresh refresh = Refresh::kDirty;
  FrameRun last;
  PpaFrameCounters last_ops;
  unsigned frame = 0;
  bool reset = true;
  for (;;) {
    if (reset) {
      sw_pipeline_.Reset(backend_, software_, software_canvas_.surface, scratch_);
      ppa_pipeline_.Reset(backend_, rasterizer_, primary_.surface, scratch_);
      last = {};
      last_ops = {};
      frame = 0;
    }
    const auto policy =
        mode == RunMode::kApprox ? PpaPolicy::kExperimentalApprox : PpaPolicy::kStrictExact;
    rasterizer_.set_policy(policy);
    const bool sw = mode == RunMode::kSoftware;
    if (!BuildScene(list_, assets_, {scene, policy}, frame)) {
      PpaFatalFault("interactive scene recording failed");
    }
    Canvas canvas(list_, kScreen);
    if (!DrawHud(canvas, accelerated_, mode, scene, refresh, last, last_ops)) {
      PpaFatalFault("interactive HUD recording failed");
    }
    const auto current = Frame(sw ? sw_pipeline_ : ppa_pipeline_, sw ? software_canvas_ : primary_,
                               scene, reset ? Refresh::kFull : refresh, false);
    if (current.stats.status == RenderStatus::kOk) {
      if (frame % 15 == 0) {
        last = current;
        last_ops = counters_;
      }
      ++frame;
    } else if (current.stats.status != RenderStatus::kIdle) {
      PpaFatalFault("interactive compositor failed");
    }
    reset = false;

    M5.update();
    const auto touch = M5.Touch.getDetail();
    if (touch.wasPressed() && touch.x >= 0 && touch.x < kScreen.width && touch.y >= 0 &&
        touch.y < kScreen.height) {
      const Rect point{static_cast<int16_t>(touch.x), static_cast<int16_t>(touch.y), 1, 1};
      for (unsigned i = 0; i < kButtons.size(); ++i) {
        if (!kButtons[i].Contains(point)) {
          continue;
        }
        if (i < 3) {
          if (i == 0 || accelerated_) {
            mode = static_cast<RunMode>(i);
            reset = true;
          }
        } else if (i == 3) {
          scene = static_cast<Scene>((static_cast<unsigned>(scene) + 1) % 4);
          reset = true;
        } else if (i == 4) {
          refresh = refresh == Refresh::kFull ? Refresh::kDirty : Refresh::kFull;
          reset = true;
        } else {
          Run();
          reset = true;
        }
        break;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(12));
  }
}

}

extern "C" void esp_heap_trace_alloc_hook(void*, std::size_t, uint32_t) {
  if (observing_heap.load(std::memory_order_relaxed)) {
    allocation_calls.fetch_add(1, std::memory_order_relaxed);
  }
}

extern "C" void esp_heap_trace_free_hook(void*) {
  if (observing_heap.load(std::memory_order_relaxed)) {
    free_calls.fetch_add(1, std::memory_order_relaxed);
  }
}

extern "C" void app_main() {
  auto config = M5.config();
  M5.begin(config);
  const bool internal_display_initialized =
      M5.getDisplayCount() != 0 && &M5.getDisplay(0) == &M5.Display;
  void* storage = heap_caps_aligned_alloc(alignof(Benchmark), sizeof(Benchmark),
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (storage == nullptr) {
    PpaFatalFault("allocation failed for benchmark state");
  }
  auto& benchmark = *new (storage) Benchmark();
  benchmark.Init(internal_display_initialized);
  benchmark.Run();
  benchmark.Interact();
}
