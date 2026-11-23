#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "pages/page_frosted_weather.h"
#include "pages/page_minimal_clock.h"
#include "pages/page_pop_print_poster.h"

namespace mcui::showcase {

class PageSet {
 public:
  Scene& operator[](std::size_t index) { return *pages_[index]; }

 private:
  MinimalClock clock_;
  PopPrintPoster poster_;
  FrostedWeather weather_;
  std::array<Scene*, kPageCount> pages_{&clock_, &poster_, &weather_};
};

inline constexpr std::size_t kArenaBytes = 4096;
inline constexpr uint16_t kSentinel = 0xfd13;

struct StripWorkspace {
  int16_t rows = kStripRows;
  MemoryDomain effects_domain = MemoryDomain::kDefault;
};

class RenderWorkspace {
 public:
  bool Init(ShowcaseAllocator::Domain& alloc, const ShowcaseViewport& v, bool isolated_full_frame,
            StripWorkspace strip = {}) {
    const auto cell = MediaFontCell(std::max(WeatherTtfSize(v), FontSize(v, 14)));
    cell_width_ = cell.width;
    cell_height_ = cell.height;
    const auto pixels = static_cast<std::size_t>(v.bounds().Area());
    const int blur_rows = strip.rows + 2 * std::lround(18 * v.scale);
    const auto strip_pixels =
        static_cast<std::size_t>(v.width) * std::min<int>(v.height, blur_rows);
    std::size_t effects_bytes = StripEffectsBytes(v);
    if (isolated_full_frame) {
      effects_bytes = pixels * 7;
    } else if (strip.effects_domain == MemoryDomain::kPsramRequired) {
      // Two RGB565 tile planes and the three-channel horizontal blur plane.
      effects_bytes = std::max(effects_bytes, strip_pixels * 7);
    }
    const auto vector_bytes = std::size_t{20000} + std::max(0, v.width - 320) * 8;
    const auto ttf_bytes = std::size_t{8192} + std::max(0, v.height - 240) * 40;
    constexpr std::size_t kSlots = 36;
    if (!effects_.Init(alloc, effects_bytes, strip.effects_domain, 8) ||
        !vector_.Init(alloc, vector_bytes, MemoryDomain::kDefault, 8) ||
        !ttf_.Init(alloc, ttf_bytes, MemoryDomain::kDefault, alignof(std::max_align_t)) ||
        !slots_.Init(alloc, kSlots) || !atlas_.Init(alloc, kSlots * cell_width_ * cell_height_)) {
      return false;
    }
    Reset();
    return true;
  }

  void Reset() {
    rasterizer_.SetVectorScratch({vector_.data(), vector_.size()});
    cache_ = {slots_.data(), slots_.size(), atlas_.data(),
              atlas_.size(), cell_width_,   cell_height_};
    cache_.Clear();
    rasterizer_.SetTtfCache(&cache_, {ttf_.data(), ttf_.size()});
  }

  SoftwareRasterizer& rasterizer() { return rasterizer_; }
  TtfGlyphCache& cache() { return cache_; }
  EffectsScratch effects() const { return {effects_.data(), effects_.size()}; }
  std::size_t atlas_bytes() const { return atlas_.size(); }
  std::size_t slot_bytes() const { return slots_.size() * sizeof(TtfGlyphSlot); }

 private:
  ShowcaseBuffer<std::byte> effects_;
  ShowcaseBuffer<std::byte> vector_;
  ShowcaseBuffer<std::byte> ttf_;
  ShowcaseBuffer<TtfGlyphSlot> slots_;
  ShowcaseBuffer<uint8_t> atlas_;
  TtfGlyphCache cache_;
  SoftwareRasterizer rasterizer_;
  uint16_t cell_width_ = 0;
  uint16_t cell_height_ = 0;
};

struct Hooks {
  void (*begin_allocations)() = nullptr;
  std::size_t (*end_allocations)() = nullptr;
  void (*diagnose)(const char*, int, const char*, int, int, uint16_t, uint16_t, Rect) = nullptr;
  void (*capture)(void*, const char*, unsigned, const ShowcaseBackend&) = nullptr;
  void* capture_context = nullptr;
  void (*between_frames)() = nullptr;
};

struct FrameTiming {
  uint64_t record = 0;
  uint64_t prepare = 0;
  uint64_t wall = 0;
  uint64_t present_wait = 0;
  uint64_t end_wait = 0;
  uint64_t scheduler_wait = 0;

  uint64_t total() const { return record + wall - std::min(wall, scheduler_wait); }
};

class ShowcaseRunner {
 public:
  ShowcaseRunner(ShowcaseAllocator& allocator, Clock clock, Hooks hooks = {})
      : allocator_(allocator), clock_(clock), hooks_(hooks) {}
  ~ShowcaseRunner() { StopPreview(); }

  bool Init(int w, int h, ShowcaseMaskShape mask, MemoryDomain strips, bool checks,
            StripWorkspace workspace = {}) {
    verify_ = checks;
    strip_rows_ = workspace.rows;
    if (!InitViewport(allocator_, w, h, mask, circle_, view_) ||
        !strip_a_.Init(allocator_.viewport, w * strip_rows_, strips, 4) ||
        !strip_b_.Init(allocator_.viewport, w * strip_rows_, strips, 4) ||
        !commands_.Init(allocator_.viewport, kCommandCapacity, MemoryDomain::kDefault,
                        alignof(DrawCmd), kBoardDrawCmdBytes) ||
        !history_.Init(allocator_.viewport, kCommandCapacity, MemoryDomain::kDefault,
                       alignof(DrawCmd), kBoardDrawCmdBytes) ||
        !arena_.Init(allocator_.viewport, kArenaBytes, MemoryDomain::kDefault, 16) ||
        !main_.Init(allocator_.viewport, view_, false, workspace)) {
      return false;
    }
    return !checks || InitHost();
  }

  const ShowcaseViewport& viewport() const { return view_; }
  Scene& GetScene(std::size_t index) { return scenes_[index]; }

  bool StartPreview(Scene& scene, IDisplayBackend& backend) {
    StopPreview();
    if (!Enter(scene)) {
      scene.Exit();
      return false;
    }
    preview_scene_ = &scene;
    preview_.emplace(backend, main_.rasterizer(), StripConfig());
    preview_index_ = 0;
    return true;
  }

  void StopPreview() {
    preview_.reset();
    if (preview_scene_ != nullptr) {
      preview_scene_->Exit();
      preview_scene_ = nullptr;
    }
  }

  RenderStatus StepPreview() {
    if (!preview_) return RenderStatus::kInvalidConfig;
    if (preview_index_ == kSampleCount) {
      if (!preview_scene_->ResetPlayback()) return RenderStatus::kInvalidConfig;
      preview_->InvalidateAll();
      preview_index_ = 0;
    }
    const bool idle = preview_index_ == kAnimatedFrames;
    const auto frame = idle ? kAnimatedFrames - 1 : preview_index_;
    const auto before = allocator_.attempts();
    DisplayList list(commands_.data(), commands_.size());
    FrameArena arena(arena_.data(), arena_.size());
    if ((preview_index_ % 2 != 0 && arena.AllocRaw(16, 8) == nullptr) ||
        !preview_scene_->RecordFrame(list, arena, frame, view_)) {
      return RenderStatus::kInvalidConfig;
    }
    auto result = preview_->RenderFrame(list).status;
    if (before != allocator_.attempts() ||
        result != (idle ? RenderStatus::kIdle : RenderStatus::kOk)) {
      return RenderStatus::kInvalidConfig;
    }
    ++preview_index_;
    return result;
  }

  bool Enter(Scene& scene, std::size_t fail_at = 0) {
    allocator_.BeginScene(fail_at);
    main_.Reset();
    if (verify_) {
      direct_.Reset();
      reference_.Reset();
    }
    const auto start = clock_();
    const bool entered = scene.Enter(allocator_.scene, main_.rasterizer(), view_);
    enter_total_ = clock_() - start;
    return entered;
  }

  bool Run(Scene& scene, PageMetrics& out, ShowcaseMode mode, IDisplayBackend* external = nullptr) {
    out = {};
    out.id = scene.Id();
    if (!Enter(scene)) {
      scene.Exit();
      Diagnose(scene, -1, "Enter failed");
      return false;
    }
    out.timing.enter_total = enter_total_;
    out.peaks.enter_peak_bytes = allocator_.scene_peak();
    out.peaks.steady_bytes = allocator_.Stats(Account::kScene).bytes;
    out.peaks.max_single_alloc_bytes = allocator_.scene_max_alloc();
    out.peaks.strip_peak_board_bytes = allocator_.strip_peak();
    out.peaks.viewport_bytes = allocator_.Stats(Account::kViewport).bytes;
    out.peaks.viewport_board_bytes = allocator_.Stats(Account::kViewport).board_bytes;
    out.peaks.host_verification_bytes = allocator_.Stats(Account::kHost).bytes;
    out.peaks.ttf_atlas_bytes = main_.atlas_bytes();
    out.peaks.ttf_slot_meta_bytes = main_.slot_bytes();
    const bool perf = mode == ShowcaseMode::kPerf;
    TimingSeries timing;
    const bool preflight = RunScript(scene, out, timing, verify_, !perf, external, 0);
    bool ok = preflight;
    if (perf && ok) {
      TimingSeries warmup;
      ok = scene.ResetPlayback() && RunScript(scene, out, warmup, false, false, external, 0);
      for (int repeat = 0; ok && repeat < 4; ++repeat) {
        ok = scene.ResetPlayback() && RunScript(scene, out, timing, false, true, external, repeat);
      }
    }
    timing.Summarize(out);
    scene.Exit();
    out.gates.live_allocs_after_exit = allocator_.Stats(Account::kScene).blocks;
    return ok && out.gates.live_allocs_after_exit == 0;
  }

 private:
  struct Issue {
    const char* message = nullptr;
    int sample = -1;
    int x = -1;
    int y = -1;
    uint16_t expected = 0;
    uint16_t actual = 0;
    Rect dirty{};
  };

  struct TimingSeries {
    std::array<uint64_t, 44> totals{};
    uint32_t count = 0;
    FrameTiming sum{};

    void Add(FrameTiming t) {
      totals[count++] = t.total();
      sum.record += t.record;
      sum.prepare += t.prepare;
      sum.wall += t.wall;
      sum.present_wait += t.present_wait;
      sum.end_wait += t.end_wait;
      sum.scheduler_wait += t.scheduler_wait;
    }

    void Summarize(PageMetrics& out) {
      if (count == 0) {
        return;
      }
      auto& t = out.timing;
      const double n = count;
      std::sort(totals.begin(), totals.begin() + count);
      t.sample_count = count;
      t.total_p50 = totals[(count * 50 + 99) / 100 - 1];
      t.total_p95 = totals[(count * 95 + 99) / 100 - 1];
      t.total_max = totals[count - 1];
      t.record_avg = sum.record / n;
      t.prepare_avg = sum.prepare / n;
      t.render_frame_wall_avg = sum.wall / n;
      t.present_wait_us = sum.present_wait / n;
      t.end_frame_wait_us = sum.end_wait / n;
      t.scheduler_wait_us = sum.scheduler_wait / n;
      t.backend_wait_avg = t.present_wait_us + t.end_frame_wait_us;
      t.render_us =
          std::max(0.0, t.render_frame_wall_avg - t.backend_wait_avg - t.scheduler_wait_us);
    }
  };

  bool InitHost() {
    auto& host = allocator_.host;
    const auto count = view_.bounds().Area();
    return strip_display_.Init(host, view_) && direct_display_.Init(host, view_, false) &&
           direct_pixels_.Init(host, count) && ref_pixels_.Init(host, count) &&
           direct_history_.Init(host, kCommandCapacity) && direct_.Init(host, view_, true) &&
           reference_.Init(host, view_, true);
  }

  CompositorConfig StripConfig() const {
    return {.mode = RenderMode::kPartialStrip,
            .primary_surface = RgbSurface(strip_a_.data(), view_.width, strip_rows_),
            .secondary_surface = RgbSurface(strip_b_.data(), view_.width, strip_rows_),
            .prev_cmd_storage = history_.data(),
            .prev_cmd_capacity = history_.size(),
            .clear_color = kGround,
            .dirty_config = {.merge_overhead_px = 0},
            .effects_scratch = main_.effects()};
  }

  CompositorConfig DirectConfig() const {
    return {.primary_surface = RgbSurface(direct_pixels_.data(), view_.width, view_.height),
            .prev_cmd_storage = direct_history_.data(),
            .prev_cmd_capacity = direct_history_.size(),
            .clear_color = kGround,
            .dirty_config = {.merge_overhead_px = 0},
            .effects_scratch = direct_.effects()};
  }

  static IdleCheck GetIdle(const FrameStats& stats, const BackendFrame& backend) {
    return {stats.status,   stats.dirty_rect_count, stats.dirty_pixels, stats.replayed_pixels,
            backend.begins, backend.presents,       backend.ends};
  }

  bool RunScript(Scene& scene, PageMetrics& out, TimingSeries& timing, bool checked, bool measure,
                 IDisplayBackend* external, int repeat) {
    IDisplayBackend& target = external == nullptr ? strip_display_ : *external;
    ObservedBackend strip(target, clock_);
    strip.SetTiming(measure);
    strip.SetYield(hooks_.between_frames);
    TimingRasterizerProxy proxy(main_.rasterizer(), clock_);
    Compositor renderer(strip, proxy, StripConfig());
    ObservedBackend full(direct_display_, clock_);
    full.SetTiming(false);
    std::optional<Compositor> direct;
    if (checked) {
      std::fill_n(direct_pixels_.data(), direct_pixels_.size(), kSentinel);
      direct.emplace(full, direct_.rasterizer(), DirectConfig());
      out.pixel_hashes_status = HashStatus::kRecorded;
      out.gates.direct_strip_equal = out.gates.fullframe_ref_equal = Gate::kPass;
      out.gates.independent_assertions = out.gates.motion_bounds_verified = Gate::kPass;
    }
    DisplayList list(commands_.data(), commands_.size());
    FrameArena frame_arena(arena_.data(), arena_.size());
    const auto attempts = allocator_.attempts();
    if (hooks_.begin_allocations != nullptr) {
      hooks_.begin_allocations();
    }
    bool ok = true;
    Issue issue;
    const auto note = [&](const char* what, std::size_t sample) {
      if (issue.message == nullptr) issue = {what, static_cast<int>(sample)};
    };
    for (std::size_t i = 0; i < kSampleCount && ok; ++i) {
      const bool idle = i == kAnimatedFrames;
      const uint32_t frame = idle ? kAnimatedFrames - 1 : i;
      const auto start = measure ? clock_() : 0;
      list.Clear();
      if ((i % 2 != 0 && frame_arena.AllocRaw(16, 8) == nullptr) ||
          !scene.RecordFrame(list, frame_arena, frame, view_)) {
        note("RecordFrame failed", i);
        ok = false;
        break;
      }
      const auto recorded = measure ? clock_() : 0;
      proxy.Reset(measure);
      strip.Reset();
      const auto stats = renderer.RenderFrame(list);
      const auto rendered = measure ? clock_() : 0;
      const auto backend = strip.frame();
      const FrameTiming t{recorded - start,     proxy.prepare_us(), rendered - recorded,
                          backend.present_wait, backend.end_wait,   backend.scheduler_wait};
      if (idle) {
        out.idle_frame_included = true;
        out.idle_check = GetIdle(stats, backend);
        if (measure && repeat == 0) {
          out.timing.idle_frame_total = t.total();
        }
      } else if (measure && i == 0) {
        if (repeat == 0) {
          out.timing.cold_frame_total = t.total();
        }
      } else if (measure) {
        timing.Add(t);
      }
      auto& sample = out.samples[i];
      sample.sample_index = i;
      sample.logical_frame = frame;
      sample.is_idle = idle;
      out.sequence_size = i + 1;
      ok = idle ? out.idle_check.Passed() : stats.status == RenderStatus::kOk;
      if (!ok) {
        note(stats.status == RenderStatus::kScratchExhausted
                 ? "RenderFrame scratch exhausted"
                 : "unexpected RenderStatus or idle activity",
             i);
      }
      if (checked && ok) {
        full.Reset();
        const auto direct_stats = direct->RenderFrame(list);
        if (idle) {
          out.direct_idle_check = GetIdle(direct_stats, full.frame());
          out.has_direct_idle = true;
        }
        const bool direct_ok =
            idle ? out.direct_idle_check.Passed() : direct_stats.status == RenderStatus::kOk;
        const auto ref = RgbSurface(ref_pixels_.data(), view_.width, view_.height);
        const auto ref_status = RenderToSurface(reference_.rasterizer(), ref, list, kGround, true,
                                                view_.mask, reference_.effects());
        sample.hash = HashVisible(view_, strip_display_.pixels());
        sample.has_hash = true;
        if (!direct_ok) note("direct render status or idle activity", i);
        if (ref_status != RenderStatus::kOk) note("full-frame reference render status", i);
        if (!direct_ok || !ComparePixels(i, direct_pixels_.data(), true, issue)) {
          out.gates.direct_strip_equal = Gate::kFail;
        }
        if (ref_status != RenderStatus::kOk ||
            !ComparePixels(i, ref_pixels_.data(), false, issue)) {
          out.gates.fullframe_ref_equal = Gate::kFail;
        }
        if (!idle) {
          const VerifyFrame f{view_, strip_display_, list, stats, frame};
          if (i > 0 && sample.hash == out.samples[i - 1].hash) {
            out.gates.independent_assertions = Gate::kFail;
            note("animated frame did not change visible pixels", i);
          }
          if (!scene.AssertPixels(f)) {
            out.gates.independent_assertions = Gate::kFail;
            note("independent pixel assertion failed", i);
          }
          if (!scene.AssertMotion(f)) {
            out.gates.motion_bounds_verified = Gate::kFail;
            note("motion bounds assertion failed", i);
          }
        } else {
          if (sample.hash != out.samples[i - 1].hash) note("idle pixel hash changed", i);
          ok &= direct_ok && sample.hash == out.samples[i - 1].hash;
        }
        if (hooks_.capture != nullptr && !idle) {
          hooks_.capture(hooks_.capture_context, scene.Id(), i, strip_display_);
        }
      }
      if (!idle && repeat == 0 && (checked || !verify_)) {
        out.dirty_transfer_ratio_avg +=
            static_cast<double>(backend.transfer_pixels) / view_.bounds().Area();
        out.dirty_visible_ratio_avg +=
            static_cast<double>(backend.visible_pixels) / view_.visible_pixels;
        out.replayed_pixels_avg += stats.replayed_pixels;
        out.culled_cmds_avg += stats.culled_cmds;
      }
      out.peaks.arena_bytes = std::max(out.peaks.arena_bytes, frame_arena.PeakBytes());
      auto& raster = main_.rasterizer();
      out.peaks.vector_scratch_bytes =
          std::max(out.peaks.vector_scratch_bytes, raster.LastVectorScratchPeakBytes());
      out.peaks.effects_scratch_bytes =
          std::max(out.peaks.effects_scratch_bytes, renderer.LastEffectsScratchPeakBytes());
      out.peaks.ttf_scratch_bytes =
          std::max(out.peaks.ttf_scratch_bytes, raster.LastTtfScratchPeakBytes());
      out.peaks.ttf_used_slots = std::max(out.peaks.ttf_used_slots, main_.cache().UsedSlots());
      out.peaks.ttf_evictions = main_.cache().EvictionCount();
      frame_arena.Reset();
      if (!idle && hooks_.between_frames != nullptr) {
        hooks_.between_frames();
      }
    }
    if (hooks_.end_allocations != nullptr) {
      out.gates.global_hot_path_allocs += hooks_.end_allocations();
    }
    out.gates.showcase_hot_path_allocs += allocator_.attempts() - attempts;
    if (issue.message != nullptr && hooks_.diagnose != nullptr) {
      hooks_.diagnose(scene.Id(), issue.sample, issue.message, issue.x, issue.y, issue.expected,
                      issue.actual, issue.dirty);
    }
    if (checked || !verify_) {
      out.dirty_transfer_ratio_avg /= kAnimatedFrames;
      out.dirty_visible_ratio_avg /= kAnimatedFrames;
      out.replayed_pixels_avg /= kAnimatedFrames;
      out.culled_cmds_avg /= kAnimatedFrames;
    }
    if (checked) {
      out.has_scene_hash = true;
      out.scene_pixel_hash_fnv64 = HashSamples(out);
    }
    out.gates.idle_frame_verified = ok && out.idle_frame_included ? Gate::kPass : Gate::kFail;
    return ok && strip_display_.valid() && direct_display_.valid() &&
           out.gates.direct_strip_equal != Gate::kFail &&
           out.gates.fullframe_ref_equal != Gate::kFail &&
           out.gates.motion_bounds_verified != Gate::kFail &&
           out.gates.independent_assertions != Gate::kFail &&
           out.gates.showcase_hot_path_allocs == 0 && out.gates.global_hot_path_allocs == 0;
  }

  bool ComparePixels(int sample, const uint16_t* pixels, bool sentinel, Issue& issue) const {
    const auto* reference = strip_display_.pixels();
    for (int y = 0; y < view_.height; ++y) {
      const auto span = view_.RowSpan(Coord(y));
      for (int x = 0; x < view_.width; ++x) {
        const bool inside = x >= span.x_min && x < span.x_max;
        const auto offset = y * view_.width + x;
        const auto expected = inside ? reference[offset] : kSentinel;
        if ((inside || sentinel) && pixels[offset] != expected) {
          Rect dirty{};
          for (std::size_t j = 0; j < strip_display_.rect_count(); ++j) {
            if (strip_display_.rects()[j].Contains(Box(x, y, 1, 1))) {
              dirty = strip_display_.rects()[j];
              break;
            }
          }
          if (issue.message == nullptr) {
            issue = {
                sentinel ? "direct" : "fullframe", sample, x, y, expected, pixels[offset], dirty};
          }
          return false;
        }
      }
    }
    return true;
  }

  void Diagnose(Scene& scene, int index, const char* message) const {
    if (hooks_.diagnose != nullptr) {
      hooks_.diagnose(scene.Id(), index, message, -1, -1, 0, 0, {});
    }
  }

  ShowcaseAllocator& allocator_;
  Clock clock_;
  Hooks hooks_;
  PageSet scenes_;
  CircleMaskProvider circle_;
  ShowcaseViewport view_;
  ShowcaseBuffer<uint16_t> strip_a_, strip_b_, direct_pixels_, ref_pixels_;
  ShowcaseBuffer<DrawCmd> commands_, history_, direct_history_;
  ShowcaseBuffer<std::byte> arena_;
  ShowcaseBackend strip_display_, direct_display_;
  RenderWorkspace main_, direct_, reference_;
  std::optional<Compositor> preview_;
  Scene* preview_scene_ = nullptr;
  uint32_t preview_index_ = 0;
  uint64_t enter_total_ = 0;
  int16_t strip_rows_ = kStripRows;
  bool verify_ = false;
};

}  // namespace mcui::showcase
