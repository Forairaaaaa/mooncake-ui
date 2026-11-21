# Spec 01: L1 渲染内核（`mcui::render`）与无头仿真最小闭环

* **Spec 编号**：`01-l1-render-core`
* **状态**：`Accepted`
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
4. `tests/unit/`：覆盖几何、掩码裁剪、脏区 Diff/合并/对齐/顺序交换、遮挡剔除与双模式像素一致性校验的单元测试。
5. `examples/l1_basic_dial/`：纯 L1 示例（允许简洁引导注释），演示使用 `mcui::render` + `headless` 后端输出多帧并验证局刷效果。

### 本阶段明确不做（Non-Goals）
* 不引入 `LovyanGFX`、`PlutoSVG`、`Clay`、`Emscripten` 或任何 ESP-IDF 依赖（留给 Phase 2+）。
* 不实现任何 L2/L3 概念（无 `Widget`、无 `Observable`、无输入/手势系统）。
* 不实现复杂矢量贝塞尔或 TTF 解析（本阶段内置软件光栅器聚焦 `FillRect`、`RoundRect`、`Line`、`Arc`、`Blit` 与内置紧凑 5×7 或 8×8 ASCII 位图字模渲染）。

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

## 3. 核心数据结构与冻结的公开 API 规格

所有核心符号位于命名空间 `mcui::render`；无头后端位于命名空间 `mcui::backend`。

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
  constexpr int32_t Area() const;
  constexpr bool Intersects(const Rect& other) const;
  constexpr bool TouchesOrIntersects(const Rect& other) const;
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
  * `Rect::AlignTo` 向外扩边：左边界向下对齐到 `align_x` 倍数，右边界向上对齐到 `align_x` 倍数（Y 同理，`align == 0` 按 `1` 处理），最后裁剪到 `bounds`。
  * `IMaskSpanProvider::RowSpan(y)` 返回半开区间 `[x_min, x_max)`；`mask == nullptr` 时视为 `[0, width)`。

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
  Surface SubSurface(const Rect& rect) const;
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

bool DrawCmdContentEquals(const DrawCmd& a, const DrawCmd& b);

class DisplayList {
 public:
  DisplayList() = default;
  DisplayList(DrawCmd* storage, size_t capacity);

  void Clear();
  bool Push(const DrawCmd& cmd);
  size_t Count() const;
  size_t Capacity() const;
  const DrawCmd* Data() const;
  DrawCmd* MutableData();
  const DrawCmd* FindById(uint32_t id) const;
  int32_t FindIndexById(uint32_t id) const;
};
```

* **不变量**：
  * `DisplayList` 不拥有 `storage`，零动态堆分配。
  * **帧内 `id` 必须唯一**：`Push(cmd)` 若容量已满、或 `storage == nullptr`、或当前列表中已存在相同 `cmd.id`，返回 `false` 且不修改列表。
  * `DrawCmdContentEquals(a, b)` 按语义字段比较 `type`、`z_layer`、`opaque`、`bounds`、`clip`、`color` 及对应 `type` 的活跃 `payload` 成员（不比较 padding 字节，也不比较 `dirty_hint`）。

### 3.4 `dirty_tracker.h`

```cpp
struct DirtyConfig {
  uint8_t max_rects = 8;
  uint8_t full_frame_threshold_percent = 65;
  uint32_t merge_overhead_px = 1024;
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

* **确定性算法不变量**：
  1. 若 `caps.width <= 0 || caps.height <= 0`，清空手动队列并返回空 `DirtyResult`。
  2. 若调用过 `InvalidateAll()`，清空手动队列，直接输出对齐后的全屏矩形并置 `full_frame = true`。
  3. **指令 Diff 与绘制顺序变化检测**（绘制顺序定义：`Order(a) < Order(b)` 当且仅当 `a.z_layer < b.z_layer || (a.z_layer == b.z_layer && a_idx < b_idx)`）：
     * 仅在 `curr` 出现：加入 `curr.bounds`。
     * 仅在 `prev` 出现：加入 `prev.bounds`。
     * `prev` 与 `curr` 均有（记为 `p`、`c`）：
       * 若 `!DrawCmdContentEquals(p, c)`：若 `!c.dirty_hint.Empty()` 则加入 `c.dirty_hint`，否则加入 `p.bounds` 与 `c.bounds`。
       * **顺序交换检测**：对任意另一对共同存活的指令 `(p2, c2)`，若在 `prev` 与 `curr` 中的相对绘制顺序反转（`(Order(p) < Order(p2)) != (Order(c) < Order(c2))`），且 `c.bounds.Intersects(c2.bounds)`，则将交集 `c.bounds.Intersect(c2.bounds)` 加入脏区（若同时存在 `dirty_hint`，两者并存，顺序变化不得被 `dirty_hint` 遮蔽）。
  4. **确定性合并与对齐管线**：
     * **Step A（裁剪）**：将所有手动 `Invalidate` 与 Diff 矩形裁剪到屏幕 `screen_bounds = {0, 0, caps.width, caps.height}`，丢弃空矩形。
     * **Step B（邻接与低开销合并）**：按字典序 `(i, j)`（`i < j`）重复扫描，只要 `r[i].TouchesOrIntersects(r[j])` 或 `Union(r[i], r[j]).Area() - r[i].Area() - r[j].Area() <= merge_overhead_px`，就用 `Union(r[i], r[j])` 替换 `r[i]` 并移除 `r[j]`，直到收敛。
     * **Step C（容量归并）**：设有效上限 `limit = min(config.max_rects, kMaxCapacity)`（若 `max_rects == 0` 按 `1` 处理）。当 `count > limit` 时，遍历所有 `i < j`，选择 `extra = Union.Area() - r[i].Area() - r[j].Area()` 最小的一对合并；平局规则依次为：`Union.Area()` 更小 → `i` 更小 → `j` 更小。
     * **Step D（硬件对齐 + 对齐后去重叠）**：对所有保留矩形执行 `AlignTo(caps.align_x, caps.align_y, screen_bounds)`；然后重新合并所有相交或相接的矩形（`TouchesOrIntersects`），保证输出矩形集合**两两互不重叠**。
     * **Step E（全屏退化与并集）**：由于矩形两两不重叠，直接累加 `dirty_pixels = sum(r[i].Area())`（无重复计数）。若 `dirty_pixels * 100 >= screen_bounds.Area() * config.full_frame_threshold_percent`，退化为单条全屏矩形并置 `full_frame = true`。最后计算 `union_rect` 并清空本帧手动脏区队列。

### 3.5 `rasterizer.h` & `software_rasterizer.h`

```cpp
class IRasterizer {
 public:
  virtual ~IRasterizer() = default;
  virtual void FillRectRaw(const Surface& target,
                           const Point& target_origin,
                           const Rect& clip_screen,
                           Color color,
                           const IMaskSpanProvider* mask) = 0;
  virtual void Draw(const Surface& target,
                    const Point& target_origin,
                    const Rect& clip_screen,
                    const DrawCmd& cmd,
                    const IMaskSpanProvider* mask) = 0;
};

class SoftwareRasterizer : public IRasterizer {
 public:
  void FillRectRaw(const Surface& target,
                   const Point& target_origin,
                   const Rect& clip_screen,
                   Color color,
                   const IMaskSpanProvider* mask) override;
  void Draw(const Surface& target,
            const Point& target_origin,
            const Rect& clip_screen,
            const DrawCmd& cmd,
            const IMaskSpanProvider* mask) override;
};
```

* 所有像素写入必须同时受 `clip_screen`、`target` 边界与 `mask->RowSpan(y)` 三重裁剪，严禁越界。
* `SoftwareRasterizer` 支持 `Color::a < 255` 的 RGB565 Alpha 混合（正确处理 `kRgb565` 与 `kRgb565Swapped`）以及全部 6 种 `CmdType`。

### 3.6 `display_backend.h`、`canvas.h` 与 `compositor.h`

```cpp
class IDisplayBackend {
 public:
  virtual ~IDisplayBackend() = default;
  virtual DisplayCaps Caps() const = 0;
  virtual void BeginFrame(const Rect& union_dirty) {}
  virtual void Present(const Rect& area, const Surface& src) = 0;
  virtual void EndFrame() {}
};

class Canvas {
 public:
  Canvas(DisplayList& list, const Rect& viewport);

  void SetLayer(uint8_t z_layer);
  void SetClip(const Rect& clip);
  void ResetClip();

  bool Clear(uint32_t id, Color color);
  bool FillRect(uint32_t id, const Rect& rect, Color color, const Rect& dirty_hint = {});
  bool RoundRect(uint32_t id,
                 const Rect& rect,
                 int16_t radius,
                 Color fill_color,
                 int16_t border_width = 0,
                 Color border_color = {},
                 const Rect& dirty_hint = {});
  bool Line(uint32_t id,
            Point p0,
            Point p1,
            int16_t thickness,
            Color color,
            const Rect& dirty_hint = {});
  bool Arc(uint32_t id,
           Point center,
           int16_t radius,
           int16_t thickness,
           int16_t start_deg_10,
           int16_t end_deg_10,
           Color color,
           const Rect& dirty_hint = {});
  bool Text(uint32_t id,
            Point origin,
            const char* str,
            uint8_t scale,
            Color color,
            const Rect& dirty_hint = {});
  bool Blit(uint32_t id,
            Point dst,
            const uint16_t* pixels,
            int16_t src_w,
            int16_t src_h,
            int16_t src_stride,
            bool opaque = true,
            const Rect& dirty_hint = {});
};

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
  DrawCmd* prev_cmd_storage = nullptr;
  size_t prev_cmd_capacity = 0;
  Color clear_color = Color::FromHex(0x000000);
  DirtyConfig dirty_config{};
};

class Compositor {
 public:
  Compositor(IDisplayBackend& backend,
             IRasterizer& rasterizer,
             const CompositorConfig& config);

  void Invalidate(const Rect& rect);
  void InvalidateAll();
  FrameStats RenderFrame(const DisplayList& curr);
};
```

* **`Compositor` 核心与一致性不变量**：
  1. **首帧行为**：构造时内部 `DirtyTracker` 默认执行 `InvalidateAll()`，确保首帧全屏渲染。
  2. **`prev_` 存储与溢出契约**：`prev_` 严格使用调用方提供的 `(prev_cmd_storage, prev_cmd_capacity)`，零堆分配。若本帧 `curr.Count() > prev_cmd_capacity` 或 `prev_cmd_storage == nullptr`，本帧仍正常渲染，随后清空 `prev_` 并标记下一帧 `InvalidateAll()`，严禁越界拷贝。
  3. **清底与遮挡剔除规则（保证双模式 100% 逐像素一致）**：
     * 对每个最终脏矩形 `dirty_rect`，收集与 `dirty_rect` 相交的指令并按 `(z_layer, index)` 升序遍历。
     * 从后往前查找最后一个满足 `cmd.opaque && cmd.clip.Contains(dirty_rect) && cmd.bounds.Contains(dirty_rect)` 的全覆盖不透明指令索引 `start_idx`：
       * 若找到：跳过 `start_idx` 之前的全部下层指令（计入 `stats.culled_cmds`），且**无需清底**，直接从 `start_idx` 开始重绘。
       * 若未找到：先用 `rasterizer.FillRectRaw(..., dirty_rect, config.clear_color, caps.mask)` 将待重绘区域（仅掩码内）初始化为 `config.clear_color`，再从第 0 条相交指令顺序重绘。
  4. **双模式执行**：
     * `kDirectBuffer`：以 `target_origin = {0, 0}` 渲染到 `primary_surface`，再调用 `backend.Present(dirty_rect, primary_surface.SubSurface(dirty_rect))`。
     * `kPartialStrip`：将 `dirty_rect` 按 `primary_surface.height` 切分为水平条带（宽度不超过 `primary_surface.width`，超出时同时做水平分块或按条带宽度裁剪），每块在 `primary_surface`（与有效的 `secondary_surface` 交替）上以 `target_origin = {tile.x, tile.y}` 渲染，并调用 `backend.Present(tile, active_surface.SubSurface({0, 0, tile.width, tile.height}))`。
  5. 若 `dirty.count == 0`：直接返回空 `FrameStats`，不调用 `BeginFrame` / `Present` / `EndFrame`。

### 3.7 `backends/headless/headless_backend.h`

```cpp
namespace mcui::backend {

class HeadlessBackend : public mcui::render::IDisplayBackend {
 public:
  explicit HeadlessBackend(mcui::render::DisplayCaps caps);

  mcui::render::DisplayCaps Caps() const override;
  void BeginFrame(const mcui::render::Rect& union_dirty) override;
  void Present(const mcui::render::Rect& area,
               const mcui::render::Surface& src) override;
  void EndFrame() override;

  const uint16_t* Framebuffer() const;
  size_t FramebufferPixelCount() const;
  uint32_t BeginFrameCount() const;
  uint32_t PresentCallCount() const;
  uint32_t EndFrameCount() const;
  size_t LastFrameDirtyRectCount() const;
  const mcui::render::Rect* LastFrameDirtyRects() const;

  bool SavePng(const char* path) const;
  bool SaveDirtyOverlayPng(const char* path) const;
  std::string ExportStatsJson(const mcui::render::FrameStats& stats) const;
};

}  // namespace mcui::backend
```

## 4. 边界条件与错误处理

* **禁用异常与 RTTI**：所有模块在 `-fno-exceptions -fno-rtti` 下编译，错误通过 `bool` 返回值、空 `Rect` / 空 `FrameStats` 或静态容量截断安全返回，严禁崩溃或越界。
* **空/非法输入防御**：`Surface::Valid() == false`、空 `Rect`、`DisplayCaps` 宽高 `<= 0` 或 `align_x/y == 0`（按 `1` 处理）均需安全跳过，不得除零或解引用空指针。
* **容量与重复 ID 行为**：`DisplayList::Push` 满容量或重复 `id` 返回 `false`；`Compositor` 面对 `curr.Count() > prev_cmd_capacity` 安全渲染并将下一帧退化为全屏；`DirtyTracker` 达到上限时按确定性规则归并矩形。
* **文本与 Blit 截断**：`DrawCmd::payload.text` 超过 24 字节时安全截断并记录实际 `text_len`；`kBlit` 当 `pixels == nullptr` 或源尺寸 `<= 0` 时安全忽略。

## 5. 验收标准（Acceptance Criteria）

架构侧验收本阶段交付时，以下条款必须全部通过：

1. **编译与风格**：
   * `cmake --preset headless && cmake --build --preset headless` 零警告通过（开启 `-Wall -Wextra -fno-exceptions -fno-rtti`）。
   * 除 `examples/` 外，`include/`、`src/`、`backends/`、`tests/` 全部文件 **0 条注释**。
   * 头文件完全自包含，`mcui::render` 无任何 L2/L3 符号引用。
2. **单元测试全绿（`ctest --preset headless`）**：
   * `test_dirty_tracker`：验证无变化返回 0 脏区、单指令移动输出旧+新框合并、**重复 `id` 被拒绝**、**重叠指令仅交换绘制顺序时准确产生交集脏区**、`dirty_hint` 生效且不遮蔽顺序交换、对齐后二次去重叠、超阈值退化全屏、`align_x`/`align_y` 对齐扩边。
   * `test_compositor`：
     * 验证**同一场景（含空场景、删除旧指令、半透明叠加）在 `kDirectBuffer` 与 `kPartialStrip`（含极小条带如高度 16px）下最终输出的整帧像素 100% 逐字节一致**。
     * 验证 `IMaskSpanProvider`（例如圆形掩码）严格阻止掩码外像素被写入。
     * 验证不透明全覆盖背景触发 `culled_cmds > 0` 且跳过无谓清底。
     * 验证无变化帧不触发 `BeginFrame` / `Present` / `EndFrame`。
     * 验证 `prev_cmd_capacity` 不足时不越界且下一帧安全全屏兜底。
3. **无头示例闭环**：
   * 运行 `l1_basic_dial` 示例，成功生成第 1 帧全屏 PNG、第 2 帧局部刷新 PNG、脏区标注 PNG 以及 JSON 诊断输出，且第 2 帧 `dirty_pixels` 显著小于整屏像素。

## 6. 变更日志（Changelog）

* **2026-11-21（Rev 1）**：按 `docs/SPEC_PROTOCOL.md` 对齐元信息头、补充边界条件与错误处理章节，状态锁定为 `Ready`。
* **2026-11-21（Accepted）**：架构侧完成 Phase 1 实测验收（零警告编译、2/2 单元测试全绿、`l1_basic_dial` 局部刷新率 5.88%、非 `examples/` 0 注释、渲染层 0 堆分配），状态更新为 `Accepted`。
* **2026-11-21（Rev 2 — 裁决 4 项 `[SPEC_BLOCKER]`）**：
  1. 冻结 `DisplayList`、`IDisplayBackend`、`Canvas`、`Compositor`、`HeadlessBackend` 完整 C++20 公开签名；明确 `Compositor` 的 `prev_` 由调用方通过 `CompositorConfig` 提供及溢出兜底契约，补齐 `Compositor::Invalidate` / `InvalidateAll`。
  2. 明确首帧全屏失效与清底规则：仅当脏区未被不透明指令完全覆盖时才以 `clear_color` 填充掩码内区域，保证双模式逐像素一致且不增加全覆盖背景的额外填充开销。
  3. 明确 `DisplayList` 帧内 `id` 唯一（重复返回 `false`），并将重叠存活指令的相对绘制顺序反转纳入 Diff，且不被 `dirty_hint` 遮蔽。
  4. 冻结 `DirtyTracker` 确定性合并参数（`merge_overhead_px = 1024`）、容量归并平局规则，以及对齐后二次去重叠再算全屏退化阈值的顺序。
