#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#ifdef __linux__
#include <pthread.h>
#endif

#include "headless_backend.h"
#include "mooncake_ui/kit/builder.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/effects.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/ttf.h"
#include "tests/unit/fixtures/media_ttf.h"

namespace {

using namespace mcui::render;

constexpr Rect kVectorViewport{0, 0, 64, 64};
constexpr Rect kUiViewport{0, 0, 240, 160};
constexpr Paint kWhite = Paint::Solid(Color::FromHex(0xffffff));

constexpr const char* kOpenPath = "M6 39 Q30 5 51 34 C63 55 38 59 29 32 L8 14";
constexpr const char* kClosedPath = "M6 39 Q30 5 51 34 C63 55 38 59 29 32 L8 14 Z";
constexpr StrokePattern kDashed{.dashes = {6, 4}, .dash_count = 2, .dash_offset = 2};
constexpr StrokePattern kWrapped{.dashes = {6, 4},
                                 .dash_count = 2,
                                 .dash_offset = 2,
                                 .trim_start = 0.375f,
                                 .trim_end = 0.75f,
                                 .trim_offset = 1.5f};

std::array<uint16_t, kUiViewport.Area()> g_pixels{};
std::array<uint16_t, 240 * 16> g_strip_a{};
std::array<uint16_t, 240 * 16> g_strip_b{};
alignas(std::max_align_t) std::array<std::byte, 64 * 1024> g_vector_scratch{};
alignas(std::max_align_t) std::array<std::byte, 64 * 1024> g_effects_scratch{};
alignas(std::max_align_t) std::array<std::byte, 32 * 1024> g_ttf_scratch{};
std::array<TtfGlyphSlot, 64> g_ttf_slots{};
std::array<uint8_t, 64 * 24 * 24> g_ttf_atlas{};
std::array<DrawCmd, 96> g_commands{};
std::array<DrawCmd, 96> g_prev_commands{};
std::array<mcui::core::WidgetStateSlot, 16> g_state_slots{};
std::array<PathVerb, 32> g_verbs{};
std::array<PointF, 64> g_points{};
SoftwareRasterizer g_rasterizer;
TtfFont g_ttf_font;
TtfGlyphCache g_ttf_cache;

uint32_t HashPixels(const uint16_t* data, std::size_t count) {
  uint32_t hash = 2166136261u;
  for (std::size_t i = 0; i < count; ++i) {
    hash = (hash ^ data[i]) * 16777619u;
  }
  return hash;
}

class ProbeRoundMask final : public IMaskSpanProvider {
 public:
  Span RowSpan(int16_t y) const override {
    if (y < 0 || y >= kUiViewport.height) {
      return {};
    }
    const int16_t inset = y < 16 ? static_cast<int16_t>(16 - y) : 0;
    return {inset, static_cast<int16_t>(kUiViewport.width - inset)};
  }
};

[[gnu::noinline]] bool RunVectorCase(const char* svg, bool fill, const StrokePattern* pattern,
                                     uint32_t& hash) {
  std::fill_n(g_pixels.data(), kVectorViewport.Area(), uint16_t{0});
  PathBuilder path{g_verbs.data(), g_verbs.size(), g_points.data(), g_points.size()};
  DisplayList list{g_commands.data(), g_commands.size()};
  Canvas canvas{list, kVectorViewport};
  g_rasterizer.SetVectorScratch({g_vector_scratch.data(), g_vector_scratch.size()});
  const StrokeStyle style{3, 4, LineCap::kRound, LineJoin::kRound, pattern};
  bool ok = false;
  if (path.AddSvgPath(svg)) {
    const bool recorded = fill ? canvas.FillPath(1, path.View(), kWhite)
                               : canvas.StrokePath(1, path.View(), kWhite, style);
    Surface target{g_pixels.data(), kVectorViewport.width, kVectorViewport.height,
                   kVectorViewport.width};
    ok = recorded &&
         RenderToSurface(g_rasterizer, target, list, Color::FromHex(0)) == RenderStatus::kOk;
  }
  hash = HashPixels(g_pixels.data(), kVectorViewport.Area());
  return ok;
}

[[gnu::noinline]] bool RunVectorFill(uint32_t& hash) {
  return RunVectorCase(kClosedPath, true, nullptr, hash);
}

[[gnu::noinline]] bool RunVectorStroke(uint32_t& hash) {
  return RunVectorCase(kOpenPath, false, nullptr, hash);
}

[[gnu::noinline]] bool RunVectorDashOpen(uint32_t& hash) {
  return RunVectorCase(kOpenPath, false, &kDashed, hash);
}

[[gnu::noinline]] bool RunVectorTrimWrapOpen(uint32_t& hash) {
  return RunVectorCase(kOpenPath, false, &kWrapped, hash);
}

[[gnu::noinline]] bool RunVectorTrimWrapClosed(uint32_t& hash) {
  return RunVectorCase(kClosedPath, false, &kWrapped, hash);
}

[[gnu::noinline]] bool RunCompositorStrip(uint32_t& hash) {
  ProbeRoundMask mask;
  const DisplayCaps caps{
      .width = kUiViewport.width, .height = kUiViewport.height, .mask = &mask};
  mcui::backend::HeadlessBackend backend(caps);
  DisplayList current{g_commands.data(), g_commands.size()};
  Compositor compositor(
      backend, g_rasterizer,
      CompositorConfig{
          .mode = RenderMode::kPartialStrip,
          .primary_surface = {g_strip_a.data(), kUiViewport.width, 16, kUiViewport.width},
          .secondary_surface = {g_strip_b.data(), kUiViewport.width, 16, kUiViewport.width},
          .prev_cmd_storage = g_prev_commands.data(),
          .prev_cmd_capacity = g_prev_commands.size(),
      });
  Canvas canvas{current, kUiViewport};
  bool ok = canvas.Clear(1, Color::FromHex(0x10141c)) &&
            canvas.RoundRect(2, {12, 12, 216, 60}, 12, Color::FromHex(0x202a3c), 2,
                             Color::FromHex(0x4a90e2)) &&
            canvas.Text(3, {24, 28}, "MooncakeUI Strip", 2, Color::FromHex(0xffffff)) &&
            canvas.Arc(4, {120, 116}, 28, 6, 0, 2700, Color::FromHex(0x38d39f));
  const FrameStats stats = compositor.RenderFrameSwap(current);
  ok = ok && stats.status == RenderStatus::kOk;
  hash = HashPixels(backend.Framebuffer(), backend.FramebufferPixelCount());
  return ok;
}

[[gnu::noinline]] bool RunEffectsBlur(uint32_t& hash) {
  std::fill_n(g_pixels.data(), kVectorViewport.Area(), uint16_t{0});
  DisplayList list{g_commands.data(), g_commands.size()};
  Canvas canvas{list, kVectorViewport};
  const StackBlurPassParams blur{.radius = 4, .tint = Color::FromHex(0x102030, 80)};
  bool ok = canvas.Clear(1, Color::FromHex(0x182230)) &&
            canvas.RoundRect(2, {6, 6, 52, 52}, 10, Color::FromHex(0xe85d75)) &&
            canvas.CustomPixelPass(3, {12, 12, 40, 40}, EffectsPassStackBlur, &blur, blur.radius);
  Surface target{g_pixels.data(), kVectorViewport.width, kVectorViewport.height,
                 kVectorViewport.width};
  ok = ok && RenderToSurface(g_rasterizer, target, list, Color::FromHex(0), true, nullptr,
                             {g_effects_scratch.data(), g_effects_scratch.size()}) ==
                 RenderStatus::kOk;
  hash = HashPixels(g_pixels.data(), kVectorViewport.Area());
  return ok;
}

[[gnu::noinline]] bool RunTtfText(uint32_t& hash) {
  std::fill_n(g_pixels.data(), kUiViewport.Area(), uint16_t{0});
  g_ttf_cache.Clear();
  g_rasterizer.SetTtfCache(&g_ttf_cache, {g_ttf_scratch.data(), g_ttf_scratch.size()});
  DisplayList list{g_commands.data(), g_commands.size()};
  Canvas canvas{list, kUiViewport};
  bool ok = g_ttf_font.Valid() && canvas.Clear(1, Color::FromHex(0x0d1117)) &&
            canvas.TextTtf(2, {12, 48}, "Mooncake 0123", g_ttf_font, 18.0f,
                           Color::FromHex(0xf0f6fc));
  Surface target{g_pixels.data(), kUiViewport.width, kUiViewport.height, kUiViewport.width};
  ok = ok && RenderToSurface(g_rasterizer, target, list, Color::FromHex(0)) == RenderStatus::kOk;
  g_rasterizer.SetTtfCache(nullptr, {});
  hash = HashPixels(g_pixels.data(), kUiViewport.Area());
  return ok;
}

[[gnu::noinline]] bool RunKitPageScroll(uint32_t& hash) {
  std::fill_n(g_pixels.data(), kUiViewport.Area(), uint16_t{0});
  DisplayList list{g_commands.data(), g_commands.size()};
  Canvas canvas{list, kUiViewport};
  g_state_slots.fill({});
  mcui::core::UiStateStore state_store(g_state_slots.data(), g_state_slots.size());
  mcui::kit::PageBuilder page({
      .canvas = &canvas,
      .viewport = kUiViewport,
      .state_store = &state_store,
  });
  mcui::core::Observable<bool> enabled(true);
  mcui::core::Observable<float> volume(65.0f);
  page.ScrollView({.id = 10, .height = 148, .immediate_focus_reveal = true}, [&] {
    page.Label({.text = "Settings"});
    page.Button({.id = 11, .label = "Apply"});
    page.SwitchItem({.id = 12,
                     .title = "Auto Sync",
                     .value = mcui::core::Binding<bool>::FromObservable(enabled)});
    page.Slider({.id = 13, .value = mcui::core::Binding<float>::FromObservable(volume)});
    page.ProgressBar({.value = volume.Get() / 100.0f});
    page.Label({.text = "Footer"});
  });
  Surface target{g_pixels.data(), kUiViewport.width, kUiViewport.height, kUiViewport.width};
  const bool ok =
      RenderToSurface(g_rasterizer, target, list, Color::FromHex(0x0f1115)) == RenderStatus::kOk;
  hash = HashPixels(g_pixels.data(), kUiViewport.Area());
  return ok;
}

constexpr uint8_t kSentinel = 0xA5;

using CaseFn = bool (*)(uint32_t&);

#ifdef __linux__
constexpr std::size_t kThreadStackBytes = 256 * 1024;
alignas(4096) uint8_t g_thread_stack[kThreadStackBytes];

struct WorkerArgs {
  CaseFn fn = nullptr;
  uintptr_t base_sp = 0;
  uint32_t hash = 0;
  bool ok = false;
};

void* WorkerMain(void* ctx) {
  auto& args = *static_cast<WorkerArgs*>(ctx);
  volatile uint8_t anchor = 0;
  args.base_sp =
      reinterpret_cast<uintptr_t>(const_cast<const uint8_t*>(&anchor)) + sizeof(anchor);
  args.ok = args.fn(args.hash);
  return nullptr;
}

[[gnu::noinline]] std::size_t MeasureCase(CaseFn fn, bool& ok, uint32_t& hash) {
  ok = fn(hash);
  std::memset(g_thread_stack, kSentinel, sizeof(g_thread_stack));
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  if (pthread_attr_setstack(&attr, g_thread_stack, kThreadStackBytes) != 0) {
    pthread_attr_destroy(&attr);
    ok = false;
    return 0;
  }
  WorkerArgs args{.fn = fn};
  pthread_t thread{};
  if (pthread_create(&thread, &attr, WorkerMain, &args) != 0) {
    pthread_attr_destroy(&attr);
    ok = false;
    return 0;
  }
  pthread_join(thread, nullptr);
  pthread_attr_destroy(&attr);
  ok = args.ok;
  hash = args.hash;
  std::size_t untouched = 0;
  while (untouched < kThreadStackBytes && g_thread_stack[untouched] == kSentinel) {
    ++untouched;
  }
  const uintptr_t deepest = reinterpret_cast<uintptr_t>(&g_thread_stack[untouched]);
  return args.base_sp > deepest ? static_cast<std::size_t>(args.base_sp - deepest) : 0;
}
#else
constexpr std::size_t kPaintBytes = 32768;

[[gnu::noinline]] void PaintStack() {
  uint8_t region[kPaintBytes];
  volatile uint8_t* ptr = region;
  asm volatile("" : "+r"(ptr) : : "memory");
  for (std::size_t i = 0; i < kPaintBytes; ++i) {
    ptr[i] = kSentinel;
  }
}

[[gnu::noinline]] std::size_t ScanStack(uintptr_t caller_sp) {
  uint8_t region[kPaintBytes];
  const volatile uint8_t* ptr = region;
  asm volatile("" : "+r"(ptr) : : "memory");
  for (std::size_t i = 0; i < kPaintBytes; ++i) {
    if (ptr[i] != kSentinel) {
      const uintptr_t deepest = reinterpret_cast<uintptr_t>(const_cast<const uint8_t*>(ptr + i));
      return caller_sp > deepest ? static_cast<std::size_t>(caller_sp - deepest) : 0;
    }
  }
  return 0;
}

[[gnu::noinline]] std::size_t MeasureCase(CaseFn fn, bool& ok, uint32_t& hash) {
  volatile uint8_t anchor = 0;
  const uintptr_t base =
      reinterpret_cast<uintptr_t>(const_cast<const uint8_t*>(&anchor)) + sizeof(anchor);
  ok = fn(hash);
  PaintStack();
  ok = fn(hash);
  return ScanStack(base);
}
#endif

struct ProbeCase {
  const char* name;
  CaseFn fn;
};

constexpr ProbeCase kProbeCases[] = {
    {"vector_fill", RunVectorFill},
    {"vector_stroke", RunVectorStroke},
    {"vector_dash_open", RunVectorDashOpen},
    {"vector_trim_wrap_open", RunVectorTrimWrapOpen},
    {"vector_trim_wrap_closed", RunVectorTrimWrapClosed},
    {"l1_compositor_strip", RunCompositorStrip},
    {"l1_effects_blur", RunEffectsBlur},
    {"l1_ttf_text", RunTtfText},
    {"l3_page_scroll", RunKitPageScroll},
};

}

int main() {
  g_ttf_font.Init(mcui::examples::kMediaFont, sizeof(mcui::examples::kMediaFont), 1, 1);
  g_ttf_cache = TtfGlyphCache(g_ttf_slots.data(), g_ttf_slots.size(), g_ttf_atlas.data(),
                              g_ttf_atlas.size(), 24, 24);
  bool all_ok = true;
  std::puts("{");
  for (std::size_t i = 0; i < std::size(kProbeCases); ++i) {
    bool ok = false;
    uint32_t hash = 0;
    const std::size_t peak = MeasureCase(kProbeCases[i].fn, ok, hash);
    all_ok = all_ok && ok;
    std::printf("  \"%s\": {\"ok\": %s, \"peak_stack_bytes\": %zu, \"hash\": \"%08x\"}%s\n",
                kProbeCases[i].name, ok ? "true" : "false", peak, hash,
                i + 1 < std::size(kProbeCases) ? "," : "");
  }
  std::puts("}");
  return all_ok ? 0 : 1;
}
