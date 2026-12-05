# Design: OpenGL ES 3.0 / OpenGL 3.3 Core `DisplayList` GPU Backend

## Architecture Overview

`backends/gles/` introduces an opt-in GPU renderer (`mcui::backend::GlesRenderer`, CMake target `mcui_gles`) that consumes `mcui::render::DisplayList` directly in GPU memory—completely bypassing the CPU `Compositor` framebuffer—while maintaining strict unidirectional dependency `backends/gles -> mcui::render`.

```
Application (L1 / L2 / L3)  --->  Canvas  --->  DisplayList (IR)
                                                   |
                   +-------------------------------+-------------------------------+
                   v                                                               v
   CPU / MCU Track (existing)                                     GPU Track (Phase 2)
   Compositor + SoftwareRasterizer                                mcui::backend::GlesRenderer
   (headless / wasm / m5gfx / DMA2D / PPA)                        (GLES 3.0 / GL 3.3 Core)
                                                                      |             |
                                                                      v             v
                                                                 sdl_gles     linux_drm_gles
                                                           (macOS/Linux GPU)  (Raspberry Pi)
```

## Public C++20 API Signatures

### 1. `backends/gles/gl_api.h`

Defines self-contained standard GL scalar typedefs (`GlEnum = uint32_t`, `GlUint = uint32_t`, `GlInt = int32_t`, `GlSizei = int32_t`, `GlFloat = float`, `GlBoolean = uint8_t`, `GlBitfield = uint32_t`, `GlSizeiPtr = std::ptrdiff_t`, `GlIntPtr = std::ptrdiff_t`), required GL constants (standard Khronos values), and the function-pointer table:

```cpp
namespace mcui::backend {

enum class GlProfile : uint8_t {
  kGles300 = 0,
  kGl330Core = 1,
};

using GlProcLoader = void* (*)(const char* name, void* user_data);

struct GlApi {
  // Shader & program lifecycle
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

  // VAO / VBO / EBO & draw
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

  // Textures & FBOs
  void (*GenTextures)(GlSizei n, GlUint* textures) = nullptr;
  void (*DeleteTextures)(GlSizei n, const GlUint* textures) = nullptr;
  void (*ActiveTexture)(GlEnum texture) = nullptr;
  void (*BindTexture)(GlEnum target, GlUint texture) = nullptr;
  void (*BindSampler)(GlUint unit, GlUint sampler) = nullptr;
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
  void (*FramebufferTexture2D)(GlEnum target, GlEnum attachment, GlEnum textarget,
                               GlUint texture, GlInt level) = nullptr;
  GlEnum (*CheckFramebufferStatus)(GlEnum target) = nullptr;
  void (*BlitFramebuffer)(GlInt src_x0, GlInt src_y0, GlInt src_x1, GlInt src_y1, GlInt dst_x0,
                          GlInt dst_y0, GlInt dst_x1, GlInt dst_y1, GlBitfield mask,
                          GlEnum filter) = nullptr;

  // Raster state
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
  void (*GetIntegerv)(GlEnum pname, GlInt* data) = nullptr;
  GlEnum (*GetError)() = nullptr;

  // Optional host readback, also used by the offscreen pixel self-test
  void (*ReadPixels)(GlInt x, GlInt y, GlSizei width, GlSizei height, GlEnum format, GlEnum type,
                     void* data) = nullptr;

  void (*PolygonMode)(GlEnum face, GlEnum mode) = nullptr;

  bool Complete() const;
};

bool LoadGlApi(GlProcLoader loader, void* user_data, GlApi& out_api);

}
```
`GlApi::Complete()` checks the shared profile entry points. `ReadPixels` is optional, and `GlesRenderer::Init` requires `PolygonMode` for `kGl330Core`.

### 2. `backends/gles/gles_backend.h`

```cpp
namespace mcui::backend {

struct GlesConfig {
  GlProfile profile = GlProfile::kGles300;
  std::size_t max_cached_textures = 64;
  std::size_t max_fallback_textures = 64;
  uint8_t max_blur_levels = 4;
};

struct GlesFrameTarget {
  GlUint framebuffer = 0;
  int16_t width = 0;
  int16_t height = 0;
  render::Color clear_color = render::Color::FromHex(0x000000, 255);
  bool clear = true;
  bool round_mask = false;
};

struct GlesFrameStats {
  render::RenderStatus status = render::RenderStatus::kOk;
  uint32_t commands_processed = 0;
  uint32_t native_draw_calls = 0;
  uint32_t fallback_draw_calls = 0;
  uint32_t gpu_blur_passes = 0;
  uint32_t texture_uploads = 0;
  uint32_t texture_cache_hits = 0;
};

class GlesRenderer {
 public:
  GlesRenderer() = default;
  ~GlesRenderer();
  GlesRenderer(const GlesRenderer&) = delete;
  GlesRenderer& operator=(const GlesRenderer&) = delete;

  render::RenderStatus Init(const GlApi& api, const GlesConfig& config = {});
  void Shutdown();
  bool Initialized() const;

  void InvalidateTextureCache();
  GlesFrameStats RenderDisplayList(const render::DisplayList& list,
                                   const GlesFrameTarget& target);

  const char* LastError() const;

 private:
  ...
};

}
```

## Shader & Rendering Pipeline Details

### Coordinate & Alpha Conventions
- **Screen Coordinates**: `DisplayList` uses top-left origin `(0, 0)`, Y downward. Vertex shaders transform `(x, y)` to NDC via `vec2((x / vp.x) * 2.0 - 1.0, 1.0 - (y / vp.y) * 2.0)`.
- **Scissor**: `glScissor(clip.x, target.height - (clip.y + clip.height), clip.width, clip.height)`.
- **Premultiplied Alpha**: All textures and fragment shader outputs are premultiplied RGBA8. Blend modes map cleanly to `glBlendFuncSeparate` / `glBlendEquationSeparate`:
  - `kSrcOver`: `(ONE, ONE_MINUS_SRC_ALPHA)`
  - `kSrc`: `GL_BLEND` disabled (or `(ONE, ZERO)`)
  - `kAdd` (under `MCUI_RENDER_EFFECTS`): `(ONE, ONE)`
  - `kScreen`: `(ONE, ONE_MINUS_SRC_COLOR, ONE, ONE_MINUS_SRC_ALPHA)`
  - `kMultiply`: sample the current premultiplied destination from a separate scene copy and replace with `src.rgb * dst.rgb + src.rgb * (1 - dst.a) + dst.rgb * (1 - src.a)` and `src.a + dst.a - src.a * dst.a`. For indexed meshes, refresh the copy between triangles to preserve submission order for overlapping geometry.
  - `kDstIn`: `(ZERO, SRC_ALPHA)`
  - `kSrcIn`: `(DST_ALPHA, ZERO)`
- **Round Screen Mask**: When `target.round_mask == true`, if rendering through the internal scene FBO (or via an elliptical mask uniform on all fragment shaders—uniform `u_round_mask` + `u_viewport` in fragment shaders is simplest and requires zero extra stencil/FBO passes!). Using an elliptical `u_round_mask` check directly in fragment shaders guarantees crisp round-screen masking in both direct and FBO paths with zero extra attachments.

### Built-In Shader Programs (Dual-Profile GLSL 300 es / 330 core)
1. **`kProgramShape` (SDF RoundRect / FillRect / Line / Arc)**:
   - Renders a single quad covering the command's bounds.
   - `u_shape_kind` selects:
     - `0` (`kFillRect` / `kRoundRect`): Analytical rounded-box SDF with `fill_color`, `border_width`, and `border_color`, anti-aliased over 1px edge width.
     - `1` (`kLine`): Analytical capsule distance to segment `(p0, p1)` with half-width `thickness * 0.5`.
     - `2` (`kArc`): Analytical ring + angular sector SDF (`center`, `radius`, `thickness`, `start_rad`, `sweep_rad`).
   - Supports optional bound `AlphaMaskDesc` texture (`u_has_mask`, `u_mask_tex`, `u_mask_rect`).
2. **`kProgramBlit` (Textured Quad & 2.5D Perspective / Deformable Mesh)**:
   - Vertex attributes: `a_pos_w` (`vec3`: `x, y, w`), `a_uv` (`vec2`: normalized `[0,1]` texcoords), `a_color` (`vec4`: straight RGBA `[0,1]`).
   - Vertex shader outputs `gl_Position = vec4(ndc * a_pos_w.z, 0.0, a_pos_w.z)` after normalizing positive mesh `w` values by the mesh maximum so hardware rasterizer performs exact perspective-correct interpolation of `v_uv` and `v_color` without clip-coordinate overflow for large homogeneous depths, and affine interpolation when `w == 1.0`.
   - Fragment shader samples `u_tex` (honoring `EdgeMode::kClamp` vs `EdgeMode::kTransparent` with transparent-border fade when UV is outside `[0, 1]`), modulates premultiplied texel by `v_color` (RGB × alpha) and `u_opacity`, applies optional `AlphaMaskDesc`, and outputs premultiplied RGBA.
   - With a valid mask and `kSrc`, `kDstIn`, or `kSrcIn`, affine surface blits replay over the clipped bounds and evaluate mask-zero clearing before testing source coverage. Out-of-range transparent samples follow L1 blend semantics. Meshes apply this order within each covered triangle. Invalid non-null mask descriptors skip the command.
   - Used for `kBlit`, `kBlitSurface` (4 vertices transformed by `Matrix2D`), `kBlitMesh` (arbitrary vertex/index arrays), and cached fallback textures!
3. **`kProgramKawaseDown` & `kProgramKawaseUp` (Dual-Kawase Blur for `kBackdropBlur`)**:
   - Standard 5-tap Dual-Kawase downsample and 8-tap Dual-Kawase upsample shaders operating on internal ping-pong FBO levels (half, quarter, eighth resolution depending on `params.radius`).
4. **`kProgramBackdropComposite`**:
   - Reads the unblurred original premultiplied RGBA from `u_scene_tex` and the filtered premultiplied RGBA from `u_blur_tex` at `gl_FragCoord.xy / u_viewport` (writing into a distinct ping-pong scene FBO attachment before swapping `scene_tex`, avoiding undefined feedback loops).
   - Blends `params.tint` over the filtered premultiplied RGBA (preserving transparent pixels when `radius == 0`, `tint.a == 0`, and `noise_amplitude == 0`), adds deterministic screen-space noise (`params.noise_amplitude`, `params.noise_seed`), un-premultiplies both samples at partially covered corners, interpolates straight RGBA using the quantized analytical coverage, then re-premultiplies, and writes with replacement (`kSrc`) blending so both opaque and translucent targets match L1 semantics.
5. **`kProgramBlitFbo`**:
   - Simple full-screen triangle/quad blit copying `scene_fbo` color texture to `target.framebuffer` when the frame used an internal `scene_fbo` (when a visible `kBackdropBlur` or `kMultiply` command is present).
   - When `target.clear == false` and a scene FBO is needed, copy existing `target.framebuffer` pixels into `scene_fbo` via `GlApi::BlitFramebuffer` (`GL_READ_FRAMEBUFFER` = `target.framebuffer`, `GL_DRAW_FRAMEBUFFER` = `scene_fbo`, `GL_COLOR_BUFFER_BIT`, `GL_NEAREST`) before replaying commands, preserving zero CPU readback.

### Texture Cache & Fallback Bridge
- **Source Texture Cache (`surface_cache_`)**:
  - Bounded array/vector of up to `config.max_cached_textures` entries.
  - Key: `(data, width, height, stride_bytes, format)`. A nonzero `content_version` allows a cache hit without scanning pixels. For version zero, including `Canvas::Blit`, hash the visible byte range of each row and skip stride padding.
  - Uploads unpack `kRgb565` / `kRgb565Swapped` / `kArgb8888` / `kAlpha8` into a reusable CPU staging vector as premultiplied `GL_RGBA8` on cache miss or a version or hash change.
- **Fallback Raster Cache (`fallback_cache_`)**:
  - Handles `kText`, `kAlphaMask`, `kTtfText`, `kFillPath`, and `kStrokePath` (any draw command not shaded natively).
  - CPU-only `kCustomPass` commands (which require reading back previously composited framebuffer pixels into a CPU callback) are explicitly rejected during `RenderDisplayList` preflight with `RenderStatus::kInvalidConfig` and a diagnostic message in `LastError()`, preserving zero-readback GPU execution (callers targeting GPU frosted glass should use declarative `kBackdropBlur`).
  - Compares the serialized raster key fields, including the command type, bounds, clip, blend, color, version, and source identity. Bitmap text includes actual text bytes, font metrics and pointers, and fingerprints over the consumed glyphs and glyph bitmaps. Packed alpha masks hash only the visible intersection with the active clip rather than copying full mask buffers into the cache key.
  - On cache miss: rasterizes just that command into a reusable ARGB8888 `SoftwareRasterizer` staging buffer sized to `cmd.bounds` (with origin `cmd.bounds.TopLeft()`), uploads as premultiplied `GL_RGBA8`, and caches under LRU.
  - On cache hit (e.g., static HUD labels or icons): zero CPU rasterization, zero upload, single GPU quad draw!

### GL state ownership

Call with the owning context current and a framebuffer with a writable RGBA color attachment. Replay owns the viewport, scissor, blend, color mask, raster tests, pixel unpack state, geometry bindings, and texture/sampler units 0–3. The desktop core profile additionally sets polygon fill and disables framebuffer sRGB, color logic operations, sample masks, and primitive restart. The host configures draw and read attachments and re-establishes any shared state needed by its own passes.

On any return with an initialized renderer and valid target dimensions, the target is bound for both draw and read with the target viewport. Program, VAO, array buffer, and texture/sampler bindings on units 0–3 are cleared, texture unit 0 is selected, and scissor and blending are disabled. Preflight rejection leaves the target pixels untouched.

## Platform Hosts

### 1. `examples/platforms/sdl_gles/`
- Standalone CMake project (`mcui_example_sdl_gles`) linking `mcui_gles`, `mcui_example_<app>`, and `SDL2`.
- Supports `l1_cover_flow`, `l1_benchmark`, `l1_confetti`, `l1_thinking_orb`, `l3_settings`, `l3_meters` (using scoped normal variables—not `CACHE FORCE`—to enable `MCUI_RENDER_EFFECTS` / `MCUI_RENDER_VECTOR` for `l1_cover_flow`).
- Selects `GlProfile::kGl330Core` on macOS/desktop OpenGL and `GlProfile::kGles300` when configured with OpenGL ES (or `-DMCUI_SDL_GLES_PROFILE=gles3`).
- CLI options:
  - `--width W`, `--height H`, `--frames N`, `--round`, `--offscreen`, `--save-png PATH`, `--json PATH`, `--self-test`, `--help`.
  - In `--offscreen` mode: creates a hidden SDL window + offscreen FBO of `(width, height)`, renders `N` frames through `GlesRenderer`, reads back ONLY the final frame via `glReadPixels` to write PNG (reusing a small MIT PNG encoder / zlib or `HeadlessBackend`-style minimal uncompressed PNG writer—no extra external library needed!), writes JSON stats (`native_draw_calls`, `fallback_draw_calls`, `gpu_blur_passes`, `texture_uploads`, `texture_cache_hits`, `avg_frame_us`), and exits 0.
  - With Effects enabled, `--self-test` compares real GPU output to `RenderToSurface` for multiply, masked blits and meshes, rounded backdrop blur, and padded texture uploads. Positive-radius blur compares against the software reference with a tolerance for the different kernels.
  - In interactive window mode: forwards keyboard/mouse/wheel to `IExampleApp::OnInput` and renders smoothly with vsync.

### 2. `examples/platforms/linux_drm_gles/`
- Standalone Linux CMake project (`mcui_example_linux_drm_gles`) targeting Raspberry Pi / Embedded Linux SBCs without X11 or Wayland.
- Uses `libdrm` + `libgbm` + `libEGL` + `libGLESv2` (resolve `GlApi` through `eglGetProcAddress`, then `dlsym(RTLD_DEFAULT, name)` for core symbols, and report the first missing required entry point), reuses `examples/platforms/linux_drm/evdev_input.{h,cc}`, renders via `GlesRenderer` (`GlProfile::kGles300`), and page-flips GBM front buffers on DRM/KMS with clean CRTC restoration on exit/`SIGINT`/`SIGTERM`.
- Guarded cleanly on non-Linux hosts with clear CMake diagnostics.

## Files to Add or Modify

### Added Backend & Test Files
- `backends/gles/gl_api.h`
- `backends/gles/gl_api.cc`
- `backends/gles/gles_backend.h`
- `backends/gles/gles_shaders.h` (internal header)
- `backends/gles/gles_shaders.cc`
- `backends/gles/gles_backend.cc`
- `tests/unit/test_gles_backend.cc`

### Modified Build Files
- `CMakeLists.txt`: Add `option(MCUI_BUILD_GLES ... OFF)`, build `mcui_gles` when `MCUI_BUILD_GLES OR (PROJECT_IS_TOP_LEVEL AND MCUI_BUILD_HEADLESS AND BUILD_TESTING)`, and add `test_gles_backend` under `BUILD_TESTING AND MCUI_BUILD_HEADLESS`.

### Added Example Hosts & Docs
- `examples/platforms/sdl_gles/CMakeLists.txt`
- `examples/platforms/sdl_gles/main.cc`
- `examples/platforms/sdl_gles/README.md`
- `examples/platforms/linux_drm_gles/CMakeLists.txt`
- `examples/platforms/linux_drm_gles/drm_egl_display.h`
- `examples/platforms/linux_drm_gles/drm_egl_display.cc`
- `examples/platforms/linux_drm_gles/main.cc`
- `examples/platforms/linux_drm_gles/README.md`

## Constraints & Compliance
- C++20 `-Wall -Wextra -fno-exceptions -fno-rtti`, zero global mutable singletons, MIT-only (zero GPL/LGPL/AGPL, zero vendored GLAD/GLEW).
- Minimal invariant-only comments outside `examples/`.
- Zero changes to `libmcui_render.a`, `libmcui_core.a`, `libmcui_kit.a`; all 6 gates in `python3 tools/check_gates.py` remain `PASS`.
