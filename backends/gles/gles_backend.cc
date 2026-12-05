#include "gles_backend.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <limits>
#include <numbers>
#include <span>
#include <vector>

#include "gles_shaders.h"
#include "mooncake_ui/render/font.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace mcui::backend {
namespace {

using namespace render;
using namespace mcui::backend::detail;

constexpr float kByteScale = 1.0f / 255.0f;
constexpr Color kWhite{255, 255, 255, 255};
constexpr uint32_t kUnwritten = 0x00ff0000;

struct Vertex {
  float x;
  float y;
  float w;
  float u;
  float v;
  Color color;
};

struct Texture {
  GlUint id = 0;
  int width = 0;
  int height = 0;
  GlEnum filter = 0;
};

struct RenderBuffer {
  Texture texture;
  GlUint framebuffer = 0;
};

struct SurfaceEntry {
  Texture texture;
  SurfaceView view{};
  uint32_t version = 0;
  uint64_t content_hash = 0;
  uint64_t used = 0;
};

struct FallbackEntry {
  Texture texture;
  Texture coverage;
  std::vector<std::byte> key;
  uint64_t used = 0;
  bool has_coverage = false;
};

struct Frame {
  const GlesFrameTarget& target;
  Rect viewport{0, 0, target.width, target.height};
  GlesFrameStats stats{};
  GlUint program = 0;
  bool multiply = false;
};

template <typename Cache>
auto Oldest(Cache& cache, GlUint pinned = 0) {
  typename Cache::value_type* oldest = nullptr;
  for (auto& entry : cache) {
    if (entry.texture.id == 0) {
      return &entry;
    }
    if (entry.texture.id != pinned && (oldest == nullptr || entry.used < oldest->used)) {
      oldest = &entry;
    }
  }
  return oldest;
}

bool EqualSurface(const SurfaceView& a, const SurfaceView& b) {
  return a.data == b.data && a.width == b.width && a.height == b.height &&
         a.stride_bytes == b.stride_bytes && a.format == b.format;
}

std::array<Vertex, 4> Quad(float x, float y, float right, float bottom, Color color = kWhite) {
  return {{{x, y, 1, 0, 0, color},
           {right, y, 1, 1, 0, color},
           {x, bottom, 1, 0, 1, color},
           {right, bottom, 1, 1, 1, color}}};
}

std::array<Vertex, 4> Quad(const Rect& rect, Color color = kWhite) {
  return Quad(rect.x, rect.y, rect.Right(), rect.Bottom(), color);
}

bool KeepsZeroSource(BlendMode mode) {
#if MCUI_RENDER_EFFECTS
  return mode == BlendMode::kDstIn || mode == BlendMode::kSrcIn;
#else
  (void)mode;
  return false;
#endif
}

class Fingerprint {
 public:
  template <typename T>
  void Add(T value) {
    AddBytes(&value, sizeof(value));
  }

  void AddBytes(const void* data, std::size_t size) {
    for (auto byte : std::span(static_cast<const uint8_t*>(data), size)) {
      hash_ = (hash_ ^ byte) * 1099511628211ull;
    }
  }

  uint64_t value() const { return hash_; }

 private:
  uint64_t hash_ = 14695981039346656037ull;
};

uint64_t SurfaceContentHash(SurfaceView view) {
  Fingerprint hash;
  const auto* row = static_cast<const uint8_t*>(view.data);
  const auto row_bytes = static_cast<std::size_t>(view.width) * BytesPerPixel(view.format);
  for (int y = 0; y < view.height; ++y) {
    hash.AddBytes(row + static_cast<std::size_t>(y) * view.stride_bytes, row_bytes);
  }
  return hash.value();
}

class RasterKey {
 public:
  explicit RasterKey(std::vector<std::byte>& bytes) : bytes_(bytes) { bytes_.clear(); }

  template <typename T>
  void Add(T value) {
    AddBytes(std::as_bytes(std::span{&value, 1}));
  }

  void AddBytes(std::span<const std::byte> data) {
    if (data.empty()) return;
    const auto offset = bytes_.size();
    bytes_.resize(offset + data.size());
    std::memcpy(bytes_.data() + offset, data.data(), data.size());
  }

  void AddRect(Rect rect) {
    AddPoint({rect.x, rect.y});
    Add(rect.width);
    Add(rect.height);
  }

  void AddPoint(Point point) {
    Add(point.x);
    Add(point.y);
  }

  void AddColor(Color color) {
    Add(color.r);
    Add(color.g);
    Add(color.b);
    Add(color.a);
  }

 private:
  std::vector<std::byte>& bytes_;
};

void AddBitmapFontForText(RasterKey& key, const BitmapFont* font, const char* text,
                          std::size_t length) {
  key.Add(font);
  if (font == nullptr) return;

  key.Add(font->line_height);
  key.Add(font->baseline);
  key.Add(font->bpp);
  key.Add(font->glyphs);
  key.Add(font->glyph_count);
  key.Add(font->bitmap_data);
  key.Add(font->bitmap_size);
  Fingerprint glyphs;
  Fingerprint bitmap;
  if (text != nullptr && font->glyphs != nullptr && font->glyph_count > 0) {
    const bool valid_bpp = font->bpp == FontBpp::k1Bit || font->bpp == FontBpp::k4Bit;
    for (std::size_t cursor = 0; cursor < length && text[cursor] != '\0';) {
      const uint32_t cp = DecodeUtf8Next(text, length, cursor);
      const Glyph* glyph = font->FindGlyph(cp);
      if (glyph == nullptr && cp != '?') {
        glyph = font->FindGlyph('?');
      }
      glyphs.Add(glyph != nullptr);
      if (glyph == nullptr) continue;
      glyphs.Add(glyph->codepoint);
      glyphs.Add(glyph->width);
      glyphs.Add(glyph->height);
      glyphs.Add(glyph->x_offset);
      glyphs.Add(glyph->y_offset);
      glyphs.Add(glyph->x_advance);
      glyphs.Add(glyph->bitmap_offset);
      if (valid_bpp && font->bitmap_data != nullptr && glyph->width > 0 && glyph->height > 0 &&
          glyph->bitmap_offset <= font->bitmap_size) {
        const std::size_t row_bytes =
            font->bpp == FontBpp::k1Bit ? (glyph->width + 7) / 8 : (glyph->width + 1) / 2;
        const std::size_t bytes = row_bytes * glyph->height;
        if (bytes <= font->bitmap_size - glyph->bitmap_offset) {
          bitmap.AddBytes(font->bitmap_data + glyph->bitmap_offset, bytes);
        }
      }
    }
  }
  key.Add(glyphs.value());
  key.Add(bitmap.value());
}

using PackedMask = decltype(DrawCmd::payload.alpha_mask);

int PackedMaskRowBytes(const PackedMask& mask) {
  if (mask.mask_data == nullptr || mask.src_w <= 0 || mask.src_h <= 0 ||
      (mask.bpp != 1 && mask.bpp != 4 && mask.bpp != 8)) {
    return 0;
  }
  const int bytes = (mask.src_w * mask.bpp + 7) / 8;
  if (mask.src_stride_bytes < bytes) {
    return 0;
  }
  const auto address = reinterpret_cast<std::uintptr_t>(mask.mask_data);
  const auto size =
      std::size_t{static_cast<unsigned>(mask.src_h - 1)} * mask.src_stride_bytes + bytes;
  return size <= std::numeric_limits<std::uintptr_t>::max() - address ? bytes : 0;
}

#if MCUI_RENDER_VECTOR
template <typename Gradient>
bool ValidGradient(const Gradient* gradient) {
  if (gradient == nullptr || gradient->stop_count < 2 ||
      gradient->stop_count > Gradient::kMaxStops || gradient->spread > SpreadMode::kReflect ||
      !gradient->local_transform.IsFinite()) {
    return false;
  }
  const auto stops = std::span(gradient->stops, gradient->stop_count);
  return std::all_of(stops.begin(), stops.end(),
                     [](const auto& stop) { return std::isfinite(stop.offset); });
}

bool ValidPaint(const Paint& paint) {
  const auto finite = [](PointF point) { return std::isfinite(point.x) && std::isfinite(point.y); };
  switch (paint.type) {
    case PaintType::kSolid:
      return true;
    case PaintType::kLinearGradient: {
      const auto* gradient = paint.shader.linear;
      return ValidGradient(gradient) && finite(gradient->p0) && finite(gradient->p1);
    }
    case PaintType::kRadialGradient: {
      const auto* gradient = paint.shader.radial;
      return ValidGradient(gradient) && finite(gradient->center) &&
             std::isfinite(gradient->radius) && gradient->radius >= 0;
    }
    case PaintType::kConicGradient: {
      const auto* gradient = paint.shader.conic;
      return ValidGradient(gradient) && finite(gradient->center) &&
             std::isfinite(gradient->start_angle_rad) && std::isfinite(gradient->sweep_angle_rad);
    }
    case PaintType::kPattern: {
      const auto* pattern = paint.shader.pattern;
      return pattern != nullptr && pattern->surface.Valid() &&
             pattern->local_transform.IsFinite() && pattern->tile_x <= TileMode::kMirror &&
             pattern->tile_y <= TileMode::kMirror && pattern->sample_mode <= SampleMode::kBilinear;
    }
  }
  return false;
}
#endif

void BuildFallbackKey(const DrawCmd& cmd, Rect clip, std::vector<std::byte>& bytes) {
  RasterKey key(bytes);
  key.Add(cmd.type);
  key.Add(cmd.content_version);
  key.Add(cmd.blend_mode);
  key.AddColor(cmd.color);
  key.AddRect(cmd.bounds);
  key.AddRect(clip);
  key.Add(cmd.alpha_mask_hash);
  key.Add(cmd.alpha_mask != nullptr);
  if (cmd.alpha_mask != nullptr) {
    const auto& mask = *cmd.alpha_mask;
    key.Add(mask.mask.data);
    key.Add(mask.mask.width);
    key.Add(mask.mask.height);
    key.Add(mask.mask.stride_bytes);
    key.Add(mask.mask.format);
    key.Add(mask.version);
    if (mask.version == 0) key.Add(SurfaceContentHash(mask.mask));
    key.AddPoint(mask.origin);
  }
  switch (cmd.type) {
    case CmdType::kText: {
      const auto& text = cmd.payload.text;
      key.AddPoint(text.origin);
      const char* data = text.is_external ? text.external.ptr : text.text;
      const std::size_t length =
          text.is_external ? text.external.len
                           : std::min<std::size_t>(text.text_len, sizeof(text.text));
      AddBitmapFontForText(key, text.font, data, length);
      key.Add(text.scale);
      key.Add(text.is_external);
      key.Add(length);
      if (data != nullptr) {
        key.AddBytes(std::as_bytes(std::span(data, length)));
      }
      break;
    }
    case CmdType::kAlphaMask: {
      const auto& mask = cmd.payload.alpha_mask;
      key.Add(mask.mask_data);
      key.Add(mask.src_w);
      key.Add(mask.src_h);
      key.Add(mask.src_stride_bytes);
      key.AddPoint(mask.dst);
      key.Add(mask.bpp);
      const int row_bytes = PackedMaskRowBytes(mask);
      Fingerprint visible_mask;
      if (row_bytes > 0) {
        const Rect mask_rect{mask.dst.x, mask.dst.y, mask.src_w, mask.src_h};
        const Rect visible = mask_rect.Intersect(clip);
        if (!visible.Empty()) {
          const int x0 = visible.x - mask.dst.x;
          const int x1 = x0 + visible.width;
          const int y0 = visible.y - mask.dst.y;
          const int y1 = y0 + visible.height;
          const int first_bit = x0 * mask.bpp;
          const int last_bit = x1 * mask.bpp;
          const int first_byte = first_bit / 8;
          const int last_byte = (last_bit - 1) / 8;
          const auto head_mask = static_cast<uint8_t>(0xffu >> (first_bit % 8));
          const int tail_bits = last_bit % 8;
          const auto tail_mask = static_cast<uint8_t>(0xffu << ((8 - tail_bits) % 8));
          for (int y = y0; y < y1; ++y) {
            const auto* row =
                mask.mask_data + static_cast<std::size_t>(y) * mask.src_stride_bytes;
            if (first_byte == last_byte) {
              visible_mask.Add(static_cast<uint8_t>(row[first_byte] & head_mask & tail_mask));
            } else {
              visible_mask.Add(static_cast<uint8_t>(row[first_byte] & head_mask));
              if (last_byte > first_byte + 1) {
                visible_mask.AddBytes(row + first_byte + 1,
                                      static_cast<std::size_t>(last_byte - first_byte - 1));
              }
              visible_mask.Add(static_cast<uint8_t>(row[last_byte] & tail_mask));
            }
          }
        }
      }
      key.Add(visible_mask.value());
      break;
    }
#if MCUI_RENDER_TTF
    case CmdType::kTtfText: {
      const auto& text = cmd.payload.ttf_text;
      key.Add(text.font);
      key.Add(text.font_id);
      key.Add(text.font_version);
      key.Add(text.size_px_x4);
      key.Add(text.text_len);
      key.Add(text.text_hash);
      key.AddPoint(text.origin);
      key.Add(text.ellipsis_dots);
      break;
    }
#endif
#if MCUI_RENDER_VECTOR
    case CmdType::kFillPath:
    case CmdType::kStrokePath: {
      const auto& vector = cmd.payload.vector_path;
      const auto& m = vector.transform;
      key.Add(vector.paint_hash);
      key.Add(vector.paint.type);
      key.AddColor(vector.paint.color);
      key.Add(vector.path.verb_count);
      key.Add(vector.path.point_count);
      for (std::size_t i = 0; i < vector.path.verb_count; ++i) {
        key.Add(vector.path.verbs[i]);
      }
      for (std::size_t i = 0; i < vector.path.point_count; ++i) {
        key.Add(vector.path.points[i].x);
        key.Add(vector.path.points[i].y);
      }
      key.Add(m.a);
      key.Add(m.b);
      key.Add(m.c);
      key.Add(m.d);
      key.Add(m.tx);
      key.Add(m.ty);
      key.Add(vector.fill_rule);
      key.Add(vector.opacity);
      if (cmd.type == CmdType::kStrokePath) {
        key.Add(vector.stroke.width);
        key.Add(vector.stroke.miter_limit);
        key.Add(vector.stroke.cap);
        key.Add(vector.stroke.join);
      }
      break;
    }
#endif
    default:
      break;
  }
}

void UnpackRgba(SurfaceView source, std::vector<uint8_t>& output) {
  output.resize(static_cast<std::size_t>(source.width) * source.height * 4);
  uint8_t* dst = output.data();
  for (int y = 0; y < source.height; ++y) {
    const auto* row = static_cast<const uint8_t*>(source.data) +
                      static_cast<std::size_t>(y) * source.stride_bytes;
    for (int x = 0; x < source.width; ++x, dst += 4) {
      switch (source.format) {
        case PixelFormat::kRgb565:
        case PixelFormat::kRgb565Swapped: {
          uint16_t pixel;
          std::memcpy(&pixel, row + x * 2, sizeof(pixel));
          if (source.format == PixelFormat::kRgb565Swapped) {
            pixel = static_cast<uint16_t>((pixel >> 8) | (pixel << 8));
          }
          const int r = pixel >> 11;
          const int g = (pixel >> 5) & 63;
          const int b = pixel & 31;
          dst[0] = (r << 3) | (r >> 2);
          dst[1] = (g << 2) | (g >> 4);
          dst[2] = (b << 3) | (b >> 2);
          dst[3] = 255;
          break;
        }
        case PixelFormat::kArgb8888: {
          uint32_t pixel;
          std::memcpy(&pixel, row + x * 4, sizeof(pixel));
          dst[0] = pixel >> 16;
          dst[1] = pixel >> 8;
          dst[2] = pixel;
          dst[3] = pixel >> 24;
          break;
        }
        case PixelFormat::kAlpha8:
          dst[0] = dst[1] = dst[2] = dst[3] = row[x];
          break;
      }
    }
  }
}

}

struct GlesRenderer::State {
  GlApi gl;
  GlesConfig config;
  std::array<Program, kProgramCount> programs{};
  GlInt max_texture_size = 0;
  GlUint vao = 0;
  GlUint vbo = 0;
  GlUint ebo = 0;
  uint64_t use_counter = 0;
  std::deque<SurfaceEntry> surface_cache;
  std::vector<FallbackEntry> fallback_cache;
  std::vector<std::byte> fallback_key;
  SurfaceEntry transient_source;
  SurfaceEntry transient_mask;
  FallbackEntry transient_fallback;
  Texture empty_texture;
  std::vector<uint8_t> rgba;
  std::vector<uint32_t> raster_pixels;
#if MCUI_RENDER_EFFECTS
  std::vector<uint32_t> coverage_pixels;
#endif
  SoftwareRasterizer rasterizer;
#if MCUI_RENDER_VECTOR
  std::vector<std::max_align_t> vector_scratch;
#endif
#if MCUI_RENDER_TTF
  std::vector<TtfGlyphSlot> glyph_slots;
  std::vector<uint8_t> glyph_pixels;
  std::vector<std::max_align_t> ttf_scratch;
  TtfGlyphCache glyph_cache;
#endif
#if MCUI_RENDER_EFFECTS
  std::vector<Vertex> vertices;
  RenderBuffer scene;
  RenderBuffer next_scene;
  std::vector<RenderBuffer> blur_levels;
#endif

  State(const GlApi& api, const GlesConfig& cfg) : gl(api), config(cfg) {}

  ~State() {
    Invalidate();
    DestroyTexture(empty_texture);
#if MCUI_RENDER_EFFECTS
    DestroyBuffer(scene);
    DestroyBuffer(next_scene);
    for (auto& level : blur_levels) {
      DestroyBuffer(level);
    }
#endif
    if (vao != 0) gl.DeleteVertexArrays(1, &vao);
    if (vbo != 0) gl.DeleteBuffers(1, &vbo);
    if (ebo != 0) gl.DeleteBuffers(1, &ebo);
    for (const auto& program : programs) {
      if (program.id != 0) gl.DeleteProgram(program.id);
    }
  }

  GlEnum DrainErrors() {
    GlEnum first = gl.GetError();
    if (first != kNoError) {
      while (gl.GetError() != kNoError) {
      }
    }
    return first;
  }

  bool Init(char* error, GlSizei capacity) {
    DrainErrors();
    gl.GetIntegerv(kMaxTextureSize, &max_texture_size);
    if (DrainErrors() != kNoError || max_texture_size <= 0) {
      std::snprintf(error, capacity, "Could not query GL_MAX_TEXTURE_SIZE");
      return false;
    }
    for (std::size_t i = 0; i < programs.size(); ++i) {
      if (!CreateProgram(gl, config.profile, static_cast<ProgramKind>(i), programs[i], error,
                         capacity)) {
        return false;
      }
    }

    gl.GenVertexArrays(1, &vao);
    gl.GenBuffers(1, &vbo);
    gl.GenBuffers(1, &ebo);
    if (vao == 0 || vbo == 0 || ebo == 0) {
      std::snprintf(error, capacity, "Could not allocate GLES geometry buffers");
      return false;
    }
    gl.BindVertexArray(vao);
    gl.BindBuffer(kArrayBuffer, vbo);
    gl.BindBuffer(kElementArrayBuffer, ebo);
    gl.VertexAttribPointer(0, 3, kFloat, 0, sizeof(Vertex), nullptr);
    gl.VertexAttribPointer(1, 2, kFloat, 0, sizeof(Vertex),
                           reinterpret_cast<const void*>(offsetof(Vertex, u)));
    gl.VertexAttribPointer(2, 4, kUnsignedByte, 1, sizeof(Vertex),
                           reinterpret_cast<const void*>(offsetof(Vertex, color)));
    for (GlUint attribute = 0; attribute < 3; ++attribute) {
      gl.EnableVertexAttribArray(attribute);
    }
    gl.BindVertexArray(0);
    gl.BindBuffer(kArrayBuffer, 0);
    return true;
  }

  void DestroyTexture(Texture& texture) {
    if (texture.id != 0) {
      gl.DeleteTextures(1, &texture.id);
      texture = {};
    }
  }

  void DestroyFallback(FallbackEntry& entry) {
    DestroyTexture(entry.texture);
    DestroyTexture(entry.coverage);
    entry = {};
  }

  void Invalidate() {
    for (auto& entry : surface_cache) {
      DestroyTexture(entry.texture);
      entry = {};
    }
    for (auto& entry : fallback_cache) {
      DestroyFallback(entry);
    }
    DestroyTexture(transient_source.texture);
    DestroyTexture(transient_mask.texture);
    DestroyFallback(transient_fallback);
  }

  void BindTexture(Texture& texture, GlEnum unit, GlEnum filter) {
    gl.ActiveTexture(unit);
    gl.BindTexture(kTexture2D, texture.id);
    if (texture.filter != filter) {
      gl.TexParameteri(kTexture2D, kTextureMinFilter, filter);
      gl.TexParameteri(kTexture2D, kTextureMagFilter, filter);
      texture.filter = filter;
    }
  }

  bool FitsTexture(int width, int height) const {
    return width > 0 && height > 0 && width <= max_texture_size && height <= max_texture_size;
  }

  bool StoreTexture(Texture& texture, int width, int height, const void* pixels) {
    if (!FitsTexture(width, height) || DrainErrors() != kNoError) {
      return false;
    }
    const bool create = texture.id == 0;
    if (create) {
      gl.GenTextures(1, &texture.id);
      if (texture.id == 0) {
        return false;
      }
    }
    gl.ActiveTexture(kTexture0);
    gl.BindTexture(kTexture2D, texture.id);
    if (create) {
      gl.TexParameteri(kTexture2D, kTextureWrapS, kClampToEdge);
      gl.TexParameteri(kTexture2D, kTextureWrapT, kClampToEdge);
    }
    if (!create && width == texture.width && height == texture.height && pixels != nullptr) {
      gl.TexSubImage2D(kTexture2D, 0, 0, 0, width, height, kRgba, kUnsignedByte, pixels);
    } else {
      gl.TexImage2D(kTexture2D, 0, kRgba8, width, height, 0, kRgba, kUnsignedByte, pixels);
    }
    if (DrainErrors() != kNoError) {
      DestroyTexture(texture);
      return false;
    }
    texture.width = width;
    texture.height = height;
    return true;
  }

  Texture* Source(Frame& frame, SurfaceView view, uint32_t version, GlUint pinned = 0,
                  bool mask = false) {
    if (!FitsTexture(view.width, view.height)) {
      return nullptr;
    }
    const uint64_t content_hash = version == 0 ? SurfaceContentHash(view) : 0;
    SurfaceEntry* entry = nullptr;
    for (auto& candidate : surface_cache) {
      if (candidate.texture.id != 0 && EqualSurface(candidate.view, view)) {
        entry = &candidate;
        if (entry->version == version && entry->content_hash == content_hash) {
          ++frame.stats.texture_cache_hits;
          entry->used = ++use_counter;
          return &entry->texture;
        }
        if (entry->texture.id == pinned) {
          entry = nullptr;
        }
        break;
      }
    }
    if (entry == nullptr) {
      if (surface_cache.size() < config.max_cached_textures) {
        surface_cache.emplace_back();
        entry = &surface_cache.back();
      } else {
        entry = Oldest(surface_cache, pinned);
      }
    }
    if (entry == nullptr) {
      entry = mask ? &transient_mask : &transient_source;
    }
    UnpackRgba(view, rgba);
    if (!StoreTexture(entry->texture, view.width, view.height, rgba.data())) {
      DestroyTexture(entry->texture);
      *entry = {};
      return nullptr;
    }
    entry->view = view;
    entry->version = version;
    entry->content_hash = content_hash;
    entry->used = ++use_counter;
    ++frame.stats.texture_uploads;
    return &entry->texture;
  }

  const Program& Use(Frame& frame, ProgramKind kind) {
    const auto& program = programs[kind];
    if (frame.program != program.id) {
      gl.UseProgram(program.id);
      frame.program = program.id;
    }
    return program;
  }

  void GeometryUniforms(const Program& program, const Frame& frame) {
    const auto& u = program.uniforms;
    gl.Uniform2f(u[kViewport], frame.target.width, frame.target.height);
    gl.Uniform1i(u[kRoundMask], frame.target.round_mask);
  }

  void ColorUniform(GlInt uniform, Color color) {
    const float alpha = color.a * kByteScale;
    gl.Uniform4f(uniform, color.r * kByteScale * alpha, color.g * kByteScale * alpha,
                 color.b * kByteScale * alpha, alpha);
  }

  void RectUniform(GlInt uniform, Rect rect) {
    gl.Uniform4f(uniform, rect.x, rect.y, rect.width, rect.height);
  }

  bool Mask(Frame& frame, const Program& program, const AlphaMaskDesc* mask, GlUint pinned = 0) {
    const auto& u = program.uniforms;
    const bool valid = mask != nullptr && mask->Valid();
    gl.Uniform1i(u[kHasMask], valid);
    gl.Uniform1i(u[kMaskTex], 1);
    if (!valid) {
      BindTexture(empty_texture, kTexture0 + 1, kNearest);
      return true;
    }
    Texture* texture = Source(frame, mask->mask, mask->version, pinned, true);
    if (texture == nullptr) {
      return false;
    }
    BindTexture(*texture, kTexture0 + 1, kNearest);
    gl.Uniform4f(u[kMaskRect], mask->origin.x, mask->origin.y, mask->mask.width, mask->mask.height);
    return true;
  }

  void MultiplyUniforms(const Program& program, Frame& frame) {
    const auto& u = program.uniforms;
    gl.Uniform1i(u[kMultiplyBlend], frame.multiply);
    gl.Uniform1i(u[kDestinationTex], 3);
#if MCUI_RENDER_EFFECTS
    BindTexture(frame.multiply ? next_scene.texture : empty_texture, kTexture0 + 3, kNearest);
#else
    BindTexture(empty_texture, kTexture0 + 3, kNearest);
#endif
  }

  void Blend(BlendMode mode) {
    GlEnum source = kOne;
    GlEnum dest = kOneMinusSrcAlpha;
    GlEnum alpha_source = kOne;
    GlEnum alpha_dest = kOneMinusSrcAlpha;
    switch (mode) {
      case BlendMode::kSrc:
        gl.Disable(kBlend);
        return;
      case BlendMode::kSrcOver:
        break;
#if MCUI_RENDER_EFFECTS
      case BlendMode::kAdd:
        dest = alpha_dest = kOne;
        break;
      case BlendMode::kScreen:
        dest = kOneMinusSrcColor;
        break;
      case BlendMode::kMultiply:
        gl.Disable(kBlend);
        return;
      case BlendMode::kDstIn:
        source = alpha_source = kZero;
        dest = alpha_dest = kSrcAlpha;
        break;
      case BlendMode::kSrcIn:
        source = alpha_source = kDstAlpha;
        dest = alpha_dest = kZero;
        break;
#endif
    }
    gl.Enable(kBlend);
    gl.BlendFuncSeparate(source, dest, alpha_source, alpha_dest);
  }

  void Scissor(const Frame& frame, Rect clip) {
    gl.Scissor(clip.x, frame.target.height - clip.Bottom(), clip.width, clip.height);
  }

  void Draw(std::span<const Vertex> geometry, std::span<const uint16_t> indices = {}) {
    gl.BufferData(kArrayBuffer, geometry.size_bytes(), geometry.data(), kStreamDraw);
    if (indices.empty()) {
      gl.DrawArrays(kTriangleStrip, 0, static_cast<GlSizei>(geometry.size()));
    } else {
      gl.BufferData(kElementArrayBuffer, indices.size_bytes(), indices.data(), kStreamDraw);
      gl.DrawElements(kTriangles, static_cast<GlSizei>(indices.size()), kUnsignedShort, nullptr);
    }
  }

  bool Shape(Frame& frame, const DrawCmd& cmd, Rect clip) {
    const auto& program = Use(frame, kShape);
    const auto& u = program.uniforms;
    GeometryUniforms(program, frame);
    if (!Mask(frame, program, cmd.alpha_mask)) {
      return false;
    }
    gl.Uniform1i(u[kClearZeroMask],
                 cmd.alpha_mask != nullptr &&
                     (cmd.blend_mode == BlendMode::kSrc || KeepsZeroSource(cmd.blend_mode)));
    MultiplyUniforms(program, frame);
    ColorUniform(u[kColor], cmd.color);
    switch (cmd.type) {
      case CmdType::kFillRect:
      case CmdType::kRoundRect: {
        gl.Uniform1i(u[kShapeKind], 0);
        RectUniform(u[kRect], cmd.bounds);
        float radius = 0;
        float border = 0;
        if (cmd.type == CmdType::kRoundRect) {
          const auto& shape = cmd.payload.round_rect;
          const int limit = std::min(cmd.bounds.width, cmd.bounds.height) / 2;
          radius = std::clamp<int>(shape.radius, 0, limit);
          border = std::max<int>(shape.border_width, 0);
          ColorUniform(u[kBorder], shape.border_color);
        }
        gl.Uniform4f(u[kParams], radius, border, 0, 0);
        break;
      }
      case CmdType::kLine: {
        const auto& line = cmd.payload.line;
        if (line.thickness <= 0) return true;
        gl.Uniform1i(u[kShapeKind], 1);
        gl.Uniform4f(u[kRect], line.p0.x, line.p0.y, line.p1.x, line.p1.y);
        gl.Uniform4f(u[kParams], line.thickness * 0.5f, 0, 0, 0);
        break;
      }
      case CmdType::kArc: {
        const auto& arc = cmd.payload.arc;
        const int delta = arc.end_deg_10 - arc.start_deg_10;
        if (arc.radius < 0 || arc.thickness <= 0 || delta == 0) return true;
        constexpr float kRadians = std::numbers::pi_v<float> / 1800.0f;
        const int start = (arc.start_deg_10 % 3600 + 3600) % 3600;
        const int sweep = std::abs(delta) >= 3600 ? 3600 : (delta % 3600 + 3600) % 3600;
        gl.Uniform1i(u[kShapeKind], 2);
        gl.Uniform4f(u[kRect], arc.center.x, arc.center.y, 0, 0);
        gl.Uniform4f(u[kParams], arc.radius, arc.thickness * 0.5f, start * kRadians,
                     sweep == 3600 ? 7.0f : sweep * kRadians);
        break;
      }
      default:
        return false;
    }
    Draw(Quad(clip));
    ++frame.stats.native_draw_calls;
    return true;
  }

  void Blit(Frame& frame, Texture& texture, SampleMode sample, EdgeMode edge, uint8_t opacity,
            bool keep_zero, std::span<const Vertex> geometry,
            std::span<const uint16_t> indices = {}, Texture* coverage = nullptr) {
    const auto& program = Use(frame, kBlit);
    const auto& u = program.uniforms;
    GeometryUniforms(program, frame);
    const bool linear = sample == SampleMode::kBilinear;
    BindTexture(texture, kTexture0, linear ? kLinear : kNearest);
    gl.Uniform1i(u[kTex], 0);
    gl.Uniform1i(u[kCoverageTex], 2);
    gl.Uniform1i(u[kHasCoverage], coverage != nullptr);
    BindTexture(coverage != nullptr ? *coverage : empty_texture, kTexture0 + 2, kNearest);
    gl.Uniform1f(u[kOpacity], opacity * kByteScale);
    gl.Uniform1i(u[kEdgeMode], edge == EdgeMode::kClamp ? 0 : (linear ? 2 : 1));
    gl.Uniform1i(u[kKeepZero], keep_zero);
    MultiplyUniforms(program, frame);
    gl.Uniform2f(u[kTexelSize], 1.0f / texture.width, 1.0f / texture.height);
    Draw(geometry, indices);
  }

  bool BindBlitMask(Frame& frame, DrawCmd const& cmd, Texture& texture) {
    return Mask(frame, Use(frame, kBlit), cmd.alpha_mask, texture.id);
  }

  bool BlitSurface(Frame& frame, const DrawCmd& cmd, Rect clip) {
    SurfaceView source;
    Matrix2D transform;
    SampleMode sample = SampleMode::kNearest;
    EdgeMode edge = EdgeMode::kClamp;
    uint8_t opacity = 255;
    if (cmd.type == CmdType::kBlit) {
      const auto& data = cmd.payload.blit;
      source = SurfaceView::FromRgb565(data.pixels, data.src_w, data.src_h, data.src_stride);
      transform = Matrix2D::Translate(data.dst.x, data.dst.y);
      opacity = cmd.color.a;
    } else {
      const auto& data = cmd.payload.blit_surface;
      source = data.src;
      transform = data.transform;
      sample = data.sample_mode;
      edge = data.edge_mode;
      opacity = data.opacity;
    }
    Matrix2D inverse;
    if (!source.Valid() || !transform.Invert(inverse)) {
      return true;
    }
    const bool keep_zero = KeepsZeroSource(cmd.blend_mode) && edge == EdgeMode::kTransparent;
    const bool clear_mask = cmd.alpha_mask != nullptr &&
                            (cmd.blend_mode == BlendMode::kSrc || KeepsZeroSource(cmd.blend_mode));
    const bool draw_bounds = keep_zero || clear_mask;
    const bool expanded = sample == SampleMode::kBilinear && edge == EdgeMode::kTransparent;
    const float pad = expanded ? 0.5f : 0.0f;
    auto quad = draw_bounds ? Quad(clip)
                            : Quad(-pad, -pad, source.width + pad, source.height + pad);
    for (auto& v : quad) {
      if (source.format == PixelFormat::kAlpha8) v.color = cmd.color;
      const PointF uv = draw_bounds ? inverse.TransformPoint({v.x, v.y}) : PointF{v.x, v.y};
      v.u = uv.x / source.width;
      v.v = uv.y / source.height;
      if (!draw_bounds) {
        const PointF screen = transform.TransformPoint({v.x, v.y});
        v.x = screen.x;
        v.y = screen.y;
      }
    }
    Texture* texture = Source(frame, source, cmd.content_version);
    if (texture == nullptr || !BindBlitMask(frame, cmd, *texture)) {
      return false;
    }
    const auto& u = programs[kBlit].uniforms;
    gl.Uniform1i(u[kClearZeroMask], clear_mask);
    gl.Uniform1i(u[kTestClampBounds], draw_bounds && edge == EdgeMode::kClamp);
    Blit(frame, *texture, sample, edge, opacity, keep_zero, quad);
    ++frame.stats.native_draw_calls;
    return true;
  }

#if MCUI_RENDER_EFFECTS
  bool BlitMesh(Frame& frame, const DrawCmd& cmd) {
    const auto& mesh = cmd.payload.blit_mesh;
    if (!mesh.src.Valid() || mesh.vertices == nullptr || mesh.indices == nullptr ||
        mesh.index_count == 0 || mesh.index_count % 3 != 0) {
      return true;
    }
    const std::span indices(mesh.indices, mesh.index_count);
    if (std::any_of(indices.begin(), indices.end(),
                    [&](uint16_t index) { return index >= mesh.vertex_count; })) {
      return true;
    }

    float w_scale = 1.0f;
    if (mesh.perspective_correct) {
      w_scale = 0.0f;
      for (uint16_t index : indices) {
        const float w = mesh.vertices[index].w;
        if (!std::isfinite(w) || w <= 1e-6f) {
          return true;
        }
        w_scale = std::max(w_scale, w);
      }
    }

    vertices.clear();
    vertices.reserve(mesh.vertex_count);
    for (const auto& v : std::span(mesh.vertices, mesh.vertex_count)) {
      // DisplayList mesh UVs are in texels; normalize positive w to keep clip coordinates finite.
      const float w = mesh.perspective_correct ? (v.w / w_scale) : 1.0f;
      vertices.push_back({v.x, v.y, w, v.u / mesh.src.width, v.v / mesh.src.height, v.color});
    }
    Texture* texture = Source(frame, mesh.src, cmd.content_version);
    if (texture == nullptr || !BindBlitMask(frame, cmd, *texture)) {
      return false;
    }
    const auto& u = programs[kBlit].uniforms;
    gl.Uniform1i(u[kClearZeroMask],
                 cmd.alpha_mask != nullptr &&
                     (cmd.blend_mode == BlendMode::kSrc || KeepsZeroSource(cmd.blend_mode)));
    gl.Uniform1i(u[kTestClampBounds], false);
    const bool keep_zero = KeepsZeroSource(cmd.blend_mode);
    if (frame.multiply) {
      for (std::size_t i = 0; i < indices.size(); i += 3) {
        if (i != 0 && !SnapshotDestination(frame)) return false;
        const std::array triangle{vertices[indices[i]], vertices[indices[i + 1]],
                                  vertices[indices[i + 2]]};
        const std::array<uint16_t, 3> order{0, 1, 2};
        Blit(frame, *texture, mesh.sample_mode, mesh.edge_mode, mesh.opacity,
             keep_zero, triangle, order);
        ++frame.stats.native_draw_calls;
      }
    } else {
      Blit(frame, *texture, mesh.sample_mode, mesh.edge_mode, mesh.opacity,
           keep_zero, vertices, indices);
      ++frame.stats.native_draw_calls;
    }
    return true;
  }
#endif

#if MCUI_RENDER_VECTOR || MCUI_RENDER_TTF
  RenderStatus PrepareFallback(const DrawCmd& cmd, Rect clip) {
    DrawCmd item;
    DisplayList list_storage(&item, 1);
    list_storage.Push(cmd);

    constexpr std::size_t kScratchLimit = 64 * 1024 * 1024;
    constexpr std::size_t kInitialScratch = 32 * 1024 / sizeof(std::max_align_t);
    constexpr std::size_t kMaxScratch = kScratchLimit / sizeof(std::max_align_t);
#if MCUI_RENDER_VECTOR
    if (cmd.type == CmdType::kFillPath || cmd.type == CmdType::kStrokePath) {
      if (vector_scratch.empty()) {
        vector_scratch.resize(kInitialScratch);
      }
      while (true) {
        rasterizer.SetVectorScratch(
            {vector_scratch.data(), vector_scratch.size() * sizeof(std::max_align_t)});
        const auto status = rasterizer.PrepareFrame(list_storage, clip);
        if (status != RenderStatus::kScratchExhausted || vector_scratch.size() >= kMaxScratch) {
          return status;
        }
        vector_scratch.resize(std::min(kMaxScratch, vector_scratch.size() * 2));
      }
    }
#endif
#if MCUI_RENDER_TTF
    if (cmd.type == CmdType::kTtfText) {
      rasterizer.SetTtfOverflowPolicy(TtfOverflowPolicy::kStrictFail);
      if (ttf_scratch.empty()) {
        ttf_scratch.resize(kInitialScratch);
      }
      uint16_t width = glyph_cache.Valid() ? glyph_cache.CellWidth() : 32;
      uint16_t height = glyph_cache.Valid() ? glyph_cache.CellHeight() : 32;
      std::size_t slots = std::max<std::size_t>(32, glyph_slots.size());
      while (true) {
        const std::size_t area = std::size_t{width} * height;
        if (slots > kScratchLimit / area) {
          return RenderStatus::kScratchExhausted;
        }
        if (width != glyph_cache.CellWidth() || height != glyph_cache.CellHeight() ||
            slots != glyph_slots.size()) {
          glyph_slots.assign(slots, {});
          glyph_pixels.resize(slots * area);
          glyph_cache = TtfGlyphCache(glyph_slots.data(), slots, glyph_pixels.data(),
                                      glyph_pixels.size(), width, height);
        }
        rasterizer.SetTtfCache(&glyph_cache,
                               {ttf_scratch.data(), ttf_scratch.size() * sizeof(std::max_align_t)});
        const auto status = rasterizer.PrepareFrame(list_storage, clip);
        if (status == RenderStatus::kOk) {
          return status;
        }
        const auto& diag = rasterizer.LastTtfDiag();
        switch (diag.last_failure) {
          case TtfFailureReason::kGlyphExceedsCell:
            if (diag.glyph_width <= width && diag.glyph_height <= height) return status;
            width = std::max(width, diag.glyph_width);
            height = std::max(height, diag.glyph_height);
            break;
          case TtfFailureReason::kCacheSlotsExhausted:
            slots *= 2;
            break;
          case TtfFailureReason::kScratchExhausted:
            if (ttf_scratch.size() >= kMaxScratch) return status;
            ttf_scratch.resize(std::min(kMaxScratch, ttf_scratch.size() * 2));
            break;
          default:
            return status;
        }
      }
    }
#endif
    return RenderStatus::kOk;
  }
#endif

  RenderStatus RasterFallback(Frame& frame, const DrawCmd& cmd, Rect clip, FallbackEntry& entry) {
#if MCUI_RENDER_VECTOR || MCUI_RENDER_TTF
    const auto status = PrepareFallback(cmd, clip);
    if (status != RenderStatus::kOk) {
      return status;
    }
#endif
    DrawCmd source = cmd;
    uint32_t background = 0;
    const bool src = cmd.blend_mode == BlendMode::kSrc;
#if MCUI_RENDER_EFFECTS
    const bool src_in = cmd.blend_mode == BlendMode::kSrcIn;
    if (src_in || cmd.blend_mode == BlendMode::kDstIn) {
      background = 0xffffffff;
    }
#else
    constexpr bool src_in = false;
#endif
    if (src) {
      // Transparent red marks untouched pixels only in staging; it is stripped before upload.
      background = kUnwritten;
    } else if (!KeepsZeroSource(cmd.blend_mode)) {
      source.blend_mode = BlendMode::kSrcOver;
    }
    raster_pixels.assign(clip.Area(), background);
    const Surface dst =
        Surface::FromArgb8888(raster_pixels.data(), clip.width, clip.height, clip.width);
    rasterizer.Draw(dst, {clip.x, clip.y}, clip, source, nullptr);
    const bool track_coverage = src || src_in;
    if (track_coverage) {
#if MCUI_RENDER_EFFECTS
      if (src_in) {
        // SrcIn output depends on destination alpha. Two opaque backgrounds identify untouched
        // pixels without changing the source returned by the software rasterizer.
        coverage_pixels.assign(clip.Area(), 0xff000000);
        const Surface check =
            Surface::FromArgb8888(coverage_pixels.data(), clip.width, clip.height, clip.width);
        rasterizer.Draw(check, {clip.x, clip.y}, clip, source, nullptr);
      }
#endif
      rgba.assign(raster_pixels.size() * 4, 0);
      for (std::size_t i = 0; i < raster_pixels.size(); ++i) {
        bool touched = raster_pixels[i] != kUnwritten;
#if MCUI_RENDER_EFFECTS
        if (src_in) {
          touched = raster_pixels[i] == coverage_pixels[i];
        }
#endif
        if (touched) {
          rgba[i * 4 + 3] = 255;
        } else {
          raster_pixels[i] = 0;
        }
      }
      if (!StoreTexture(entry.coverage, clip.width, clip.height, rgba.data())) {
        return RenderStatus::kInvalidConfig;
      }
      ++frame.stats.texture_uploads;
    } else {
      DestroyTexture(entry.coverage);
    }

    UnpackRgba(SurfaceView::FromSurface(dst), rgba);
    if (!StoreTexture(entry.texture, clip.width, clip.height, rgba.data())) {
      return RenderStatus::kInvalidConfig;
    }
    entry.has_coverage = track_coverage;
    ++frame.stats.texture_uploads;
    return RenderStatus::kOk;
  }

  bool Fallback(Frame& frame, const DrawCmd& cmd, Rect clip) {
    if (!FitsTexture(clip.width, clip.height)) {
      return false;
    }
    BuildFallbackKey(cmd, clip, fallback_key);
    auto it = std::find_if(fallback_cache.begin(), fallback_cache.end(), [&](const auto& entry) {
      return entry.texture.id != 0 && entry.key == fallback_key;
    });
    FallbackEntry* entry = nullptr;
    if (it != fallback_cache.end()) {
      ++frame.stats.texture_cache_hits;
      entry = &*it;
    } else {
      if (fallback_cache.size() < config.max_fallback_textures) {
        fallback_cache.emplace_back();
        entry = &fallback_cache.back();
      } else {
        entry = Oldest(fallback_cache);
      }
      if (entry == nullptr) {
        entry = &transient_fallback;
      }
      frame.stats.status = RasterFallback(frame, cmd, clip, *entry);
      if (frame.stats.status != RenderStatus::kOk) {
        DestroyFallback(*entry);
        return false;
      }
      entry->key = fallback_key;
    }
    entry->used = ++use_counter;
    const auto& program = Use(frame, kBlit);
    Mask(frame, program, nullptr);
    gl.Uniform1i(program.uniforms[kClearZeroMask], false);
    gl.Uniform1i(program.uniforms[kTestClampBounds], false);
    Blit(frame, entry->texture, SampleMode::kNearest, EdgeMode::kClamp, 255, false, Quad(clip), {},
         entry->has_coverage ? &entry->coverage : nullptr);
    ++frame.stats.fallback_draw_calls;
    return true;
  }

#if MCUI_RENDER_EFFECTS
  void DestroyBuffer(RenderBuffer& buffer) {
    if (buffer.framebuffer != 0) {
      gl.DeleteFramebuffers(1, &buffer.framebuffer);
    }
    DestroyTexture(buffer.texture);
    buffer = {};
  }

  bool EnsureBuffer(RenderBuffer& buffer, int width, int height) {
    if (buffer.framebuffer != 0 && buffer.texture.width == width &&
        buffer.texture.height == height) {
      return true;
    }
    if (!StoreTexture(buffer.texture, width, height, nullptr)) {
      DestroyBuffer(buffer);
      return false;
    }
    BindTexture(buffer.texture, kTexture0, kLinear);
    if (buffer.framebuffer == 0) {
      gl.GenFramebuffers(1, &buffer.framebuffer);
      if (buffer.framebuffer == 0) {
        DestroyBuffer(buffer);
        return false;
      }
    }
    gl.BindFramebuffer(kFramebuffer, buffer.framebuffer);
    gl.FramebufferTexture2D(kFramebuffer, kColorAttachment0, kTexture2D, buffer.texture.id, 0);
    if (gl.CheckFramebufferStatus(kFramebuffer) != kFramebufferComplete) {
      DestroyBuffer(buffer);
      return false;
    }
    return true;
  }

  void CopyFramebuffer(GlUint from, GlUint to, int width, int height) {
    gl.BindFramebuffer(kReadFramebuffer, from);
    gl.BindFramebuffer(kDrawFramebuffer, to);
    gl.BlitFramebuffer(0, 0, width, height, 0, 0, width, height, kColorBufferBit, kNearest);
  }

  bool SnapshotDestination(Frame& frame) {
    if (!EnsureBuffer(next_scene, frame.target.width, frame.target.height)) return false;
    gl.Disable(kScissorTest);
    CopyFramebuffer(scene.framebuffer, next_scene.framebuffer, frame.target.width,
                    frame.target.height);
    gl.BindFramebuffer(kFramebuffer, scene.framebuffer);
    gl.Enable(kScissorTest);
    return true;
  }

  std::size_t BlurLevelCount(const Frame& frame, uint16_t radius) const {
    const auto max_axis = static_cast<unsigned>(std::max(frame.target.width, frame.target.height));
    const int radius_bits = static_cast<int>(std::bit_width(static_cast<unsigned>(radius)));
    const int axis_bits = static_cast<int>(std::bit_width(max_axis - 1));
    return static_cast<std::size_t>(std::min(
        {std::max(1, radius_bits - 2), std::max(1, axis_bits), int{config.max_blur_levels}}));
  }

  void BlurPass(Frame& frame, ProgramKind kind, Texture& input, RenderBuffer& output,
                float offset) {
    gl.BindFramebuffer(kFramebuffer, output.framebuffer);
    gl.Viewport(0, 0, output.texture.width, output.texture.height);
    const auto& u = Use(frame, kind).uniforms;
    BindTexture(input, kTexture0, kLinear);
    gl.Uniform1i(u[kTex], 0);
    gl.Uniform2f(u[kOffset], offset / input.width, offset / input.height);
    gl.DrawArrays(kTriangles, 0, 3);
    ++frame.stats.gpu_blur_passes;
  }

  bool Backdrop(Frame& frame, const DrawCmd& cmd, Rect clip) {
    const auto& params = cmd.payload.backdrop_blur.params;
    gl.Disable(kScissorTest);
    gl.Disable(kBlend);

    if (!EnsureBuffer(next_scene, frame.target.width, frame.target.height)) {
      return false;
    }
    CopyFramebuffer(scene.framebuffer, next_scene.framebuffer, frame.target.width,
                    frame.target.height);
    Texture* blurred = &scene.texture;
    if (params.radius != 0) {
      const std::size_t levels = BlurLevelCount(frame, params.radius);
      blur_levels.resize(std::max(levels, blur_levels.size()));
      int width = frame.target.width;
      int height = frame.target.height;
      for (std::size_t i = 0; i < levels; ++i) {
        width = (width + 1) / 2;
        height = (height + 1) / 2;
        if (!EnsureBuffer(blur_levels[i], width, height)) {
          return false;
        }
      }

      Texture* input = &scene.texture;
      const float offset =
          std::clamp(params.radius / static_cast<float>(1u << levels) * 0.5f, 0.5f, 2.0f);
      for (std::size_t i = 0; i < levels; ++i) {
        BlurPass(frame, kKawaseDown, *input, blur_levels[i], offset);
        input = &blur_levels[i].texture;
      }
      for (std::size_t i = levels - 1; i > 0; --i) {
        BlurPass(frame, kKawaseUp, blur_levels[i].texture, blur_levels[i - 1], offset);
      }
      blurred = &blur_levels.front().texture;
    }

    gl.BindFramebuffer(kFramebuffer, next_scene.framebuffer);
    gl.Viewport(0, 0, frame.target.width, frame.target.height);
    gl.Enable(kScissorTest);
    Scissor(frame, clip);
    Blend(BlendMode::kSrc);
    const auto& program = Use(frame, kBackdrop);
    const auto& u = program.uniforms;
    GeometryUniforms(program, frame);
    if (!Mask(frame, program, cmd.alpha_mask)) {
      return false;
    }
    BindTexture(scene.texture, kTexture0, kNearest);
    BindTexture(*blurred, kTexture0 + 2, params.radius == 0 ? kNearest : kLinear);
    gl.Uniform1i(u[kSceneTex], 0);
    gl.Uniform1i(u[kBlurTex], 2);
    RectUniform(u[kRect], cmd.bounds);
    ColorUniform(u[kColor], params.tint);
    const float radius = std::clamp(params.corner_radius * 1.0f, 0.0f,
                                    std::min(cmd.bounds.width, cmd.bounds.height) * 0.5f);
    gl.Uniform4f(u[kParams], radius, params.noise_amplitude, 0, 0);
    gl.Uniform1i(u[kSeed], std::bit_cast<int32_t>(params.noise_seed));
    Draw(Quad(clip));
    std::swap(scene, next_scene);
    ++frame.stats.native_draw_calls;
    return true;
  }
#endif

  bool Replay(Frame& frame, const DrawCmd& cmd, Rect clip) {
#if MCUI_RENDER_EFFECTS
    frame.multiply = cmd.blend_mode == BlendMode::kMultiply && cmd.type != CmdType::kBackdropBlur;
    if (frame.multiply && !SnapshotDestination(frame)) return false;
#endif
    Scissor(frame, clip);
    Blend(cmd.blend_mode);
    switch (cmd.type) {
      case CmdType::kFillRect:
      case CmdType::kRoundRect:
      case CmdType::kLine:
      case CmdType::kArc:
        return Shape(frame, cmd, clip);
      case CmdType::kBlit:
      case CmdType::kBlitSurface:
        return BlitSurface(frame, cmd, clip);
#if MCUI_RENDER_EFFECTS
      case CmdType::kBlitMesh:
        return BlitMesh(frame, cmd);
      case CmdType::kBackdropBlur:
        return Backdrop(frame, cmd, clip);
      case CmdType::kCustomPass:
        return false;
#endif
      case CmdType::kText:
      case CmdType::kAlphaMask:
#if MCUI_RENDER_TTF
      case CmdType::kTtfText:
#endif
#if MCUI_RENDER_VECTOR
      case CmdType::kFillPath:
      case CmdType::kStrokePath:
#endif
        return Fallback(frame, cmd, clip);
    }
    return false;
  }

  void StartFrame() {
    DrainErrors();
    for (GlUint unit = 0; unit < 4; ++unit) {
      gl.BindSampler(unit, 0);
    }
    gl.Disable(kScissorTest);
    gl.Disable(kDepthTest);
    gl.Disable(kStencilTest);
    gl.Disable(kCullFace);
    gl.Disable(kDither);
    gl.Disable(kRasterizerDiscard);
    gl.Disable(kSampleAlphaToCoverage);
    gl.Disable(kSampleCoverage);
    if (config.profile == GlProfile::kGl330Core) {
      gl.Disable(kFramebufferSrgb);
      gl.Disable(kColorLogicOp);
      gl.Disable(kSampleMask);
      gl.Disable(kPrimitiveRestart);
      gl.PolygonMode(kFrontAndBack, kPolygonFill);
    }
    gl.ColorMask(1, 1, 1, 1);
    gl.BlendEquationSeparate(kFuncAdd, kFuncAdd);
    gl.BindBuffer(kPixelUnpackBuffer, 0);
    gl.PixelStorei(kUnpackAlignment, 1);
    gl.PixelStorei(kUnpackRowLength, 0);
    gl.PixelStorei(kUnpackSkipRows, 0);
    gl.PixelStorei(kUnpackSkipPixels, 0);
    gl.BindVertexArray(vao);
    gl.BindBuffer(kArrayBuffer, vbo);
  }

  GlesFrameStats Render(const DisplayList& list, const GlesFrameTarget& target, char* error,
                        GlSizei capacity) {
    Frame frame{target};
    std::array<bool, 256> layers{};
#if MCUI_RENDER_EFFECTS
    bool uses_scene = false;
#endif
    for (const auto& cmd : std::span(list.Data(), list.Count())) {
#if MCUI_RENDER_EFFECTS
      if (cmd.type == CmdType::kCustomPass) {
        std::snprintf(error, capacity, "kCustomPass is unsupported without GPU readback");
        return {.status = RenderStatus::kInvalidConfig};
      }
#endif
      layers[cmd.z_layer] = true;
      if (cmd.alpha_mask != nullptr && !cmd.alpha_mask->Valid()) continue;
#if MCUI_RENDER_EFFECTS
      const bool needs_scene =
          cmd.type == CmdType::kBackdropBlur || cmd.blend_mode == BlendMode::kMultiply;
      const Rect clip = frame.viewport.Intersect(cmd.bounds).Intersect(cmd.clip);
      uses_scene |= needs_scene && !clip.Empty();
#endif
#if MCUI_RENDER_VECTOR
      if (cmd.type == CmdType::kFillPath || cmd.type == CmdType::kStrokePath) {
        const auto& vector = cmd.payload.vector_path;
        if (!vector.path.Valid() || !ValidPaint(vector.paint) || !vector.transform.IsFinite()) {
          std::snprintf(error, capacity, "Invalid GLES path or paint for command %u", cmd.id);
          return {.status = RenderStatus::kInvalidConfig};
        }
      }
#endif
      if (cmd.type == CmdType::kAlphaMask && PackedMaskRowBytes(cmd.payload.alpha_mask) == 0) {
        std::snprintf(error, capacity, "Invalid GLES packed alpha mask for command %u", cmd.id);
        return {.status = RenderStatus::kInvalidConfig};
      }
    }

    if (empty_texture.id == 0) {
      constexpr std::array<uint8_t, 4> kZeroPixel{};
      if (!StoreTexture(empty_texture, 1, 1, kZeroPixel.data())) {
        std::snprintf(error, capacity, "Could not allocate GLES placeholder texture");
        return {.status = RenderStatus::kInvalidConfig};
      }
    }
    GlUint framebuffer = target.framebuffer;
#if MCUI_RENDER_EFFECTS
    if (uses_scene) {
      if (!EnsureBuffer(scene, target.width, target.height)) {
        std::snprintf(error, capacity, "Could not allocate GLES scene framebuffer");
        return {.status = RenderStatus::kInvalidConfig};
      }
      if (!target.clear) {
        CopyFramebuffer(target.framebuffer, scene.framebuffer, target.width, target.height);
      }
      framebuffer = scene.framebuffer;
    }
#endif

    gl.BindFramebuffer(kFramebuffer, framebuffer);
    gl.Viewport(0, 0, target.width, target.height);
    if (target.clear) {
      const auto& color = target.clear_color;
      const float alpha = color.a * kByteScale;
      gl.ClearColor(color.r * kByteScale * alpha, color.g * kByteScale * alpha,
                    color.b * kByteScale * alpha, alpha);
      gl.Clear(kColorBufferBit);
    }
    gl.Enable(kScissorTest);
    for (std::size_t layer = 0; layer < layers.size() && frame.stats.status == RenderStatus::kOk;
         ++layer) {
      if (!layers[layer]) {
        continue;
      }
      for (const auto& cmd : std::span(list.Data(), list.Count())) {
        if (cmd.z_layer != layer) {
          continue;
        }
        ++frame.stats.commands_processed;
        const Rect clip = frame.viewport.Intersect(cmd.bounds).Intersect(cmd.clip);
        if (clip.Empty() || (cmd.alpha_mask != nullptr && !cmd.alpha_mask->Valid())) continue;
        if (!Replay(frame, cmd, clip)) {
          if (frame.stats.status == RenderStatus::kOk) {
            frame.stats.status = RenderStatus::kInvalidConfig;
          }
          std::snprintf(error, capacity, "GLES replay failed for command %u (type %u, status %u)",
                        cmd.id, static_cast<unsigned>(cmd.type),
                        static_cast<unsigned>(frame.stats.status));
          break;
        }
      }
    }

#if MCUI_RENDER_EFFECTS
    if (uses_scene && frame.stats.status == RenderStatus::kOk) {
      gl.Disable(kScissorTest);
      gl.Disable(kBlend);
      gl.BindFramebuffer(kFramebuffer, target.framebuffer);
      gl.Viewport(0, 0, target.width, target.height);
      BindTexture(scene.texture, kTexture0, kNearest);
      gl.Uniform1i(Use(frame, kCopy).uniforms[kTex], 0);
      gl.DrawArrays(kTriangles, 0, 3);
    }
#endif
    return frame.stats;
  }

  void EndFrame(const GlesFrameTarget& target) {
    gl.Disable(kScissorTest);
    gl.Disable(kBlend);
    gl.BindFramebuffer(kFramebuffer, target.framebuffer);
    gl.Viewport(0, 0, target.width, target.height);
    gl.BindVertexArray(0);
    gl.BindBuffer(kArrayBuffer, 0);
    gl.UseProgram(0);
    for (GlEnum unit = kTexture0 + 4; unit > kTexture0;) {
      gl.ActiveTexture(--unit);
      gl.BindTexture(kTexture2D, 0);
    }
  }
};

GlesRenderer::GlesRenderer() = default;

GlesRenderer::~GlesRenderer() = default;

RenderStatus GlesRenderer::Init(const GlApi& api, const GlesConfig& config) {
  Shutdown();
  if (!api.Complete() ||
      (config.profile != GlProfile::kGles300 && config.profile != GlProfile::kGl330Core) ||
      (config.profile == GlProfile::kGl330Core && api.PolygonMode == nullptr) ||
      config.max_blur_levels == 0) {
    std::snprintf(error_, sizeof(error_), "Incomplete GL API or invalid GLES configuration");
    return RenderStatus::kInvalidConfig;
  }
  auto state = std::make_unique<State>(api, config);
  if (!state->Init(error_, sizeof(error_))) {
    return RenderStatus::kInvalidConfig;
  }
  state_ = std::move(state);
  return RenderStatus::kOk;
}

void GlesRenderer::Shutdown() {
  state_.reset();
  error_[0] = '\0';
}

bool GlesRenderer::Initialized() const { return state_ != nullptr; }

void GlesRenderer::InvalidateTextureCache() {
  if (state_ != nullptr) {
    state_->Invalidate();
  }
}

GlesFrameStats GlesRenderer::RenderDisplayList(const DisplayList& list,
                                               const GlesFrameTarget& target) {
  error_[0] = '\0';
  if (!Initialized() || target.width <= 0 || target.height <= 0) {
    std::snprintf(error_, sizeof(error_), "GLES is uninitialized or the target size is invalid");
    return {.status = RenderStatus::kInvalidConfig};
  }
  state_->StartFrame();
  auto stats = state_->Render(list, target, error_, sizeof(error_));
  state_->EndFrame(target);
  const GlEnum gl_error = state_->DrainErrors();
  if (gl_error != kNoError && stats.status == RenderStatus::kOk) {
    std::snprintf(error_, sizeof(error_), "GLES frame failed with GL error 0x%x", gl_error);
    stats.status = RenderStatus::kInvalidConfig;
  }
  return stats;
}

const char* GlesRenderer::LastError() const { return error_; }

}
