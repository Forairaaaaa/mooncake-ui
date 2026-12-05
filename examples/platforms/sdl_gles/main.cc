#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include "common/example_app.h"
#include "gles_backend.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/std_allocator.h"

namespace mcui::examples {
namespace {

using namespace backend;
using namespace core;
using namespace render;
using Clock = std::chrono::steady_clock;
constexpr uint32_t kFrameMs = 16;

struct Options {
  int16_t width = 320;
  int16_t height = 240;
  uint32_t frames = 0;
  bool round = false;
  bool offscreen = false;
  bool help = false;
  const char* png = nullptr;
  const char* json = nullptr;
};

bool Parse(int argc, char** argv, Options& options) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view flag = argv[i];
    if (flag == "--help") {
      options.help = true;
    } else if (flag == "--round") {
      options.round = true;
    } else if (flag == "--offscreen") {
      options.offscreen = true;
    } else {
      if (++i == argc || std::string_view(argv[i]).empty() ||
          std::string_view(argv[i]).starts_with("--")) {
        return false;
      }
      if (flag == "--save-png") {
        options.png = argv[i];
      } else if (flag == "--json") {
        options.json = argv[i];
      } else {
        const std::string_view arg = argv[i];
        uint32_t value = 0;
        const auto end = arg.data() + arg.size();
        const auto [ptr, ec] = std::from_chars(arg.data(), end, value);
        if (ec != std::errc{} || ptr != end || value == 0) {
          return false;
        }
        if (flag == "--frames") {
          options.frames = value;
        } else if ((flag == "--width" || flag == "--height") && value <= INT16_MAX) {
          (flag == "--width" ? options.width : options.height) = static_cast<int16_t>(value);
        } else {
          return false;
        }
      }
    }
  }
  if (options.offscreen && options.frames == 0) {
    options.frames = 1;
  }
  return options.png == nullptr || options.offscreen;
}

class RoundScreenMask final : public IMaskSpanProvider {
 public:
  RoundScreenMask(int16_t width, int16_t height) : width_(width), height_(height) {}

  Span RowSpan(int16_t y) const override {
    if (y < 0 || y >= height_) return {};
    const double dy = (2.0 * y + 1.0) / height_ - 1.0;
    const double center = (width_ - 1) * 0.5;
    const double half = width_ * 0.5 * std::sqrt(1.0 - dy * dy);
    return {static_cast<int16_t>(std::ceil(center - half)),
            static_cast<int16_t>(std::floor(center + half) + 1)};
  }

 private:
  int16_t width_;
  int16_t height_;
};

class CaptureBuffer {
 public:
  explicit CaptureBuffer(const GlApi& gl) : gl_(gl) {}
  ~CaptureBuffer() {
    if (framebuffer != 0) gl_.DeleteFramebuffers(1, &framebuffer);
    if (texture_ != 0) gl_.DeleteTextures(1, &texture_);
  }
  bool Init(int width, int height) {
    gl_.GenTextures(1, &texture_);
    gl_.GenFramebuffers(1, &framebuffer);
    if (texture_ == 0 || framebuffer == 0) {
      return false;
    }
    gl_.BindTexture(kTexture2D, texture_);
    gl_.TexImage2D(kTexture2D, 0, kRgba8, width, height, 0, kRgba, kUnsignedByte, nullptr);
    gl_.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
    gl_.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
    gl_.BindFramebuffer(kFramebuffer, framebuffer);
    gl_.FramebufferTexture2D(kFramebuffer, kColorAttachment0, kTexture2D, texture_, 0);
    return gl_.CheckFramebufferStatus(kFramebuffer) == kFramebufferComplete;
  }

  GlUint framebuffer = 0;

 private:
  const GlApi& gl_;
  GlUint texture_ = 0;
};

struct Counts {
  uint64_t native = 0;
  uint64_t fallback = 0;
  uint64_t blur = 0;
  uint64_t uploads = 0;
  uint64_t hits = 0;

  void Add(const GlesFrameStats& stats) {
    native += stats.native_draw_calls;
    fallback += stats.fallback_draw_calls;
    blur += stats.gpu_blur_passes;
    uploads += stats.texture_uploads;
    hits += stats.texture_cache_hits;
  }
};

bool SaveJson(const Options& options, uint32_t frames, const Counts& totals,
              const GlesFrameStats& last, Clock::duration duration) {
  std::ofstream out(options.json);
  const double average =
      std::chrono::duration<double, std::micro>(duration).count() / std::max(1u, frames);
  out << "{\n"
      << "  \"width\": " << options.width << ",\n"
      << "  \"height\": " << options.height << ",\n"
      << "  \"frames\": " << frames << ",\n"
      << "  \"native_draw_calls\": " << totals.native << ",\n"
      << "  \"fallback_draw_calls\": " << totals.fallback << ",\n"
      << "  \"gpu_blur_passes\": " << totals.blur << ",\n"
      << "  \"texture_uploads\": " << totals.uploads << ",\n"
      << "  \"texture_cache_hits\": " << totals.hits << ",\n"
      << "  \"last_frame_texture_uploads\": " << last.texture_uploads << ",\n"
      << "  \"last_frame_texture_cache_hits\": " << last.texture_cache_hits << ",\n"
      << "  \"avg_frame_us\": " << average << "\n}\n";
  out.close();
  return static_cast<bool>(out);
}

std::array<uint8_t, 4> BigEndian(uint32_t value) {
  return {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
          static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
}

constexpr auto MakeCrcTable() {
  constexpr uint32_t kPolynomial = 0xedb88320;
  std::array<uint32_t, 256> table{};
  for (std::size_t i = 0; i < table.size(); ++i) {
    uint32_t value = static_cast<uint32_t>(i);
    for (int bit = 0; bit < 8; ++bit) {
      value = (value >> 1) ^ ((value & 1) != 0 ? kPolynomial : 0);
    }
    table[i] = value;
  }
  return table;
}

uint32_t UpdateCrc(uint32_t crc, std::span<const uint8_t> bytes) {
  constexpr auto kCrcTable = MakeCrcTable();
  for (uint8_t byte : bytes) {
    crc = (crc >> 8) ^ kCrcTable[(crc ^ byte) & 0xff];
  }
  return crc;
}

bool WriteBytes(std::FILE* file, std::span<const uint8_t> bytes) {
  return bytes.empty() || std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
}

bool WriteChunk(std::FILE* file, const std::array<uint8_t, 4>& type,
                std::span<const uint8_t> data) {
  const auto length = BigEndian(static_cast<uint32_t>(data.size()));
  const auto checksum = BigEndian(~UpdateCrc(UpdateCrc(0xffffffffu, type), data));
  return WriteBytes(file, length) && WriteBytes(file, type) && WriteBytes(file, data) &&
         WriteBytes(file, checksum);
}

class PngImageData {
 public:
  explicit PngImageData(std::FILE* file) : file_(file) {}

  bool Begin() { return WriteChunk(file_, kIdat, std::array<uint8_t, 2>{0x78, 0x01}); }

  bool Append(uint8_t byte) {
    if (used_ == kBlockSize && !Flush(false)) {
      return false;
    }
    block_[kHeaderSize + used_++] = byte;
    adler_a_ = (adler_a_ + byte) % 65521u;
    adler_b_ = (adler_b_ + adler_a_) % 65521u;
    return true;
  }

  bool Finish() {
    return Flush(true) && WriteChunk(file_, kIdat, BigEndian((adler_b_ << 16) | adler_a_));
  }

 private:
  bool Flush(bool final) {
    const auto len = static_cast<uint16_t>(used_);
    const auto inverse = static_cast<uint16_t>(~len);
    block_[0] = final ? 1 : 0;
    block_[1] = static_cast<uint8_t>(len);
    block_[2] = static_cast<uint8_t>(len >> 8);
    block_[3] = static_cast<uint8_t>(inverse);
    block_[4] = static_cast<uint8_t>(inverse >> 8);
    const bool written =
        WriteChunk(file_, kIdat, std::span<const uint8_t>(block_.data(), kHeaderSize + used_));
    used_ = 0;
    return written;
  }

  static constexpr std::size_t kHeaderSize = 5;
  static constexpr std::size_t kBlockSize = 65535;
  static constexpr std::array<uint8_t, 4> kIdat{'I', 'D', 'A', 'T'};
  std::FILE* file_;
  std::array<uint8_t, kHeaderSize + kBlockSize> block_{};
  std::size_t used_ = 0;
  uint32_t adler_a_ = 1;
  uint32_t adler_b_ = 0;
};

bool SavePng(const GlApi& gl, const Options& options) {
  const int width = options.width;
  const int height = options.height;
  std::vector<uint8_t> pixels(static_cast<std::size_t>(width) * height * 4);
  gl.ReadPixels(0, 0, width, height, kRgba, kUnsignedByte, pixels.data());
  std::FILE* file = std::fopen(options.png, "wb");
  if (file == nullptr) {
    return false;
  }

  constexpr std::array<uint8_t, 8> kSignature{137, 80, 78, 71, 13, 10, 26, 10};
  const auto w = BigEndian(width);
  const auto h = BigEndian(height);
  const std::array<uint8_t, 13> header{w[0], w[1], w[2], w[3], h[0], h[1], h[2],
                                       h[3], 8,    6,    0,    0,    0};
  PngImageData image(file);
  bool ok = WriteBytes(file, kSignature) && WriteChunk(file, {'I', 'H', 'D', 'R'}, header) &&
            image.Begin();
  // ReadPixels starts with the bottom row. PNG stores top-down, straight-alpha RGBA.
  for (int y = height - 1; ok && y >= 0; --y) {
    ok = image.Append(0);
    const auto* row = pixels.data() + static_cast<std::size_t>(y) * width * 4;
    for (int x = 0; ok && x < width; ++x, row += 4) {
      const int alpha = row[3];
      for (int c = 0; ok && c < 3; ++c) {
        const int straight = alpha == 0 ? 0 : std::min(255, (row[c] * 255 + alpha / 2) / alpha);
        ok = image.Append(static_cast<uint8_t>(straight));
      }
      ok = ok && image.Append(row[3]);
    }
  }
  ok = ok && image.Finish() && WriteChunk(file, {'I', 'E', 'N', 'D'}, {});
  return std::fclose(file) == 0 && ok;
}

KeyCode TranslateKey(SDL_Keycode key) {
  switch (key) {
    case SDLK_UP:
      return KeyCode::kUp;
    case SDLK_DOWN:
      return KeyCode::kDown;
    case SDLK_LEFT:
      return KeyCode::kLeft;
    case SDLK_RIGHT:
      return KeyCode::kRight;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
    case SDLK_SPACE:
      return KeyCode::kSelect;
    case SDLK_BACKSPACE:
    case SDLK_ESCAPE:
      return KeyCode::kBack;
    default:
      return KeyCode::kNone;
  }
}

void ForwardInput(IExampleApp& app, const SDL_Event& event, const Options& options) {
  InputEvent input;
  const auto pointer = [&](int x, int y) {
    return Point{static_cast<int16_t>(std::clamp(x, 0, options.width - 1)),
                 static_cast<int16_t>(std::clamp(y, 0, options.height - 1))};
  };
  switch (event.type) {
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
      if (event.button.button != SDL_BUTTON_LEFT) return;
      input.type = event.type == SDL_MOUSEBUTTONDOWN ? InputEventType::kPointerDown
                                                     : InputEventType::kPointerUp;
      input.pos = pointer(event.button.x, event.button.y);
      break;
    case SDL_MOUSEMOTION:
      input.type = InputEventType::kPointerMove;
      input.pos = pointer(event.motion.x, event.motion.y);
      break;
    case SDL_MOUSEWHEEL: {
      const int delta = std::clamp(event.wheel.y, -INT16_MAX, INT16_MAX);
      input.type = InputEventType::kEncoderDelta;
      input.encoder_delta = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -delta : delta;
      break;
    }
    case SDL_KEYDOWN:
    case SDL_KEYUP:
      input.key = TranslateKey(event.key.keysym.sym);
      if (input.key == KeyCode::kNone) return;
      input.type = event.type == SDL_KEYDOWN ? InputEventType::kKeyDown : InputEventType::kKeyUp;
      break;
    default:
      return;
  }
  input.timestamp_ms = event.common.timestamp;
  app.OnInput(input);
}

int RunFrames(IExampleApp& app, SDL_Window& window, const Options& options, const GlApi& gl,
              GlesRenderer& renderer, GlUint framebuffer, bool paced) {
  StaticDisplayList<1024> commands;
  std::vector<std::byte> arena_bytes(65536);
  FrameArena arena(arena_bytes.data(), arena_bytes.size());
  const GlesFrameTarget target{.framebuffer = framebuffer,
                               .width = options.width,
                               .height = options.height,
                               .round_mask = options.round};
  Counts totals;
  Clock::duration duration{};
  GlesFrameStats last;
  uint32_t frames = 0;
  uint32_t previous = SDL_GetTicks();
  const bool escape_quits = std::string_view(app.Name()) != "l1_cover_flow";
  bool quit = false;
  while (!quit && (options.frames == 0 || frames < options.frames)) {
    SDL_Event event;
    while (SDL_PollEvent(&event) != 0) {
      if (options.offscreen) continue;
      if (event.type == SDL_QUIT ||
          (escape_quits && event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE)) {
        quit = true;
        break;
      }
      ForwardInput(app, event, options);
    }
    if (quit) break;

    const uint32_t now = options.offscreen ? frames * kFrameMs : SDL_GetTicks();
    app.Update(options.offscreen ? kFrameMs : now - previous, now);
    previous = now;
    commands.List().Clear();
    arena.Reset();

    const auto start = Clock::now();
    Canvas canvas(commands.List(), {0, 0, options.width, options.height}, &arena);
    app.Render(canvas);
    last = renderer.RenderDisplayList(commands.List(), target);
    const auto elapsed = Clock::now() - start;
    duration += elapsed;
    if (last.status != RenderStatus::kOk) {
      std::fprintf(stderr, "GLES frame %u failed: %s\n", frames + 1, renderer.LastError());
      return 1;
    }
    totals.Add(last);
    if (!options.offscreen) {
      SDL_GL_SwapWindow(&window);
      const uint32_t frame_ms = SDL_GetTicks() - now;
      if (!paced && frame_ms < kFrameMs) {
        SDL_Delay(kFrameMs - frame_ms);
      }
    }
    const auto us = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
    const auto area = static_cast<uint32_t>(options.width) * options.height;
    app.OnFrameComplete({{.cmd_count = last.commands_processed,
                          .dirty_rect_count = 1,
                          .dirty_pixels = area,
                          .full_frame = true,
                          .replayed_pixels = area},
                         us,
                         0,
                         us});
    ++frames;
  }

  if (options.png != nullptr && !SavePng(gl, options)) {
    std::fprintf(stderr, "Could not write PNG: %s\n", options.png);
    return 1;
  }
  if (options.json != nullptr && !SaveJson(options, frames, totals, last, duration)) {
    std::fprintf(stderr, "Could not write JSON: %s\n", options.json);
    return 1;
  }
  return 0;
}

int Run(const Options& options) {
  constexpr bool kUseEs = MCUI_GLES_USE_ES;
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
                      kUseEs ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, kUseEs ? 0 : 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, kUseEs ? 0 : SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
  SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);

  auto& app = GetExampleApp();
  const auto flags = SDL_WINDOW_OPENGL | (options.offscreen ? SDL_WINDOW_HIDDEN : 0);
  std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
      SDL_CreateWindow(app.Name(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, options.width,
                       options.height, flags),
      SDL_DestroyWindow);
  std::unique_ptr<void, decltype(&SDL_GL_DeleteContext)> context(
      window ? SDL_GL_CreateContext(window.get()) : nullptr, SDL_GL_DeleteContext);
  if (!context) {
    std::fprintf(stderr, "Could not create the SDL GL context: %s\n", SDL_GetError());
    return 1;
  }
  const bool paced = SDL_GL_SetSwapInterval(options.offscreen ? 0 : 1) == 0 && !options.offscreen;
  GlApi gl;
  if (!LoadGlApi([](const char* name, void*) { return SDL_GL_GetProcAddress(name); }, nullptr,
                 gl) ||
      (options.png != nullptr && gl.ReadPixels == nullptr)) {
    std::fputs("Required desktop GL/GLES entry points are unavailable.\n", stderr);
    return 1;
  }

  CaptureBuffer buffer(gl);
  if (options.offscreen && !buffer.Init(options.width, options.height)) {
    std::fputs("Could not create the offscreen framebuffer.\n", stderr);
    return 1;
  }
  GlesRenderer renderer;
  if (renderer.Init(gl, {.profile = kUseEs ? GlProfile::kGles300 : GlProfile::kGl330Core}) !=
      RenderStatus::kOk) {
    std::fprintf(stderr, "Could not initialize GLES renderer: %s\n", renderer.LastError());
    return 1;
  }
  StdHeapAllocator allocator;
  const RoundScreenMask mask(options.width, options.height);
  if (!app.Init({{.width = options.width,
                  .height = options.height,
                  .format = PixelFormat::kRgb565,
                  .mask = options.round ? &mask : nullptr},
                 &allocator})) {
    std::fputs("Could not initialize the example app.\n", stderr);
    return 1;
  }
  const int result = RunFrames(app, *window, options, gl, renderer, buffer.framebuffer, paced);
  app.Shutdown();
  return result;
}

}
}

int main(int argc, char** argv) {
  mcui::examples::Options options;
  const bool valid = mcui::examples::Parse(argc, argv, options);
  if (!valid || options.help) {
    std::fprintf(valid ? stdout : stderr,
                 "Usage: %s [--width W] [--height H] [--frames N] [--round] "
                 "[--offscreen [--save-png PATH]] [--json PATH] [--help]\n",
                 argv[0]);
    return valid ? 0 : 1;
  }

  SDL_SetMainReady();
  if (SDL_Init(SDL_INIT_VIDEO) != 0) {
    std::fprintf(stderr, "Could not initialize SDL: %s\n", SDL_GetError());
    return 1;
  }
  const int result = mcui::examples::Run(options);
  SDL_Quit();
  return result;
}
