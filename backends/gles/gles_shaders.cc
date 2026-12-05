#include "gles_shaders.h"

#include <cstdio>

namespace mcui::backend::detail {
namespace {

constexpr const char* kVertex = R"glsl(
layout(location = 0) in vec3 a_pos_w;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_color;
uniform vec2 u_viewport;
out vec2 v_uv;
out vec4 v_color;

void main() {
  vec2 ndc = a_pos_w.xy / u_viewport * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
  gl_Position = vec4(ndc * a_pos_w.z, 0.0, a_pos_w.z);
  v_uv = a_uv;
  v_color = a_color;
}
)glsl";

constexpr const char* kFullscreen = R"glsl(
out vec2 v_uv;

void main() {
  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
  v_uv = p;
}
)glsl";

constexpr const char* kFragment = R"glsl(
out vec4 frag_color;
)glsl";

constexpr const char* kScreen = R"glsl(
uniform vec2 u_viewport;
uniform bool u_round_mask;

vec2 screen_point() {
  return vec2(gl_FragCoord.x, u_viewport.y - gl_FragCoord.y);
}

void clip_screen() {
  if (u_round_mask) {
    vec2 p = gl_FragCoord.xy / u_viewport * 2.0 - 1.0;
    if (dot(p, p) > 1.0) discard;
  }
}
)glsl";

constexpr const char* kMask = R"glsl(
uniform bool u_has_mask;
uniform sampler2D u_mask_tex;
uniform vec4 u_mask_rect;

float mask_coverage(vec2 p) {
  if (!u_has_mask) return 1.0;
  vec2 local = p - u_mask_rect.xy;
  if (any(lessThan(local, vec2(0.0))) ||
      any(greaterThanEqual(local, u_mask_rect.zw))) return 0.0;
  return texelFetch(u_mask_tex, ivec2(local), 0).a;
}
)glsl";

constexpr const char* kMultiply = R"glsl(
uniform bool u_multiply_blend;
uniform sampler2D u_destination_tex;

vec4 composite_source(vec4 src) {
  if (!u_multiply_blend) return src;
  src = floor(src * 255.0 + 0.5) / 255.0;
  vec4 dst = texelFetch(u_destination_tex, ivec2(gl_FragCoord.xy), 0);
  return vec4(src.rgb * dst.rgb + src.rgb * (1.0 - dst.a) + dst.rgb * (1.0 - src.a),
              src.a + dst.a - src.a * dst.a);
}
)glsl";

constexpr const char* kRoundedBox = R"glsl(
float box_distance(vec2 p, vec2 half_size, float radius) {
  vec2 q = abs(p) - half_size + radius;
  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

float coverage(float distance) {
  return clamp(0.5 - distance, 0.0, 1.0);
}
)glsl";

constexpr const char* kShapeFragment = R"glsl(
uniform int u_shape_kind;
uniform bool u_clear_zero_mask;
uniform vec4 u_rect;
uniform vec4 u_params;
uniform vec4 u_color;
uniform vec4 u_border;

void main() {
  clip_screen();
  vec2 p = screen_point();
  float mask = mask_coverage(p);
  if (u_clear_zero_mask && mask == 0.0) {
    frag_color = vec4(0.0);
    return;
  }
  vec4 color;
  if (u_shape_kind == 0) {
    vec2 half_size = u_rect.zw * 0.5;
    vec2 local = p - u_rect.xy - half_size;
    float radius = u_params.x;
    float border = u_params.y;
    float outer = coverage(box_distance(local, half_size, radius));
    if (outer <= 0.0) discard;
    if (border > 0.0) {
      vec2 inner_half = half_size - border;
      float inner = 0.0;
      if (all(greaterThan(inner_half, vec2(0.0)))) {
        inner = coverage(box_distance(local, inner_half, max(0.0, radius - border)));
      }
      color = u_color * inner + u_border * max(0.0, outer - inner);
    } else {
      color = u_color * outer;
    }
  } else {
    float distance;
    if (u_shape_kind == 1) {
      vec2 delta = u_rect.zw - u_rect.xy;
      vec2 local = p - u_rect.xy;
      float t = clamp(dot(delta, local) / max(dot(delta, delta), 1.0), 0.0, 1.0);
      distance = length(local - t * delta) - u_params.x;
    } else {
      vec2 local = p - u_rect.xy;
      float r = length(local);
      distance = abs(r - u_params.x) - u_params.y;
      const float tau = 6.28318530718;
      if (u_params.w < tau) {
        float angle = r > 0.0 ? atan(local.y, local.x) : 0.0;
        float half_sweep = u_params.w * 0.5;
        float offset = mod(angle - u_params.z - half_sweep + tau * 1.5, tau) - tau * 0.5;
        distance = max(distance, (abs(offset) - half_sweep) * r);
      }
    }
    float amount = coverage(distance);
    if (amount <= 0.0) discard;
    color = u_color * amount;
  }
  frag_color = composite_source(color * mask);
}
)glsl";

constexpr const char* kBlitFragment = R"glsl(
in vec2 v_uv;
in vec4 v_color;
uniform sampler2D u_tex;
uniform sampler2D u_coverage_tex;
uniform bool u_has_coverage;
uniform int u_edge_mode;
uniform bool u_keep_zero;
uniform bool u_clear_zero_mask;
uniform bool u_test_clamp_bounds;
uniform vec2 u_texel_size;
uniform float u_opacity;

void main() {
  clip_screen();
  if (u_has_coverage && texture(u_coverage_tex, v_uv).a == 0.0) discard;
  float mask = mask_coverage(screen_point());
  if (u_clear_zero_mask && mask == 0.0) {
    frag_color = vec4(0.0);
    return;
  }

  vec4 pixel = texture(u_tex, v_uv);
  if (u_edge_mode == 1 || u_test_clamp_bounds) {
    if (any(lessThan(v_uv, vec2(0.0))) || any(greaterThanEqual(v_uv, vec2(1.0)))) {
      if (!u_keep_zero) discard;
      pixel = vec4(0.0);
    }
  } else if (u_edge_mode == 2) {
    vec2 on_edge = min(v_uv, 1.0 - v_uv) / u_texel_size;
    vec2 weight = clamp(0.5 + on_edge, 0.0, 1.0);
    if (!u_keep_zero && (weight.x <= 0.0 || weight.y <= 0.0)) discard;
    pixel *= weight.x * weight.y;
  }
  frag_color = composite_source(pixel * vec4(v_color.rgb, 1.0) *
                                (v_color.a * u_opacity * mask));
}
)glsl";

constexpr const char* kDownFragment = R"glsl(
in vec2 v_uv;
uniform sampler2D u_tex;
uniform vec2 u_offset;

void main() {
  vec2 d = u_offset;
  frag_color = (4.0 * texture(u_tex, v_uv) +
    texture(u_tex, v_uv + vec2(-d.x, -d.y)) + texture(u_tex, v_uv + vec2(d.x, -d.y)) +
    texture(u_tex, v_uv + vec2(-d.x, d.y)) + texture(u_tex, v_uv + vec2(d.x, d.y))) / 8.0;
}
)glsl";

constexpr const char* kUpFragment = R"glsl(
in vec2 v_uv;
uniform sampler2D u_tex;
uniform vec2 u_offset;

void main() {
  vec2 d = u_offset;
  vec4 diagonal =
    texture(u_tex, v_uv + vec2(-d.x, -d.y)) + texture(u_tex, v_uv + vec2(d.x, -d.y)) +
    texture(u_tex, v_uv + vec2(-d.x, d.y)) + texture(u_tex, v_uv + vec2(d.x, d.y));
  vec4 axial =
    texture(u_tex, v_uv + vec2(-2.0 * d.x, 0.0)) + texture(u_tex, v_uv + vec2(2.0 * d.x, 0.0)) +
    texture(u_tex, v_uv + vec2(0.0, -2.0 * d.y)) + texture(u_tex, v_uv + vec2(0.0, 2.0 * d.y));
  frag_color = (2.0 * diagonal + axial) / 12.0;
}
)glsl";

constexpr const char* kBackdropFragment = R"glsl(
uniform sampler2D u_scene_tex;
uniform sampler2D u_blur_tex;
uniform vec4 u_rect;
uniform vec4 u_color;
uniform vec4 u_params;
uniform int u_seed;

uint noise_hash(ivec2 p) {
  uint h = uint(p.x) * 0x9e3779b9u ^ uint(p.y) * 0x85ebca6bu ^ uint(u_seed);
  h = (h ^ (h >> 16u)) * 0x85ebca6bu;
  h = (h ^ (h >> 13u)) * 0xc2b2ae35u;
  return h ^ (h >> 16u);
}

vec4 quantize_rgba(vec4 color) {
  return floor(color * 255.0 + 0.5) / 255.0;
}

vec4 straight_rgba(vec4 color) {
  return color.a > 0.0 ? quantize_rgba(vec4(min(color.rgb / color.a, 1.0), color.a))
                       : vec4(0.0);
}

vec4 premultiply(vec4 color) {
  return vec4(color.rgb * color.a, color.a);
}

void main() {
  clip_screen();
  vec2 p = screen_point();
  vec2 half_size = u_rect.zw * 0.5;
  float amount = coverage(box_distance(p - u_rect.xy - half_size, half_size, u_params.x));
  vec2 uv = gl_FragCoord.xy / u_viewport;
  vec4 original = texture(u_scene_tex, uv);
  vec4 filtered = quantize_rgba(texture(u_blur_tex, uv));
  filtered = quantize_rgba(u_color) + quantize_rgba(filtered * (1.0 - u_color.a));
  int amplitude = int(u_params.y);
  if (amplitude > 0) {
    int offset = int(noise_hash(ivec2(p)) % uint(2 * amplitude + 1)) - amplitude;
    int delta = offset * int(filtered.a * 255.0 + 0.5) / 255;
    filtered.rgb = clamp(filtered.rgb + float(delta) / 255.0, 0.0, filtered.a);
  }

  float weight = floor(amount * mask_coverage(p) * 255.0 + 0.5) / 255.0;
  if (weight <= 0.0) {
    frag_color = original;
  } else if (weight >= 1.0) {
    frag_color = filtered;
  } else {
    vec4 straight = mix(straight_rgba(original), straight_rgba(filtered), weight);
    frag_color = premultiply(quantize_rgba(straight));
  }
}
)glsl";

constexpr const char* kCopyFragment = R"glsl(
in vec2 v_uv;
uniform sampler2D u_tex;

void main() {
  frag_color = texture(u_tex, v_uv);
}
)glsl";

constexpr std::array<const char*, kProgramCount> kBodies{
    kShapeFragment, kBlitFragment, kDownFragment, kUpFragment, kBackdropFragment, kCopyFragment};

constexpr std::array<const char*, kUniformCount> kUniformNames{
    "u_viewport",  "u_round_mask", "u_has_mask",  "u_clear_zero_mask", "u_mask_tex",
    "u_mask_rect", "u_shape_kind", "u_rect",      "u_params",          "u_color",
    "u_border",    "u_tex",        "u_scene_tex", "u_blur_tex",        "u_opacity",
    "u_edge_mode", "u_texel_size", "u_keep_zero", "u_coverage_tex",    "u_has_coverage",
    "u_offset",    "u_seed",       "u_multiply_blend", "u_destination_tex",
    "u_test_clamp_bounds"};

GlUint Compile(const GlApi& gl, GlEnum type, const char* const* parts, GlSizei count, char* error,
               GlSizei capacity) {
  const GlUint shader = gl.CreateShader(type);
  if (shader != 0) {
    gl.ShaderSource(shader, count, parts, nullptr);
    gl.CompileShader(shader);
    GlInt compiled = 0;
    gl.GetShaderiv(shader, kCompileStatus, &compiled);
    if (compiled != 0) {
      return shader;
    }
  }

  std::snprintf(error, capacity, "GL shader compilation failed");
  if (shader != 0) {
    gl.GetShaderInfoLog(shader, capacity, nullptr, error);
    gl.DeleteShader(shader);
    if (error[0] == '\0') {
      std::snprintf(error, capacity, "GL shader compilation failed");
    }
  }
  return 0;
}

}

bool CreateProgram(const GlApi& gl, GlProfile profile, ProgramKind kind, Program& result,
                   char* error, GlSizei capacity) {
  const char* preamble = profile == GlProfile::kGles300
                             ? "#version 300 es\nprecision highp float;\nprecision highp int;\n"
                               "precision highp sampler2D;\n"
                             : "#version 330 core\n";
  const bool draw_geometry = kind == kShape || kind == kBlit || kind == kBackdrop;
  const char* vertex_parts[] = {preamble, draw_geometry ? kVertex : kFullscreen};
  const GlUint vertex = Compile(gl, kVertexShader, vertex_parts, 2, error, capacity);
  if (vertex == 0) {
    return false;
  }

  const char* fragment_parts[] = {preamble,
                                  kFragment,
                                  draw_geometry ? kScreen : "",
                                  draw_geometry ? kMask : "",
                                  (kind == kShape || kind == kBackdrop) ? kRoundedBox : "",
                                  (kind == kShape || kind == kBlit) ? kMultiply : "",
                                  kBodies[kind]};
  const GlUint fragment = Compile(gl, kFragmentShader, fragment_parts, 7, error, capacity);
  if (fragment == 0) {
    gl.DeleteShader(vertex);
    return false;
  }

  const GlUint program = gl.CreateProgram();
  GlInt linked = 0;
  if (program != 0) {
    gl.AttachShader(program, vertex);
    gl.AttachShader(program, fragment);
    gl.LinkProgram(program);
    gl.GetProgramiv(program, kLinkStatus, &linked);
  }
  gl.DeleteShader(vertex);
  gl.DeleteShader(fragment);
  if (linked == 0) {
    std::snprintf(error, capacity, "GL program linking failed");
    if (program != 0) {
      gl.GetProgramInfoLog(program, capacity, nullptr, error);
      gl.DeleteProgram(program);
      if (error[0] == '\0') {
        std::snprintf(error, capacity, "GL program linking failed");
      }
    }
    return false;
  }

  result.id = program;
  for (std::size_t i = 0; i < result.uniforms.size(); ++i) {
    result.uniforms[i] = gl.GetUniformLocation(program, kUniformNames[i]);
  }
  return true;
}

}
