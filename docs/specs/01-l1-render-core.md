# Spec 01: L1 渲染内核（`mcui::render`）与无头仿真最小闭环

* **Spec 编号**：`01-l1-render-core`
* **状态**：`Ready`
* **目标阶段**：Phase 1
* **依赖的已验收 Spec**：None
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`
* **编码约束提醒**：Google C++20（`-fno-exceptions -fno-rtti`）、`snake_case.h/.cc`、**非 `examples/` 严禁写任何注释**、热路径零动态堆分配。

## 1. 范围与非目标

### 本阶段必须交付
1. 顶层 `CMakeLists.txt` 与 `CMakePresets.json`（`headless` 预设，零外部依赖即可在 macOS/Linux 上编译并运行全部测试）。
2. `mcui::render` 核心库（纯 C++20，零外部图形库依赖），包含：
   * 基础值类型与通用行跨度掩码（`types.h`）
   * 非拥有像素缓冲视图（`surface.h`）
   * 扁平绘制指令与固定容量指令表（`draw_cmd.h`、`display_list.h`）
   * 帧间自动 Diff、脏区合并、对齐与手动旁路（`dirty_tracker.h`）
   * 光栅接口与内置最小软件光栅器（`rasterizer.h`、`software_rasterizer.h`）
   * 显示后端契约（`display_backend.h`）
   * 面向调用方的简洁画布门面（`canvas.h`）
   * 支持 `kDirectBuffer` 与 `kPartialStrip` 双模式的合成调度器（`compositor.h`）
3. `backends/headless/`：基于内存帧缓冲的无头后端，支持输出真实像素 PNG（内置最小无压缩 PNG 编码器或 MIT/Public-Domain 单头文件 `stb_image_write.h`）、脏区叠加标注 PNG 与 JSON 诊断报告。
4. `tests/unit/`：覆盖几何、掩码裁剪、脏区 Diff/合并/对齐、遮挡剔除与双模式像素一致性校验的单元测试。
5. `examples/l1_basic_dial/`：纯 L1 示例（允许简洁引导注释），演示使用 `mcui::render` + `headless` 后端输出多帧并验证局刷效果。

### 本阶段明确不做（Non-Goals）
* 不引入 `LovyanGFX`、`PlutoSVG`、`Clay`、`Emscripten` 或任何 ESP-IDF 依赖（留给 Phase 2+）。
* 不实现任何 L2/L3 概念（无 `Widget`、无 `Observable`、无输入/手势系统）。
* 不实现复杂矢量贝塞尔或 TTF 解析（本阶段内置软件光栅器聚焦 `FillRect`、`RoundRect`、`Line`、`Arc`、`Blit` 与 8×8/内置等宽点阵数字/ASCII 渲染，足以支撑 L1 管线与视觉闭环验证）。

## 2. 目录与文件清单

```text
mooncake-ui/
├── CMakeLists.txt
├── CMakePresets.json
├── include/mooncake_ui/render/
│   ├── types.h
│   ├── surface.h
│   ├── draw_cmd.h
│   ├── display_list.h
│   ├── dirty_tracker.h
│   ├── rasterizer.h
│   ├── software_rasterizer.h
│   ├── display_backend.h
│   ├── canvas.h
│   └── compositor.h
├── src/render/
│   ├── types.cc
│   ├── display_list.cc
│   ├── dirty_tracker.cc
│   ├── software_rasterizer.cc
│   ├── canvas.cc
│   └── compositor.cc
├── backends/headless/
│   ├── headless_backend.h
│   └── headless_backend.cc
├── examples/l1_basic_dial/
│   └── main.cc
└── tests/unit/
    ├── test_main.cc
    ├── test_dirty_tracker.cc
    └── test_compositor.cc
```

## 3. 核心数据结构与公开 API 规格

所有符号位于命名空间 `mcui::render`。

### 3.1 `types.h`

```cpp
enum class PixelFormat : uint8_t {
  kRgb565 = 0,
  kRgb565Swapped = 1,
};

struct Point {
  int16_t x = 0;
  int16_t y = 0;
};

struct Size {
  int16_t width = 0;
  int16_t height = 0;
};

struct Rect {
  int16_t x = 0;
  int16_t y = 0;
  int16_t width = 0;
  int16_t height = 0;

  constexpr bool Empty() const;
  constexpr int16_t Right() const;
  constexpr int16_t Bottom() const;
  constexpr bool Intersects(const Rect& other) const;
  constexpr bool Contains(const Rect& other) const;
  constexpr Rect Intersect(const Rect& other) const;
  constexpr Rect Union(const Rect& other) const;
  constexpr Rect AlignTo(uint8_t align_x, uint8_t align_y, const Rect& bounds) const;
};

struct Color {
  uint8_t r = 0;
  uint8_t g = 0;
  uint8_t b = 0;
  uint8_t a = 255;

  constexpr uint16_t ToRgb565() const;
  constexpr uint16_t ToRgb565Swapped() const;
  static constexpr Color FromRgb(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255);
  static constexpr Color FromHex(uint32_t rgb, uint8_t a = 255);
};

struct Span {
  int16_t x_min = 0;
  int16_t x_max = 0;
  constexpr bool Empty() const;
};

class IMaskSpanProvider {
 public:
  virtual ~IMaskSpanProvider() = default;
  virtual Span RowSpan(int16_t y) const = 0;
};

struct DisplayCaps {
  int16_t width = 0;
  int16_t height = 0;
  uint8_t align_x = 1;
  uint8_t align_y = 1;
  PixelFormat format = PixelFormat::kRgb565;
  const IMaskSpanProvider* mask = nullptr;
};
```

* **不变量**：
  * `Rect::AlignTo` 向外扩边：左边界向下对齐到 `align_x` 倍数，右边界向上对齐到 `align_x` 倍数（Y 同理），最后裁剪到 `bounds` 范围内。
  * `IMaskSpanProvider::RowSpan(y)` 返回半开区间 `[x_min, x_max)`；当 `DisplayCaps::mask == nullptr` 时视为全行可见 `[0, width)`。

### 3.2 `surface.h`

```cpp
struct Surface {
  uint16_t* pixels = nullptr;
  int16_t width = 0;
  int16_t height = 0;
  int16_t stride_px = 0;
  PixelFormat format = PixelFormat::kRgb565;

  constexpr bool Valid() const;
  uint16_t* RowPtr(int16_t y) const;
};
```

### 3.3 `draw_cmd.h` & `display_list.h`

```cpp
enum class CmdType : uint8_t {
  kFillRect = 0,
  kRoundRect = 1,
  kLine = 2,
  kArc = 3,
  kText = 4,
  kBlit = 5,
};

struct DrawCmd {
  uint32_t id = 0;
  uint8_t z_layer = 0;
  CmdType type = CmdType::kFillRect;
  bool opaque = false;
  Rect bounds{};
  Rect clip{};
  Rect dirty_hint{};
  Color color{};
  union {
    struct {
      int16_t radius;
      int16_t border_width;
      Color border_color;
    } round_rect;
    struct {
      Point p0;
      Point p1;
      int16_t thickness;
    } line;
    struct {
      Point center;
      int16_t radius;
      int16_t thickness;
      int16_t start_deg_10;
      int16_t end_deg_10;
    } arc;
    struct {
      Point origin;
      uint8_t scale;
      uint8_t text_len;
      char text[24];
    } text;
    struct {
      const uint16_t* pixels;
      int16_t src_w;
      int16_t src_h;
      int16_t src_stride;
      Point dst;
    } blit;
  } payload{};
};
```

* **`DisplayList` 约束**：
  * 接受调用方传入的固定数组 `DrawCmd* storage` 与 `size_t capacity`（零动态分配）。
  * 提供 `Clear()`、`Push(const DrawCmd& cmd)`（满容量返回 `false` 不崩溃）、`Count()`、`Data()`、`FindById(uint32_t id)`。
  * `DrawCmd` 必须为可安全比较的值结构（Diff 时按语义字段比较或构造前零初始化整个结构体，避免 padding 字节导致误判脏区）。

### 3.4 `dirty_tracker.h`

```cpp
struct DirtyConfig {
  uint8_t max_rects = 8;
  uint8_t full_frame_threshold_percent = 65;
};

struct DirtyResult {
  static constexpr size_t kMaxCapacity = 16;
  Rect rects[kMaxCapacity]{};
  size_t count = 0;
  Rect union_rect{};
  bool full_frame = false;
};

class DirtyTracker {
 public:
  explicit DirtyTracker(DirtyConfig config = {});

  void Invalidate(const Rect& rect);
  void InvalidateAll();
  DirtyResult Compute(const DisplayList& prev,
                      const DisplayList& curr,
                      const DisplayCaps& caps);
};
```

* **算法不变量**：
  1. 若调用过 `InvalidateAll()`，直接输出单条全屏矩形并置 `full_frame = true`。
  2. 对比 `prev` 与 `curr`：
     * 仅在 `curr` 出现：加入 `curr.bounds`。
     * 仅在 `prev` 出现：加入 `prev.bounds`。
     * 两者均有且内容不同：若 `curr.dirty_hint` 非空，加入 `curr.dirty_hint`，否则同时加入 `prev.bounds` 与 `curr.bounds`。
  3. 合并所有手动 `Invalidate` 与 Diff 产生的矩形：先裁剪到屏幕范围，再合并相交或合并后增量面积小于阈值的矩形；若最终数量超过 `config.max_rects`，归并最近矩形直到满足上限。
  4. 对齐：按 `caps.align_x` / `caps.align_y` 向外对齐。
  5. 若合并后总像素面积占屏幕面积比例 `>= full_frame_threshold_percent`，退化为单条全屏矩形并置 `full_frame = true`。
  6. 计算并填充 `union_rect`，最后清空本帧累积的手动脏区队列。

### 3.5 `rasterizer.h` & `software_rasterizer.h`

```cpp
class IRasterizer {
 public:
  virtual ~IRasterizer() = default;
  virtual void Draw(const Surface& target,
                    const Point& target_origin,
                    const Rect& clip_screen,
                    const DrawCmd& cmd,
                    const IMaskSpanProvider* mask) = 0;
};
```

* `target_origin` 表示 `target` 左上角在屏幕坐标系中的位置（在 `kDirectBuffer` 模式下为 `{0, 0}`，在 `kPartialStrip` 模式下为 `{strip.x, strip.y}`）。
* `SoftwareRasterizer` 实现 `IRasterizer`：
  * 所有像素写入必须同时受 `clip_screen`、`target` 边界与 `mask->RowSpan(y)` 三重裁剪，**严禁越界写内存**。
  * 支持 `Color::a < 255` 的 RGB565 Alpha 混合（含 `kRgb565Swapped` 字节序正确处理）。
  * 支持 `kFillRect`、`kRoundRect`、`kLine`、`kArc`、`kText`（内置紧凑 5×7 或 8×8 ASCII 位图字模）、`kBlit`。

### 3.6 `display_backend.h`、`canvas.h` 与 `compositor.h`

```cpp
enum class RenderMode : uint8_t {
  kDirectBuffer = 0,
  kPartialStrip = 1,
};

struct FrameStats {
  uint32_t cmd_count = 0;
  uint32_t dirty_rect_count = 0;
  uint32_t dirty_pixels = 0;
  uint32_t culled_cmds = 0;
  bool full_frame = false;
};

struct CompositorConfig {
  RenderMode mode = RenderMode::kDirectBuffer;
  Surface primary_surface{};
  Surface secondary_surface{};
  DirtyConfig dirty_config{};
};
```

* **`Compositor` 核心流程（`RenderFrame(const DisplayList& curr)`）**：
  1. 调用 `DirtyTracker::Compute(prev_, curr, caps)` 得到 `DirtyResult`。
  2. 若 `dirty.count == 0`：直接返回空 `FrameStats`，**不调用 `BeginFrame` / `Present` / `EndFrame`**。
  3. 调用 `backend.BeginFrame(dirty.union_rect)`。
  4. 按模式渲染每个脏矩形 `dirty_rect`：
     * 找出与 `dirty_rect` 相交且按 `(z_layer, index)` 升序排列的指令子集。
     * **不透明遮挡剔除**：从后往前扫描，若某条指令满足 `cmd.opaque && cmd.clip.Contains(dirty_rect) && cmd.bounds.Contains(dirty_rect)`，则它之前的下层指令全部跳过并计入 `stats.culled_cmds`。
     * **`kDirectBuffer`**：以 `target_origin = {0, 0}` 渲染到 `primary_surface`，再传子区域视图给 `backend.Present(dirty_rect, sub_surface)`。
     * **`kPartialStrip`**：将 `dirty_rect` 按 `primary_surface.height` 切成水平条带；逐条带在 `primary_surface`（与可选 `secondary_surface` 交替）上以 `target_origin = {dirty_rect.x, strip_y}` 渲染，并调用 `backend.Present(strip_rect, strip_surface)`。
  5. 调用 `backend.EndFrame()`，将 `curr` 内容交换/复制为下一帧的 `prev_`。
* **`Canvas`**：对 `DisplayList` 的轻量封装门面，提供简洁的链式/结构体参数提交方法（`Clear`、`FillRect`、`RoundRect`、`Line`、`Arc`、`Text`、`Blit`），自动填充 `bounds` 与默认 `clip`。

### 3.7 `backends/headless/`

* `HeadlessBackend` 继承 `IDisplayBackend`：
  * 内部持有完整 RGB565 镜像缓冲（仅测试/仿真端允许分配），每次 `Present(area, src)` 将像素拷入对应区域并记录本帧所有 `area`。
  * 提供：
    * `SavePng(const char* path)`：导出真实像素 PNG。
    * `SaveDirtyOverlayPng(const char* path)`：导出叠加红色脏矩形边框的调试 PNG。
    * `ExportStatsJson(const FrameStats& stats)`：输出包含分辨率、脏区列表、脏像素占比、剔除指令数的 JSON 字符串。

## 4. 边界条件与错误处理

* **禁用异常与 RTTI**：所有模块在 `-fno-exceptions -fno-rtti` 下编译，错误通过 `bool` 返回值、空 `Rect` / 空 `FrameStats` 或静态容量截断安全返回，严禁崩溃或越界。
* **空/非法输入防御**：`Surface::Valid() == false`、空 `Rect`、`DisplayCaps` 宽高 `<= 0` 或 `align_x/y == 0`（按 `1` 处理）均需安全跳过，不得除零或解引用空指针。
* **容量溢出行为**：`DisplayList::Push` 满容量返回 `false`；`DirtyTracker` 手动队列或结果达到容量上限时自动归并矩形，严禁动态扩容或越界写。
* **文本与 Blit 截断**：`DrawCmd::payload.text` 超过 24 字节时安全截断并记录实际 `text_len`；`kBlit` 当 `pixels == nullptr` 或源尺寸 `<= 0` 时安全忽略。

## 5. 验收标准（Acceptance Criteria）

架构侧验收本阶段交付时，以下条款必须全部通过：

1. **编译与风格**：
   * `cmake --preset headless && cmake --build --preset headless` 零警告通过（开启 `-Wall -Wextra -fno-exceptions -fno-rtti`）。
   * 除 `examples/` 外，`include/`、`src/`、`backends/`、`tests/` 全部文件 **0 条注释**。
   * 头文件完全自包含，`mcui::render` 无任何 L2/L3 符号引用。
2. **单元测试全绿（`ctest --preset headless`）**：
   * `test_dirty_tracker`：验证无变化返回 0 脏区、单指令移动输出旧+新框合并、`dirty_hint` 生效、超阈值退化全屏、`align_x`/`align_y` 对齐扩边。
   * `test_compositor`：
     * 验证**同一场景在 `kDirectBuffer` 与 `kPartialStrip`（含极小条带如高度 16px）下最终输出的整帧像素 100% 逐字节一致**。
     * 验证 `IMaskSpanProvider`（例如圆形掩码）严格阻止掩码外像素被写入。
     * 验证不透明全覆盖背景触发 `culled_cmds > 0`。
     * 验证无变化帧不触发 `BeginFrame` / `Present` / `EndFrame`。
3. **无头示例闭环**：
   * 运行 `l1_basic_dial` 示例，成功生成第 1 帧全屏 PNG、第 2 帧局部刷新 PNG、脏区标注 PNG 以及 JSON 诊断输出，且第 2 帧 `dirty_pixels` 显著小于整屏像素。

## 6. 变更日志（Changelog）

* **2026-11-21**：按 `docs/SPEC_PROTOCOL.md` 对齐元信息头、补充边界条件与错误处理章节，状态锁定为 `Ready`。
