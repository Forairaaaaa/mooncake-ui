#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#if MCUI_WASM_HAS_GLES
#include <GLES3/gl3.h>
#include <emscripten/html5.h>
#include "gles_backend.h"
#endif
#else
#define EMSCRIPTEN_KEEPALIVE
#endif

#include "common/example_app.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/owned_surface.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"
#include "wasm_backend.h"

namespace mcui::examples {

#if MCUI_WASM_ALL_APPS
IExampleApp& GetExampleApp_l1_dynamic_island();
IExampleApp& GetExampleApp_l1_m3_chat();
IExampleApp& GetExampleApp_l1_cover_flow();
IExampleApp& GetExampleApp_l1_app_opening();
IExampleApp& GetExampleApp_l3_settings();
IExampleApp& GetExampleApp_l3_meters();
IExampleApp& GetExampleApp_l1_thinking_orb();
IExampleApp& GetExampleApp_l1_confetti();
IExampleApp& GetExampleApp_l1_benchmark();
#endif

namespace {

using core::InputEvent;
using core::InputEventType;
using core::KeyCode;
using render::Canvas;
using render::Color;
using render::DisplayCaps;
using render::PixelFormat;
using render::RenderStatus;

struct AppEntry {
  const char* id;
  const char* title;
  const char* layer;
  const char* subtitle;
  int16_t default_width;
  int16_t default_height;
  int16_t default_radius;
  IExampleApp& (*get_app)();
};

constexpr int16_t kPhoneWidth = 402;
constexpr int16_t kPhoneHeight = 874;
constexpr int16_t kPhoneRadius = 62;

constexpr AppEntry PhoneEntry(const char* id, IExampleApp& (*get_app)()) {
  const bool opening = std::string_view(id) == "l1_app_opening";
  const char* title = opening ? "App Opening" : "Dynamic Island";
  const char* subtitle =
      opening ? "Tap an icon, tap again to close" : "Fluid music capsule & springs";
  return {id, title, "L1", subtitle, kPhoneWidth, kPhoneHeight, kPhoneRadius, get_app};
}

#if MCUI_WASM_ALL_APPS
constexpr std::array<AppEntry, 9> kApps{{
    {"l1_cover_flow", "Cover Flow", "L1", "2.5D perspective sleeves & Click Wheel", 480, 800, 44,
     &GetExampleApp_l1_cover_flow},
    PhoneEntry("l1_app_opening", &GetExampleApp_l1_app_opening),
    PhoneEntry("l1_dynamic_island", &GetExampleApp_l1_dynamic_island),
    {"l1_m3_chat", "M3 Expressive Chat", "L1", "Spring-morphed bubbles & themes", 410, 620, 12,
     &GetExampleApp_l1_m3_chat},
    {"l3_settings", "Settings", "L3", "Touch settings, sliders & dialogs", 360, 480, 24,
     &GetExampleApp_l3_settings},
    {"l3_meters", "Meters & Gauges", "L3", "5 animated gauges & NumberFlow", 360, 360, 42,
     &GetExampleApp_l3_meters},
    {"l1_thinking_orb", "Thinking Orb", "L1", "Nine-state dotted orb animations", 320, 320, 160,
     &GetExampleApp_l1_thinking_orb},
    {"l1_confetti", "Confetti", "L1", "Falling tumbling paper pieces", 480, 320, 20,
     &GetExampleApp_l1_confetti},
    {"l1_benchmark", "L1 Benchmark", "L1", "15 raster & dirty-rect benchmarks", 480, 320, 16,
     &GetExampleApp_l1_benchmark},
}};
#else
constexpr std::string_view kSingleAppId = MCUI_WASM_SINGLE_APP_ID;
constexpr std::array<AppEntry, 1> kApps{{
    kSingleAppId == "l1_app_opening" || kSingleAppId == "l1_dynamic_island"
        ? PhoneEntry(MCUI_WASM_SINGLE_APP_ID, &GetExampleApp)
        : AppEntry{MCUI_WASM_SINGLE_APP_ID, MCUI_WASM_SINGLE_APP_ID, "Demo", "Single example build",
                   480, 320, 20, &GetExampleApp},
}};
#endif

int16_t MaxCornerRadius(int width, int height) {
  const int short_side = std::min(width, height);
  const int long_side = std::max(width, height);
  if (short_side <= 0) {
    return 0;
  }
  const double aspect = static_cast<double>(long_side) / static_cast<double>(short_side);
  const double t = std::clamp((aspect - 1.0) / 0.2, 0.0, 1.0);
  const double ratio = 0.5 - 0.25 * t;
  return static_cast<int16_t>(std::floor(static_cast<double>(short_side) * ratio));
}

class RoundedRectMask final : public render::IMaskSpanProvider {
 public:
  void Configure(int16_t width, int16_t height, int16_t radius) {
    width_ = std::max<int16_t>(0, width);
    height_ = std::max<int16_t>(0, height);
    const int16_t max_r = MaxCornerRadius(width_, height_);
    radius_ = std::clamp<int16_t>(radius, 0, max_r);
  }

  int16_t Radius() const { return radius_; }

  bool Active() const { return radius_ > 0; }

  render::Span RowSpan(int16_t y) const override {
    if (y < 0 || y >= height_ || width_ <= 0) {
      return {};
    }
    if (radius_ <= 0) {
      return {0, width_};
    }
    const double r = static_cast<double>(radius_);
    const double py = static_cast<double>(y) + 0.5;
    double dy = 0.0;
    if (py < r) {
      dy = r - py;
    } else if (py > static_cast<double>(height_) - r) {
      dy = py - (static_cast<double>(height_) - r);
    } else {
      return {0, width_};
    }
    if (dy >= r) {
      return {};
    }
    const double inset = r - std::sqrt(r * r - dy * dy);
    const int16_t left = static_cast<int16_t>(std::clamp<int>(
        static_cast<int>(std::floor(inset)), 0, static_cast<int>(width_)));
    const int16_t right = static_cast<int16_t>(std::clamp<int>(
        static_cast<int>(std::ceil(static_cast<double>(width_) - inset)), 0,
        static_cast<int>(width_)));
    return left < right ? render::Span{left, right} : render::Span{};
  }

 private:
  int16_t width_ = 0;
  int16_t height_ = 0;
  int16_t radius_ = 0;
};

#if defined(__EMSCRIPTEN__) && MCUI_WASM_HAS_GLES
backend::GlApi MakeWebGl2Api() {
  using namespace backend;
  GlApi api{};
  api.CreateShader = [](GlEnum t) -> GlUint { return glCreateShader(t); };
  api.ShaderSource = [](GlUint s, GlSizei c, const char* const* str, const GlInt* len) {
    glShaderSource(s, c, str, len);
  };
  api.CompileShader = [](GlUint s) { glCompileShader(s); };
  api.GetShaderiv = [](GlUint s, GlEnum p, GlInt* out) { glGetShaderiv(s, p, out); };
  api.GetShaderInfoLog = [](GlUint s, GlSizei m, GlSizei* l, char* log) {
    glGetShaderInfoLog(s, m, l, log);
  };
  api.DeleteShader = [](GlUint s) { glDeleteShader(s); };
  api.CreateProgram = []() -> GlUint { return glCreateProgram(); };
  api.AttachShader = [](GlUint p, GlUint s) { glAttachShader(p, s); };
  api.LinkProgram = [](GlUint p) { glLinkProgram(p); };
  api.GetProgramiv = [](GlUint p, GlEnum pn, GlInt* out) { glGetProgramiv(p, pn, out); };
  api.GetProgramInfoLog = [](GlUint p, GlSizei m, GlSizei* l, char* log) {
    glGetProgramInfoLog(p, m, l, log);
  };
  api.DeleteProgram = [](GlUint p) { glDeleteProgram(p); };
  api.UseProgram = [](GlUint p) { glUseProgram(p); };
  api.GetUniformLocation = [](GlUint p, const char* n) -> GlInt {
    return glGetUniformLocation(p, n);
  };
  api.Uniform1i = [](GlInt l, GlInt v0) { glUniform1i(l, v0); };
  api.Uniform1f = [](GlInt l, GlFloat v0) { glUniform1f(l, v0); };
  api.Uniform2f = [](GlInt l, GlFloat v0, GlFloat v1) { glUniform2f(l, v0, v1); };
  api.Uniform4f = [](GlInt l, GlFloat v0, GlFloat v1, GlFloat v2, GlFloat v3) {
    glUniform4f(l, v0, v1, v2, v3);
  };
  api.GenVertexArrays = [](GlSizei n, GlUint* a) { glGenVertexArrays(n, a); };
  api.DeleteVertexArrays = [](GlSizei n, const GlUint* a) { glDeleteVertexArrays(n, a); };
  api.BindVertexArray = [](GlUint a) { glBindVertexArray(a); };
  api.GenBuffers = [](GlSizei n, GlUint* b) { glGenBuffers(n, b); };
  api.DeleteBuffers = [](GlSizei n, const GlUint* b) { glDeleteBuffers(n, b); };
  api.BindBuffer = [](GlEnum t, GlUint b) { glBindBuffer(t, b); };
  api.BufferData = [](GlEnum t, GlSizeiPtr s, const void* d, GlEnum u) {
    glBufferData(t, static_cast<GLsizeiptr>(s), d, u);
  };
  api.EnableVertexAttribArray = [](GlUint i) { glEnableVertexAttribArray(i); };
  api.VertexAttribPointer = [](GlUint i, GlInt s, GlEnum t, GlBoolean n, GlSizei st,
                               const void* p) { glVertexAttribPointer(i, s, t, n, st, p); };
  api.DrawArrays = [](GlEnum m, GlInt f, GlSizei c) { glDrawArrays(m, f, c); };
  api.DrawElements = [](GlEnum m, GlSizei c, GlEnum t, const void* idx) {
    glDrawElements(m, c, t, idx);
  };
  api.GenTextures = [](GlSizei n, GlUint* t) { glGenTextures(n, t); };
  api.DeleteTextures = [](GlSizei n, const GlUint* t) { glDeleteTextures(n, t); };
  api.ActiveTexture = [](GlEnum t) { glActiveTexture(t); };
  api.BindSampler = [](GlUint u, GlUint s) { glBindSampler(u, s); };
  api.BindTexture = [](GlEnum t, GlUint tex) { glBindTexture(t, tex); };
  api.TexParameteri = [](GlEnum t, GlEnum p, GlInt v) { glTexParameteri(t, p, v); };
  api.TexImage2D = [](GlEnum t, GlInt lvl, GlInt ifmt, GlSizei w, GlSizei h, GlInt b, GlEnum fmt,
                      GlEnum ty, const void* d) {
    glTexImage2D(t, lvl, ifmt, w, h, b, fmt, ty, d);
  };
  api.TexSubImage2D = [](GlEnum t, GlInt lvl, GlInt xo, GlInt yo, GlSizei w, GlSizei h, GlEnum fmt,
                         GlEnum ty, const void* d) {
    glTexSubImage2D(t, lvl, xo, yo, w, h, fmt, ty, d);
  };
  api.PixelStorei = [](GlEnum p, GlInt v) { glPixelStorei(p, v); };
  api.GenFramebuffers = [](GlSizei n, GlUint* f) { glGenFramebuffers(n, f); };
  api.DeleteFramebuffers = [](GlSizei n, const GlUint* f) { glDeleteFramebuffers(n, f); };
  api.BindFramebuffer = [](GlEnum t, GlUint f) { glBindFramebuffer(t, f); };
  api.FramebufferTexture2D = [](GlEnum t, GlEnum a, GlEnum tt, GlUint tex, GlInt lvl) {
    glFramebufferTexture2D(t, a, tt, tex, lvl);
  };
  api.CheckFramebufferStatus = [](GlEnum t) -> GlEnum { return glCheckFramebufferStatus(t); };
  api.BlitFramebuffer = [](GlInt sx0, GlInt sy0, GlInt sx1, GlInt sy1, GlInt dx0, GlInt dy0,
                           GlInt dx1, GlInt dy1, GlBitfield m, GlEnum f) {
    glBlitFramebuffer(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, m, f);
  };
  api.GetIntegerv = [](GlEnum p, GlInt* d) { glGetIntegerv(p, d); };
  api.GetError = []() -> GlEnum { return glGetError(); };
  api.Viewport = [](GlInt x, GlInt y, GlSizei w, GlSizei h) { glViewport(x, y, w, h); };
  api.Scissor = [](GlInt x, GlInt y, GlSizei w, GlSizei h) { glScissor(x, y, w, h); };
  api.Enable = [](GlEnum c) { glEnable(c); };
  api.Disable = [](GlEnum c) { glDisable(c); };
  api.BlendFuncSeparate = [](GlEnum sr, GlEnum dr, GlEnum sa, GlEnum da) {
    glBlendFuncSeparate(sr, dr, sa, da);
  };
  api.BlendEquationSeparate = [](GlEnum mr, GlEnum ma) { glBlendEquationSeparate(mr, ma); };
  api.ClearColor = [](GlFloat r, GlFloat g, GlFloat b, GlFloat a) { glClearColor(r, g, b, a); };
  api.Clear = [](GlBitfield m) { glClear(m); };
  api.ColorMask = [](GlBoolean r, GlBoolean g, GlBoolean b, GlBoolean a) {
    glColorMask(r, g, b, a);
  };
  api.ReadPixels = [](GlInt x, GlInt y, GlSizei w, GlSizei h, GlEnum f, GlEnum t, void* d) {
    glReadPixels(x, y, w, h, f, t, d);
  };
  api.PolygonMode = nullptr;
  return api;
}
#endif

class WasmHost {
 public:
  bool Init(int width, int height, int corner_radius = 0, int app_index = 0,
            bool prefer_webgl = true) {
    ShutdownAll();
    if (!EnsureScratch()) {
      return false;
    }
    if (app_index < 0 || app_index >= static_cast<int>(kApps.size())) {
      app_index = 0;
    }
    app_index_ = app_index;
    InitWebGl(prefer_webgl);
    if (!ConfigureSurface(width, height, corner_radius)) {
      ShutdownAll();
      return false;
    }
    IExampleApp& app = kApps[static_cast<std::size_t>(app_index_)].get_app();
    if (!app.Init({caps_, &allocator_})) {
      ShutdownAll();
      return false;
    }
    app_ = &app;
    force_redraw_ = true;
    return true;
  }

  bool Resize(int width, int height, int corner_radius) {
    if (app_ == nullptr) {
      return false;
    }
    constexpr int kMaxDim = std::numeric_limits<int16_t>::max();
    if (width <= 0 || height <= 0 || width > kMaxDim || height > kMaxDim) {
      return false;
    }
    const int16_t clamped_r = static_cast<int16_t>(
        std::clamp(corner_radius, 0, static_cast<int>(MaxCornerRadius(width, height))));
    if (caps_.width == width && caps_.height == height && mask_.Radius() == clamped_r) {
      return true;
    }
    if (!ConfigureSurface(width, height, clamped_r)) {
      return false;
    }
#if defined(__EMSCRIPTEN__) && MCUI_WASM_HAS_GLES
    if (webgl_ready_) {
      emscripten_webgl_make_context_current(gl_ctx_);
      gles_.InvalidateTextureCache();
    }
#endif
    if (!app_->Resize({caps_, &allocator_})) {
      return false;
    }
    force_redraw_ = true;
    return true;
  }

  bool SelectApp(int app_index, int width, int height, int corner_radius) {
    if (app_index < 0 || app_index >= static_cast<int>(kApps.size())) {
      return false;
    }
    if (app_ != nullptr) {
      app_->Shutdown();
      app_ = nullptr;
    }
    app_index_ = app_index;
    if (!ConfigureSurface(width, height, corner_radius)) {
      return false;
    }
#if defined(__EMSCRIPTEN__) && MCUI_WASM_HAS_GLES
    if (webgl_ready_) {
      emscripten_webgl_make_context_current(gl_ctx_);
      gles_.InvalidateTextureCache();
    }
#endif
    IExampleApp& next = kApps[static_cast<std::size_t>(app_index_)].get_app();
    if (!next.Init({caps_, &allocator_})) {
      return false;
    }
    app_ = &next;
    now_ms_ = 0;
    new_input_ = false;
    force_redraw_ = true;
    return true;
  }

  bool SetRenderer(int mode) {
#if defined(__EMSCRIPTEN__) && MCUI_WASM_HAS_GLES
    if (mode == 1) {
      if (!webgl_ready_) {
        InitWebGl(true);
      }
      if (!webgl_ready_) {
        use_webgl_ = false;
        return false;
      }
      use_webgl_ = true;
      emscripten_webgl_make_context_current(gl_ctx_);
      gles_.InvalidateTextureCache();
      force_redraw_ = true;
      return true;
    }
#else
    (void)mode;
#endif
    use_webgl_ = false;
    if (compositor_) {
      compositor_->InvalidateAll();
    }
    force_redraw_ = true;
    return true;
  }

  int RendererMode() const { return use_webgl_ ? 1 : 0; }

  int WebGlAvailable() const { return webgl_ready_ ? 1 : 0; }

  bool Step(uint32_t dt_ms) {
    presented_ = false;
    if (app_ == nullptr) {
      return false;
    }
    now_ms_ += dt_ms;
    app_->Update(dt_ms, now_ms_);
    if (!app_->NeedsRedraw() && !new_input_ && !force_redraw_) {
      return false;
    }
    new_input_ = false;
    const bool forced = force_redraw_;
    force_redraw_ = false;

    const auto start = std::chrono::steady_clock::now();
    current_->List().Clear();
    Canvas canvas(current_->List(), {0, 0, caps_.width, caps_.height}, &arena_);
    app_->Render(canvas);

#if defined(__EMSCRIPTEN__) && MCUI_WASM_HAS_GLES
    if (use_webgl_ && webgl_ready_) {
      emscripten_webgl_make_context_current(gl_ctx_);
      const backend::GlesFrameTarget target{
          .framebuffer = 0,
          .width = caps_.width,
          .height = caps_.height,
          .clear_color = Color::FromHex(0x000000),
          .clear = true,
          .round_mask = false,
      };
      last_gles_stats_ = gles_.RenderDisplayList(current_->List(), target);
      arena_.Reset();
      const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
                                  std::chrono::steady_clock::now() - start)
                                  .count();
      last_frame_us_ = static_cast<uint32_t>(
          std::clamp<int64_t>(elapsed_us, 0, std::numeric_limits<uint32_t>::max()));
      last_cpu_stats_ = {};
      last_cpu_stats_.status = last_gles_stats_.status;
      last_cpu_stats_.dirty_rect_count = 1;
      last_cpu_stats_.dirty_pixels =
          static_cast<uint32_t>(caps_.width) * static_cast<uint32_t>(caps_.height);
      presented_ = last_gles_stats_.status == RenderStatus::kOk;
      if (presented_) {
        app_->OnFrameComplete({last_cpu_stats_, last_frame_us_, 0, last_frame_us_});
      } else {
        use_webgl_ = false;
        if (compositor_) {
          compositor_->InvalidateAll();
        }
        force_redraw_ = true;
      }
      return presented_;
    }
#endif

    if (forced && compositor_) {
      compositor_->InvalidateAll();
    }
    const auto stats = compositor_->RenderFrameSwap(current_->List());
    arena_.Reset();
    const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
                                std::chrono::steady_clock::now() - start)
                                .count();
    last_frame_us_ = static_cast<uint32_t>(
        std::clamp<int64_t>(elapsed_us, 0, std::numeric_limits<uint32_t>::max()));
    last_cpu_stats_ = stats;
    presented_ = stats.status == RenderStatus::kOk && backend_->LastFrameDirtyRectCount() != 0;
    if (stats.status == RenderStatus::kOk || stats.status == RenderStatus::kIdle) {
      app_->OnFrameComplete({stats, last_frame_us_, 0, last_frame_us_});
    } else {
      current_->List().Clear();
    }
    return presented_;
  }

  const uint8_t* Rgba() const { return backend_ ? backend_->RgbaFramebuffer() : nullptr; }

  uint32_t RgbaLength() const {
    return backend_ ? static_cast<uint32_t>(backend_->RgbaByteCount()) : 0;
  }

  uint32_t DirtyCount() const {
    return (!use_webgl_ && presented_) ? static_cast<uint32_t>(backend_->LastFrameDirtyRectCount())
                                       : 0;
  }

  bool DirtyRect(uint32_t index, int32_t* out_xywh) const {
    if (out_xywh == nullptr || index >= DirtyCount()) {
      return false;
    }
    const auto& rect = backend_->LastFrameDirtyRects()[index];
    out_xywh[0] = rect.x;
    out_xywh[1] = rect.y;
    out_xywh[2] = rect.width;
    out_xywh[3] = rect.height;
    return true;
  }

  void Pointer(int type, int x, int y) {
    if (app_ == nullptr || type < 0 || type > 2) {
      return;
    }
    ForwardInput({.type = static_cast<InputEventType>(type),
                  .timestamp_ms = now_ms_,
                  .pos = {static_cast<int16_t>(std::clamp(x, 0, static_cast<int>(caps_.width) - 1)),
                          static_cast<int16_t>(
                              std::clamp(y, 0, static_cast<int>(caps_.height) - 1))}});
  }

  void Key(int key_code, int pressed) {
    if (app_ == nullptr || key_code <= 0 || key_code > std::numeric_limits<uint16_t>::max()) {
      return;
    }
    ForwardInput({.type = pressed ? InputEventType::kKeyDown : InputEventType::kKeyUp,
                  .timestamp_ms = now_ms_,
                  .key = static_cast<KeyCode>(key_code)});
  }

  void Wheel(int delta) {
    if (app_ == nullptr || delta == 0) {
      return;
    }
    ForwardInput({.type = InputEventType::kEncoderDelta,
                  .timestamp_ms = now_ms_,
                  .encoder_delta = static_cast<int16_t>(std::clamp(delta, -16, 16))});
  }

  const char* AppInfoJson() {
    if (app_info_json_.empty()) {
      app_info_json_ = "[";
      for (std::size_t i = 0; i < kApps.size(); ++i) {
        if (i != 0) {
          app_info_json_ += ',';
        }
        const auto& a = kApps[i];
        app_info_json_ += "{\"id\":\"";
        app_info_json_ += a.id;
        app_info_json_ += "\",\"title\":\"";
        app_info_json_ += a.title;
        app_info_json_ += "\",\"layer\":\"";
        app_info_json_ += a.layer;
        app_info_json_ += "\",\"subtitle\":\"";
        app_info_json_ += a.subtitle;
        app_info_json_ += "\",\"width\":";
        app_info_json_ += std::to_string(a.default_width);
        app_info_json_ += ",\"height\":";
        app_info_json_ += std::to_string(a.default_height);
        app_info_json_ += ",\"radius\":";
        app_info_json_ += std::to_string(a.default_radius);
        app_info_json_ += '}';
      }
      app_info_json_ += ']';
    }
    return app_info_json_.c_str();
  }

  const char* StatsJson() {
    const uint32_t total_px = std::max<uint32_t>(
        1, static_cast<uint32_t>(caps_.width) * static_cast<uint32_t>(caps_.height));
    const double dirty_pct =
        use_webgl_ ? 100.0 : (100.0 * static_cast<double>(last_cpu_stats_.dirty_pixels) / total_px);
    char buf[384];
#if defined(__EMSCRIPTEN__) && MCUI_WASM_HAS_GLES
    const uint32_t native_draws = use_webgl_ ? last_gles_stats_.native_draw_calls : 0;
    const uint32_t fallback_draws = use_webgl_ ? last_gles_stats_.fallback_draw_calls : 0;
    const uint32_t blur_passes = use_webgl_ ? last_gles_stats_.gpu_blur_passes : 0;
#else
    const uint32_t native_draws = 0;
    const uint32_t fallback_draws = 0;
    const uint32_t blur_passes = 0;
#endif
    std::snprintf(
        buf, sizeof(buf),
        "{\"app_index\":%d,\"width\":%d,\"height\":%d,\"radius\":%d,"
        "\"renderer\":\"%s\",\"webgl_available\":%s,\"frame_us\":%u,"
        "\"dirty_rects\":%u,\"dirty_pct\":%.1f,\"native_draws\":%u,"
        "\"fallback_draws\":%u,\"blur_passes\":%u}",
        app_index_, static_cast<int>(caps_.width), static_cast<int>(caps_.height),
        static_cast<int>(mask_.Radius()), use_webgl_ ? "webgl2" : "cpu",
        webgl_ready_ ? "true" : "false", static_cast<unsigned>(last_frame_us_),
        static_cast<unsigned>(last_cpu_stats_.dirty_rect_count), dirty_pct,
        static_cast<unsigned>(native_draws), static_cast<unsigned>(fallback_draws),
        static_cast<unsigned>(blur_passes));
    stats_json_ = buf;
    return stats_json_.c_str();
  }

  int AppCount() const { return static_cast<int>(kApps.size()); }

 private:
  bool EnsureScratch() {
    if (!scratch_ready_) {
      if (arena_.Init(allocator_, 64 * 1024) != RenderStatus::kOk) {
        return false;
      }
#if MCUI_RENDER_VECTOR
      constexpr std::size_t kVectorBytes = 64 * 1024;
      if (vector_storage_.Init(allocator_, kVectorBytes) != RenderStatus::kOk) {
        return false;
      }
      rasterizer_.SetVectorScratch({vector_storage_.AllocRaw(kVectorBytes), kVectorBytes});
#endif
#if MCUI_RENDER_EFFECTS
      constexpr std::size_t kEffectsBytes = 128 * 1024;
      if (effects_storage_.Init(allocator_, kEffectsBytes) != RenderStatus::kOk) {
        return false;
      }
      effects_scratch_ = {effects_storage_.AllocRaw(kEffectsBytes), kEffectsBytes};
#endif
      scratch_ready_ = true;
    }
    return true;
  }

  void InitWebGl(bool prefer_webgl) {
#if defined(__EMSCRIPTEN__) && MCUI_WASM_HAS_GLES
    if (!webgl_ready_) {
      EmscriptenWebGLContextAttributes attrs;
      emscripten_webgl_init_context_attributes(&attrs);
      attrs.majorVersion = 2;
      attrs.minorVersion = 0;
      attrs.alpha = EM_FALSE;
      attrs.depth = EM_FALSE;
      attrs.stencil = EM_FALSE;
      attrs.antialias = EM_FALSE;
      attrs.preserveDrawingBuffer = EM_FALSE;
      attrs.powerPreference = EM_WEBGL_POWER_PREFERENCE_HIGH_PERFORMANCE;
      gl_ctx_ = emscripten_webgl_create_context("#canvas-gl", &attrs);
      if (gl_ctx_ > 0 && emscripten_webgl_make_context_current(gl_ctx_) == EMSCRIPTEN_RESULT_SUCCESS) {
        const backend::GlApi api = MakeWebGl2Api();
        backend::GlesConfig cfg{};
        cfg.profile = backend::GlProfile::kGles300;
        if (gles_.Init(api, cfg) == RenderStatus::kOk) {
          webgl_ready_ = true;
        } else {
          emscripten_webgl_destroy_context(gl_ctx_);
          gl_ctx_ = 0;
        }
      }
    }
    use_webgl_ = prefer_webgl && webgl_ready_;
#else
    (void)prefer_webgl;
    webgl_ready_ = false;
    use_webgl_ = false;
#endif
  }

  bool ConfigureSurface(int width, int height, int corner_radius) {
    constexpr int kMaxDim = std::numeric_limits<int16_t>::max();
    if (width <= 0 || height <= 0 || width > kMaxDim || height > kMaxDim) {
      return false;
    }
    mask_.Configure(static_cast<int16_t>(width), static_cast<int16_t>(height),
                    static_cast<int16_t>(corner_radius));
    caps_ = {
        .width = static_cast<int16_t>(width),
        .height = static_cast<int16_t>(height),
        .format = PixelFormat::kRgb565,
        .mask = mask_.Active() ? &mask_ : nullptr,
    };
    compositor_.reset();
    current_.reset();
    backend_.reset();
    framebuffer_.Destroy();
    history_.List().Clear();
    if (framebuffer_.Create(allocator_, caps_.width, caps_.height, caps_.format) !=
        RenderStatus::kOk) {
      return false;
    }
    // Keep the layout mask, but let the browser clip both phone canvases after scaling.
    DisplayCaps raster_caps = caps_;
    if (width == kPhoneWidth && height == kPhoneHeight && mask_.Radius() == kPhoneRadius) {
      raster_caps.mask = nullptr;
    }
    backend_.emplace(raster_caps);
    if (backend_->RgbaFramebuffer() == nullptr) {
      return false;
    }
    current_.emplace();
    render::CompositorConfig cfg{
        .mode = render::RenderMode::kDirectBuffer,
        .primary_surface = framebuffer_.MutableSurface(),
        .prev_cmd_storage = history_.List().MutableData(),
        .prev_cmd_capacity = history_.List().Capacity(),
    };
#if MCUI_RENDER_EFFECTS
    cfg.effects_scratch = effects_scratch_;
#endif
    compositor_.emplace(*backend_, rasterizer_, cfg);
    return true;
  }

  void ShutdownAll() {
    if (app_ != nullptr) {
      app_->Shutdown();
      app_ = nullptr;
    }
    compositor_.reset();
    current_.reset();
    backend_.reset();
    framebuffer_.Destroy();
    now_ms_ = 0;
    new_input_ = false;
    force_redraw_ = false;
    presented_ = false;
  }

  void ForwardInput(const InputEvent& input) {
    app_->OnInput(input);
    new_input_ = true;
  }

  render::StdHeapAllocator allocator_;
  render::FrameArena arena_;
#if MCUI_RENDER_VECTOR
  render::FrameArena vector_storage_;
#endif
#if MCUI_RENDER_EFFECTS
  render::FrameArena effects_storage_;
  render::EffectsScratch effects_scratch_{};
#endif
  bool scratch_ready_ = false;
  RoundedRectMask mask_;
  DisplayCaps caps_{};
  render::OwnedSurface framebuffer_;
  render::SoftwareRasterizer rasterizer_;
  render::StaticDisplayList<512> history_;
  std::optional<render::StaticDisplayList<512>> current_;
  std::optional<backend::WasmBackend> backend_;
  std::optional<render::Compositor> compositor_;
#if defined(__EMSCRIPTEN__) && MCUI_WASM_HAS_GLES
  EMSCRIPTEN_WEBGL_CONTEXT_HANDLE gl_ctx_ = 0;
  backend::GlesRenderer gles_;
  backend::GlesFrameStats last_gles_stats_{};
#endif
  bool webgl_ready_ = false;
  bool use_webgl_ = false;
  IExampleApp* app_ = nullptr;
  int app_index_ = 0;
  uint32_t now_ms_ = 0;
  uint32_t last_frame_us_ = 0;
  render::FrameStats last_cpu_stats_{};
  bool new_input_ = false;
  bool force_redraw_ = false;
  bool presented_ = false;
  std::string app_info_json_;
  std::string stats_json_;
};

WasmHost host;

}  // namespace
}  // namespace mcui::examples

extern "C" {

EMSCRIPTEN_KEEPALIVE int mcui_init(int width, int height, int corner_radius, int app_index,
                                   int prefer_webgl) {
  return mcui::examples::host.Init(width, height, corner_radius, app_index, prefer_webgl != 0) ? 1
                                                                                               : 0;
}

EMSCRIPTEN_KEEPALIVE int mcui_resize(int width, int height, int corner_radius) {
  return mcui::examples::host.Resize(width, height, corner_radius) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int mcui_step(uint32_t dt_ms) {
  return mcui::examples::host.Step(dt_ms) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int mcui_app_count() { return mcui::examples::host.AppCount(); }

EMSCRIPTEN_KEEPALIVE const char* mcui_app_info_json() {
  return mcui::examples::host.AppInfoJson();
}

EMSCRIPTEN_KEEPALIVE int mcui_select_app(int app_index, int width, int height, int corner_radius) {
  return mcui::examples::host.SelectApp(app_index, width, height, corner_radius) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int mcui_set_renderer(int mode) {
  return mcui::examples::host.SetRenderer(mode) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int mcui_renderer_mode() { return mcui::examples::host.RendererMode(); }

EMSCRIPTEN_KEEPALIVE int mcui_webgl_available() { return mcui::examples::host.WebGlAvailable(); }

EMSCRIPTEN_KEEPALIVE const uint8_t* mcui_rgba_ptr() { return mcui::examples::host.Rgba(); }

EMSCRIPTEN_KEEPALIVE uint32_t mcui_rgba_len() { return mcui::examples::host.RgbaLength(); }

EMSCRIPTEN_KEEPALIVE uint32_t mcui_dirty_count() { return mcui::examples::host.DirtyCount(); }

EMSCRIPTEN_KEEPALIVE int mcui_dirty_rect(uint32_t index, int32_t* out_xywh) {
  return mcui::examples::host.DirtyRect(index, out_xywh) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void mcui_pointer(int type, int x, int y) {
  mcui::examples::host.Pointer(type, x, y);
}

EMSCRIPTEN_KEEPALIVE void mcui_key(int key_code, int pressed) {
  mcui::examples::host.Key(key_code, pressed);
}

EMSCRIPTEN_KEEPALIVE void mcui_wheel(int delta) { mcui::examples::host.Wheel(delta); }

EMSCRIPTEN_KEEPALIVE const char* mcui_stats_json() { return mcui::examples::host.StatsJson(); }

}  // extern "C"

#ifndef __EMSCRIPTEN__
int main() {
  const int count = mcui_app_count();
  if (count <= 0) {
    std::fputs("No apps registered.\n", stderr);
    return 1;
  }
  if (!mcui_init(400, 320, 20, 0, 0)) {
    std::fputs("WASM smoke initialization failed.\n", stderr);
    return 1;
  }
  for (int i = 0; i < count; ++i) {
    const int w = (i % 2 == 0) ? 360 : 480;
    const int h = (i % 2 == 0) ? 480 : 320;
    const int r = (i % 3 == 0) ? 24 : 0;
    if (!mcui_select_app(i, w, h, r)) {
      std::fprintf(stderr, "WASM smoke select app %d failed.\n", i);
      return 1;
    }
    int rendered = 0;
    for (int frame = 0; frame < 6; ++frame) {
      rendered += mcui_step(16);
    }
    if (rendered == 0 || mcui_rgba_ptr() == nullptr ||
        mcui_rgba_len() != static_cast<uint32_t>(w * h * 4)) {
      std::fprintf(stderr, "WASM smoke render failed on app %d.\n", i);
      return 1;
    }
    const int rw = 320;
    const int rh = 320;
    const int rr = 160;
    if (!mcui_resize(rw, rh, rr)) {
      std::fprintf(stderr, "WASM smoke resize failed on app %d.\n", i);
      return 1;
    }
    int post_resize = 0;
    for (int frame = 0; frame < 4; ++frame) {
      post_resize += mcui_step(16);
    }
    if (post_resize == 0 || mcui_rgba_len() != static_cast<uint32_t>(rw * rh * 4)) {
      std::fprintf(stderr, "WASM smoke post-resize render failed on app %d.\n", i);
      return 1;
    }
  }
  std::printf("WASM smoke passed: %d app(s) rendered and resized cleanly.\n", count);
  return 0;
}
#endif
