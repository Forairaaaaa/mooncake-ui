# Spec 13: L1 v2 基础契约、多格式 Surface、资源版本化、离屏渲染与 2D 仿射变换

* **Spec 编号**：`13-l1-v2-foundation`
* **状态**：`Accepted`
* **目标阶段**：v0.7（L1 v2 渲染引擎第一阶段底座，落实 `docs/L1_ARCHITECTURE.md` §3.1–§3.3 与 §5 Spec 13 放行条件）
* **依赖的已验收 Spec**：`docs/specs/archive/01`–`12`（均已 `Accepted`）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/L1_ARCHITECTURE.md`
* **编码约束提醒**：Google C++20（`-fno-exceptions -fno-rtti`）、`snake_case.h/.cc`、**非 `examples/` 严禁写任何注释**、核心层热路径零动态堆分配、严禁引入 GPL/FTL 等白名单外依赖。

## 1. 范围与非目标

### 本阶段必须交付
1. **多格式 `Surface` / `SurfaceView` 与预乘 `kArgb8888` / `kAlpha8` 契约**：
   * `PixelFormat` 扩展支持 `kRgb565`、`kRgb565Swapped`、`kArgb8888`（宿主机 `uint32_t` 预乘 Alpha `(a<<24)|(r<<16)|(g<<8)|b`）与 `kAlpha8`（1 字节覆盖度）。
   * `Surface` 保留全部既有 RGB565 字段与构造兼容，新增字节步长与多格式工厂方法、按字节区间计算内存跨度 `ByteSpan()` 与多格式 `SubSurface()`；新增只读 `SurfaceView` 分离源/目标。
   * `SoftwareRasterizer` 支持向 `kRgb565`、`kRgb565Swapped`、`kArgb8888`（预乘合成，透明 `kSrc` 可清空像素）与 `kAlpha8` 绘制，并支持 `BlendMode::kSrcOver` 与 `BlendMode::kSrc`。
2. **资源版本化、`RenderStatus` 与严格遮挡剔除**：
   * `DrawCmd` 新增 `content_version`、`blend_mode`、`dither` 与统一贴图指令 `CmdType::kBlitSurface`（支持全部 4 种源格式、`Matrix2D` 仿射变换、`SampleMode::kNearest` / `kBilinear`、`opacity` 及 `kAlpha8` 着色）。
   * `DirtyTracker` / `DrawCmdContentEquals` 严格比较 `content_version`、`blend_mode`、`dither`、变换与采样模式，彻底解决同地址更新离屏内容被判静止帧的问题。
   * `Compositor::RenderFrame` 通过 `FrameStats::status` 返回显式 `RenderStatus`（`kOk` / `kIdle` / `kInvalidConfig` / `kScratchExhausted`）并统计 `replayed_pixels`；严格收紧遮挡剔除（旋转贴图、半透明或非全覆盖指令不得误判遮挡）。
3. **2D 仿射变换栈与 `Canvas` 统一作用域锁**：
   * 新增 `include/mooncake_ui/render/matrix.h`（`Matrix2D`：平移、缩放、旋转、乘法、求逆、点/包围盒变换、奇异矩阵检测）。
   * `Canvas` 新增固定深度变换栈（`kMaxTransformStackDepth = 8`）与 `QualityHint`；扩展 `ClipGuard` 同步保存并恢复变换栈深度/下限、当前矩阵与 `QualityHint`，确保 `CustomCanvas` / `CustomInteractive` / `ScrollView` 绝不泄漏 Canvas 状态。
   * 单位矩阵与纯整数平移 100% 走既有轴对齐零开销快路径；`Canvas::BlitSurface`、`Canvas::BlitTransform`、`Canvas::AlphaMaskTransform` 支持任意旋转缩放与绝对坐标 `(x, y)` 4×4 Bayer 有序抖动一次性量化至 RGB565（旧路径默认关闭抖动，逐字节一致）。
4. **显式离屏渲染 `RenderToSurface`**：
   * 在 `compositor.h` 提供独立 `RenderToSurface(...)` 入口，复用同一 `IRasterizer` 将 `DisplayList` 渲染到任意有效 `Surface`（含 `kArgb8888` 透明清底与 `kAlpha8` 蒙版生成），与屏幕历史快照解耦，并检测读写内存别名冲突（冲突时返回 `RenderStatus::kInvalidConfig`）。
5. **三套构建系统模块化开关骨架**：
   * 在 `CMakeLists.txt` 与 `Kconfig` 中新增 L1 v2 模块开关（`MCUI_RENDER_VECTOR`、`MCUI_RENDER_EFFECTS`、`MCUI_RENDER_TTF`、`MCUI_RENDER_CODEC_QOI`、`MCUI_RENDER_CODEC_PNG`、`MCUI_RENDER_CODEC_JPEG`，默认 `OFF`），导出对应编译宏，为 Spec 14–16 真正按模块排除源文件建立一致契约。

### 本阶段明确不做（Non-Goals）
* 不在本阶段引入矢量路径光栅器（Spec 14）、模糊/像素后处理滤镜（Spec 15）、运行时 TTF 或图片编解码器（Spec 16）。
* 不实现 `BlendMode::kAdd` / `kMultiply` / `kScreen` / `kDstIn` / `kSrcIn`（留待 Spec 15，本阶段仅冻结并落地 `kSrcOver` 与 `kSrc`）。
* 不修改现有 L2/L3 公开 API 与既有 RGB565 默认渲染像素结果。

## 2. 目录与文件清单

```text
mooncake-ui/
├── CMakeLists.txt                          (更新: 预置 L1 v2 模块化选项并导出编译宏)
├── Kconfig                                 (更新: 预置 L1 v2 模块化 Kconfig 开关)
├── include/mooncake_ui/render/
│   ├── types.h                             (更新: 扩展 PixelFormat、新增 BytesPerPixel/BlendMode/SampleMode/QualityHint/RenderStatus 与 Color 预乘转换)
│   ├── matrix.h                            (新增: 2D 仿射矩阵 Matrix2D 与包围盒变换)
│   ├── surface.h                           (更新: 多格式字节步长 Surface、ByteSpan、多格式 SubSurface 与只读 SurfaceView)
│   ├── draw_cmd.h                          (更新: 新增 kBlitSurface、content_version、blend_mode、dither)
│   ├── canvas.h                            (更新: 变换栈、QualityHint、ClipGuard 统一状态恢复、BlitSurface/BlitTransform/AlphaMaskTransform)
│   └── compositor.h                        (更新: FrameStats 新增 status/replayed_pixels，新增 RenderToSurface)
├── src/render/
│   ├── display_list.cc                     (更新: DrawCmdContentEquals 覆盖 content_version/blend_mode/dither/kBlitSurface)
│   ├── canvas.cc                           (更新: 变换栈、统一作用域锁、BlitSurface/BlitTransform/AlphaMaskTransform 与保守设备包围盒)
│   ├── software_rasterizer.cc              (更新: 多格式 kRgb565/kRgb565Swapped/kArgb8888/kAlpha8、kSrc/kSrcOver、仿射 kNearest/kBilinear、绝对坐标 Bayer 抖动)
│   └── compositor.cc                       (更新: 按字节重叠校验、RenderStatus/replayed_pixels、严格遮挡判断、RenderToSurface 与读写别名检测)
└── tests/unit/
    ├── test_compositor.cc                  (更新: RenderStatus 区分、同址 content_version 刷新、多格式重叠校验、RenderToSurface 与别名拒绝)
    └── test_raster_quality.cc              (更新: Matrix2D 数学与奇异保护、预乘 ARGB8888/Alpha8 离屏合成、kSrc 透明清底、仿射旋转缩放 kNearest/kBilinear、绝对坐标抖动与 Swapped 字节序一致)
```

## 3. 冻结的公开 API 与核心不变量

### 3.1 `types.h` 扩展（`include/mooncake_ui/render/types.h`）

```cpp
enum class PixelFormat : uint8_t {
  kRgb565 = 0,
  kRgb565Swapped = 1,
  kArgb8888 = 2,
  kAlpha8 = 3,
};

constexpr uint8_t BytesPerPixel(PixelFormat format) {
  switch (format) {
    case PixelFormat::kRgb565:
    case PixelFormat::kRgb565Swapped:
      return 2;
    case PixelFormat::kArgb8888:
      return 4;
    case PixelFormat::kAlpha8:
      return 1;
  }
  return 0;
}

enum class BlendMode : uint8_t {
  kSrcOver = 0,
  kSrc = 1,
};

enum class SampleMode : uint8_t {
  kNearest = 0,
  kBilinear = 1,
};

enum class QualityHint : uint8_t {
  kSmooth = 0,
  kFast = 1,
};

enum class RenderStatus : uint8_t {
  kOk = 0,
  kIdle = 1,
  kInvalidConfig = 2,
  kScratchExhausted = 3,
};
```

在 `Color` 中新增预乘 `kArgb8888` 转换方法：
```cpp
  constexpr uint32_t ToPremulArgb8888() const;
  static constexpr Color FromPremulArgb8888(uint32_t premul);
```
* 预乘规则：`pr = (r * a + 127) / 255`（`g`、`b` 同理），打包为 `(uint32_t(a) << 24) | (uint32_t(pr) << 16) | (uint32_t(pg) << 8) | pb`。

### 3.2 `Matrix2D`（`include/mooncake_ui/render/matrix.h`）

```cpp
struct PointF {
  float x = 0.0f;
  float y = 0.0f;
};

struct Matrix2D {
  float a = 1.0f;
  float b = 0.0f;
  float c = 0.0f;
  float d = 1.0f;
  float tx = 0.0f;
  float ty = 0.0f;

  static constexpr Matrix2D Identity();
  static constexpr Matrix2D Translate(float dx, float dy);
  static constexpr Matrix2D Scale(float sx, float sy);
  static Matrix2D Rotate(float radians);
  static constexpr Matrix2D Multiply(const Matrix2D& lhs, const Matrix2D& rhs);

  constexpr bool IsIdentity() const;
  bool IsFinite() const;
  bool Invert(Matrix2D& out) const;
  constexpr PointF TransformPoint(PointF p) const;
  Rect TransformBounds(const Rect& rect) const;
};
```
* **乘法与坐标约定**：列向量映射 `x' = a * x + c * y + tx`、`y' = b * x + d * y + ty`；`Multiply(lhs, rhs).TransformPoint(p) == lhs.TransformPoint(rhs.TransformPoint(p))`。
* **奇异保护**：`det = a * d - b * c`；若 `!IsFinite()` 或 `std::abs(det) <= 1e-6f`，`Invert` 返回 `false`。
* **`TransformBounds`**：变换 `rect` 四个顶点 `(x, y)`、`(Right, y)`、`(x, Bottom)`、`(Right, Bottom)`，取最小外接整数矩形（`floor` 下界、`ceil` 上界并安全钳位至 `int16_t` 范围）。

### 3.3 多格式 `Surface` 与 `SurfaceView`（`include/mooncake_ui/render/surface.h`）

新增字节区间结构 `ByteRange`：
```cpp
struct ByteRange {
  std::uintptr_t begin = 0;
  std::uintptr_t end = 0;

  constexpr bool Empty() const { return begin >= end; }
  constexpr bool Overlaps(const ByteRange& other) const {
    return !Empty() && !other.Empty() && begin < other.end && other.begin < end;
  }
};
```

保留既有 `Surface` 前 5 个字段顺序（`pixels`、`width`、`height`、`stride_px`、`format`）确保所有旧代码聚合初始化 100% 兼容，末尾追加 `void* data = nullptr;` 与 `int32_t stride_bytes = 0;`：

* `static Surface FromBytes(void* data, int16_t width, int16_t height, int32_t stride_bytes, PixelFormat format);`
* `static Surface FromArgb8888(uint32_t* pixels, int16_t width, int16_t height, int16_t stride_px);`
* `static Surface FromAlpha8(uint8_t* pixels, int16_t width, int16_t height, int16_t stride_px);`
* `uint8_t* BytesData() const;`（优先返回 `data`，否则 `pixels`）
* `int32_t EffectiveStrideBytes() const;`（以 `stride_bytes` 为权威：`stride_bytes > 0 ? stride_bytes : int32_t(stride_px) * BytesPerPixel(format)`）
* `bool Valid() const;`：校验指针非空、宽高 > 0、`EffectiveStrideBytes() >= width * bpp`、地址与步长满足像素格式自然对齐（2/4/1 字节），且首像素到末行有效像素末尾的字节跨度不溢出 `std::uintptr_t`（即 `base + span >= base`）。
* `ByteRange ByteSpan() const;`：无效时返回 `{0, 0}`；有效时返回从首像素起到末行最后一个有效像素之后的半开区间 `[base, base + uintptr_t(height - 1) * EffectiveStrideBytes() + uintptr_t(width) * bpp)`（不包含末行尾部填充）。
* `uint8_t* RowBytes(int16_t y) const;`、`uint32_t* RowArgb8888(int16_t y) const;`、`uint8_t* RowAlpha8(int16_t y) const;`；保留 `uint16_t* RowPtr(int16_t y) const;` 供 RGB565 兼容，**行偏移统一按 `EffectiveStrideBytes()` 计算**。
* `Surface SubSurface(const Rect& rect) const;`：统一支持全部 4 种格式；对 `kRgb565`/`kRgb565Swapped` 同步维护 `pixels`、`data` 与 `stride_bytes`，当 `EffectiveStrideBytes() / 2 <= 32767` 时同步写入 `stride_px`，超出 `int16_t` 范围时将 `stride_px` 置为 `0`（由 `EffectiveStrideBytes()` 提供权威步长）。
* 新增只读 `SurfaceView`（`const void* data`、`int16_t width`、`int16_t height`、`int32_t stride_bytes`、`PixelFormat format`，提供 `FromSurface(const Surface&)`、`FromRgb565`、`FromArgb8888`、`FromAlpha8`、`Valid()`、`ByteSpan()`、`RowBytes(y)`，语义与 `Surface` 一致）。

### 3.4 `DrawCmd`、`Canvas` 与 `RenderToSurface`

* `DrawCmd`：
  * 新增 `CmdType::kBlitSurface = 7`。
  * 新增公共字段：`uint32_t content_version = 0;`、`BlendMode blend_mode = BlendMode::kSrcOver;`、`bool dither = false;`。
  * `payload` 新增：
    ```cpp
    struct {
      SurfaceView src;
      Matrix2D transform;
      SampleMode sample_mode;
      uint8_t opacity;
    } blit_surface;
    ```
* `Canvas`：
  * 新增 `kMaxTransformStackDepth = 8`。
  * 新增 `bool PushTransform(const Matrix2D& matrix)`（与当前矩阵右乘压栈）、`bool PopTransform()`、`Matrix2D Transform() const`、`void SetQuality(QualityHint quality)`、`QualityHint Quality() const`。
  * `ClipGuard` 扩展保存并恢复 `saved_transform_depth`、`saved_min_transform_depth`、`saved_transform`、`saved_quality`；`PopTransform()` 同样受 `min_transform_depth_` 下限锁定，防止 `CustomCanvas`/`CustomInteractive` 逃逸破坏外层变换栈。
  * 新增：
    ```cpp
    bool BlitSurface(uint32_t id, const SurfaceView& src, Point dst, uint32_t content_version = 0,
                     BlendMode blend = BlendMode::kSrcOver, bool dither = false,
                     const Rect& dirty_hint = {});
    bool BlitTransform(uint32_t id, const SurfaceView& src, const Matrix2D& local_transform,
                       SampleMode sample = SampleMode::kBilinear, uint32_t content_version = 0,
                       BlendMode blend = BlendMode::kSrcOver, uint8_t opacity = 255,
                       bool dither = false, const Rect& dirty_hint = {});
    bool AlphaMaskTransform(uint32_t id, const SurfaceView& alpha8_src,
                            const Matrix2D& local_transform, Color color,
                            SampleMode sample = SampleMode::kBilinear,
                            uint32_t content_version = 0, BlendMode blend = BlendMode::kSrcOver,
                            bool dither = false, const Rect& dirty_hint = {});
    ```
  * 若 `src` 无效或合成总变换矩阵奇异（不可逆），直接返回 `false` 不入队。
* `Compositor` 与 `RenderToSurface`（`include/mooncake_ui/render/compositor.h`）：
  * `FrameStats` 末尾追加 `RenderStatus status = RenderStatus::kOk;` 与 `uint32_t replayed_pixels = 0;`。
  * `Compositor::RenderFrame`：配置非法返回 `status = RenderStatus::kInvalidConfig`；合法且无脏区返回 `status = RenderStatus::kIdle`；正常提交返回 `status = RenderStatus::kOk`；双缓冲重叠按实际字节区间校验。
  * 新增独立函数：
    ```cpp
    RenderStatus RenderToSurface(IRasterizer& rasterizer, const Surface& target,
                                 const DisplayList& list, Color clear_color = Color::FromHex(0, 0),
                                 bool clear = true, const IMaskSpanProvider* mask = nullptr);
    ```
    * 若 `!target.Valid()` 或 `list` 中任一源像素缓冲字节区间与 `target` 字节区间重叠，返回 `RenderStatus::kInvalidConfig` 且不写目标缓冲；
    * `clear == true` 时强制以 `BlendMode::kSrc` 清空目标缓冲（`kArgb8888` 写入 `clear_color.ToPremulArgb8888()`，`kAlpha8` 写入 `clear_color.a`，`kRgb565`/`kRgb565Swapped` 写入对应 565 值）。

### 3.5 光栅化与绝对坐标有序抖动不变量（`src/render/software_rasterizer.cc`）

* **预乘 `kArgb8888` 合成**：
  * `kSrc`：直接覆盖目标像素（即使源 `a == 0` 也清空为 `0`）。
  * `kSrcOver`：`out = src_premul + dst_premul * (255 - src_a) / 255`（精确四舍五入）。
* **双线性采样（`SampleMode::kBilinear`）**：
  * 在预乘空间内进行四邻域插值，源图外缘边界视为透明 `0`（避免透明边缘黑边），再以目标格式合成；`kNearest` 直接采样最近整数 texel，越界丢弃。
* **一次性绝对坐标有序抖动（`dither == true` 且目标为 `kRgb565` / `kRgb565Swapped`）**：
  * 使用固定 4×4 Bayer 矩阵，以**设备绝对坐标 `(screen_x & 3, screen_y & 3)`** 索引阈值对 8-bit R/G/B 加微小抖动偏置后量化为 5-6-5，**量化后再执行字节交换（`kRgb565Swapped`）**，保证整帧与条带模式、两种字节序下逐像素完全一致；`dither == false` 时保持既有精确截断量化，与 v0.6 逐字节一致。

## 4. 边界条件与错误处理

* 既有 L2/L3 全部源码与 11 组单测不得出现源码破坏或像素回归；`kRgb565`/`kRgb565Swapped` 在 `dither == false` 下的输出与 v0.6 逐字节一致。
* 非紧密步长（`stride_bytes > width * bpp`）的 `Surface` / `SurfaceView` 在全部 4 种格式下均不得越界读取或写脏行尾填充字节。
* `Canvas` 变换栈满时 `PushTransform` 返回 `false` 且不修改栈；`EnterClipScope` / `ExitClipScope` 必须同时锁定与恢复变换栈与 `QualityHint`。
* 非 `examples/` 全部 C/C++ 文件严格保持 **0 注释**、核心层 **0 动态堆分配**、`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告。

## 5. 验收标准（Acceptance Criteria）

1. **构建与模块开关**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first` 零警告通过。
   * `source .tools/emsdk/emsdk_env.sh && cmake --build --preset wasm` 零警告通过。
   * 非 `examples/` 全部 C/C++ 文件 **0 条注释**，核心三层 **0 动态堆分配**。
   * 若 OrbStack 容器可用，验证 `idf.py build`（`esp32`）与 `pio run -e m5stack-core2` 零警告通过。
2. **单元测试全绿（`ctest --preset headless --output-on-failure` 及 ASan/UBSan 11/11）**：
   * `test_raster_quality`：覆盖 `Matrix2D` 乘法/求逆/奇异拒绝、`kArgb8888` 预乘合成与 `kSrc` 透明清底、`kAlpha8` 蒙版写入与 `AlphaMaskTransform` 着色旋转、`BlitTransform` 的 `kNearest`/`kBilinear` 透明边缘与非紧密步长、绝对坐标 Bayer 抖动在整帧与条带及 Swapped 下逐字节一致。
   * `test_compositor`：覆盖 `RenderStatus::kOk / kIdle / kInvalidConfig` 区分、同地址更新像素递增 `content_version` 立即触发脏区刷新、旋转贴图不误判遮挡、`RenderToSurface` 离屏渲染与读写别名拒绝，以及 `Canvas` `EnterClipScope`/`ExitClipScope` 对变换栈与 `QualityHint` 的下限锁定恢复。
3. **无头回归验证**：
   * 既有 `l1_basic_dial`、`l2_headless_panel`、`l3_settings_demo` 输出与 v0.6 基线逐字节一致。

## 6. 变更日志（Changelog）

* **2026-11-22（Accepted）**：架构复核通过（`headless` / `wasm` 零警告、`ctest` 11/11 全绿、0 注释、核心层 0 堆分配、三大无头示例与 v0.6 基线逐字节一致、板端双工具链复核通过）。接受 `src/render/dirty_tracker.cc` 的补充修改（资源版本/混合/抖动或 `kBlitSurface` 变化时忽略窄 `dirty_hint` 强制刷新旧/新完整包围盒）。
* **2026-11-22（Rev 2 — 裁决 `[SPEC_BLOCKER]`）**：采纳方案 1，明确 `stride_bytes`（`EffectiveStrideBytes()`）为权威步长，RGB565 步长超过 `int16_t` 表示范围时将 `stride_px` 置 `0` 且 `RowPtr(y)` 统一按字节步长寻址；冻结 `ByteRange` 与 `ByteSpan()` 签名及半开区间 `[base, base + (height - 1) * stride + width * bpp)`（排除末行尾部填充，无效视图返回 `{0, 0}`）。
* **2026-11-22（Rev 1）**：基于定稿的 `docs/L1_ARCHITECTURE.md`（Rev 2）冻结 Spec 13（多格式 `Surface`/`SurfaceView`、预乘 `kArgb8888`/`kAlpha8`、`content_version`、`RenderStatus`、统一作用域 `ClipGuard`、`Matrix2D` 与仿射贴图、绝对坐标 Bayer 抖动、`RenderToSurface` 与模块化构建开关骨架），状态设为 `Ready`。
