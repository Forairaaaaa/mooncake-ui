#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <new>

#include "showcase_compare.h"
#include "showcase_runner.h"

#if defined(__APPLE__)
#include <dlfcn.h>
#endif
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define MCUI_SHOWCASE_ASAN 1
#endif
#endif
#if defined(__APPLE__) && MCUI_SHOWCASE_ASAN
#include <sanitizer/allocator_interface.h>
#endif

#include "headless_backend.h"
#include "mooncake_ui/render/std_allocator.h"

namespace {

std::atomic<bool> watch_allocations{false};
std::atomic<std::size_t> allocation_count{0};

void CountAllocation() {
  if (watch_allocations.load(std::memory_order_relaxed)) {
    allocation_count.fetch_add(1, std::memory_order_relaxed);
  }
}

#if defined(__APPLE__) && MCUI_SHOWCASE_ASAN
void SanitizerAllocation(const volatile void*, std::size_t) { CountAllocation(); }
void SanitizerFree(const volatile void*) {}
#elif defined(__APPLE__)
using MallocLogger = void (*)(uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uint32_t);
MallocLogger prior_logger = nullptr;
void LogAllocation(uint32_t type, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uint32_t e) {
  constexpr uint32_t kAllocate = 2;
  if ((type & kAllocate) != 0) {
    CountAllocation();
  }
  if (prior_logger != nullptr) {
    prior_logger(type, a, b, c, d, e);
  }
}
#endif

bool InstallAllocationProbe() {
#if defined(__APPLE__) && MCUI_SHOWCASE_ASAN
  return __sanitizer_install_malloc_and_free_hooks(SanitizerAllocation, SanitizerFree) != 0;
#elif defined(__APPLE__)
  auto* logger = static_cast<MallocLogger*>(dlsym(RTLD_DEFAULT, "malloc_logger"));
  if (logger == nullptr) {
    return false;
  }
  prior_logger = *logger;
  *logger = LogAllocation;
  return true;
#elif defined(__linux__)
  return true;
#else
  return false;
#endif
}

void BeginAllocations() {
  allocation_count.store(0, std::memory_order_relaxed);
  watch_allocations.store(true, std::memory_order_relaxed);
}

std::size_t EndAllocations() {
  watch_allocations.store(false, std::memory_order_relaxed);
  return allocation_count.load(std::memory_order_relaxed);
}

}  // namespace

#if defined(__linux__)
extern "C" void* __real_malloc(std::size_t);
extern "C" void* __real_calloc(std::size_t, std::size_t);
extern "C" void* __real_realloc(void*, std::size_t);

extern "C" void* __wrap_malloc(std::size_t bytes) {
  CountAllocation();
  return __real_malloc(bytes);
}

extern "C" void* __wrap_calloc(std::size_t count, std::size_t bytes) {
  CountAllocation();
  return __real_calloc(count, bytes);
}

extern "C" void* __wrap_realloc(void* memory, std::size_t bytes) {
  CountAllocation();
  return __real_realloc(memory, bytes);
}

void* operator new(std::size_t bytes) {
  if (void* result = __wrap_malloc(std::max<std::size_t>(1, bytes)); result != nullptr) {
    return result;
  }
  std::abort();
}

void* operator new[](std::size_t bytes) { return ::operator new(bytes); }

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }
#endif

namespace {

using namespace mcui::showcase;
using mcui::backend::HeadlessBackend;
namespace fs = std::filesystem;

uint64_t Now() {
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

constexpr const char* Abi() {
#if defined(__aarch64__)
  return "arm64";
#elif defined(__x86_64__)
  return "x86_64";
#else
  return "unknown";
#endif
}

void Diagnose(const char* id, int frame, const char* reason, int x, int y, uint16_t expected,
              uint16_t actual, Rect dirty) {
  if (x < 0) {
    std::fprintf(stderr, "%s sample %d: %s\n", id, frame, reason);
  } else {
    std::fprintf(stderr,
                 "%s sample %d %s x=%d y=%d expected_rgb565=%04x actual_rgb565=%04x "
                 "dirty_rect=[%d,%d,%d,%d]\n",
                 id, frame, reason, x, y, expected, actual, dirty.x, dirty.y, dirty.width,
                 dirty.height);
  }
}

struct Options {
  const char* out = nullptr;
  const char* compare = nullptr;
  const char* scene = "all";
  int width = 320;
  int height = 240;
  ShowcaseMaskShape mask = ShowcaseMaskShape::kRect;
  ShowcaseMode mode = ShowcaseMode::kCorrectness;
  std::size_t budget = kBoardBudget;
  bool explicit_budget = false;
  bool self_test = false;
  CompareOptions compare_options;
};

template <typename N>
bool Number(std::string_view value, N& out) {
  if (value.empty()) {
    return false;
  }
  const auto end = value.data() + value.size();
  const auto parsed = std::from_chars(value.data(), end, out);
  return parsed.ec == std::errc{} && parsed.ptr == end;
}

bool ReadOptions(int argc, char** argv, Options& o) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view name = argv[i];
    if (name == "--self-test") {
      o.self_test = true;
      continue;
    }
    if (name == "--allow-pixel-diff") {
      o.compare_options.allow_pixel_diff = true;
      continue;
    }
    if (++i == argc) {
      return false;
    }
    const std::string_view value = argv[i];
    if (name == "--out") {
      o.out = argv[i];
    } else if (name == "--compare") {
      o.compare = argv[i];
    } else if (name == "--scene" && (value == "all" || SceneIndex(value) >= 0)) {
      o.scene = argv[i];
    } else if (name == "--mask" && (value == "rect" || value == "round")) {
      o.mask = value == "rect" ? ShowcaseMaskShape::kRect : ShowcaseMaskShape::kRound;
    } else if (name == "--mode" && (value == "correctness" || value == "perf")) {
      o.mode = value == "correctness" ? ShowcaseMode::kCorrectness : ShowcaseMode::kPerf;
    } else if (name == "--size") {
      const auto sep = value.find('x');
      if (sep == std::string_view::npos || !Number(value.substr(0, sep), o.width) ||
          !Number(value.substr(sep + 1), o.height) || !ValidSize(o.width, o.height)) {
        return false;
      }
    } else if (name == "--frames" && value == "12") {
      continue;
    } else if (name == "--mem-limit-bytes") {
      if (!Number(value, o.budget) || o.budget == 0) return false;
      o.explicit_budget = true;
    } else if (name == "--mem-tolerance-bytes") {
      if (!Number(value, o.compare_options.memory_bytes)) return false;
    } else if (name == "--mem-tolerance-pct" || name == "--perf-regression-pct") {
      auto& field =
          name == "--mem-tolerance-pct" ? o.compare_options.memory_pct : o.compare_options.perf_pct;
      if (!Number(value, field) || !std::isfinite(field) || field < 0) return false;
    } else {
      return false;
    }
  }
  return o.self_test || o.out != nullptr;
}

void InitReport(const Options& o, const ShowcaseViewport& v, ShowcaseReport& report) {
  report.platform = "headless";
  report.abi = Abi();
  report.build_type = MCUI_SHOWCASE_BUILD_TYPE;
  report.width = v.width;
  report.height = v.height;
  report.mask_shape = v.mask_shape;
  report.visible_pixels = v.visible_pixels;
  report.mode = o.mode;
  report.clock_source = "steady_clock";
  report.scene_selection = o.scene;
  report.transfer_mode = "host_capture";
}

class FrameCaptures {
 public:
  bool Init(ShowcaseAllocator::Domain& allocator, const ShowcaseViewport& v) {
    for (auto& snap : frames_) {
      if (!snap.pixels.Init(allocator, v.bounds().Area()) ||
          !snap.dirty.Init(allocator, v.bounds().Area() / 4)) {
        return false;
      }
    }
    return true;
  }

  void Reset() {
    for (auto& snap : frames_) {
      snap.count = 0;
      snap.frame = -1;
    }
  }

  static void Capture(void* context, const char* id, unsigned frame,
                      const ShowcaseBackend& backend) {
    auto& self = *static_cast<FrameCaptures*>(context);
    int index = -1;
    if (frame == 5) index = 0;
    if (std::strcmp(id, kPageIds[2]) == 0 && frame == 0) index = 1;
    if (std::strcmp(id, kPageIds[2]) == 0 && frame == 11) index = 2;
    if (index < 0) return;
    auto& snap = self.frames_[index];
    std::copy_n(backend.pixels(), snap.pixels.size(), snap.pixels.data());
    std::copy_n(backend.rects(), backend.rect_count(), snap.dirty.data());
    snap.count = backend.rect_count();
    snap.frame = frame;
  }

  bool Save(const fs::path& out, const ShowcaseViewport& view, const char* id) const {
    for (const auto& snap : frames_) {
      if (snap.frame < 0) continue;
      const auto stem = std::string(id) + "_frame_" + std::to_string(snap.frame);
      const Surface full = RgbSurface(snap.pixels.data(), view.width, view.height);
      HeadlessBackend display(CapsFor(view));
      const Rect bounds = view.bounds();
      display.BeginFrame(bounds);
      display.Present(bounds, full);
      display.EndFrame();
      if (!display.SavePng((out / (stem + ".png")).c_str())) return false;
      display.BeginFrame(bounds);
      for (std::size_t i = 0; i < snap.count; ++i) {
        const Rect rect = snap.dirty[i];
        display.Present(rect, full.SubSurface(rect));
      }
      display.EndFrame();
      if (!display.SaveDirtyOverlayPng((out / (stem + "_dirty.png")).c_str())) return false;
    }
    return true;
  }

 private:
  struct Snapshot {
    ShowcaseBuffer<uint16_t> pixels;
    ShowcaseBuffer<Rect> dirty;
    std::size_t count = 0;
    int frame = -1;
  };

  std::array<Snapshot, 3> frames_;
};

Hooks HeadlessHooks() { return {BeginAllocations, EndAllocations, Diagnose}; }

bool RunSuite(const Options& options, ShowcaseReport& report) {
  report = {};
  const bool screenshot = options.out != nullptr;
  const bool budget =
      options.width == 320 && options.height == 240 && options.mask == ShowcaseMaskShape::kRect;
  StdHeapAllocator heap;
  ShowcaseAllocator allocator(heap, budget || options.explicit_budget ? options.budget : 0);
  bool ok = true;
  {
    FrameCaptures captures;
    auto hooks = HeadlessHooks();
    hooks.capture = screenshot ? FrameCaptures::Capture : nullptr;
    hooks.capture_context = &captures;
    ShowcaseRunner runner(allocator, Now, hooks);
    if (!runner.Init(options.width, options.height, options.mask, MemoryDomain::kDefault, true)) {
      std::fputs("viewport allocation failed\n", stderr);
      return false;
    }
    const auto& viewport = runner.viewport();
    if (screenshot && !captures.Init(allocator.host, viewport)) {
      std::fputs("snapshot allocation failed\n", stderr);
      return false;
    }
    InitReport(options, viewport, report);
    const bool all = std::strcmp(options.scene, "all") == 0;
    for (std::size_t i = 0; i < kPageCount; ++i) {
      auto& scene = runner.GetScene(i);
      if (!all && std::strcmp(options.scene, scene.Id()) != 0) continue;
      if (screenshot) captures.Reset();
      auto& metrics = report.scenes[report.scene_count++];
      const bool passed = runner.Run(scene, metrics, options.mode);
      ok &= passed;
      if (screenshot && passed) ok &= captures.Save(options.out, viewport, scene.Id());
      std::fprintf(stdout, "%s %s  strip peak %zu B  hot allocation %zu/%zu\n", scene.Id(),
                   passed ? "PASS" : "FAIL", metrics.peaks.strip_peak_board_bytes,
                   metrics.gates.showcase_hot_path_allocs, metrics.gates.global_hot_path_allocs);
    }
  }
  report.all_gates_passed = ok && allocator.Empty();
  return report.all_gates_passed;
}

bool CompareFile(const Options& options, const ShowcaseReport& current) {
  std::ifstream input(options.compare, std::ios::binary);
  if (!input) {
    std::fprintf(stderr, "cannot open baseline %s\n", options.compare);
    return false;
  }
  const std::string data((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>{});
  JsonValue parsed;
  ShowcaseReport baseline;
  std::string error;
  if (!JsonReader(data).Read(parsed)) {
    std::fputs("baseline $: malformed JSON\n", stderr);
    return false;
  }
  if (!ParseReport(parsed, baseline, error) ||
      !Compare(baseline, current, options.compare_options, error, stdout)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return false;
  }
  return true;
}

bool RoundTrip(const ShowcaseReport& report) {
  FILE* file = std::tmpfile();
  if (file == nullptr) return false;
  bool ok = WriteReport(file, report) && std::fflush(file) == 0;
  std::rewind(file);
  std::string data;
  char chunk[2048];
  while (const auto size = std::fread(chunk, 1, sizeof(chunk), file)) {
    data.append(chunk, size);
  }
  ok &= std::ferror(file) == 0;
  ok &= std::fclose(file) == 0;
  JsonValue tree;
  ShowcaseReport decoded;
  std::string error;
  return ok && JsonReader(data).Read(tree) && ParseReport(tree, decoded, error) &&
         Compare(report, decoded, {}, error);
}

bool CompareSelfTest(const ShowcaseReport& baseline) {
  std::string error;
  const CompareOptions strict;
  if (!Compare(baseline, baseline, strict, error) || !RoundTrip(baseline)) return false;
  auto platform_report = baseline;
  platform_report.platform = "esp32";
  platform_report.abi = "xtensa-esp32";
  for (auto& scene : platform_report.scenes) {
    scene.pixel_hashes_status = HashStatus::kNotRun;
    scene.has_scene_hash = false;
    scene.has_direct_idle = false;
    for (auto& sample : scene.samples) {
      sample.has_hash = false;
    }
    for (auto [name, field] : kGateFields) {
      if (field != &Gates::idle_frame_verified) {
        scene.gates.*field = Gate::kNotRun;
      }
    }
  }
  if (!Compare(platform_report, platform_report, strict, error) || !RoundTrip(platform_report) ||
      Compare(platform_report, baseline, strict, error)) {
    return false;
  }
  platform_report.platform = "headless";
  platform_report.abi = baseline.abi;
  if (Compare(platform_report, baseline, strict, error)) return false;
  auto other = baseline;
  other.abi = "incompatible";
  if (Compare(baseline, other, strict, error)) return false;
  other = baseline;
  --other.scene_count;
  if (Compare(other, other, strict, error)) return false;
  other = baseline;
  other.scene_selection = other.scenes[0].id;
  other.scene_count = 1;
  if (Compare(other, other, strict, error)) return false;
  other = baseline;
  other.scenes[1].id = other.scenes[0].id;
  if (Compare(other, other, strict, error)) return false;
  other = baseline;
  auto& s = other.scenes[0];
  std::move(s.samples.begin() + 5, s.samples.end(), s.samples.begin() + 4);
  --s.sequence_size;
  if (Compare(other, other, strict, error)) return false;
  other = baseline;
  s.samples[3].hash ^= 1;
  if (Compare(baseline, other, {.allow_pixel_diff = true}, error)) return false;
  s.scene_pixel_hash_fnv64 = HashSamples(s);
  if (Compare(baseline, other, strict, error) ||
      !Compare(baseline, other, {.allow_pixel_diff = true}, error))
    return false;
  other = baseline;
  s.samples.back().hash ^= 1;
  s.scene_pixel_hash_fnv64 = HashSamples(s);
  if (Compare(other, other, {.allow_pixel_diff = true}, error)) return false;
  other = baseline;
  s.idle_check.backend_end_delta = 1;
  if (Compare(other, other, strict, error)) return false;
  other = baseline;
  other.scenes[0].peaks.ttf_evictions = 0;
  auto changed = other;
  changed.scenes[0].peaks.ttf_evictions = 1;
  if (!Compare(other, other, strict, error) || Compare(other, changed, strict, error) ||
      !Compare(other, changed, {.memory_bytes = 1}, error))
    return false;
  changed = other;
  other.scenes[0].timing.total_p95 = 100;
  changed.scenes[0].timing.total_p95 = 111;
  return !Compare(other, changed, {.perf_pct = 10}, error);
}

enum class Injection { kShowcase, kNew, kIdleMalloc };

class AllocationScene final : public Scene {
 public:
  AllocationScene(ShowcaseAllocator& allocator, Injection which)
      : Scene("allocation_self_test", "Allocation self-test"),
        allocator_(allocator),
        which_(which) {}

  bool RecordFrame(DisplayList& list, FrameArena&, uint32_t frame,
                   const ShowcaseViewport& v) override {
    const bool last = frame == kAnimatedFrames - 1 && ++last_count_ == 2;
    if (which_ == Injection::kShowcase && frame == 1) {
      const AllocRequest request{16};
      void* ptr = allocator_.scene.Allocate(request);
      if (ptr == nullptr) return false;
      allocator_.scene.Deallocate(ptr, request);
    } else if (which_ == Injection::kNew && frame == 1) {
      void* (*volatile make)(std::size_t) = ::operator new;
      ::operator delete(make(16));
    } else if (which_ == Injection::kIdleMalloc && last) {
      auto* volatile make = std::malloc;
      std::free(make(16));
    }
    Canvas c(list, v.bounds());
    return c.Clear(1, kGround) && c.FillRect(2, Box(3 + frame, 4, 4, 4), kAmber);
  }

 private:
  ShowcaseAllocator& allocator_;
  Injection which_;
  int last_count_ = 0;
};

bool TtfInsufficientSlots() {
  TtfFont font;
  if (!font.Init(mcui::examples::kMediaFont, sizeof(mcui::examples::kMediaFont), 1)) {
    return false;
  }
  TtfGlyphSlot slots[2]{};
  uint8_t atlas[20 * 20 * 2]{};
  alignas(16) uint8_t scratch[8192]{};
  TtfGlyphCache cache(slots, std::size(slots), atlas, sizeof(atlas), 20, 20);
  SoftwareRasterizer raster;
  raster.SetTtfCache(&cache, {scratch, sizeof(scratch)});
  constexpr DisplayCaps caps{.width = 32, .height = 32};
  uint16_t frame[32 * 32]{};
  DrawCmd history[3]{}, commands[3]{};
  HeadlessBackend backend(caps);
  Compositor engine(backend, raster,
                    {.primary_surface = RgbSurface(frame, 32, 32),
                     .prev_cmd_storage = history,
                     .prev_cmd_capacity = 3});
  DisplayList list(commands, std::size(commands));
  Canvas c(list, {0, 0, 32, 32});
  if (!c.TextTtfN(1, {2, 2}, "AB", 2, font, 14, kInk, 0, BlendMode::kSrcOver, false, {}, 3) ||
      engine.RenderFrame(list).status != RenderStatus::kScratchExhausted ||
      backend.BeginFrameCount() != 0 || backend.PresentCallCount() != 0 ||
      backend.EndFrameCount() != 0) {
    return false;
  }
  cache.Clear();
  list.Clear();
  if (!c.TextTtf(1, {2, 2}, "A", font, 14, kInk) || !c.TextTtf(2, {15, 2}, "B", font, 16, kInk) ||
      engine.RenderFrame(list).status != RenderStatus::kOk || cache.UsedSlots() != 2) {
    return false;
  }
  list.Clear();
  return c.TextTtf(2, {15, 2}, "B", font, 16, kInk) && c.TextTtf(3, {2, 2}, "C", font, 18, kInk) &&
         engine.RenderFrame(list).status == RenderStatus::kOk && cache.EvictionCount() == 1;
}

bool EffectsTiling() {
  constexpr Rect kBounds{0, 0, 32, 32};
  constexpr Rect kCard{2, 2, 28, 28};
  const StackBlurPassParams blur{.radius = 2, .noise_amplitude = 2, .noise_seed = 10};
  std::array<uint16_t, kBounds.Area()> full{}, strip_pixels{};
  alignas(8) std::array<std::byte, kBounds.Area() * 7> large{};
  constexpr DisplayCaps kCaps{.width = 32, .height = 32, .align_x = 2, .align_y = 2};
  alignas(8) std::byte limited[800]{};
  DrawCmd commands[4]{}, history[4]{};
  DisplayList list(commands, std::size(commands));
  Canvas canvas(list, kBounds);
  if (!canvas.Clear(1, Hex(0x809060)) || !canvas.FillRect(2, {7, 1, 14, 1}, Hex(0xe5e8aa)) ||
      !canvas.FillRect(3, {3, 16, 21, 2}, Hex(0x263c2b)) ||
      !canvas.CustomPixelPass(4, kCard, EffectsPassStackBlur, &blur, blur.radius)) {
    return false;
  }
  SoftwareRasterizer raster;
  auto surface = [](auto& pixels) { return RgbSurface(pixels.data(), 32, 32); };
  if (RenderToSurface(raster, surface(full), list, kGround, true, nullptr,
                      {large.data(), large.size()}) != RenderStatus::kOk) {
    return false;
  }
  HeadlessBackend backend(kCaps);
  Compositor engine(backend, raster,
                    {.mode = RenderMode::kPartialStrip,
                     .primary_surface = surface(strip_pixels),
                     .prev_cmd_storage = history,
                     .prev_cmd_capacity = std::size(history),
                     .effects_scratch = {limited, sizeof(limited)}});
  if (engine.RenderFrame(list).status != RenderStatus::kOk) return false;
  bool split_x = false, split_y = false;
  for (std::size_t i = 0; i < backend.LastFrameDirtyRectCount(); ++i) {
    const auto& rect = backend.LastFrameDirtyRects()[i];
    split_x |= rect.x > 0;
    split_y |= rect.y > 0;
  }
  return split_x && split_y && std::equal(full.begin(), full.end(), backend.Framebuffer()) &&
         full[2 * kBounds.width + 10] != Hex(0x809060).ToRgb565();
}

bool DropShadowOffsets() {
  constexpr uint8_t kSource[]{0, 0, 0, 0, 255, 0, 0, 0, 0};
  auto source = SurfaceView::FromAlpha8(kSource, 3, 3, 3);
  std::array<uint32_t, 9> result{};
  std::array<uint8_t, 9> workspace{};
  const auto destination = Surface::FromArgb8888(result.data(), 3, 3, 3);
  const auto check = [&](int16_t shift, std::size_t expected) {
    const DropShadowParams params{.offset_x = shift,
                                  .offset_y = shift,
                                  .shadow_color = Hex(0x394a3f, 192),
                                  .include_source = false};
    const uint32_t color = params.shadow_color.ToPremulArgb8888();
    if (FilterDropShadow(source, destination, params, {workspace.data(), workspace.size()}) !=
        RenderStatus::kOk)
      return false;
    for (std::size_t i = 0; i < result.size(); ++i) {
      if (result[i] != (i == expected ? color : 0)) return false;
    }
    return true;
  };
  return check(1, 8) && check(-1, 0);
}

bool BudgetAccounting() {
  StdHeapAllocator heap;
  ShowcaseAllocator allocator(heap, kBoardBudget);
  ShowcaseBuffer<std::byte> viewport, scene, host, excess;
  constexpr std::size_t kFixedBytes = kBoardBudget - kBoardWorkspaceBudget;
  if (!viewport.Init(allocator.viewport, kFixedBytes) ||
      !scene.Init(allocator.scene, kBoardWorkspaceBudget) || !host.Init(allocator.host, 16) ||
      excess.Init(allocator.scene, 1) || allocator.strip_peak() != kBoardBudget) {
    return false;
  }
  host.Release();
  scene.Release();
  viewport.Release();
  return allocator.Empty();
}

bool FailureInjections() {
  StdHeapAllocator heap;
  ShowcaseAllocator allocator(heap, kBoardBudget);
  {
    ShowcaseRunner runner(allocator, Now, HeadlessHooks());
    if (!runner.Init(320, 240, ShowcaseMaskShape::kRect, MemoryDomain::kDefault, true))
      return false;
    const auto viewport = allocator.Stats(Account::kViewport);
    for (std::size_t s = 0; s < kPageCount; ++s) {
      auto& scene = runner.GetScene(s);
      if (!runner.Enter(scene)) return false;
      const auto attempts = allocator.scene_attempts();
      scene.Exit();
      for (std::size_t n = 1; n <= attempts; ++n) {
        const bool failed = !runner.Enter(scene, n);
        scene.Exit();
        if (!failed || allocator.Stats(Account::kViewport) != viewport ||
            allocator.Stats(Account::kScene) != AllocationStats{})
          return false;
      }
    }
    for (const auto type : {Injection::kShowcase, Injection::kNew, Injection::kIdleMalloc}) {
      AllocationScene scene(allocator, type);
      PageMetrics metrics;
      if (runner.Run(scene, metrics, ShowcaseMode::kCorrectness) ||
          ((type == Injection::kShowcase) ? metrics.gates.showcase_hot_path_allocs != 1
                                          : metrics.gates.global_hot_path_allocs == 0) ||
          !metrics.idle_frame_included || metrics.gates.live_allocs_after_exit != 0)
        return false;
    }
  }
  return allocator.Empty();
}

bool HostAllocationEntrypoints() {
  auto* volatile malloc_call = std::malloc;
  auto* volatile calloc_call = std::calloc;
  auto* volatile realloc_call = std::realloc;
  void* (*volatile new_call)(std::size_t) = ::operator new;
  void* (*volatile new_array_call)(std::size_t) = ::operator new[];
  BeginAllocations();
  void* memory = malloc_call(32);
  const bool malloc_hit = EndAllocations() == 1 && memory != nullptr;
  BeginAllocations();
  void* zeroes = calloc_call(4, 32);
  const bool calloc_hit = EndAllocations() == 1 && zeroes != nullptr;
  BeginAllocations();
  void* expanded = realloc_call(memory, 256);
  const bool realloc_hit = EndAllocations() == 1 && expanded != nullptr;
  std::free(expanded == nullptr ? memory : expanded);
  std::free(zeroes);
  BeginAllocations();
  ::operator delete(new_call(48));
  const bool new_hit = EndAllocations() == 1;
  BeginAllocations();
  ::operator delete[](new_array_call(48));
  const bool new_array_hit = EndAllocations() == 1;
  return malloc_hit && calloc_hit && realloc_hit && new_hit && new_array_hit;
}

bool ViewportGeometry() {
  struct Case {
    int width;
    int height;
    uint32_t pixels;
    int empty_rows;
  };
  constexpr Case kCases[]{
      {240, 240, 45244, 0}, {466, 466, 170580, 0}, {320, 240, 45244, 0}, {240, 320, 45244, 80}};
  StdHeapAllocator heap;
  ShowcaseAllocator allocator(heap);
  for (const auto& cfg : kCases) {
    CircleMaskProvider mask;
    if (!mask.Init(allocator.viewport, cfg.width, cfg.height) ||
        mask.visible_pixels() != cfg.pixels) {
      return false;
    }
    int empty = 0;
    const int64_t diameter = std::min(cfg.width, cfg.height);
    for (int y = 0; y < cfg.height; ++y) {
      const auto span = mask.RowSpan(Coord(y));
      empty += span.Empty();
      if (span.Empty() && (span.x_min != 0 || span.x_max != 0)) return false;
      for (int x = 0; x < cfg.width; ++x) {
        const auto dx = 2 * int64_t{x} + 1 - cfg.width;
        const auto dy = 2 * int64_t{y} + 1 - cfg.height;
        if ((x >= span.x_min && x < span.x_max) != (dx * dx + dy * dy <= diameter * diameter)) {
          return false;
        }
      }
    }
    if (empty != cfg.empty_rows) return false;
    if (cfg.width == 466) {
      const auto row = mask.RowSpan(1);
      if (row.x_min != 207 || row.x_max != 259) return false;
    }
  }
  return allocator.Empty();
}

bool SelfTest(ShowcaseReport& out) {
  const bool budget = BudgetAccounting() && RunSuite({}, out);
  const bool failure = FailureInjections() && HostAllocationEntrypoints();
  const bool ttf = TtfInsufficientSlots();
  const bool effects = EffectsTiling() && DropShadowOffsets();
  const bool size =
      !ValidSize(158, 240) && !ValidSize(1026, 240) && !ValidSize(240, 241) && ViewportGeometry();
  const bool comparison = budget && CompareSelfTest(out);
  std::fprintf(stdout,
               "self-test budget=%s enter_oom_and_hot_allocations=%s ttf=%s effects=%s sizes=%s "
               "compare=%s\n",
               budget ? "PASS" : "FAIL", failure ? "PASS" : "FAIL", ttf ? "PASS" : "FAIL",
               effects ? "PASS" : "FAIL", size ? "PASS" : "FAIL", comparison ? "PASS" : "FAIL");
  return budget && failure && ttf && effects && size && comparison;
}

}  // namespace

int main(int argc, char** argv) {
  Options options;
  if (!ReadOptions(argc, argv, options)) {
    std::fputs(
        "Usage: l1_showcase --out DIR [--size WxH] [--mask rect|round] "
        "[--mode correctness|perf] [--scene all|ID] [--frames 12] "
        "[--compare FILE] [--allow-pixel-diff] [--mem-limit-bytes N] "
        "[--mem-tolerance-pct N] [--mem-tolerance-bytes N] "
        "[--perf-regression-pct N] [--self-test]\n",
        stderr);
    return 2;
  }
  if (!InstallAllocationProbe()) {
    std::fputs("global allocation probe unavailable\n", stderr);
    return 2;
  }
  ShowcaseReport report;
  bool ok = true;
  if (options.self_test) ok = SelfTest(report);
  if (options.out != nullptr) {
    std::error_code error;
    fs::create_directories(options.out, error);
    if (error) {
      std::fprintf(stderr, "%s\n", error.message().c_str());
      return 2;
    }
    ok &= RunSuite(options, report);
    const auto path = fs::path(options.out) / "showcase_report.json";
    FILE* file = std::fopen(path.c_str(), "w");
    ok &= WriteReport(file, report);
    if (file != nullptr) ok &= std::fclose(file) == 0;
  }
  if (ok && options.compare != nullptr) ok = CompareFile(options, report);
  return ok ? 0 : 1;
}
