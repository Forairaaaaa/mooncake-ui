#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "gles_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/font.h"

namespace {

using namespace mcui::backend;
using namespace mcui::render;

#define CHECK(...)                                                           \
  do {                                                                       \
    if (!(__VA_ARGS__)) {                                                    \
      std::fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #__VA_ARGS__); \
      return false;                                                          \
    }                                                                        \
  } while (false)

using Box = std::array<GlInt, 4>;
using Factors = std::array<GlEnum, 4>;

struct DrawCall {
  Box scissor;
  Factors blend;
  bool scissor_enabled;
  bool blend_enabled;
  std::array<GlUint, 4> samplers;
  GlUint attachment;
  std::array<GlUint, 4> textures;
  bool clear_zero_mask;
  std::array<GlFloat, 4> params;
};

struct CopyCall {
  GlUint from;
  GlUint to;
  Box source;
  Box destination;
  GlBitfield mask;
  GlEnum filter;
  bool scissor_enabled;
};

struct Mock {
  GlUint next_id = 1;
  std::set<GlUint> handles;
  std::vector<std::string> preambles;
  std::vector<Box> scissors;
  std::vector<CopyCall> copies;
  std::vector<DrawCall> draws;
  std::map<GlUint, GlUint> attachments;
  std::string sources;
  Factors blend{};
  bool scissor_enabled = false;
  bool blend_enabled = false;
  bool clear_zero_mask = false;
  std::array<GlFloat, 4> params{};
  std::array<GlUint, 4> samplers{};
  GlInt max_texture_size = 4096;
  GlEnum error = kNoError;
  bool fail_image = false;
  bool fail_subimage = false;
  Box scissor{};
  GlUint vao = 0;
  GlUint array_buffer = 0;
  GlUint program = 0;
  bool polygon_fill = false;
  GlUint read_framebuffer = 0;
  GlUint draw_framebuffer = 0;
  unsigned shader_checks = 0;
  unsigned program_checks = 0;
  unsigned fail_compile_at = 0;
  unsigned fail_link_at = 0;
  unsigned clear_calls = 0;
  unsigned readbacks = 0;
  unsigned indexed = 0;
  unsigned uploads = 0;
  std::array<float, 5> mesh_vertex{};
  const void* vertex_data = nullptr;
  GlEnum active_unit = kTexture0;
  std::array<GlUint, 4> bound_textures{};
  std::array<uint8_t, 4> last_pixel{};

  GlUint Make() {
    const GlUint id = next_id++;
    handles.insert(id);
    return id;
  }
};

thread_local Mock* mock = nullptr;

template <typename Signature>
struct Noop;

template <typename... Args>
struct Noop<void (*)(Args...)> {
  static void Run(Args...) {}
};

GlUint NewShader(GlEnum) { return mock->Make(); }
GlUint NewProgram() { return mock->Make(); }
void Generate(GlSizei count, GlUint* handles) {
  for (int i = 0; i < count; ++i) handles[i] = mock->Make();
}
void Remove(GlUint handle) {
  if (mock->handles.erase(handle) != 1) {
    std::fprintf(stderr, "Invalid GLES deletion of %u\n", handle);
    std::abort();
  }
}
void RemoveMany(GlSizei count, const GlUint* handles) {
  for (int i = 0; i < count; ++i) Remove(handles[i]);
}
void ShaderSource(GlUint, GlSizei count, const char* const* parts, const GlInt*) {
  if (count > 0) mock->preambles.emplace_back(parts[0]);
  for (GlSizei i = 1; i < count; ++i) mock->sources += parts[i];
}
void ShaderStatus(GlUint, GlEnum, GlInt* result) {
  *result = ++mock->shader_checks != mock->fail_compile_at;
}
void ProgramStatus(GlUint, GlEnum, GlInt* result) {
  *result = ++mock->program_checks != mock->fail_link_at;
}
void InfoLog(GlUint, GlSizei size, GlSizei*, char* message) {
  std::snprintf(message, size, "mock shader/program error");
}
GlInt UniformLocation(GlUint, const char* name) {
  const std::string_view uniform(name);
  if (uniform == "u_clear_zero_mask") return 1;
  if (uniform == "u_params") return 2;
  return -1;
}
void Uniform1i(GlInt location, GlInt value) {
  if (location == 1) mock->clear_zero_mask = value != 0;
}
void Uniform4f(GlInt location, GlFloat x, GlFloat y, GlFloat z, GlFloat w) {
  if (location == 2) mock->params = {x, y, z, w};
}
void GetIntegerv(GlEnum name, GlInt* value) {
  *value = name == kMaxTextureSize ? mock->max_texture_size : 0;
}
GlEnum GetError() {
  const auto error = mock->error;
  mock->error = kNoError;
  return error;
}
void Enable(GlEnum cap) {
  if (cap == kScissorTest) mock->scissor_enabled = true;
  if (cap == kBlend) mock->blend_enabled = true;
}
void Disable(GlEnum cap) {
  if (cap == kScissorTest) mock->scissor_enabled = false;
  if (cap == kBlend) mock->blend_enabled = false;
}
void BlendFactors(GlEnum src_rgb, GlEnum dst_rgb, GlEnum src_alpha, GlEnum dst_alpha) {
  mock->blend = {src_rgb, dst_rgb, src_alpha, dst_alpha};
}
void BindVertexArray(GlUint vao) { mock->vao = vao; }
void UseProgram(GlUint program) { mock->program = program; }
void BindBuffer(GlEnum target, GlUint buffer) {
  if (target == kArrayBuffer) mock->array_buffer = buffer;
}
void PolygonMode(GlEnum face, GlEnum mode) {
  mock->polygon_fill = face == kFrontAndBack && mode == kPolygonFill;
}
void BindSampler(GlUint unit, GlUint sampler) { mock->samplers[unit] = sampler; }
void AttachTexture(GlEnum, GlEnum, GlEnum, GlUint texture, GlInt) {
  mock->attachments[mock->draw_framebuffer] = texture;
}
GlEnum FramebufferStatus(GlEnum) { return kFramebufferComplete; }
void ScissorBox(GlInt x, GlInt y, GlSizei width, GlSizei height) {
  mock->scissor = {x, y, width, height};
}
void RecordDraw() {
  mock->scissors.push_back(mock->scissor);
  mock->draws.push_back({mock->scissor, mock->blend, mock->scissor_enabled, mock->blend_enabled,
                         mock->samplers, mock->attachments[mock->draw_framebuffer],
                         mock->bound_textures, mock->clear_zero_mask, mock->params});
}
void DrawArrays(GlEnum, GlInt, GlSizei) { RecordDraw(); }
void BufferData(GlEnum target, GlSizeiPtr, const void* data, GlEnum) {
  if (target == kArrayBuffer) mock->vertex_data = data;
}
void DrawElements(GlEnum, GlSizei, GlEnum, const void*) {
  std::memcpy(mock->mesh_vertex.data(), mock->vertex_data, sizeof(mock->mesh_vertex));
  ++mock->indexed;
  RecordDraw();
}
void ReadPixels(GlInt, GlInt, GlSizei, GlSizei, GlEnum, GlEnum, void*) { ++mock->readbacks; }
void Clear(GlBitfield) { ++mock->clear_calls; }
void ActiveTexture(GlEnum unit) { mock->active_unit = unit; }
void BindTexture(GlEnum, GlUint name) {
  mock->bound_textures[mock->active_unit - kTexture0] = name;
}
void RecordUpload(const void* pixels) {
  if (pixels != nullptr) {
    ++mock->uploads;
    std::memcpy(mock->last_pixel.data(), pixels, mock->last_pixel.size());
  }
}
void TexImage(GlEnum, GlInt, GlInt, GlSizei, GlSizei, GlInt, GlEnum, GlEnum, const void* pixels) {
  RecordUpload(pixels);
  if (mock->fail_image) {
    mock->error = 0x0505;
    mock->fail_image = false;
  }
}
void TexSubImage(GlEnum, GlInt, GlInt, GlInt, GlSizei, GlSizei, GlEnum, GlEnum,
                 const void* pixels) {
  RecordUpload(pixels);
  if (mock->fail_subimage) {
    mock->error = 0x0502;
    mock->fail_subimage = false;
  }
}
void BindFramebuffer(GlEnum target, GlUint framebuffer) {
  if (target != kDrawFramebuffer) mock->read_framebuffer = framebuffer;
  if (target != kReadFramebuffer) mock->draw_framebuffer = framebuffer;
}
void BlitFramebuffer(GlInt sx0, GlInt sy0, GlInt sx1, GlInt sy1, GlInt dx0, GlInt dy0, GlInt dx1,
                     GlInt dy1, GlBitfield mask, GlEnum filter) {
  mock->copies.push_back({mock->read_framebuffer,
                          mock->draw_framebuffer,
                          {sx0, sy0, sx1, sy1},
                          {dx0, dy0, dx1, dy1},
                          mask,
                          filter,
                          mock->scissor_enabled});
}

struct Loader {
  std::string_view missing;
};

void* Load(const char* name, void* context) {
  const std::string_view symbol(name);
  if (context != nullptr && symbol == static_cast<Loader*>(context)->missing) {
    return nullptr;
  }
#define MOCK_PROC(member, implementation) \
  if (symbol == "gl" #member) return reinterpret_cast<void*>(&implementation)
#define MOCK_NOOP(member) MOCK_PROC(member, Noop<decltype(GlApi::member)>::Run)
  MOCK_PROC(CreateShader, NewShader);
  MOCK_PROC(ShaderSource, ShaderSource);
  MOCK_NOOP(CompileShader);
  MOCK_PROC(GetShaderiv, ShaderStatus);
  MOCK_PROC(GetShaderInfoLog, InfoLog);
  MOCK_PROC(DeleteShader, Remove);
  MOCK_PROC(CreateProgram, NewProgram);
  MOCK_NOOP(AttachShader);
  MOCK_NOOP(LinkProgram);
  MOCK_PROC(GetProgramiv, ProgramStatus);
  MOCK_PROC(GetProgramInfoLog, InfoLog);
  MOCK_PROC(DeleteProgram, Remove);
  MOCK_PROC(UseProgram, UseProgram);
  MOCK_PROC(GetUniformLocation, UniformLocation);
  MOCK_PROC(Uniform1i, Uniform1i);
  MOCK_NOOP(Uniform1f);
  MOCK_NOOP(Uniform2f);
  MOCK_PROC(Uniform4f, Uniform4f);
  MOCK_PROC(GenVertexArrays, Generate);
  MOCK_PROC(DeleteVertexArrays, RemoveMany);
  MOCK_PROC(BindVertexArray, BindVertexArray);
  MOCK_PROC(GenBuffers, Generate);
  MOCK_PROC(DeleteBuffers, RemoveMany);
  MOCK_PROC(BindBuffer, BindBuffer);
  MOCK_PROC(BufferData, BufferData);
  MOCK_NOOP(EnableVertexAttribArray);
  MOCK_NOOP(VertexAttribPointer);
  MOCK_PROC(DrawArrays, DrawArrays);
  MOCK_PROC(DrawElements, DrawElements);
  MOCK_PROC(GenTextures, Generate);
  MOCK_PROC(DeleteTextures, RemoveMany);
  MOCK_PROC(ActiveTexture, ActiveTexture);
  MOCK_PROC(BindTexture, BindTexture);
  MOCK_PROC(BindSampler, BindSampler);
  MOCK_NOOP(TexParameteri);
  MOCK_PROC(TexImage2D, TexImage);
  MOCK_PROC(TexSubImage2D, TexSubImage);
  MOCK_NOOP(PixelStorei);
  MOCK_PROC(GenFramebuffers, Generate);
  MOCK_PROC(DeleteFramebuffers, RemoveMany);
  MOCK_PROC(BindFramebuffer, BindFramebuffer);
  MOCK_PROC(FramebufferTexture2D, AttachTexture);
  MOCK_PROC(CheckFramebufferStatus, FramebufferStatus);
  MOCK_PROC(BlitFramebuffer, BlitFramebuffer);
  MOCK_PROC(GetIntegerv, GetIntegerv);
  MOCK_PROC(GetError, GetError);
  MOCK_NOOP(Viewport);
  MOCK_PROC(Scissor, ScissorBox);
  MOCK_PROC(Enable, Enable);
  MOCK_PROC(Disable, Disable);
  MOCK_PROC(BlendFuncSeparate, BlendFactors);
  MOCK_NOOP(BlendEquationSeparate);
  MOCK_NOOP(ClearColor);
  MOCK_PROC(Clear, Clear);
  MOCK_NOOP(ColorMask);
  MOCK_PROC(ReadPixels, ReadPixels);
  MOCK_PROC(PolygonMode, PolygonMode);
#undef MOCK_NOOP
#undef MOCK_PROC
  return nullptr;
}

bool LoaderProfilesAndCleanup() {
  Mock gl;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  CHECK(api.Complete() && api.ReadPixels != nullptr);
  GlesRenderer renderer;
  for (auto symbol : {"glBlitFramebuffer", "glBindSampler", "glGetIntegerv", "glGetError"}) {
    Loader missing{.missing = symbol};
    CHECK(!LoadGlApi(Load, &missing, api));
    CHECK(!api.Complete() && api.CreateShader == nullptr);
    CHECK(renderer.Init(api) == RenderStatus::kInvalidConfig);
    CHECK(!renderer.Initialized() && gl.handles.empty());
  }

  Loader missing{.missing = "glReadPixels"};
  CHECK(LoadGlApi(Load, &missing, api));
  CHECK(api.ReadPixels == nullptr);
  for (const auto profile : {GlProfile::kGles300, GlProfile::kGl330Core}) {
    gl.preambles.clear();
    CHECK(renderer.Init(api, {.profile = profile}) == RenderStatus::kOk);
    CHECK(renderer.Initialized() && !gl.handles.empty() && gl.preambles.size() >= 2);
    for (const auto& source : gl.preambles) {
      if (profile == GlProfile::kGles300) {
        CHECK(source.starts_with("#version 300 es\nprecision highp float;"));
      } else {
        CHECK(source == "#version 330 core\n");
      }
    }
    renderer.Shutdown();
    CHECK(!renderer.Initialized() && gl.handles.empty());
  }

  gl.fail_compile_at = gl.shader_checks + 4;
  CHECK(renderer.Init(api) == RenderStatus::kInvalidConfig);
  CHECK(std::string_view(renderer.LastError()).find("mock shader") != std::string_view::npos);
  CHECK(gl.handles.empty());
  gl.fail_link_at = gl.program_checks + 3;
  CHECK(renderer.Init(api) == RenderStatus::kInvalidConfig);
  CHECK(gl.handles.empty());
  CHECK(renderer.Init(api) == RenderStatus::kOk);
  renderer.Shutdown();
  CHECK(gl.handles.empty());
  return true;
}

bool ReplaysNativeCommandsInOrder() {
  Mock gl;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  GlesRenderer renderer;
  CHECK(renderer.Init(api) == RenderStatus::kOk);

  constexpr Rect kViewport{0, 0, 64, 32};
  constexpr Color kColor = Color::FromHex(0xf18309);
  const uint16_t pixels[]{0xf800, 0x07e0, 0x001f, 0xffff};
  const auto source = SurfaceView::FromRgb565(pixels, 2, 2, 2);
  StaticDisplayList<16> list;
  Canvas canvas(list.List(), kViewport);
  CHECK(canvas.FillRect(1, {2, 2, 10, 8}, kColor));
  CHECK(canvas.RoundRect(2, {3, 4, 16, 12}, 3, kColor, 2, kColor));
  CHECK(canvas.Line(3, {1, 1}, {16, 16}, 2, kColor));
  CHECK(canvas.Arc(4, {16, 16}, 6, 2, 0, 3000, kColor));
  CHECK(canvas.Blit(5, {11, 1}, pixels, 2, 2, 2));
  CHECK(canvas.BlitSurface(6, source, {10, 12}));

  auto* cmds = list.List().MutableData();
  cmds[0].z_layer = 255;
  cmds[1].z_layer = 128;
  cmds[1].clip = {5, 6, 10, 9};
  cmds[2].z_layer = 128;
  cmds[3].z_layer = 1;

  gl.samplers = {77, 89, 91};
  const auto stats = renderer.RenderDisplayList(list.List(), {.width = 64, .height = 32});
  CHECK(stats.status == RenderStatus::kOk && stats.commands_processed == 6);
  CHECK(stats.native_draw_calls == 6 && stats.fallback_draw_calls == 0 && gl.readbacks == 0);
  CHECK(stats.texture_uploads == 1 && stats.texture_cache_hits == 1);
  CHECK(gl.last_pixel == std::array<uint8_t, 4>{255, 0, 0, 255});
  CHECK(gl.scissors[0] == Box{11, 29, 2, 2});
  CHECK(gl.scissors[1] == Box{10, 18, 2, 2});
  CHECK(gl.scissors[3] == Box{5, 17, 10, 9});
  CHECK(gl.scissors[4][0] == cmds[2].bounds.x);
  CHECK(gl.scissors[5] == Box{2, 22, 10, 8});
  for (const auto& draw : gl.draws) {
    CHECK(draw.samplers == std::array<GlUint, 4>{} && draw.scissor_enabled);
    CHECK(draw.blend_enabled &&
          draw.blend == Factors{kOne, kOneMinusSrcAlpha, kOne, kOneMinusSrcAlpha});
  }
  renderer.Shutdown();
  CHECK(gl.handles.empty());
  return true;
}

bool TextureLruAndVersion() {
  Mock gl;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  GlesRenderer renderer;
  CHECK(renderer.Init(api, {.max_cached_textures = 2}) == RenderStatus::kOk);

  uint32_t first{0x80402010};
  uint16_t second{0x07e0};
  uint16_t third{0x001f};
  auto blit = [&](const auto& surface, uint32_t version = 0) {
    StaticDisplayList<1> list;
    Canvas canvas(list.List(), {0, 0, 8, 8});
    if (!canvas.BlitSurface(1, surface, {1, 1}, version)) {
      return GlesFrameStats{.status = RenderStatus::kInvalidConfig};
    }
    return renderer.RenderDisplayList(list.List(), {.width = 8, .height = 8});
  };
  const auto a = SurfaceView::FromArgb8888(&first, 1, 1, 1);
  const auto b = SurfaceView::FromRgb565(&second, 1, 1, 1);
  const auto c = SurfaceView::FromRgb565(&third, 1, 1, 1);
  const auto cold = blit(a);
  CHECK(cold.status == RenderStatus::kOk && cold.texture_uploads == 1);
  CHECK(gl.last_pixel == std::array<uint8_t, 4>{0x40, 0x20, 0x10, 0x80});
  CHECK(blit(b).texture_uploads == 1);
  const auto hits = blit(a);
  CHECK(hits.texture_uploads == 0 && hits.texture_cache_hits == 1);
  const auto capacity = gl.handles.size();
  CHECK(blit(c).texture_uploads == 1 && gl.handles.size() == capacity);
  CHECK(blit(a).texture_cache_hits == 1);
  CHECK(blit(b).texture_uploads == 1);

  first = 0x60302010;
  CHECK(blit(a, 1).texture_uploads == 1);
  CHECK(gl.last_pixel == std::array<uint8_t, 4>{0x30, 0x20, 0x10, 0x60});
  CHECK(blit(a, 1).texture_cache_hits == 1);
  renderer.InvalidateTextureCache();
  CHECK(blit(a, 1).texture_uploads == 1);
  renderer.Shutdown();
  CHECK(gl.handles.empty() && gl.readbacks == 0);
  return true;
}

bool UnversionedCanvasBlitDetectsChangedTexels() {
  Mock gl;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  GlesRenderer renderer;
  CHECK(renderer.Init(api) == RenderStatus::kOk);

  uint16_t pixels[] = {0xf800, 0, 0x07e0, 0};
  StaticDisplayList<1> list;
  Canvas canvas(list.List(), {0, 0, 8, 8});
  CHECK(canvas.Blit(1, {0, 0}, pixels, 1, 2, 2));
  const auto render = [&] { return renderer.RenderDisplayList(list.List(),
                                                              {.width = 8, .height = 8}); };
  CHECK(render().texture_uploads == 1);
  pixels[1] = 0xffff;
  const auto unchanged = render();
  CHECK(unchanged.texture_uploads == 0 && unchanged.texture_cache_hits == 1);
  pixels[0] = 0x001f;
  const auto changed = render();
  CHECK(changed.status == RenderStatus::kOk && changed.texture_uploads == 1 &&
        changed.texture_cache_hits == 0);
  CHECK(gl.last_pixel == std::array<uint8_t, 4>{0, 0, 255, 255});
  CHECK(render().texture_cache_hits == 1);
  return true;
}

bool BitmapFallbackDetectsSameAddressFontReplacement() {
  Mock gl;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  GlesRenderer renderer;
  CHECK(renderer.Init(api) == RenderStatus::kOk);

  const Glyph glyph{.codepoint = 'A', .width = 2, .height = 1, .x_advance = 2};
  uint8_t bitmap = 0xf0;
  BitmapFont font{.line_height = 1, .glyphs = &glyph, .glyph_count = 1,
                  .bitmap_data = &bitmap, .bitmap_size = 1};
  StaticDisplayList<1> list;
  Canvas canvas(list.List(), {0, 0, 4, 4});
  const auto record = [&] {
    list.List().Clear();
    return canvas.Text(1, {0, 0}, "A", font, Color::FromHex(0xffffff));
  };
  const auto render = [&] { return renderer.RenderDisplayList(list.List(),
                                                              {.width = 4, .height = 4}); };
  CHECK(record());
  CHECK(render().texture_uploads == 1 && gl.last_pixel[3] == 255);
  CHECK(render().texture_cache_hits == 1);

  font = {.line_height = 1, .glyphs = &glyph, .glyph_count = 1,
          .bitmap_data = &bitmap, .bitmap_size = 1};
  bitmap = 0x0f;
  CHECK(record());
  const auto changed = render();
  CHECK(changed.status == RenderStatus::kOk && changed.texture_uploads == 1 &&
        changed.texture_cache_hits == 0 && gl.last_pixel[3] == 0);
  CHECK(render().texture_cache_hits == 1);
  return true;
}

bool RejectsInvalidCommandMaskAndCleansFrameBindings() {
  Mock gl;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  GlesRenderer renderer;
  constexpr GlesFrameTarget kTarget{.framebuffer = 970, .width = 8, .height = 8};
  const auto clean = [&] {
    return gl.draw_framebuffer == kTarget.framebuffer &&
           gl.read_framebuffer == kTarget.framebuffer && gl.vao == 0 &&
           gl.array_buffer == 0 && gl.program == 0 &&
           gl.active_unit == kTexture0 && gl.bound_textures == std::array<GlUint, 4>{} &&
           !gl.blend_enabled && !gl.scissor_enabled;
  };
  StaticDisplayList<1> list;
  Canvas canvas(list.List(), {0, 0, 8, 8});
  CHECK(canvas.FillRect(1, {0, 0, 8, 8}, Color::FromHex(0xffffff)));
  const AlphaMaskDesc invalid;
  list.List().MutableData()[0].alpha_mask = &invalid;

  for (const auto profile : {GlProfile::kGles300, GlProfile::kGl330Core}) {
    CHECK(renderer.Init(api, {.profile = profile}) == RenderStatus::kOk);
    gl.fail_image = true;
    gl.blend_enabled = gl.scissor_enabled = true;
    gl.program = 555;
    gl.active_unit = kTexture0 + 3;
    CHECK(renderer.RenderDisplayList(list.List(), kTarget).status == RenderStatus::kInvalidConfig);
    CHECK(clean());
    const auto skipped = renderer.RenderDisplayList(list.List(), kTarget);
    CHECK(skipped.status == RenderStatus::kOk && skipped.native_draw_calls == 0 && clean());
    CHECK(gl.polygon_fill == (profile == GlProfile::kGl330Core));
  }
  return true;
}

bool FallbackCacheAndInstanceIsolation() {
  Mock gl;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  GlesRenderer first;
  GlesRenderer second;
  CHECK(first.Init(api) == RenderStatus::kOk);
  CHECK(second.Init(api) == RenderStatus::kOk);

  constexpr GlesFrameTarget kTarget{.width = 32, .height = 12};
  StaticDisplayList<2> list;
  Canvas canvas(list.List(), {0, 0, 32, 12});
  CHECK(canvas.Text(1, {0, 0}, "GL", 1, Color::FromHex(0xffffff)));

  const auto initial = first.RenderDisplayList(list.List(), kTarget);
  CHECK(initial.status == RenderStatus::kOk && initial.fallback_draw_calls == 1 &&
        initial.texture_uploads == 1);
  const auto hit = first.RenderDisplayList(list.List(), kTarget);
  CHECK(hit.fallback_draw_calls == 1 && hit.texture_uploads == 0 && hit.texture_cache_hits == 1);

  CHECK(second.RenderDisplayList(list.List(), kTarget).texture_uploads == 1);
  first.Shutdown();
  CHECK(second.RenderDisplayList(list.List(), kTarget).texture_cache_hits == 1);
  list.List().MutableData()[0].payload.text.text[0] = 'O';
  CHECK(second.RenderDisplayList(list.List(), kTarget).texture_uploads == 1);
  second.Shutdown();
  CHECK(gl.handles.empty() && gl.readbacks == 0);
  return true;
}

bool UploadFailuresInvalidateCache() {
  Mock gl;
  gl.max_texture_size = 16;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  GlesRenderer renderer;
  CHECK(renderer.Init(api) == RenderStatus::kOk);
  constexpr GlesFrameTarget kTarget{.width = 32, .height = 32};
  CHECK(renderer.RenderDisplayList({}, kTarget).status == RenderStatus::kOk);
  const auto baseline = gl.handles.size();
  std::array<uint16_t, 17> pixels{};
  auto draw = [&](int16_t width, uint32_t version) {
    StaticDisplayList<1> list;
    Canvas canvas(list.List(), {0, 0, 32, 32});
    canvas.BlitSurface(1, SurfaceView::FromRgb565(pixels.data(), width, 1, width), {0, 0}, version);
    return renderer.RenderDisplayList(list.List(), kTarget);
  };
  const auto upload_count = gl.uploads;
  CHECK(draw(17, 0).status == RenderStatus::kInvalidConfig);
  CHECK(gl.uploads == upload_count && gl.handles.size() == baseline);
  gl.fail_image = true;
  auto failed = draw(1, 0);
  CHECK(failed.status == RenderStatus::kInvalidConfig && failed.texture_uploads == 0);
  CHECK(gl.handles.size() == baseline);
  CHECK(draw(1, 0).texture_uploads == 1);
  gl.fail_subimage = true;
  failed = draw(1, 1);
  CHECK(failed.status == RenderStatus::kInvalidConfig && failed.texture_uploads == 0);
  CHECK(gl.handles.size() == baseline);
  auto retry = draw(1, 1);
  CHECK(retry.status == RenderStatus::kOk && retry.texture_uploads == 1 &&
        retry.texture_cache_hits == 0);
  CHECK(draw(1, 1).texture_cache_hits == 1);
  renderer.Shutdown();
  CHECK(gl.handles.empty());
  return true;
}

bool PackedMasksUseContentIdentity() {
  Mock gl;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  GlesRenderer renderer;
  CHECK(renderer.Init(api) == RenderStatus::kOk);
  constexpr GlesFrameTarget kTarget{.width = 8, .height = 8};
  for (uint8_t bpp : {1, 4, 8}) {
    uint8_t data[]{0xff, 0, 0, 0};
    StaticDisplayList<1> list;
    Canvas canvas(list.List(), {0, 0, 8, 8});
    CHECK(canvas.AlphaMask(1, {0, 0}, data, 1, 2, 2, bpp, Color::FromHex(0xffffff)));
    const auto first = renderer.RenderDisplayList(list.List(), kTarget);
    CHECK(first.status == RenderStatus::kOk && first.texture_uploads == 1 &&
          gl.last_pixel[3] == 255);
    data[0] = 0;
    data[2] = 0xff;
    const auto second = renderer.RenderDisplayList(list.List(), kTarget);
    CHECK(second.status == RenderStatus::kOk && second.texture_uploads == 1 &&
          second.texture_cache_hits == 0 && gl.last_pixel[3] == 0);
    data[1] = 0xff;
    data[3] = 0xff;
    data[0] = static_cast<uint8_t>((1u << (8 - bpp)) - 1);
    CHECK(renderer.RenderDisplayList(list.List(), kTarget).texture_cache_hits == 1);
  }
  renderer.Shutdown();
  CHECK(gl.handles.empty());
  return true;
}

bool ShapesClearZeroMaskBeforeSdfAndDrawZeroRadiusArc() {
  Mock gl;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  GlesRenderer renderer;
  CHECK(renderer.Init(api) == RenderStatus::kOk);
  const auto zero_mask = gl.sources.find("if (u_clear_zero_mask && mask == 0.0)");
  CHECK(zero_mask != std::string::npos);
  CHECK(gl.sources.find("frag_color = vec4(0.0);", zero_mask) <
        gl.sources.find("if (outer <= 0.0) discard;", zero_mask));
  const uint8_t pixel = 0;
  const AlphaMaskDesc mask{SurfaceView::FromAlpha8(&pixel, 1, 1, 1), {9, 8}};
  StaticDisplayList<5> list;
  Canvas canvas(list.List(), {0, 0, 24, 24});
  constexpr Color kWhite = Color::FromHex(0xffffff);
  CHECK(canvas.Arc(1, {12, 12}, 0, 4, 0, 3600, kWhite));
  CHECK(canvas.RoundRect(2, {3, 5, 15, 15}, 6, kWhite));
  auto* cmds = list.List().MutableData();
  cmds[1].alpha_mask = &mask;
  cmds[1].blend_mode = BlendMode::kSrc;
#if MCUI_RENDER_EFFECTS
  for (const auto mode : {BlendMode::kDstIn, BlendMode::kSrcIn}) {
    auto copy = cmds[1];
    copy.id = static_cast<uint32_t>(list.List().Count() + 1);
    copy.blend_mode = mode;
    CHECK(list.List().Push(copy));
  }
#endif
  const auto stats = renderer.RenderDisplayList(list.List(), {.width = 24, .height = 24});
  CHECK(stats.status == RenderStatus::kOk && stats.native_draw_calls == list.List().Count());
  CHECK(gl.draws[0].params[0] == 0.0f && gl.draws[0].params[1] == 2.0f &&
        gl.draws[0].params[3] > 6.28f && !gl.draws[0].clear_zero_mask);
  CHECK(gl.draws[1].clear_zero_mask && !gl.draws[1].blend_enabled);
#if MCUI_RENDER_EFFECTS
  CHECK(gl.draws[2].clear_zero_mask && gl.draws[2].blend_enabled &&
        gl.draws[2].blend == Factors{kZero, kSrcAlpha, kZero, kSrcAlpha});
  CHECK(gl.draws[3].clear_zero_mask && gl.draws[3].blend_enabled &&
        gl.draws[3].blend == Factors{kDstAlpha, kZero, kDstAlpha, kZero});
#endif
  renderer.Shutdown();
  CHECK(gl.handles.empty());
  return true;
}

#if MCUI_RENDER_VECTOR
bool RejectsInvalidPathOrPaintBeforeHashing() {
  Mock gl;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  GlesRenderer renderer;
  CHECK(renderer.Init(api) == RenderStatus::kOk);
  constexpr Rect kViewport{0, 0, 24, 24};
  const PathVerb verb = PathVerb::kMoveTo;
  const PointF point{1, 1};
  for (unsigned invalid = 0; invalid < 3; ++invalid) {
    StaticDisplayList<1> list;
    DrawCmd command{.id = 42, .type = CmdType::kFillPath, .bounds = kViewport, .clip = kViewport};
    std::construct_at(&command.payload.vector_path);
    auto& path = command.payload.vector_path;
    path.path = {invalid == 0 ? nullptr : &verb, invalid == 1 ? nullptr : &point, 1, 1};
    path.paint = invalid == 2 ? Paint::Linear(nullptr) : Paint::Solid(Color::FromHex(0xffffff));
    CHECK(list.List().Push(command));
    CHECK(renderer.RenderDisplayList(list.List(), {.width = 24, .height = 24}).status ==
          RenderStatus::kInvalidConfig);
    CHECK(std::string_view(renderer.LastError()).find("path or paint") != std::string_view::npos);
    CHECK(gl.draws.empty() && gl.clear_calls == 0 && gl.uploads == 0);
  }
  renderer.Shutdown();
  CHECK(gl.handles.empty());
  return true;
}
#endif

#if MCUI_RENDER_EFFECTS
RenderStatus CustomPass(const PixelPassContext&) { return RenderStatus::kOk; }

bool MultiplySamplesTheCurrentScene() {
  Mock gl;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  GlesRenderer renderer;
  CHECK(renderer.Init(api) == RenderStatus::kOk);
  CHECK(gl.sources.find("src.rgb * (1.0 - dst.a)") != std::string::npos);
  CHECK(gl.sources.find("src.a + dst.a - src.a * dst.a") != std::string::npos);

  StaticDisplayList<2> list;
  constexpr Rect kViewport{0, 0, 8, 8};
  constexpr auto kRed = Color::FromHex(0xff0000);
  Canvas canvas(list.List(), kViewport);
  CHECK(canvas.FillRect(1, kViewport, kRed));
  CHECK(canvas.FillRect(2, kViewport, kRed));
  list.List().MutableData()[1].blend_mode = BlendMode::kMultiply;
  constexpr GlesFrameTarget kTarget{.framebuffer = 987, .width = 8, .height = 8};
  const auto stats = renderer.RenderDisplayList(list.List(), kTarget);
  CHECK(stats.status == RenderStatus::kOk && stats.native_draw_calls == 2);
  CHECK(gl.draws.size() == 3 && gl.copies.size() == 1 && gl.readbacks == 0);
  CHECK(gl.copies[0].from != kTarget.framebuffer && gl.copies[0].from != gl.copies[0].to);
  CHECK(!gl.draws[1].blend_enabled && gl.draws[1].attachment == gl.draws[0].attachment);
  CHECK(gl.draws[1].textures[3] == gl.attachments[gl.copies[0].to]);
  CHECK(gl.draws[1].textures[3] != gl.draws[1].attachment);
  CHECK(gl.draw_framebuffer == kTarget.framebuffer);
  return true;
}

bool BackdropCompositesPremultipliedRgbaOnSeparateAttachment() {
  Mock gl;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  GlesRenderer renderer;
  CHECK(renderer.Init(api) == RenderStatus::kOk);
  CHECK(gl.sources.find("vec4 original = texture(u_scene_tex, uv)") != std::string::npos);
  CHECK(gl.sources.find("vec4 filtered = quantize_rgba(texture(u_blur_tex, uv))") !=
        std::string::npos);
  CHECK(gl.sources.find("mix(straight_rgba(original), straight_rgba(filtered), weight)") !=
        std::string::npos);
  CHECK(gl.sources.find("frag_color = premultiply(quantize_rgba(straight))") != std::string::npos);

  constexpr Rect kViewport{0, 0, 12, 12};
  StaticDisplayList<3> list;
  Canvas canvas(list.List(), kViewport);
  CHECK(canvas.BackdropBlur(1, {1, 1, 10, 10}, {.corner_radius = 3}));
  CHECK(canvas.BackdropBlur(2, {2, 2, 8, 8},
                            {.corner_radius = 3, .tint = Color::FromHex(0xff0000, 128)}));
  const auto stats = renderer.RenderDisplayList(
      list.List(), {.width = 12, .height = 12, .clear_color = Color::FromHex(0, 0)});
  CHECK(stats.status == RenderStatus::kOk && stats.native_draw_calls == 2 &&
        stats.gpu_blur_passes == 0 && gl.copies.size() == 2 && gl.draws.size() == 3);
  for (std::size_t i = 0; i < 2; ++i) {
    const auto& draw = gl.draws[i];
    CHECK(!draw.blend_enabled && draw.scissor_enabled && draw.params[0] == 3.0f);
    CHECK(draw.attachment != draw.textures[0] && draw.textures[0] == draw.textures[2]);
  }
  CHECK(gl.draws[0].attachment == gl.draws[1].textures[0]);
  CHECK(gl.draws[1].attachment == gl.draws.back().textures[0]);
  CHECK(gl.readbacks == 0);
  renderer.Shutdown();
  CHECK(gl.handles.empty());
  return true;
}

bool BlurCopiesTargetAndRejectsCustomPassUpfront() {
  Mock gl;
  mock = &gl;
  GlApi api;
  CHECK(LoadGlApi(Load, nullptr, api));
  GlesRenderer renderer;
  CHECK(renderer.Init(api) == RenderStatus::kOk);

  constexpr Rect kViewport{0, 0, 48, 32};
  constexpr auto kWhite = Color::FromHex(0xffffff);
  constexpr GlesFrameTarget kTarget{.framebuffer = 991, .width = 48, .height = 32, .clear = false};
  const uint16_t pixels[]{0xffff, 0};
  const std::array<MeshVertex, 3> vertices{
      {{2, 2, 0.5f, 1, 0}, {20, 2, 1.5f, 1, 0}, {19, 20, 1.0f, 0, 1}}};
  const std::array<uint16_t, 3> indices{0, 1, 2};
  StaticDisplayList<5> list;
  Canvas canvas(list.List(), kViewport);
  CHECK(canvas.FillRect(1, kViewport, kWhite));
  CHECK(canvas.BlitMesh(2, SurfaceView::FromRgb565(pixels, 2, 1, 2),
                        {vertices.data(), indices.data(), vertices.size(), indices.size()}));
  CHECK(canvas.BackdropBlur(3, {4, 2, 26, 19}, {.radius = 9, .corner_radius = 4}));

  gl.scissor_enabled = true;
  gl.scissor = {1, 1, 1, 1};
  const auto stats = renderer.RenderDisplayList(list.List(), kTarget);
  CHECK(stats.status == RenderStatus::kOk && stats.native_draw_calls == 3);
  CHECK(stats.gpu_blur_passes >= 2 && gl.indexed == 1 && gl.readbacks == 0);
  CHECK(gl.mesh_vertex == std::array<float, 5>{2, 2, 0.5f / 1.5f, 0.5f, 0});
  CHECK(gl.copies.size() == 2 && gl.copies[0].from == kTarget.framebuffer &&
        gl.copies[0].to != kTarget.framebuffer && gl.copies[1].from == gl.copies[0].to);
  for (const auto& copy : gl.copies) {
    CHECK(!copy.scissor_enabled && copy.source == Box{0, 0, 48, 32});
    CHECK(copy.destination == copy.source && copy.mask == kColorBufferBit &&
          copy.filter == kNearest);
  }
  const auto& composite = gl.draws[gl.draws.size() - 2];
  CHECK(!composite.blend_enabled && composite.scissor_enabled);
  CHECK(composite.scissor == Box{4, 11, 26, 19});
  CHECK(composite.attachment != composite.textures[0] &&
        composite.attachment != composite.textures[2]);
  CHECK(composite.textures[0] != composite.textures[2]);
  CHECK(gl.draw_framebuffer == kTarget.framebuffer && gl.clear_calls == 0);
  CHECK(gl.scissors.size() == stats.native_draw_calls + stats.gpu_blur_passes + 1);

  const auto draw_calls = gl.scissors.size();
  const auto uploads = gl.uploads;
  CHECK(canvas.CustomPixelPass(4, {2, 2, 4, 4}, CustomPass, nullptr, 2));
  auto cleared = kTarget;
  cleared.clear = true;
  const auto rejected = renderer.RenderDisplayList(list.List(), cleared);
  CHECK(rejected.status == RenderStatus::kInvalidConfig && rejected.native_draw_calls == 0);
  CHECK(std::string_view(renderer.LastError()).find("kCustomPass") != std::string_view::npos);
  CHECK(gl.scissors.size() == draw_calls && gl.clear_calls == 0 && gl.copies.size() == 2);
  CHECK(gl.uploads == uploads && gl.readbacks == 0);
  renderer.Shutdown();
  CHECK(gl.handles.empty());
  return true;
}
#endif

}

bool RunTests() {
  return LoaderProfilesAndCleanup() && ReplaysNativeCommandsInOrder() && TextureLruAndVersion() &&
         UnversionedCanvasBlitDetectsChangedTexels() &&
         BitmapFallbackDetectsSameAddressFontReplacement() &&
         RejectsInvalidCommandMaskAndCleansFrameBindings() &&
         FallbackCacheAndInstanceIsolation() && UploadFailuresInvalidateCache() &&
         PackedMasksUseContentIdentity() && ShapesClearZeroMaskBeforeSdfAndDrawZeroRadiusArc()
#if MCUI_RENDER_VECTOR
         && RejectsInvalidPathOrPaintBeforeHashing()
#endif
#if MCUI_RENDER_EFFECTS
         && MultiplySamplesTheCurrentScene() &&
         BackdropCompositesPremultipliedRgbaOnSeparateAttachment() &&
         BlurCopiesTargetAndRejectsCustomPassUpfront()
#endif
      ;
}
