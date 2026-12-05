#pragma once

#include <cstddef>
#include <cstdint>

namespace mcui::backend {

using GlEnum = uint32_t;
using GlUint = uint32_t;
using GlInt = int32_t;
using GlSizei = int32_t;
using GlFloat = float;
using GlBoolean = uint8_t;
using GlBitfield = uint32_t;
using GlSizeiPtr = std::ptrdiff_t;
using GlIntPtr = std::ptrdiff_t;
inline constexpr GlEnum kNoError = 0;
inline constexpr GlEnum kZero = 0;
inline constexpr GlEnum kMaxTextureSize = 0x0D33;
inline constexpr GlEnum kOne = 1;
inline constexpr GlEnum kTriangles = 0x0004;
inline constexpr GlEnum kTriangleStrip = 0x0005;
inline constexpr GlEnum kSrcAlpha = 0x0302;
inline constexpr GlEnum kOneMinusSrcAlpha = 0x0303;
inline constexpr GlEnum kDstAlpha = 0x0304;
inline constexpr GlEnum kDstColor = 0x0306;
inline constexpr GlEnum kOneMinusSrcColor = 0x0301;
inline constexpr GlEnum kFloat = 0x1406;
inline constexpr GlEnum kUnsignedByte = 0x1401;
inline constexpr GlEnum kUnsignedShort = 0x1403;
inline constexpr GlEnum kRgba = 0x1908;
inline constexpr GlEnum kRgba8 = 0x8058;
inline constexpr GlEnum kVertexShader = 0x8B31;
inline constexpr GlEnum kFragmentShader = 0x8B30;
inline constexpr GlEnum kCompileStatus = 0x8B81;
inline constexpr GlEnum kLinkStatus = 0x8B82;
inline constexpr GlEnum kArrayBuffer = 0x8892;
inline constexpr GlEnum kElementArrayBuffer = 0x8893;
inline constexpr GlEnum kStreamDraw = 0x88E0;
inline constexpr GlEnum kTexture2D = 0x0DE1;
inline constexpr GlEnum kTexture0 = 0x84C0;
inline constexpr GlEnum kTextureMinFilter = 0x2801;
inline constexpr GlEnum kTextureMagFilter = 0x2800;
inline constexpr GlEnum kTextureWrapS = 0x2802;
inline constexpr GlEnum kTextureWrapT = 0x2803;
inline constexpr GlEnum kNearest = 0x2600;
inline constexpr GlEnum kLinear = 0x2601;
inline constexpr GlEnum kClampToEdge = 0x812F;
inline constexpr GlEnum kFramebuffer = 0x8D40;
inline constexpr GlEnum kReadFramebuffer = 0x8CA8;
inline constexpr GlEnum kDrawFramebuffer = 0x8CA9;
inline constexpr GlEnum kColorAttachment0 = 0x8CE0;
inline constexpr GlEnum kFramebufferComplete = 0x8CD5;
inline constexpr GlBitfield kColorBufferBit = 0x00004000;
inline constexpr GlEnum kScissorTest = 0x0C11;
inline constexpr GlEnum kBlend = 0x0BE2;
inline constexpr GlEnum kDepthTest = 0x0B71;
inline constexpr GlEnum kStencilTest = 0x0B90;
inline constexpr GlEnum kCullFace = 0x0B44;
inline constexpr GlEnum kDither = 0x0BD0;
inline constexpr GlEnum kRasterizerDiscard = 0x8C89;
inline constexpr GlEnum kFramebufferSrgb = 0x8DB9;
inline constexpr GlEnum kColorLogicOp = 0x0BF2;
inline constexpr GlEnum kPrimitiveRestart = 0x8F9D;
inline constexpr GlEnum kSampleAlphaToCoverage = 0x809E;
inline constexpr GlEnum kSampleCoverage = 0x80A0;
inline constexpr GlEnum kSampleMask = 0x8E51;
inline constexpr GlEnum kFrontAndBack = 0x0408;
inline constexpr GlEnum kPolygonFill = 0x1B02;
inline constexpr GlEnum kFuncAdd = 0x8006;
inline constexpr GlEnum kUnpackAlignment = 0x0CF5;
inline constexpr GlEnum kUnpackRowLength = 0x0CF2;
inline constexpr GlEnum kUnpackSkipRows = 0x0CF3;
inline constexpr GlEnum kUnpackSkipPixels = 0x0CF4;
inline constexpr GlEnum kPixelUnpackBuffer = 0x88EC;

enum class GlProfile : uint8_t {
  kGles300 = 0,
  kGl330Core = 1,
};

using GlProcLoader = void* (*)(const char* name, void* user_data);

struct GlApi {
  GlUint (*CreateShader)(GlEnum type) = nullptr;
  void (*ShaderSource)(GlUint shader, GlSizei count, const char* const* string,
                       const GlInt* length) = nullptr;
  void (*CompileShader)(GlUint shader) = nullptr;
  void (*GetShaderiv)(GlUint shader, GlEnum pname, GlInt* params) = nullptr;
  void (*GetShaderInfoLog)(GlUint shader, GlSizei max_length, GlSizei* length,
                           char* info_log) = nullptr;
  void (*DeleteShader)(GlUint shader) = nullptr;
  GlUint (*CreateProgram)() = nullptr;
  void (*AttachShader)(GlUint program, GlUint shader) = nullptr;
  void (*LinkProgram)(GlUint program) = nullptr;
  void (*GetProgramiv)(GlUint program, GlEnum pname, GlInt* params) = nullptr;
  void (*GetProgramInfoLog)(GlUint program, GlSizei max_length, GlSizei* length,
                            char* info_log) = nullptr;
  void (*DeleteProgram)(GlUint program) = nullptr;
  void (*UseProgram)(GlUint program) = nullptr;
  GlInt (*GetUniformLocation)(GlUint program, const char* name) = nullptr;
  void (*Uniform1i)(GlInt loc, GlInt v0) = nullptr;
  void (*Uniform1f)(GlInt loc, GlFloat v0) = nullptr;
  void (*Uniform2f)(GlInt loc, GlFloat v0, GlFloat v1) = nullptr;
  void (*Uniform4f)(GlInt loc, GlFloat v0, GlFloat v1, GlFloat v2, GlFloat v3) = nullptr;

  void (*GenVertexArrays)(GlSizei n, GlUint* arrays) = nullptr;
  void (*DeleteVertexArrays)(GlSizei n, const GlUint* arrays) = nullptr;
  void (*BindVertexArray)(GlUint array) = nullptr;
  void (*GenBuffers)(GlSizei n, GlUint* buffers) = nullptr;
  void (*DeleteBuffers)(GlSizei n, const GlUint* buffers) = nullptr;
  void (*BindBuffer)(GlEnum target, GlUint buffer) = nullptr;
  void (*BufferData)(GlEnum target, GlSizeiPtr size, const void* data, GlEnum usage) = nullptr;
  void (*EnableVertexAttribArray)(GlUint index) = nullptr;
  void (*VertexAttribPointer)(GlUint index, GlInt size, GlEnum type, GlBoolean normalized,
                              GlSizei stride, const void* pointer) = nullptr;
  void (*DrawArrays)(GlEnum mode, GlInt first, GlSizei count) = nullptr;
  void (*DrawElements)(GlEnum mode, GlSizei count, GlEnum type, const void* indices) = nullptr;

  void (*GenTextures)(GlSizei n, GlUint* textures) = nullptr;
  void (*DeleteTextures)(GlSizei n, const GlUint* textures) = nullptr;
  void (*ActiveTexture)(GlEnum texture) = nullptr;
  void (*BindSampler)(GlUint unit, GlUint sampler) = nullptr;
  void (*BindTexture)(GlEnum target, GlUint texture) = nullptr;
  void (*TexParameteri)(GlEnum target, GlEnum pname, GlInt param) = nullptr;
  void (*TexImage2D)(GlEnum target, GlInt level, GlInt internal_format, GlSizei width,
                     GlSizei height, GlInt border, GlEnum format, GlEnum type,
                     const void* data) = nullptr;
  void (*TexSubImage2D)(GlEnum target, GlInt level, GlInt xoffset, GlInt yoffset, GlSizei width,
                        GlSizei height, GlEnum format, GlEnum type, const void* data) = nullptr;
  void (*PixelStorei)(GlEnum pname, GlInt param) = nullptr;
  void (*GenFramebuffers)(GlSizei n, GlUint* framebuffers) = nullptr;
  void (*DeleteFramebuffers)(GlSizei n, const GlUint* framebuffers) = nullptr;
  void (*BindFramebuffer)(GlEnum target, GlUint framebuffer) = nullptr;
  void (*FramebufferTexture2D)(GlEnum target, GlEnum attachment, GlEnum textarget, GlUint texture,
                               GlInt level) = nullptr;
  GlEnum (*CheckFramebufferStatus)(GlEnum target) = nullptr;
  void (*BlitFramebuffer)(GlInt src_x0, GlInt src_y0, GlInt src_x1, GlInt src_y1, GlInt dst_x0,
                          GlInt dst_y0, GlInt dst_x1, GlInt dst_y1, GlBitfield mask,
                          GlEnum filter) = nullptr;

  void (*GetIntegerv)(GlEnum pname, GlInt* data) = nullptr;
  GlEnum (*GetError)() = nullptr;
  void (*Viewport)(GlInt x, GlInt y, GlSizei width, GlSizei height) = nullptr;
  void (*Scissor)(GlInt x, GlInt y, GlSizei width, GlSizei height) = nullptr;
  void (*Enable)(GlEnum cap) = nullptr;
  void (*Disable)(GlEnum cap) = nullptr;
  void (*BlendFuncSeparate)(GlEnum src_rgb, GlEnum dst_rgb, GlEnum src_alpha,
                            GlEnum dst_alpha) = nullptr;
  void (*BlendEquationSeparate)(GlEnum mode_rgb, GlEnum mode_alpha) = nullptr;
  void (*ClearColor)(GlFloat r, GlFloat g, GlFloat b, GlFloat a) = nullptr;
  void (*Clear)(GlBitfield mask) = nullptr;
  void (*ColorMask)(GlBoolean r, GlBoolean g, GlBoolean b, GlBoolean a) = nullptr;

  void (*ReadPixels)(GlInt x, GlInt y, GlSizei width, GlSizei height, GlEnum format, GlEnum type,
                     void* data) = nullptr;

  void (*PolygonMode)(GlEnum face, GlEnum mode) = nullptr;

  bool Complete() const;
};

bool LoadGlApi(GlProcLoader loader, void* user_data, GlApi& out_api);

}
