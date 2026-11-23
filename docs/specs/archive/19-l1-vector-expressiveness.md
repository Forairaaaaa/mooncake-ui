# Spec 19: L1 矢量表达力增强与扫掠渐变（`MCUI_RENDER_VECTOR`）

* **Spec 编号**：19
* **状态**：`Accepted`
* **所属 Phase**：L1 v1.x Phase 3（v1.3）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/DESIGN_SYSTEM.md`、`docs/L1_ENHANCEMENT_PROPOSAL.md`（Rev 4）、`docs/ARCHITECTURE.md`（v1.2）
* **依赖的已验收 Spec**：`docs/specs/archive/14-l1-vector-engine.md`（矢量引擎基线）、`docs/specs/archive/17-l1-ergonomics-nineslice.md`（`IAllocator` 基线，commit `634f4dd`）；所有新增能力严格归属 `MCUI_RENDER_VECTOR` 开关，关闭时零编译单元、零符号开销、`sizeof(DrawCmd)` 零增长

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 本期范围
落实 `docs/L1_ENHANCEMENT_PROPOSAL.md`（Rev 4）第三期目标，在保持纯 MIT、核心静态库零隐式堆分配与有界 `VectorScratch` 帧前预检契约的前提下，补齐现代 MCU 仪表与动效高频矢量表达能力：

1. **原子化 SVG 1.1 路径解析（`PathBuilder::AddSvgPath`）与托管路径（`OwnedPath`）**：
   * 在 `PathBuilder` 新增 `AddSvgPath(const char* d, std::size_t length)` 及 C 字符串便捷重载，完整支持 SVG 1.1 Path Data 全部 20 条命令（`M/m`、`L/l`、`H/h`、`V/v`、`C/c`、`S/s`、`Q/q`、`T/t`、`A/a`、`Z/z`）、紧凑数字/无分隔弧标志位、`A/a` 4 种 `(large_arc, sweep)` 组合与每段 `<= 90°` 三次贝塞尔曲线转换。
   * 严格原子回滚：任一语法错误、非有限数值或容量耗尽均将 `PathBuilder` 恢复至调用前游标；**仅容量耗尽置 `Overflowed() == true`**，语法错误不得污染 `Overflowed()`。
   * 新增基于 `IAllocator` 的托管路径 `OwnedPath`（`Create`、`CreateFromSvg`、`Reserve`、`Destroy`、`Version`、`MarkDirty`），扩容与重建均采用“先构建新存储成功后整体替换”策略（失败 0 泄漏且保留旧内容与版本号）。
2. **外置 `StrokePattern`（`Dash` 虚线 + `TrimPath` 路径裁剪）**：
   * 在 `StrokeStyle` 末尾以可空指针 `const StrokePattern* pattern = nullptr` 外置接入，严控 `sizeof(DrawCmd)` 体积膨胀；录制期将 `StrokePattern` 全部字段混入 `paint_hash`，`DrawCmdContentEquals` 严禁解引用上一帧 `pattern` 指针。
   * 冻结局部空间弧长与切分语义（含非均匀变换、开放/闭合子路径 `TrimPath` 跨零回绕接缝、`Dash` 奇数数组翻倍与独立切分次数硬上限 `kMaxDashIntervals = 4096` + 前向推进检查）。
   * **`PrepareFrame` 与 `Draw` 共用同一切分器**，确保 `VectorScratch` 恰好够 100% 通过、少 1 字节在首个 `BeginFrame`/`Present` 前返回 `RenderStatus::kScratchExhausted`。
3. **扫掠渐变（`ConicGradient`）**：
   * 扩展 `PaintType::kConicGradient` 与 `Paint::Conic(const ConicGradient*)`（不增加 `sizeof(Paint)`）。
   * 冻结数学约定：弧度制顺时针递增（`0` 指向 `+X`、`+π/2` 指向 `+Y`），支持正/负扫角、中心点、零扫角、分支切线、整圈 `2π`、`SpreadMode`（`kClamp`/`kRepeat`/`kReflect`）与绝对坐标 4×4 Bayer 有序抖动。
4. **诊断示例升级与 `$impeccable` 视觉验收**：
   * 升级 `examples/l1_vector_diagnostics/main.cc`，直观展示 `AddSvgPath`（含椭圆弧）、`ConicGradient` 扫掠渐变仪表环与 `StrokePattern`（`Dash` + 动态 `TrimPath`），校验 4 帧直写/`320×16` 双条带/独立全帧参考逐字节一致，并**必须使用 `$impeccable` 审查渲染截图并对照 `docs/DESIGN_SYSTEM.md` 打磨视觉细节**。

### 1.2 明确非目标
* **不实现**通用 `Alpha8` 蒙版下沉 Core、`TextLayout` 多行排版与离屏 `FilterDropShadow`（留待 Spec 20）。
* **不实现**完整 SVG DOM / XML 解析器（仅解析 SVG 1.1 Path `d` 属性字符串）。
* **不改动** `MCUI_RENDER_VECTOR=OFF` 时的 `sizeof(DrawCmd)`、符号表及任何既有非矢量示例输出。
* **不引入**任何第三方矢量/解析库（100% 纯 MIT 原创零堆实现）。

## 2. 目录与文件清单

### 2.1 修改文件
* `include/mooncake_ui/render/vector.h` — 新增 `PathBuilder::AddSvgPath` 重载、`OwnedPath`、`StrokePattern`、`StrokeStyle::pattern`、`ConicGradient`、`PaintType::kConicGradient`、`Paint::shader.conic` 与 `Paint::Conic(...)`
* `src/render/vector_path.cc` — 实现原子化 SVG 1.1 `AddSvgPath`、`OwnedPath`、`HashVectorPaint`（纳入 `ConicGradient`）与 `StrokePattern` 校验/哈希辅助
* `src/render/vector_rasterizer.cc` — 在 `PathOutline` 中集成 `TrimPath` + `Dash` 共用切分器（`PrepareFrame` 与 `Draw` 统一复用，含 `kMaxDashIntervals` 与前向检查）
* `src/render/canvas.cc` — `Canvas::StrokePath` 与 `PushPathCommand` 校验 `StrokePattern` 并将模式字段混入 `paint_hash`
* `src/render/display_list.cc` — `EqualPaint` 覆盖 `kConicGradient`；`EqualVector` 仅比较 `paint_hash` 与 `(stroke.pattern != nullptr)`，严禁解引用上一帧 `pattern` 指针
* `src/render/software_rasterizer.cc` — `VectorShader` 实现 `kConicGradient` 采样（含中心点、零扫角、分支切线、正/负扫角、整圈 `2π`、`SpreadMode` 与 Bayer 抖动）
* `tests/unit/test_vector.cc` — 补充 `AddSvgPath`、`OwnedPath`、`StrokePattern`（`Dash` + `TrimPath`）、`ConicGradient`、`sizeof(DrawCmd)` 报告、恰好够/少 1 B `VectorScratch` 边界与跨条带独立全帧参考图单测
* `examples/l1_vector_diagnostics/main.cc` — 融合展示 SVG 路径、扫掠渐变仪表环与虚线/裁剪动效，并完成 `$impeccable` 视觉复核

## 3. 公开 API、数据结构与核心不变量

### 3.1 `PathBuilder::AddSvgPath` 与 `OwnedPath`（`include/mooncake_ui/render/vector.h`）

```cpp
// PathBuilder 新增成员
bool AddSvgPath(const char* d, std::size_t length);
bool AddSvgPath(const char* d);

// OwnedPath（#if MCUI_RENDER_VECTOR，包含 allocator.h）
class OwnedPath {
 public:
  OwnedPath() = default;
  ~OwnedPath();

  OwnedPath(const OwnedPath&) = delete;
  OwnedPath& operator=(const OwnedPath&) = delete;
  OwnedPath(OwnedPath&& other) noexcept;
  OwnedPath& operator=(OwnedPath&& other) noexcept;

  RenderStatus Create(IAllocator& allocator, std::size_t verb_capacity,
                      std::size_t point_capacity,
                      MemoryDomain domain = MemoryDomain::kDefault);
  RenderStatus CreateFromSvg(IAllocator& allocator, const char* d, std::size_t length,
                             MemoryDomain domain = MemoryDomain::kDefault);
  RenderStatus CreateFromSvg(IAllocator& allocator, const char* d,
                             MemoryDomain domain = MemoryDomain::kDefault);
  RenderStatus Reserve(IAllocator& allocator, std::size_t verb_capacity,
                       std::size_t point_capacity,
                       MemoryDomain domain = MemoryDomain::kDefault);
  void Destroy();

  bool Valid() const;
  PathBuilder& Builder();
  const PathBuilder& Builder() const;
  PathView View() const;
  uint32_t Version() const;
  void MarkDirty();
  std::size_t VerbCapacity() const;
  std::size_t PointCapacity() const;

 private:
  IAllocator* allocator_ = nullptr;
  PathVerb* verbs_ = nullptr;
  PointF* points_ = nullptr;
  AllocRequest verbs_req_{};
  AllocRequest points_req_{};
  PathBuilder builder_{};
  uint32_t version_ = 0;
};
```

#### `AddSvgPath` 与 `OwnedPath` 核心不变量
1. **原子回滚与 `Overflowed()` 隔离**：
   * `AddSvgPath` 入口快照 `(verb_count_, point_count_, overflowed_)`。
   * 遇空指针返回 `false`（不改状态）；空串或仅空白字符返回 `true`（不写入命令）。
   * 遇语法错误（未知命令、首条非空白命令非 `M`/`m`、参数缺失/冗余、非法数字或非有限数值、连续逗号/孤立逗号、非法弧标志非 `'0'`/`'1'`）→ 恢复 `(verb_count_, point_count_, overflowed_)` 并返回 `false`（**绝不置 `overflowed_ = true`**）。
   * 遇容量不足或超过 `uint16_t` 上限 → 恢复 `(verb_count_, point_count_)`，置 `overflowed_ = true` 并返回 `false`。
2. **SVG 1.1 完整语法与 `A/a` 弧转换**：
   * 支持全部 20 条命令（`M/m/L/l/H/h/V/v/C/c/S/s/Q/q/T/t/A/a/Z/z`）、隐式重复命令（`M/m` 后继坐标对转 `L/l`）、紧凑数字（`10-5`、`.5.5`、`1e-3`）与紧凑弧标志位（`a10,10 0 0120,0`）。
   * `S/s` 仅在前一条命令为 `C/c/S/s` 时反射控制点；`T/t` 仅在前一条命令为 `Q/q/T/t` 时反射控制点；`Z/z` 将当前点重置为当前子路径起点。
   * `A/a` 按 W3C SVG 1.1 Appendix F.6 转换：起终点重合跳过；`rx == 0 || ry == 0` 退化为 `LineTo`；半径取绝对值并在过小时按 `lambda` 均匀放大；完整支持 4 种 `(large_arc, sweep)` 组合与旋转角；按每段扫角 `|Δθ| <= π/2`（`<= 90°`）拆分为 `1..4` 段 `kCubicTo`，整段生成前校验全部控制点与终点均有限。
3. **`OwnedPath` 强安全与版本**：
   * `Create`/`Reserve` 校验容量 `> 0 && <= UINT16_MAX`；先完成新缓冲分配与拷贝，成功后再释放旧缓冲并递增/初始化版本号（初始 `1`，回绕到 `0` 跳至 `1`）；任一步分配失败返回 `RenderStatus::kScratchExhausted`（0 泄漏且旧对象完好）。
   * `CreateFromSvg` 先无分配预扫校验语法并精确统计所需 `(verb_count, point_count)`（空路径或语法错误返回 `RenderStatus::kInvalidConfig` 且 0 分配），再按精确容量分配并写入；失败 0 泄漏且旧对象完好。

### 3.2 外置 `StrokePattern` 与 `StrokeStyle`（`include/mooncake_ui/render/vector.h`）

```cpp
struct StrokePattern {
  static constexpr std::size_t kMaxDashCount = 8;
  static constexpr std::size_t kMaxDashIntervals = 4096;

  float dashes[kMaxDashCount]{};
  uint8_t dash_count = 0;
  float dash_offset = 0.0f;
  float trim_start = 0.0f;
  float trim_end = 1.0f;
  float trim_offset = 0.0f;
};

struct StrokeStyle {
  float width = 1.0f;
  float miter_limit = 4.0f;
  LineCap cap = LineCap::kButt;
  LineJoin join = LineJoin::kMiter;
  const StrokePattern* pattern = nullptr;
};
```

#### `StrokePattern` 核心不变量
1. **录制期校验（`Canvas::StrokePath`）**：
   * `pattern == nullptr` 时与 Spec 14 行为逐字节一致。
   * `pattern != nullptr` 时校验：`dash_count <= kMaxDashCount`；所有 `dashes[0..dash_count-1]` 有限且 `>= 0.0f`；若 `dash_count > 0`，其总和有限且 `> 0.0f`；`dash_offset`/`trim_start`/`trim_end`/`trim_offset` 有限且 `trim_start, trim_end ∈ [0.0f, 1.0f]`；任一非法返回 `false`。
   * 若 `trim_start == trim_end`（零长度裁剪），通过校验后直接返回 `true` 且不写入命令。
   * 录制期仅将 `StrokePattern` 有效字段（`dash_count`、启用的 `dashes[0..dash_count-1]`、`dash_offset`、`trim_start`、`trim_end`、`trim_offset`）混入 `DrawCmd::payload.vector_path.paint_hash`（与既有 `HashGradient` 仅哈希 `stops[0..stop_count-1]` 保持一致，不哈希未启用的 `dashes[dash_count..7]`，避免未初始化槽位引起假阳性重绘）；`DrawCmdContentEquals` 仅比较 `paint_hash` 与 `(stroke.pattern != nullptr)`，**绝不解引用上一帧的 `pattern` 指针**。
2. **局部空间弧长与切分顺序冻结**：
   * 曲线压平与局部弧长累加均在路径局部空间完成（应用 `Matrix2D transform` 之前）；先执行 `TrimPath`，再对结果执行 `Dash`，最后将可见子段送入 `StrokeOutline`（内部转折画 `LineJoin`，子段端点画 `LineCap`，零长 `on` 段在 `LineCap != kButt` 时画 `DotCap`）。
   * **`TrimPath` 跨零与闭合接缝**：对每条总弧长 `L > 0` 的子路径，令 `s0 = min(trim_start, trim_end)`、`s1 = max(trim_start, trim_end)`、`span = s1 - s0`：
     * `span >= 1.0f`：完整保留原路径，闭合子路径保持闭合接缝（不切开）；
     * `0 < span < 1.0f`：令 `u0 = fmodf(s0 + trim_offset, 1.0f)`（负则 `+1.0f`），`u1 = u0 + span`：
       * `u1 <= 1.0f`：截取单段开口子路径 `[u0 * L, u1 * L]`；
       * `u1 > 1.0f`（跨零）：**闭合子路径**将 `[u0 * L, L]` 与 `[0, (u1 - 1.0f) * L]` 首尾连续拼接为单段开口子路径（`0` 点接缝保持 `LineJoin` 不插 cap）；**开放子路径**拆为 `[u0 * L, L]` 与 `[0, (u1 - 1.0f) * L]` 两段独立开口子路径。
   * **`Dash` 周期、相位方向与防死循环硬上限**：
     * 奇数 `dash_count` 自动重复拼接为 `2 * dash_count` 偶数周期；`dash_offset` 折叠至 `[0, period)`。**正 `dash_offset` 表示从周期起点向前消耗长度**（与 SVG `stroke-dashoffset` / Canvas2D `lineDashOffset` 一致，例如 `{6, 4}` 配 `dash_offset = 2` 时，起点立即进入首段实线剩余的 `4` 个单位，随后 `4` 间隙、`6` 实线循环）。
     * **裁剪后相位规则**：每条经 `TrimPath` 输出的子路径独立从 `phase = folded(dash_offset)` 起步；其中闭合路径跨零拼接成的单段在 `0` 接缝处连续推进不重置相位，开放路径跨零拆出的两段各自独立从 `phase` 起步。
     * 单条 `DrawCmd` 内累计切分间隔数超过 `StrokePattern::kMaxDashIntervals`（`4096`）或前向推进停滞（浮点数精度导致 `next <= current` 无法单调推进）时，立即中止并返回失败，由 `PrepareFrame` 映射为 `RenderStatus::kScratchExhausted`。
3. **单一路径切分器不变量**：`SoftwareRasterizer::PrepareFrame`（`MeasureVectorScratch`）与 `DrawVector`（`RasterizeVector`）必须调用**完全相同的切分器与轮廓生成器**，严禁另写估算公式；确保 `VectorScratch` 恰好够时 100% 渲染成功，少 1 字节时在首个 `BeginFrame`/`Present` 前返回 `RenderStatus::kScratchExhausted`。

### 3.3 `ConicGradient`（`include/mooncake_ui/render/vector.h`）

```cpp
struct ConicGradient {
  static constexpr std::size_t kMaxStops = 8;

  PointF center{};
  float start_angle_rad = 0.0f;
  float sweep_angle_rad = 2.0f * 3.14159265358979323846f;
  GradientStop stops[kMaxStops]{};
  uint8_t stop_count = 0;
  SpreadMode spread = SpreadMode::kClamp;
  Matrix2D local_transform = Matrix2D::Identity();
};

enum class PaintType : uint8_t {
  kSolid = 0,
  kLinearGradient = 1,
  kRadialGradient = 2,
  kPattern = 3,
  kConicGradient = 4,
};
```
* `Paint::shader` union 新增 `const ConicGradient* conic;`，新增静态工厂 `Paint::Conic(const ConicGradient* grad)`。

#### `ConicGradient` 数学与边界不变量
1. **方向约定**：屏幕空间（`+X` 向右、`+Y` 向下）弧度制顺时针递增，`0` 弧度指向 `+X`，`+π/2` 指向 `+Y`。
2. **零扫角（优先于中心点判定）**：先判定 `sweep_angle_rad == 0.0f`，成立时全图所有像素（含中心点 `dx == 0 && dy == 0`）统一返回排序后末色标 `stops[stop_count - 1].color`（与 `LinearGradient` 零长度、`RadialGradient` 零半径保持一致）。
3. **中心点**：当 `sweep_angle_rad != 0.0f` 且渐变局部坐标 `dx == 0.0f && dy == 0.0f` 时，确定返回排序后首色标 `stops[0].color`。
4. **角度折叠与分支切线**：
   * `theta = atan2f(dy, dx)`；
   * 若 `sweep_angle_rad > 0.0f`：将 `delta = theta - start_angle_rad` 规范化至 `[0, 2π)`，令 `value = delta / sweep_angle_rad`；
   * 若 `sweep_angle_rad < 0.0f`：将 `delta = start_angle_rad - theta` 规范化至 `[0, 2π)`，令 `value = delta / (-sweep_angle_rad)`；
   * 经过 `t = Spread(value, spread)` 与排序色标线性插值得到颜色，并支持绝对像素坐标 4×4 Bayer 有序抖动（与 `LinearGradient`/`RadialGradient` 一致）。

## 4. 边界条件与错误处理

* **无异常与零隐式堆**：核心静态库（`libmcui_render.a`、`libmcui_core.a`、`libmcui_kit.a`）在 `MCUI_RENDER_VECTOR=OFF/ON` 及全部组合下维持 **0 隐式堆分配符号**；`OwnedPath` 所有动态内存仅经外部 `IAllocator` 分配。
* **`VectorScratch` 精确 1 字节边界**：对含曲线 + `TrimPath` + `Dash` 的复杂路径，测量 `LastVectorScratchPeakBytes()` 后分别用 `peak` 字节与 `peak - 1` 字节测试 `Compositor::RenderFrame` 与 `RenderToSurface`：`peak` 字节必须返回 `RenderStatus::kOk`，`peak - 1` 字节必须返回 `RenderStatus::kScratchExhausted` 且 `BeginFrame`/`Present` 调用次数严格为 **0**。
* **上一帧指针生命周期安全（ASan）**：在帧间释放上一帧栈上/堆上的 `StrokePattern` 与 `ConicGradient` 后继续执行 Diff 与渲染，ASan 下零 UAF。
* **`sizeof(DrawCmd)` 透明审计**：在 `test_vector` 与 `[HANDOFF]` 中实测报告 `MCUI_RENDER_VECTOR=OFF`（64 位与 32 位）以及 `MCUI_RENDER_VECTOR=ON`（64 位与 32 位 ESP32/wasm32）的 `sizeof(DrawCmd)` 精确字节数。

## 5. 可执行验收标准（Acceptance Criteria）

### 5.1 构建、单测、零堆与跨平台验证
1. **ALL OFF（默认预设）**：`cmake --preset headless` 零警告构建，`ctest --preset headless` 全绿（**12/12**），既有默认示例输出与 v1.2 `634f4dd` 逐字节一致；`libmcui_render.a` 0 矢量符号、0 堆符号。
2. **仅开 `MCUI_RENDER_VECTOR=ON` 与交互组合（`VECTOR+TTF`、`VECTOR+EFFECTS`）及 ALL ON**：全部零警告构建、对应 `ctest` 全绿（ALL ON 为 **16/16**），核心归档 0 堆符号。
3. **ASan + UBSan（ALL ON）**：全套 **16/16** 单测零错误通过（含释放上一帧 `StrokePattern`/`ConicGradient` 后的 Diff UAF 测试）。
4. **WASM（ALL OFF 与 ALL ON）**：零警告构建，并在 `[HANDOFF]` 报告 `wasm32` 下 `sizeof(DrawCmd)`。
5. **ESP-IDF 5.4 `esp32` 无 PSRAM**：构建 `ALL OFF` 与单独开启 `CONFIG_MCUI_RENDER_VECTOR=y`（及 `ALL ON`），在 `[HANDOFF]` 报告 Flash / 静态 RAM 增量与 32 位 `sizeof(DrawCmd)`；同时实测 `ConicGradient`（含 `atan2f`）渲染帧时（如有连板测真机帧时，否则说明环境并附 Headless / 仿真计时）。

### 5.2 `test_vector` 必测项
1. **`PathBuilder::AddSvgPath`**：
   * 覆盖全部 20 条 SVG 1.1 命令（绝对/相对）、隐式重复命令、紧凑数字（`10-5`、`.5.5`、`1e-3`）与紧凑弧标志位（`01`）；
   * `A/a` 全部 4 种 `(large_arc, sweep)` 组合、旋转角、零半径退化为直线、过小半径自动放大与每段 `<= 90°` 三次曲线拆分校验；
   * 原子回滚：语法错误返回 `false`、游标不变且 **`Overflowed() == false`**；容量耗尽返回 `false`、游标不变且 **`Overflowed() == true`**。
2. **`OwnedPath`**：
   * `CountingAllocator` 第 N 次分配失败故障注入：0 泄漏、保留旧路径内容与版本号；
   * `Create`、`CreateFromSvg`（含空串/语法错 0 分配拒绝）、`Reserve` 扩容数据无损保留、移动语义与 `MarkDirty()` 版本递增。
3. **`StrokePattern`（`Dash` + `TrimPath`）**：
   * 偶数与奇数 `dash_count`、`dash_offset` 正/负回绕（验证 `{6, 4}` 配 `dash_offset = 2` 的前向消耗方向）、仅修改未启用 `dashes[dash_count..7]` 不触发 Diff 重绘（返回 `kIdle`）、非均匀缩放变换确定性；
   * 开放路径与闭合路径 `TrimPath`（含跨零 `trim_start + trim_offset > 1` 时：闭合路径拼接段在 `0` 接缝处保持连续 `LineJoin` 且 `Dash` 相位不重置，开放路径两段各自从 `phase` 起步；零长度裁剪跳过）；
   * 极小周期触发 `kMaxDashIntervals` 熔断返回 `RenderStatus::kScratchExhausted`；
   * **`VectorScratch` 恰好够（`peak`）vs 少 1 字节（`peak - 1`）边界**：少 1 字节返回 `kScratchExhausted` 且 `BeginFrame`/`Present` 均为 **0**；
   * 跨条带一致性：含虚线 + `TrimPath` 路径在**独立整帧全量参考图**、`kDirectBuffer` 与 `320×16` `kPartialStrip` 三者逐字节完全一致。
4. **`ConicGradient`**：
   * 正/负扫角、中心点、零扫角（含 `sweep_angle_rad == 0` 且命中中心点返回末色标的优先断言）、分支切线（`start_angle_rad` 两侧）、整圈 `2π`、`kClamp`/`kRepeat`/`kReflect`、`local_transform` 旋转/平移、三类目标格式（RGB565/Swapped/预乘 ARGB8888）+ 绝对坐标 Bayer 抖动与跨条带逐字节一致。

### 5.3 示例与 `$impeccable` 视觉验收（强制）
* 运行升级后的 `l1_vector_diagnostics` 输出 4 帧 PNG、脏区图与 JSON 诊断，断言 4 帧直写、`320×16` 双条带与独立全帧参考图逐字节一致且第 4 帧返回 `RenderStatus::kIdle`。
* **必须使用 `$impeccable`** 对照 `docs/DESIGN_SYSTEM.md` 审查 `l1_vector_diagnostics` 渲染截图（重点核查 SVG 弧线平滑度、扫掠渐变环色带/接缝、虚线仪表刻度与信息层级），根据审查意见打磨细节并在 `[HANDOFF]` 中附 `$impeccable` 审查结果与截图路径。

### 5.4 代码与规范红线
* 遵守 `AGENTS.md` §3.1（非 `examples/` 严禁废话注释、TODO、废弃代码；仅允许极少量可验证不变量说明）与单向依赖 `kit -> core -> render -> HAL`。
* `git diff --check` 通过且不提交 `build/`、`.tools/` 或临时产物。

## 6. 变更日志（Changelog）

* **2026-11-23 (Accepted)**：通过 Architect 独立验收（Headless ALL OFF 12/12、仅 VECTOR 13/13、ALL ON 16/16、128 组合零残留零堆、ASan/UBSan、WASM、ESP-IDF 5.4 esp32 无 PSRAM 与 M5Stack Core2 实机 `atan2f` 基准、以及 `$impeccable` 视觉复核全绿，归档至 `docs/specs/archive/`）。
* **2026-11-23 (Rev 2)**：裁决三项 `[SPEC_BLOCKER]`：① `ConicGradient` 采纳方案 1（零扫角优先于中心点，全图含中心返回末色标，与 `LinearGradient`/`RadialGradient` 一致）；② `StrokePattern` 采纳方案 1（正 `dash_offset` 从周期起点向前消耗长度；`TrimPath` 后每段独立应用相位，闭合跨零拼接段接缝处连续推进）；③ `StrokePattern` 哈希采纳方案 2（仅哈希 `dash_count`、启用的 `dashes[0..dash_count-1]`、`dash_offset` 与 `trim_*`，不哈希未启用槽位，与 `HashGradient` 一致并防未初始化槽位假阳性重绘）；同步补齐 §5.2 验收断言。
* **2026-11-23 (Rev 1)**：初版冻结为 `Ready`，落实 `docs/L1_ENHANCEMENT_PROPOSAL.md`（Rev 4）Spec 19 全部架构契约、数学不变量与 `$impeccable` 视觉验收要求。
