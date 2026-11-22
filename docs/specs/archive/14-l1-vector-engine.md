# Spec 14: L1 有界矢量路径引擎、渐变着色与 Alpha8 蒙版（`MCUI_RENDER_VECTOR`）

* **Spec 编号**：14
* **状态**：`Accepted`
* **所属 Phase**：L1 v2 Phase 2（v0.8）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/L1_ARCHITECTURE.md`（Rev 2）、`docs/ARCHITECTURE.md`（v0.7）
* **依赖的已验收 Spec**：`docs/specs/archive/13-l1-v2-foundation.md`（v0.7 基线，commit `13c7b26`）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 本期范围
在 Spec 13 冻结的多格式 `Surface`、`Matrix2D`、`content_version`、`RenderStatus` 与模块裁剪开关之上，实现完全可选、零堆分配、纯 MIT 许可的 L1 矢量渲染模块（由 `MCUI_RENDER_VECTOR` 控制编译与链接）：

1. **纯 MIT 有界抗锯齿扫描线光栅器（Coverage-Direct）**：
   * 自研纯 C++20 有界抗锯齿扫描线光栅器（先按局部环绕/奇偶规则确定填充区间，再积分像素覆盖度），零第三方 FTL/GPL 依赖、零动态堆分配（无 `malloc`/`realloc`/`new`）。
   * 逐扫描行直接输出 `[0, 255]` 像素覆盖度，交由 L1 统一着色管线一次性混合写入 `kRgb565`、`kRgb565Swapped`、预乘 `kArgb8888` 与 `kAlpha8`，**不分配任何中间 ARGB8888 桥接画布**。
2. **固定容量路径构建与视图（`PathBuilder` / `PathView`）**：
   * 支持 `MoveTo`、`LineTo`、`QuadTo`、`CubicTo`、`Close` 五类原语，以及面向 AI 友好的便捷几何构造（`AddRect`、`AddRoundRect`、`AddCircle`、`AddEllipse`、`AddPolygon`）。
   * 支持静态常量路径、帧内构建路径与原地形变路径（通过 `content_version` 驱动精确 Diff）。
3. **矢量填充与描边（`Canvas::FillPath` / `Canvas::StrokePath`）**：
   * `FillPath` 支持 `FillRule::kNonZero` 与 `FillRule::kEvenOdd`，正确处理孔洞、多子路径与自交多边形。
   * `StrokePath` 支持 `width > 0`、`LineCap`（`kButt`、`kRound`、`kSquare`）、`LineJoin`（`kMiter`、`kRound`、`kBevel`）与 `miter_limit`。
4. **通用着色器（`Paint`）**：
   * `kSolid`（纯色）、`kLinearGradient`（2–8 色标 + `SpreadMode`）、`kRadialGradient`（2–8 色标 + `SpreadMode`）、`kPattern`（`SurfaceView` + 局部矩阵 + `TileMode` + `SampleMode`）。
   * 支持 `dither = true` 时以设备绝对坐标 `(x, y)` 锚定的 4×4 Bayer 抖动量化至 RGB565/Swapped。
5. **Alpha8 覆盖度蒙版（`Canvas::SetAlphaMask` / `ClearAlphaMask`）**：
   * 支持将任意矢量路径通过 `RenderToSurface` 渲染到 `kAlpha8` 离屏面构建蒙版，并挂载到 `Canvas`（纳入 `ClipGuard` 统一作用域恢复），对后续矢量绘制进行逐像素覆盖度调制（蒙版区域外覆盖度为 0）。
6. **帧前 Scratch 校验与耗尽契约（`IRasterizer::PrepareFrame`）**：
   * 所有曲线展开、描边轮廓、边表与单行覆盖度缓冲均由调用方提供的固定 `VectorScratch` 承担。
   * `Compositor::RenderFrame` 与 `RenderToSurface` 在首次 `BeginFrame` / `Present` / 清屏前执行 `PrepareFrame`，scratch 不足时立即返回 `RenderStatus::kScratchExhausted`，并记录峰值占用字节数。
7. **L1 矢量能力综合诊断与展示示例（`l1_vector_diagnostics`）**：
   * 以真实嵌入式仪表与矢量特性标本矩阵为核心（不再套用卡通参考图），在 `320×240` 上覆盖全部矢量填充/描边/着色/蒙版/局部脏区与稳态 `kIdle` 能力，**零依赖 Spec 16 运行时 TTF**，输出多帧 PNG、脏区图与 JSON 指标（含 `LastVectorScratchPeakBytes` 与直写/双条带逐字节一致性校验）。

### 1.2 明确非目标
* **不引入原版 PlutoVG**（其含 FTL 源码与 `realloc`）或其他带 GPL/LGPL/FTL 许可的第三方库。
* **不新增高阶混合模式**（`Add`/`Multiply`/`Screen`/`DstIn`/`SrcIn` 留待 Spec 15；本期仅支持 Spec 13 冻结的 `BlendMode::kSrcOver` 与 `BlendMode::kSrc`）。
* **不实现空间滤镜与毛玻璃**（`StackBlur`、`CustomPixelPass` 留待 Spec 15）。
* **不实现运行时 TTF 字体与 PNG/JPEG/QOI 解码**（留待 Spec 16）。
* **不改动 `MCUI_RENDER_VECTOR=OFF` 时的 `DrawCmd` 体积、旧 API 签名及既有 L1/L2/L3 像素输出**。

---

## 2. 目录与文件清单

### 2.1 新增文件
* `include/mooncake_ui/render/vector.h` — 矢量路径、着色器、描边样式与 `VectorScratch` 公开数据结构（仅在 `#if defined(MCUI_RENDER_VECTOR)` 下激活核心定义，或始终可安全包含但实现受开关控制；见 §3.1）
* `src/render/vector_path.cc` — `PathBuilder`、`PathView` 边界计算、描述符哈希与几何辅助实现（仅 `MCUI_RENDER_VECTOR` 开启时编入）
* `src/render/vector_rasterizer.cc` — 有界曲线展开、描边轮廓生成、子扫描线区间覆盖度光栅器与统一着色管线（仅 `MCUI_RENDER_VECTOR` 开启时编入）
* `tests/unit/test_vector.cc` — 矢量引擎专项单元测试（仅 `MCUI_RENDER_VECTOR=ON` 时编译并注册至 CTest）
* `examples/l1_vector_diagnostics/main.cc` — L1 矢量能力综合诊断与展示 Headless 示例（仅 `MCUI_BUILD_HEADLESS=ON` 且 `MCUI_RENDER_VECTOR=ON` 时构建）

### 2.2 修改文件
* `CMakeLists.txt` — `MCUI_RENDER_VECTOR` 开启时将 `src/render/vector_path.cc`、`src/render/vector_rasterizer.cc` 加入 `mcui_render`（及 ESP-IDF `mcui_srcs`）；开启时注册 `test_vector` 与 `l1_vector_diagnostics`；关闭时彻底排除矢量 `.cc`
* `include/mooncake_ui/render/draw_cmd.h` — `#if defined(MCUI_RENDER_VECTOR)` 下扩展 `CmdType::kFillPath`、`CmdType::kStrokePath` 与 `DrawCmd::payload.vector_path`
* `include/mooncake_ui/render/canvas.h` — `#if defined(MCUI_RENDER_VECTOR)` 下扩展 `ClipGuard`（保存/恢复 `alpha_mask` 状态）及 `Canvas::SetAlphaMask`、`ClearAlphaMask`、`FillPath`、`StrokePath`
* `include/mooncake_ui/render/rasterizer.h` — `IRasterizer` 增加带默认实现的 `PrepareFrame(const DisplayList& list, const Rect& viewport)`
* `include/mooncake_ui/render/software_rasterizer.h` — `#if defined(MCUI_RENDER_VECTOR)` 下增加 `SetVectorScratch`、`VectorScratchCapacityBytes`、`LastVectorScratchPeakBytes` 与 `PrepareFrame` 覆写
* `src/render/display_list.cc` — `DrawCmdContentEquals` 支持 `kFillPath` / `kStrokePath`（严禁解引用上一帧指针）
* `src/render/dirty_tracker.cc` — `kFillPath` / `kStrokePath` 变更时使用旧/新 `bounds` 触发完整脏区（不因窄 `dirty_hint` 漏刷）
* `src/render/canvas.cc` — 实现 `SetAlphaMask`/`ClearAlphaMask`/`FillPath`/`StrokePath` 与 `ClipGuard` 蒙版恢复
* `src/render/compositor.cc` — `RenderFrame` 与 `RenderToSurface` 在首次 `BeginFrame`/`Present`/清屏前调用 `rasterizer_.PrepareFrame(...)`；`Covers` 对矢量命令保守返回 `false`；`SourceBytes` 检查矢量 `kPattern` 与 `alpha_mask` 的字节区间防读写别名
* `src/render/software_rasterizer.cc` — 分发 `kFillPath`/`kStrokePath` 至矢量模块并实现 `PrepareFrame`

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 模块裁剪隔离不变量
* **`MCUI_RENDER_VECTOR` 关闭时（默认）**：
  * `src/render/vector_path.cc` 与 `src/render/vector_rasterizer.cc` **不得编入** `mcui_render`（CMake 与 ESP-IDF 均须物理排除）。
  * `DrawCmd`、`ClipGuard`、`Canvas`、`SoftwareRasterizer` 内存布局与 Spec 13 保持完全一致，链接产物（`libmcui_render.a` / 固件 ELF）中**零矢量符号**。
* **`MCUI_RENDER_VECTOR` 开启时（`MCUI_RENDER_VECTOR=1`）**：
  * 全部矢量 API、命令类型与光栅实现激活，且核心静态库（`mcui_render` / `mcui_core` / `mcui_kit`）依然保持**零堆分配符号**（无 `malloc`/`calloc`/`realloc`/`free`/`operator new`）。

### 3.2 `vector.h` 核心数据结构

```cpp
#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/matrix.h"
#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

struct RectF {
  float left = 0.0f;
  float top = 0.0f;
  float right = 0.0f;
  float bottom = 0.0f;

  constexpr bool Empty() const { return left >= right || top >= bottom; }
};

enum class PathVerb : uint8_t {
  kMoveTo = 0,
  kLineTo = 1,
  kQuadTo = 2,
  kCubicTo = 3,
  kClose = 4,
};

struct PathView {
  const PathVerb* verbs = nullptr;
  const PointF* points = nullptr;
  uint16_t verb_count = 0;
  uint16_t point_count = 0;

  constexpr bool Empty() const { return verb_count == 0; }
  bool Valid() const;
  RectF ComputeBounds() const;
};

class PathBuilder {
 public:
  PathBuilder() = default;
  PathBuilder(PathVerb* verbs, std::size_t verb_capacity, PointF* points,
              std::size_t point_capacity);

  void Clear();
  bool MoveTo(float x, float y);
  bool LineTo(float x, float y);
  bool QuadTo(float cx, float cy, float x, float y);
  bool CubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y);
  bool Close();

  bool AddRect(float x, float y, float w, float h);
  bool AddRoundRect(float x, float y, float w, float h, float rx, float ry);
  bool AddCircle(float cx, float cy, float r);
  bool AddEllipse(float cx, float cy, float rx, float ry);
  bool AddPolygon(const PointF* pts, std::size_t count, bool close = true);

  PathView View() const;
  bool Overflowed() const;
  std::size_t VerbCount() const;
  std::size_t PointCount() const;

 private:
  PathVerb* verbs_ = nullptr;
  std::size_t verb_capacity_ = 0;
  std::size_t verb_count_ = 0;
  PointF* points_ = nullptr;
  std::size_t point_capacity_ = 0;
  std::size_t point_count_ = 0;
  bool overflowed_ = false;
};

enum class FillRule : uint8_t {
  kNonZero = 0,
  kEvenOdd = 1,
};

enum class LineCap : uint8_t {
  kButt = 0,
  kRound = 1,
  kSquare = 2,
};

enum class LineJoin : uint8_t {
  kMiter = 0,
  kRound = 1,
  kBevel = 2,
};

struct StrokeStyle {
  float width = 1.0f;
  float miter_limit = 4.0f;
  LineCap cap = LineCap::kButt;
  LineJoin join = LineJoin::kMiter;
};

enum class SpreadMode : uint8_t {
  kClamp = 0,
  kRepeat = 1,
  kReflect = 2,
};

enum class TileMode : uint8_t {
  kClamp = 0,
  kRepeat = 1,
  kMirror = 2,
};

struct GradientStop {
  float offset = 0.0f;
  Color color{};
};

struct LinearGradient {
  static constexpr std::size_t kMaxStops = 8;

  PointF p0{};
  PointF p1{};
  GradientStop stops[kMaxStops]{};
  uint8_t stop_count = 0;
  SpreadMode spread = SpreadMode::kClamp;
  Matrix2D local_transform = Matrix2D::Identity();
};

struct RadialGradient {
  static constexpr std::size_t kMaxStops = 8;

  PointF center{};
  float radius = 0.0f;
  GradientStop stops[kMaxStops]{};
  uint8_t stop_count = 0;
  SpreadMode spread = SpreadMode::kClamp;
  Matrix2D local_transform = Matrix2D::Identity();
};

struct SurfacePattern {
  SurfaceView surface{};
  Matrix2D local_transform = Matrix2D::Identity();
  TileMode tile_x = TileMode::kClamp;
  TileMode tile_y = TileMode::kClamp;
  SampleMode sample_mode = SampleMode::kBilinear;
};

enum class PaintType : uint8_t {
  kSolid = 0,
  kLinearGradient = 1,
  kRadialGradient = 2,
  kPattern = 3,
};

struct Paint {
  PaintType type = PaintType::kSolid;
  Color color{};
  union {
    const LinearGradient* linear;
    const RadialGradient* radial;
    const SurfacePattern* pattern;
  } shader{nullptr};

  static constexpr Paint Solid(Color c) { return {PaintType::kSolid, c, {nullptr}}; }
  static constexpr Paint Linear(const LinearGradient* grad) {
    Paint p{};
    p.type = PaintType::kLinearGradient;
    p.shader.linear = grad;
    return p;
  }
  static constexpr Paint Radial(const RadialGradient* grad) {
    Paint p{};
    p.type = PaintType::kRadialGradient;
    p.shader.radial = grad;
    return p;
  }
  static constexpr Paint Pattern(const SurfacePattern* pat) {
    Paint p{};
    p.type = PaintType::kPattern;
    p.shader.pattern = pat;
    return p;
  }
};

struct VectorScratch {
  void* data = nullptr;
  std::size_t size_bytes = 0;

  constexpr bool Valid() const { return data != nullptr && size_bytes > 0; }
};

}
```

#### `PathView::Valid()` 与点数契约
* 每个 `PathVerb` 消耗的点数固定为：
  * `kMoveTo`：1 点
  * `kLineTo`：1 点
  * `kQuadTo`：2 点（控制点 + 终点）
  * `kCubicTo`：3 点（控制点 1 + 控制点 2 + 终点）
  * `kClose`：0 点
* `PathView::Valid()` 仅在满足以下全部条件时返回 `true`：
  1. `verb_count > 0` 且 `verbs != nullptr`；
  2. 全部 verb 消耗点数总和严格等于 `point_count`（若 `point_count > 0` 则 `points != nullptr`）；
  3. 第一个 verb 为 `kMoveTo`（避免无起点的裸线段/曲线）；
  4. 所有用到的点坐标均为有限浮点（`std::isfinite`）。
* `PathBuilder::AddRoundRect` 需将 `rx`、`ry` 夹紧至 `[0, w/2]` 与 `[0, h/2]`，用 4 段三次贝塞尔近似（经典系数 `kappa = 0.5522847498f`），当 `rx == 0 || ry == 0` 退化为矩形。`AddCircle` / `AddEllipse` 同样使用 4 段三次贝塞尔闭合曲线。

### 3.3 `DrawCmd` 扩展与语义快照不变量（`#if defined(MCUI_RENDER_VECTOR)`）

```cpp
enum class CmdType : uint8_t {
  kFillRect = 0,
  kRoundRect = 1,
  kLine = 2,
  kArc = 3,
  kText = 4,
  kBlit = 5,
  kAlphaMask = 6,
  kBlitSurface = 7,
#if defined(MCUI_RENDER_VECTOR)
  kFillPath = 8,
  kStrokePath = 9,
#endif
};
```

在 `DrawCmd::payload` 联合体中新增：
```cpp
#if defined(MCUI_RENDER_VECTOR)
    struct {
      PathView path;
      Paint paint;
      StrokeStyle stroke;
      Matrix2D transform;
      SurfaceView alpha_mask;
      Point alpha_mask_origin;
      uint32_t alpha_mask_version;
      uint64_t paint_hash;
      FillRule fill_rule;
      uint8_t opacity;
    } vector_path;
#endif
```

**不变量（严守 L1 v2 §3.2 铁律）**：
1. **绝不解引用上一帧指针**：`DrawCmdContentEquals(a, b)` 对 `kFillPath` / `kStrokePath` 仅比较值字段（`bounds`、`clip`、`z_layer`、`content_version`、`blend_mode`、`dither`、`transform`、`fill_rule`、`opacity`、`stroke`、`paint.type`、`paint.color`、`paint.shader` 指针值、`paint_hash`、`path.verbs`/`path.points` 指针与计数、`alpha_mask` 元数据与 `alpha_mask_origin`/`alpha_mask_version`），**严禁解引用 `a` 或 `b` 中的任何指针**。
2. **`paint_hash` 录制期预计算**：在 `Canvas::FillPath` / `Canvas::StrokePath` 录制时，针对 live 的 `Paint`（及其指向的 `LinearGradient` / `RadialGradient` / `SurfacePattern` 的全部有效字段与 stops）计算 64 位 FNV-1a 哈希写入 `paint_hash`。调用方修改可变 `Path`、可变 `Gradient` 或可变 `SurfacePattern` 内容时仍须递增 `content_version`（作为防碰撞与地址复用的权威版本）。
3. **保守设备空间 `bounds`**：
   * `FillPath`：将 `path.ComputeBounds()` 经 `effective_transform`（`Canvas::Transform() * local_transform`）映射到设备空间后外扩 `1 px`（抗锯齿足迹），再与 `ClipBounds()` 求交。
   * `StrokePath`：先在局部空间按最大描边半宽 `half_w = stroke.width * 0.5f` 外扩（`kMiter` 按 `half_w * std::max(1.0f, stroke.miter_limit)`，其余按 `half_w * 1.42f` 保守覆盖方头/圆头），再经 `effective_transform` 映射并外扩 `1 px`，与 `ClipBounds()` 求交。
   * 若存在激活的 `alpha_mask`，再与 `{mask_origin.x, mask_origin.y, alpha_mask.width, alpha_mask.height}` 求交（因为蒙版外覆盖度恒为 0）。
4. **遮挡剔除**：`Compositor` 的 `Covers()` 对 `kFillPath` / `kStrokePath` 始终返回 `false`（矢量轮廓边界与抗锯齿边缘不可假定覆盖整个外接矩形）。

### 3.4 `Canvas` 与 `ClipGuard` 扩展（`#if defined(MCUI_RENDER_VECTOR)`）

```cpp
// ClipGuard 额外保存以下字段（仅 MCUI_RENDER_VECTOR 开启时存在）：
  SurfaceView saved_alpha_mask{};
  Point saved_alpha_mask_origin{};
  uint32_t saved_alpha_mask_version = 0;

// Canvas 新增接口（仅 MCUI_RENDER_VECTOR 开启时存在）：
  bool SetAlphaMask(const SurfaceView& alpha8_mask, Point origin = {},
                    uint32_t mask_version = 0);
  void ClearAlphaMask();

  bool FillPath(uint32_t id, const PathView& path, const Paint& paint,
                FillRule fill_rule = FillRule::kNonZero,
                const Matrix2D& local_transform = Matrix2D::Identity(),
                uint32_t content_version = 0,
                BlendMode blend = BlendMode::kSrcOver,
                uint8_t opacity = 255, bool dither = false,
                const Rect& dirty_hint = {});

  bool StrokePath(uint32_t id, const PathView& path, const Paint& paint,
                  const StrokeStyle& stroke,
                  const Matrix2D& local_transform = Matrix2D::Identity(),
                  uint32_t content_version = 0,
                  BlendMode blend = BlendMode::kSrcOver,
                  uint8_t opacity = 255, bool dither = false,
                  const Rect& dirty_hint = {});
```

* `SetAlphaMask` 仅接受 `alpha8_mask.Valid() && alpha8_mask.format == PixelFormat::kAlpha8`，非法时返回 `false` 且不修改当前蒙版；`EnterClipScope` 保存当前蒙版，`ExitClipScope` 精确恢复。
* `FillPath` / `StrokePath` 在录制前校验：
  * `path.Valid()`；
  * `effective_transform = Matrix2D::Multiply(transform_, local_transform)` 有限；
  * `Paint` 合法（`kLinearGradient` 需 `shader.linear != nullptr`、`stop_count >= 2 && stop_count <= 8`、坐标与 offset 有限且非退化或退化有定义见 §4；`kRadialGradient` 需 `shader.radial != nullptr`、`stop_count >= 2 && stop_count <= 8`、`radius >= 0`；`kPattern` 需 `shader.pattern != nullptr && shader.pattern->surface.Valid()` 且局部矩阵有限）；
  * `StrokePath` 额外要求 `std::isfinite(stroke.width) && stroke.width > 0.0f && std::isfinite(stroke.miter_limit) && stroke.miter_limit >= 1.0f`；
  * `opacity == 0` 或最终 `bounds.Empty()` 时按无可见像素处理：不写入无效命令并返回 `true`（与 `BlitSurface` 一致）；参数非法时返回 `false` 且不修改 `DisplayList`。

### 3.5 `IRasterizer` 与 `SoftwareRasterizer` 扩展

```cpp
// include/mooncake_ui/render/rasterizer.h
class IRasterizer {
 public:
  virtual ~IRasterizer() = default;
  virtual RenderStatus PrepareFrame(const DisplayList& list, const Rect& viewport) {
    (void)list;
    (void)viewport;
    return RenderStatus::kOk;
  }
  virtual void FillRectRaw(const Surface& target, const Point& target_origin,
                           const Rect& clip_screen, Color color, const IMaskSpanProvider* mask) = 0;
  virtual void Draw(const Surface& target, const Point& target_origin, const Rect& clip_screen,
                    const DrawCmd& cmd, const IMaskSpanProvider* mask) = 0;
};
```

```cpp
// include/mooncake_ui/render/software_rasterizer.h
class SoftwareRasterizer : public IRasterizer {
 public:
#if defined(MCUI_RENDER_VECTOR)
  void SetVectorScratch(VectorScratch scratch);
  std::size_t VectorScratchCapacityBytes() const;
  std::size_t LastVectorScratchPeakBytes() const;
  RenderStatus PrepareFrame(const DisplayList& list, const Rect& viewport) override;
#endif
  void FillRectRaw(const Surface& target, const Point& target_origin, const Rect& clip_screen,
                   Color color, const IMaskSpanProvider* mask) override;
  void Draw(const Surface& target, const Point& target_origin, const Rect& clip_screen,
            const DrawCmd& cmd, const IMaskSpanProvider* mask) override;
};
```

#### `PrepareFrame` 与 `VectorScratch` 铁律
1. 若 `list` 中在 `viewport` 内没有任何可见的 `kFillPath` / `kStrokePath` 命令，`PrepareFrame` 立即返回 `RenderStatus::kOk`（不要求配置 `VectorScratch`）。
2. 若存在可见矢量命令：
   * 重置 `last_vector_scratch_peak_bytes_ = 0`；
   * 校验 `scratch_.Valid()` 且至少能容纳当前 `viewport.width` 对应的扫描行覆盖度缓冲与基础边表；
   * 逐条对可见矢量命令执行有界几何展开（曲线细分 + 描边轮廓生成 + 边表计数，每条命令结束后复位 scratch 指针并更新峰值高水位）；
   * 任一步超出 `scratch_.size_bytes` 即刻返回 `RenderStatus::kScratchExhausted`——此时 `Compositor::RenderFrame` **尚未调用 `backend_.BeginFrame()` 或 `Present()`**，`RenderToSurface` **尚未清屏或改写 `target`**。
3. 实际 `Draw()` 阶段复用同一确定性展开与分块扫描逻辑，绝不动态分配内存；单次调用若因直接绕过 `PrepareFrame` 导致 scratch 不足，安全中止绘制不越界写入。

### 3.6 渲染语义与跨格式一致性契约
1. **几何优先覆盖度积分（Fill-Rule-First AA）**：
   * 必须**先按局部环绕数或奇偶性确定填充区间，再积分像素 `[x, x+1) × [y, y+1)` 的覆盖度**，严禁先将整像素内多条边的有向面积相加再套用填充规则。
   * 推荐且合标的有界实现：每像素行使用不少于 `8` 条垂直子扫描线（`y_s = y + (s + 0.5f) / N`，`N >= 8`）；在每条子扫描线上求全部活动边交点 `(x, dir)` 并按 `x` 升序排序，从左至右维护整数环绕数 `winding += dir`；仅对满足 `kNonZero`（`winding != 0`）或 `kEvenOdd`（`(winding & 1) != 0`）的水平区间 `[x_i, x_{i+1}]` 精确积分像素内水平重叠宽度并除以 `N` 累加（或采用等价的精确二维区间积分），最终覆盖度 `cov` 夹紧至 `[0.0f, 1.0f]` 并四舍五入量化至 `uint8_t` `[0, 255]`。
   * 有效最终覆盖度 = `cov * opacity / 255`，若存在 `alpha_mask` 再乘以 `mask_cov / 255`（蒙版矩形外 `mask_cov = 0`）。
   * **MCU 热路径算术与边表裁剪**：光栅器内部几何展开、边表与子扫描线交点计算统一采用单精度 `float`（匹配 ESP32/Cortex-M4F 单精度硬件 FPU，避免软件模拟 `double`），边结构预计算斜率 `dx/dy` 消除子扫描线除法，并在 `RasterizeVector` 阶段按 `clip` 垂直范围剔除无关边、按 `y_min` 排序维护活动边窗口，在严格保持直写与条带逐字节一致的前提下最小化 MCU 帧时。
2. **着色坐标系**：
   * 渐变与图案在**路径局部坐标系**下定义，经 `effective_transform * paint.local_transform` 逆变换将设备像素中心 `(x + 0.5f, y + 0.5f)` 映射回着色空间采样。若合成着色矩阵不可逆，安全跳过绘制不产生 NaN。
   * 渐变色标按 `offset` 升序插值（录制或采样前对 `stops[0..stop_count-1]` 稳定排序或要求夹紧 `[0, 1]`，重复 offset 形成硬切边不除零）。
   * 线性渐变 `p0 == p1` 退化为末色标纯色；径向渐变 `radius <= 0` 退化为末色标纯色。
3. **四类目标像素格式直出**：
   * `kRgb565` / `kRgb565Swapped`：着色器输出直出 RGBA 后与有效覆盖度结合，按 `kSrcOver` / `kSrc` 混合写回 16-bit（`dither = true` 时使用与 Spec 13 相同的设备绝对坐标 `(x, y)` 4×4 Bayer 抖动，量化后再按需字节交换）。
   * `kArgb8888`（预乘 Alpha）：严格遵循预乘公式，`kSrc` 写入预乘源像素（允许清成透明），`kSrcOver` 执行 `out = src_premul + dst_premul * (255 - src_a) / 255`。
   * `kAlpha8`：仅取有效源 Alpha（`paint_a * cov / 255`），`kSrc` 直接写入，`kSrcOver` 执行 `out = src_a + dst_a * (255 - src_a) / 255`。
4. **直写与条带逐像素一致**：同一 `DisplayList` 分别以 `kDirectBuffer` 与 `kPartialStrip`（任意条带高度如 16 px、32 px）渲染，输出帧必须**逐字节完全一致**。

---

## 4. 边界条件与错误处理

* **无异常（`-fno-exceptions`）**：所有构造与构建函数均通过 `bool` 或 `RenderStatus` 显式报错。
* **`PathBuilder` 溢出**：容量不足时返回 `false`，置位 `overflowed_ = true`，已写入的此前合法指令保持不变且绝不越界写内存。
* **非有限数值**：`NaN` / `Inf` 坐标、矩阵、线宽、半径、色标偏移一律在 `PathBuilder` / `Canvas` 入口拒绝返回 `false`。
* **奇异矩阵**：`effective_transform` 行列式接近 0 时：
  * 填充面积为 0，安全不绘制（不崩溃、不除零）；
  * 描边/渐变逆矩阵失败时安全跳过，不产生未定义行为。
* **极短/退化线段与尖角 Miter**：
  * 闭合或开放路径中长度为 0 的连续点跳过线段方向计算；孤立零长子路径在 `kRound`/`kSquare` 线帽下安全退化，不除零。
  * 尖角夹角过小导致 miter 长度超过 `stroke.width * 0.5f * stroke.miter_limit` 时自动回退为 `kBevel` 连接。
* **`VectorScratch` 耗尽**：
  * 复杂路径（如高密度折线/多曲线/粗描边）超出 `VectorScratch` 容量时，在 `PrepareFrame` 阶段立即返回 `RenderStatus::kScratchExhausted`，保证 `BeginFrame` / `Present` 零调用。
* **读写别名**：
  * `RenderToSurface` 中 `kFillPath` / `kStrokePath` 引用的 `SurfacePattern::surface` 或 `alpha_mask` 若与 `target` 字节区间重叠，返回 `RenderStatus::kInvalidConfig`。
* **条带模式局部脏区**：
  * 矢量命令位置、变形（`content_version` 递增）、渐变内容（`paint_hash` 或 `content_version` 变化）、蒙版（`alpha_mask_version` 变化）更新时，`DirtyTracker` 必须将旧 `bounds` 与新 `bounds` 全部纳入脏区。

---

## 5. L1 矢量能力综合诊断与展示示例（`examples/l1_vector_diagnostics/main.cc`）

作为本 Spec 的端到端视觉、功能覆盖与性能验收载体，在 `320×240` 暗色 Studio 面板上构建结构清晰、高可读性的纯矢量诊断展示页（零依赖 Spec 16 运行时 TTF）：
1. **画面与测试覆盖矩阵（须同时直观可目测校验）**：
   * **矢量仪表与实时波形区（主视图）**：含渐变进度弧（`LinearGradient` + Bayer 抖动 + `LineCap::kRound`）、旋转刻度（`Matrix2D` + `LineCap::kButt`）、旋转尖角指针（`LineJoin::kMiter`）、径向渐变中心帽（`RadialGradient` + Bayer 抖动），以及由 `RenderToSurface` 生成的 `Alpha8` 圆角矢量蒙版裁切的实时三次贝塞尔波形与半透明渐变面积填充。
   * **填充规则对比标本**：并排展示完全相同的自交五角星（或同心孔洞路径），左侧 `FillRule::kNonZero`（实心中心）、右侧 `FillRule::kEvenOdd`（镂空中心），一眼验证填充规则差异。
   * **描边几何标本**：同屏展示 `LineCap::kButt`/`kRound`/`kSquare`（带端点参考线便于目测外延）与 `LineJoin::kMiter`/`kRound`/`kBevel` 锐角折线。
   * **高级着色标本**：含离屏 `RenderToSurface` 到预乘 `ARGB8888` 绘制的矢量纹理块作为 `PaintType::kPattern`（`TileMode::kRepeat` + 局部矩阵），以及开启 Bayer 抖动的 `SpreadMode::kReflect` 线性渐变色块。
2. **4 帧状态与一致性验收**：
   * **Frame 1**：全帧首绘（`status = ok`、`full_frame = true`）。
   * **Frame 2**：仅更新主视图指针旋转与波形控制点原地形变（`content_version` 递增），验证局部脏区仅覆盖主视图，右侧标本卡片 0 像素重绘。
   * **Frame 3**：仅更新右侧高级着色标本的图案/渐变矩阵（`paint_hash`/`content_version` 变化），验证局部脏区精确落在单张标本卡内。
   * **Frame 4**：与 Frame 3 完全一致，验证稳态返回 `RenderStatus::kIdle`（0 脏像素）。
   * 全部 4 帧须同时以 `kDirectBuffer` 与 `kPartialStrip`（`320×16` 双条带）渲染并断言**逐字节完全一致**；输出 Headless PNG、脏区可视化图与 JSON 诊断（含 `status`、`dirty_pixels`、`replayed_pixels`、`scratch_peak_bytes`、`direct_strip_equal`）。

---

## 6. 可执行验收标准（Acceptance Criteria）

### 6.1 构建与模块裁剪验证
1. **默认配置（`MCUI_RENDER_VECTOR=OFF`）**：
   * `cmake --preset headless` 与 `cmake --build --preset headless` 零警告，`ctest --preset headless --output-on-failure` 全部 11 个既有测试全绿。
   * 既有 3 个示例（`l1_basic_dial`、`l2_headless_panel`、`l3_settings_demo`）输出与 v0.7 基线逐字节一致。
   * 使用 `nm` 检查 `libmcui_render.a`：**0 个**矢量模块符号（`PathBuilder`、`FillPath`、`StrokePath`、`SetVectorScratch` 等），且核心库无堆分配符号。
2. **开启矢量模块（`MCUI_RENDER_VECTOR=ON`）**：
   * Headless 构建（`-DMCUI_RENDER_VECTOR=ON`）零警告；`ctest --output-on-failure` 全绿（含 `test_vector`）。
   * ASan + UBSan 构建并跑通全部单测（含 `test_vector`）。
   * WASM 构建（开启与关闭 `MCUI_RENDER_VECTOR`）零警告。
   * ESP-IDF `esp32`（无 PSRAM 配置）分别以 `CONFIG_MCUI_RENDER_VECTOR=n` 和 `=y` 完整构建零警告，并在 `[HANDOFF]` 中报告两者的 **Flash 增量（`.text` + `.rodata`）**、**静态 RAM 增量（`.bss` + `.data`）** 以及 `l1_vector_diagnostics` 的 **`LastVectorScratchPeakBytes()`**。
   * 使用 `nm` 检查 `MCUI_RENDER_VECTOR=ON` 时的 `libmcui_render.a`：**零堆分配符号**（`malloc`/`calloc`/`realloc`/`free`/`_Znwm`/`_Znam` 等）。

### 6.2 `test_vector` 单元测试必测项
1. `PathBuilder` 正常构建、几何辅助（`AddRect`/`AddRoundRect`/`AddCircle`/`AddEllipse`/`AddPolygon`）、非法输入拒绝与容量溢出保护（绝不越界）。
2. `FillPath`：`kNonZero` 与 `kEvenOdd` 区分（同心圆环孔洞、五角星自交区域中心差异校验，以及**两个同向且完全重合的子路径各覆盖同一像素左半边 `[px, px + 0.5)`**：`kNonZero` 量化覆盖度须落在 `127..128`，`kEvenOdd` 须严格为 `0`）。
3. `StrokePath`：三种 `LineCap`、三种 `LineJoin`（含尖角触发 `miter_limit` 回退 `kBevel`）及极短/退化段安全性。
4. `Paint`：`kSolid`、`kLinearGradient`（3 种 `SpreadMode` + Bayer 抖动）、`kRadialGradient`、`kPattern`（3 种 `TileMode` + 局部矩阵）。
5. 四种目标格式：`kRgb565`、`kRgb565Swapped`、预乘 `kArgb8888`（含透明背景 + `kSrc` / `kSrcOver`）、`kAlpha8`。
6. `Alpha8` 矢量蒙版：`RenderToSurface` 绘制矢量蒙版至 `kAlpha8` → `Canvas::SetAlphaMask` 裁切渐变填充，验证蒙版外像素完全不受影响、`ClipGuard` 退出后蒙版正确恢复、`RenderToSurface` 蒙版/图案读写别名返回 `kInvalidConfig`。
7. 动态变形与 Diff：原地形变路径顶点并递增 `content_version` 触发局部刷新；不变时返回 `kIdle`；修改上一帧 arena 内存后对比新帧在 ASan 下零 UAF。
8. 条带一致性：包含曲线、描边、渐变抖动、蒙版的场景在 `kDirectBuffer` 与 `kPartialStrip`（`320×16`）下逐字节一致。
9. `VectorScratch` 耗尽：给极小 scratch，断言 `Compositor::RenderFrame` 返回 `RenderStatus::kScratchExhausted` 且 `BeginFrame` / `Present` 调用次数为 **0**；`RenderToSurface` 返回 `kScratchExhausted` 且目标表面像素保持未改动。

### 6.3 代码红线
* 全部非 `examples/` C/C++ 文件**零注释**（包括新增的 `vector.h`、`vector_path.cc`、`vector_rasterizer.cc`、`test_vector.cc`）。
* 严格保持单向依赖：`mcui::kit -> mcui::core -> mcui::render -> HAL/Backend`。
* `git diff --check` 无尾随空白错误；全部新增源码为原创纯 MIT，无任何非白名单许可文件。

---

## 7. 变更日志（Changelog）

* **2026-11-22 (Accepted)**：通过 Architect 独立验收（Headless OFF/ON、ASan/UBSan、WASM、ESP-IDF esp32 无 PSRAM 与 M5Stack Core2 真机实测全绿，归档至 `docs/specs/archive/`）。
* **2026-11-22 (Rev 4)**：将示例目录与 CMake 目标从 `l1_vector_splash` 更名为 `l1_vector_diagnostics` 以消除命名误导；并在 §3.6.1 明确 MCU 光栅热路径使用单精度 `float`、预计算边斜率、`clip` 垂直裁剪与活动边扫描优化。
* **2026-11-22 (Rev 3)**：修订 §1.1 第 7 项、§2.1 与 §5，将 `l1_vector_splash` 升级为高测试价值的 L1 矢量能力综合诊断与展示 Demo（覆盖 `kNonZero`/`kEvenOdd`、全套 `LineCap`/`LineJoin`、`ARGB8888` 离屏 `SurfacePattern`、`SpreadMode::kReflect`、`Alpha8` 蒙版裁切、原地形变局部脏区与第 4 帧稳态 `kIdle`）。
* **2026-11-22 (Rev 2)**：采纳 `[SPEC_BLOCKER]` 方案 2，修订 §1.1、§2.1、§3.6.1 与 §6.2：冻结“先按局部环绕/奇偶规则确定填充区间，再积分像素覆盖度”语义（推荐 ≥8 条垂直子扫描线 + 精确水平区间积分），并将同向重合半像素双子路径案例纳入 `test_vector` 必测项。
* **2026-11-22 (Rev 1)**：初版冻结为 `Ready`，落实 `docs/L1_ARCHITECTURE.md`（Rev 2）§3.4 与 §5 的 Spec 14 全部契约。
