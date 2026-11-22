# Spec 09: L3 `ScrollView` 滚动容器、`Icon` / `ListItem` 控件与图标烘焙工具链

* **Spec 编号**：`09-scrollview-and-icons`
* **状态**：`Accepted`
* **目标阶段**：v0.3（打通 L1 `kAlphaMask` + L2 `ScrollState` + L3 容器与高频控件闭环）
* **依赖的已验收 Spec**：`docs/specs/archive/01`–`08`（均已 `Accepted`）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`
* **编码约束提醒**：Google C++20（`-fno-exceptions -fno-rtti`）、`snake_case.h/.cc`、**非 `examples/` 严禁写任何注释**、核心层零动态堆分配、严禁引入 GPL 依赖。

## 1. 范围与非目标

### 本阶段必须交付
1. **L1 静态蒙版资产描述符（`mcui::render`）**：
   * 在 `include/mooncake_ui/render/canvas.h` 新增纯 POD 结构体 `AlphaMaskAsset`，并在 `Canvas` 新增重载 `AlphaMask(uint32_t id, Point dst, const AlphaMaskAsset& asset, Color color, const Rect& dirty_hint = {})`。
2. **零依赖图标烘焙工具（`tools/asset_baker/bake_icon.py`）**：
   * 仅使用 Python 3 标准库（`struct`、`zlib`、`json`、`argparse`），支持将 **JSON 覆盖度网格** 或 **非隔行 8-bit PNG（Grayscale / Grayscale+Alpha / RGB / RGBA）** 烘焙为 C++20 `inline constexpr mcui::render::AlphaMaskAsset` 头文件。
   * 支持 `--bpp {1,4,8}`（默认 `4`）、`--name`、`--format {json,png}`、`--invert`，位序严格对齐 `SoftwareRasterizer` 的 MSB-first `kAlphaMask` 约定。
3. **L3 `ScrollView` 滚动容器（`mcui::kit`）**：
   * 将 L2 既有的 `mcui::core::ScrollState`（位于 `WidgetStateSlot::scroll`）接入 `PageBuilder::ScrollView`，支持垂直/水平单遍虚拟布局、触摸惯性拖滚与越界回弹、`Canvas::EnterClipScope` 视口裁剪、可见性剔除（完全滚出视口的子控件跳过绘制且不注册命中）、以及实体键/旋钮切换焦点时的**焦点自动滚入视口**。
   * 支持通过 `StyleHooks::draw_scrollbar` 定制滚动条绘制，默认样式提供细圆角滚动条。
4. **L3 `Icon` 与 `ListItem` 控件（`mcui::kit`）**：
   * `PageBuilder::Icon(const IconProps&)`：渲染 `AlphaMaskAsset` 着色图标，支持 `HStack` 固有宽度与 `color_override`。
   * `PageBuilder::ListItem(const ListItemProps&)`：返回 `core::ClickableResult`，支持可选左侧 `Icon`、主标题、副标题、右侧文本与 chevron（`>`）指示，复用 `UpdateClickable` 与焦点高亮。
   * `StyleHooks` 末尾追加 `draw_icon`、`draw_list_item`、`draw_scrollbar`（均默认 `nullptr`，保持既有初始化代码兼容）。
5. **示例与单测升级**：
   * 提供 JSON 图标源文件并用 `bake_icon.py` 生成 `examples/shared/demo_icons.h`，升级 `examples/shared/m5unified_demo_page.h`（在保留 `Output` 滑条、`Signal` 开关、`Hold to confirm` 按钮的基础上，将页面组织在 `ScrollView` 中并增加带图标的 `ListItem` 区块），同时升级 `examples/l3_settings_demo/main.cc` 展示 `ScrollView` + `Icon` + `ListItem`。
   * 覆盖完整的 C++ 单测与 Python 工具单测。

### 本阶段明确不做（Non-Goals）
* 不支持嵌套 `ScrollView` 联动手势传递（嵌套调用时内层可独立裁剪布局，但不做父子滚动接力）。
* 不引入二遍布局、动态堆扩容或第三方 Python 依赖（如 Pillow / CairoSVG）。
* 不修改 `mcui::core::ScrollState` 既有物理算法或破坏三层单向依赖方向。

## 2. 目录与文件清单

```text
mooncake-ui/
├── include/mooncake_ui/
│   ├── render/
│   │   └── canvas.h                        (更新: 新增 AlphaMaskAsset 与 Canvas::AlphaMask 重载)
│   └── kit/
│       ├── style.h                         (更新: 新增 IconProps / ListItemProps / ScrollbarState 与 StyleHooks 扩展)
│       └── builder.h                       (更新: 新增 ScrollViewProps / ScrollView / Icon / ListItem)
├── src/
│   ├── render/
│   │   └── canvas.cc                       (更新: 实现 AlphaMaskAsset 重载)
│   ├── core/
│   │   └── hit_test.cc                     (更新: 允许 focusable 空矩形条目注册以支持离屏焦点导航，HitTest 跳过空矩形)
│   └── kit/
│       ├── default_styles.cc               (更新: 实现 DrawIcon / DrawListItem / DrawScrollbar)
│       └── builder.cc                      (更新: 实现 ScrollView 虚拟布局、视口裁剪/剔除、拖滚与焦点跟随、Icon/ListItem)
├── tools/asset_baker/
│   └── bake_icon.py                        (新增: 零依赖 JSON/PNG -> AlphaMaskAsset 烘焙脚本)
├── examples/
│   ├── shared/
│   │   ├── demo_icons.h                    (新增: 由 bake_icon.py 生成的 4-bit 图标头文件)
│   │   └── m5unified_demo_page.h           (更新: 引入 ScrollView + Icon + ListItem，保留既有核心交互控件)
│   └── l3_settings_demo/main.cc            (更新: 展示 ScrollView + Icon + ListItem 渲染与滚屏输出)
└── tests/unit/
    ├── test_focus_hit.cc                   (更新: 空矩形 focusable 条目允许焦点导航且不响应 HitTest)
    ├── test_kit.cc                         (更新: ScrollView 拖滚/换向抬手/回弹/裁剪剔除/按键旋钮跨视口焦点跟随、Icon/ListItem 回归测试)
    └── test_raster_quality.cc              (更新: AlphaMaskAsset 重载测试)
```

## 3. 冻结的公开 API 与核心不变量

### 3.1 `AlphaMaskAsset` 与 `Canvas` 重载（`include/mooncake_ui/render/canvas.h`）

```cpp
struct AlphaMaskAsset {
  const uint8_t* data = nullptr;
  int16_t width = 0;
  int16_t height = 0;
  int16_t stride_bytes = 0;
  uint8_t bpp = 4;
};
```

在 `mcui::render::Canvas` 中新增：

```cpp
  bool AlphaMask(uint32_t id, Point dst, const AlphaMaskAsset& asset, Color color,
                 const Rect& dirty_hint = {});
```

* 当 `asset.data == nullptr` 时直接返回 `false`；否则转发调用既有 `AlphaMask(id, dst, asset.data, asset.width, asset.height, asset.stride_bytes, asset.bpp, color, dirty_hint)`。

### 3.2 `bake_icon.py` 规范（`tools/asset_baker/bake_icon.py`）

* **命令行接口**：
  ```text
  python3 tools/asset_baker/bake_icon.py <input> <output>
      [--format {json,png}] [--bpp {1,4,8}] [--name kBakedIcon] [--invert]
  ```
* **输入格式**：
  * `json`：`{"rows": ["..##..", ".#ff#.", ...]}`，每行等宽，`.` = `0`，`#` = `255`，十六进制字符 `0`–`f` 映射为 `val * 17`（0–255）；也支持可选整数数组（0–255）。
  * `png`：纯标准库解析非隔行 8-bit PNG（支持颜色类型 0 Grayscale、2 RGB、4 Grayscale+Alpha、6 RGBA，以及全部 5 种 PNG 行滤波器 0–4）。有 Alpha 通道（类型 4/6）取 Alpha；无 Alpha（类型 0/2）取灰度亮度 `(77 * r + 150 * g + 29 * b) >> 8`。指定 `--invert` 时对每像素执行 `255 - alpha`。
* **打包与输出**：
  * `bpp = 1`：阈值 `>= 128` 置 1，MSB-first，每行 `stride_bytes = (width + 7) // 8`。
  * `bpp = 4`：量化 `(alpha + 8) // 17`（钳位 `0..15`），每字节高 4 位为左像素、低 4 位为右像素，每行 `stride_bytes = (width + 1) // 2`。
  * `bpp = 8`：直接存 `alpha`，每行 `stride_bytes = width`。
  * 生成的 C++ 头文件包含 `#pragma once`、`#include "mooncake_ui/render/canvas.h"`、`inline constexpr uint8_t <Name>Data[]` 与 `inline constexpr mcui::render::AlphaMaskAsset <Name>{<Name>Data, <w>, <h>, <stride>, <bpp>};`，且**不生成任何注释**。

### 3.3 L3 新增 Props 与 `StyleHooks`（`include/mooncake_ui/kit/style.h`）

```cpp
struct IconProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const render::AlphaMaskAsset* asset = nullptr;
  render::Color color_override{};
  bool use_color_override = false;
  int16_t width = 0;
  int16_t height = 0;
};

struct ListItemProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* title = "";
  const char* subtitle = nullptr;
  const char* trailing_text = nullptr;
  const render::AlphaMaskAsset* icon = nullptr;
  bool enabled = true;
  bool show_chevron = false;
  int16_t width = 0;
  int16_t height = 0;
};

struct ScrollbarState {
  core::Axis axis = core::Axis::kVertical;
  float offset = 0.0f;
  float max_offset = 0.0f;
  int16_t viewport_extent = 0;
  int16_t content_extent = 0;
  bool dragging = false;
};
```

在 `StyleHooks` 末尾追加（**位于 `user_data` 之后**，均默认 `= nullptr`，保持既有位置式与指定式初始化完全兼容）：

```cpp
  void (*draw_icon)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                    const IconProps& props, const Theme& theme, void* user_data) = nullptr;
  void (*draw_list_item)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                         const ListItemProps& props, const core::ClickableResult& state,
                         const Theme& theme, void* user_data) = nullptr;
  void (*draw_scrollbar)(render::Canvas& canvas, core::WidgetId id, const render::Rect& viewport,
                         const ScrollbarState& state, const Theme& theme,
                         void* user_data) = nullptr;
```

### 3.4 `PageBuilder` 新增接口与 `ScrollView` 语义（`include/mooncake_ui/kit/builder.h`）

```cpp
struct ScrollViewProps {
  core::WidgetId id = core::kInvalidWidgetId;
  core::Axis axis = core::Axis::kVertical;
  int16_t gap = -1;
  int16_t padding = 0;
  int16_t width = 0;
  int16_t height = 0;
  bool show_scrollbar = true;
  core::ScrollConfig scroll_config{};
};
```

在 `PageBuilder` 中新增：

```cpp
  template <typename Fn>
  void ScrollView(const ScrollViewProps& props, Fn&& body);

  render::Rect Icon(const IconProps& props);
  core::ClickableResult ListItem(const ListItemProps& props);
```

* **`ScrollView` 关键不变量**：
  1. **虚拟内容布局**：
     * `BeginScrollView` 在当前父布局中分配可见视口 `viewport_rect`（若外层已处于裁剪或滚动作用域，与外层可见区取交集）；通过 `Canvas::EnterClipScope(viewport_rect)` 锁定绘制裁剪，确保子项绝不越界绘制。
     * 内部 `LayoutFrame` 记录 `scrollable = true`、`viewport = inner`、`content_origin = (horizontal ? inner.x : inner.y) - offset_px`、`cursor = content_origin`、`has_children = false`。
     * 在 `scrollable` 布局帧内调用 `AllocateRect` 时，沿滚动轴方向**不截断**到 `inner.Right()` / `inner.Bottom()`（使用 `req_h` 或 `req_w`，缺省为 `0`），仅沿非滚动轴按 `inner` 约束；每次分配成功后推进 `cursor += extent + gap` 并置 `has_children = true`。
  2. **可见性剔除、触摸命中裁剪与离屏焦点注册（`mcui::core::HitRegistry` + `PageBuilder`）**：
     * `HitRegistry::Register` 放宽空矩形校验：允许 `entry.bounds.Empty() && entry.focusable` 的条目注册（`!entry.focusable && entry.bounds.Empty()` 仍返回 `false`，保持既有测试兼容）；`HitRegistry::HitTest(Point)` 显式跳过 `bounds.Empty()` 条目，保证空矩形条目永不被触摸命中也不遮挡其他控件。
     * 当 `PageBuilder` 处于任何可见滚动裁剪区 `visible_clip` 内时：
       * **绘制剔除**：若 `rect.Intersect(visible_clip).Empty()`，直接跳过 `DrawStyled` 调用（不向 `DisplayList` 写入不可见指令）。
       * **命中与焦点注册**：`PrepareInteraction` 计算 `hit_rect = rect.Intersect(visible_clip)`。若 `hit_rect` 非空，注册 `{id, hit_rect, context_.z_layer, true, enabled}`；若 `hit_rect` 为空但子项逻辑 `rect` 非空且 `enabled`，注册 `{id, {}, context_.z_layer, true, true}`（空矩形可聚焦条目：既无法被 `HitTest` 点中，又能被 `FocusManager` 通过按键/旋钮无缝导航选中，并在下一帧触发 `EndScrollView` 自动滚入视口）。
  3. **拖滚交互与速度计算**：
     * 获取 `slot = context_.state_store ? context_.state_store->GetOrCreate(id) : nullptr`（若 `state_store != nullptr && slot == nullptr` 则 `++diagnostics_.dropped_slots`）。
     * **主轴判定仅在 `kDragStart` 执行**：`kVertical` 要求 `abs(gesture->delta.y) >= abs(gesture->delta.x)`，`kHorizontal` 要求 `abs(gesture->delta.x) >= abs(gesture->delta.y)`。
       * `kDragStart`：若 `viewport_rect.Contains({start_pos.x, start_pos.y, 1, 1})` 且主轴匹配，调用 `slot->scroll.BeginDrag()` 与 `slot->scroll.DragBy(-axis_delta, props.scroll_config)`。
       * `kDragMove`：仅当 `slot->scroll.dragging` 时，**不再做主轴过滤**，直接沿滚动轴投影调用 `slot->scroll.DragBy(-axis_delta, props.scroll_config)`。
       * `kDragEnd`：仅当 `slot->scroll.dragging` 时，**始终处理（绕过主轴过滤）**，按确定性公式计算释放速度：
         `release_v = (gesture->elapsed_ms == 0) ? 0.0f : static_cast<float>(-(end_axis - start_axis)) * 1000.0f / static_cast<float>(gesture->elapsed_ms)`，并调用 `slot->scroll.EndDrag(release_v)`，确保中途横移后抬手绝不卡死在 `dragging == true`。
  4. **范围更新与焦点自动滚入视口**：
     * `EndScrollView` 计算内容总长度 `content_extent = has_children ? max(0, cursor - content_origin - gap) : 0`，可见视口长度 `viewport_extent = horizontal ? inner.width : inner.height`，`max_offset = max(0.0f, float(content_extent - viewport_extent))`，调用 `slot->scroll.SetRange(0.0f, max_offset)`。
     * 若本帧 `ScrollView` 内有子控件处于焦点态（`focused == true`）且 `!slot->scroll.dragging`，记录该焦点子控件在屏幕坐标下的区间 `[child_start, child_end]`；若 `child_start < vp_start`，则将 `slot->scroll.offset` 减小 `vp_start - child_start`；若 `child_end > vp_end`，则将 `slot->scroll.offset` 增大 `child_end - vp_end`；最后将 `offset` 钳位至 `[0.0f, max_offset]` 并置 `velocity = 0.0f`。
     * 若 `props.show_scrollbar && max_offset > 0.0f`，在恢复裁剪前调用 `StyleHooks::draw_scrollbar`（默认样式在右侧或底边绘制 3px 宽、最小长度 12px 的圆角滑块条，颜色 `theme_.accent`（拖拽时）或 `theme_.border`（静止时））。

### 3.5 `Icon` 与 `ListItem` 默认度量与绘制

* **`Icon`**：
  * `width == 0` 且在 `HStack` 中使用 `intrinsic_width = (asset != nullptr ? asset->width : 0)`；否则 `DefaultSize(props.width, asset ? asset->width : 0)`；`height` 同理。
  * `DrawIcon` 将 `asset` 居中绘制在 `rect` 内，颜色取 `props.use_color_override ? props.color_override : theme.text_primary`，并统计 `dropped_cmds`。
* **`ListItem`**：
  * 有非空 `subtitle` 时默认高度为 `std::max<int>(theme_.button_height + 12, internal::TextHeight(TextRole::kBody, theme_) + internal::TextHeight(TextRole::kCaption, theme_) + 14)`；无 `subtitle` 时默认高度为 `theme_.button_height + 4`。
  * `DrawListItem` 绘制圆角底框（`pressed ? surface_pressed : surface`，边框 `enabled ? border : disabled`）、可选左侧图标（垂直居中，左侧内边距 `theme.padding`）、标题（及可选副标题）、可选右侧 `trailing_text` 与 2 段 `Line` 组成的 chevron（`>`），焦点时绘制 `focus_ring`；每条 `Canvas` 调用均统计 `dropped_cmds`。

## 4. 边界条件与错误处理

* `ScrollView` 无 `state_store` 时（`context_.state_store == nullptr`）仍按 `offset = 0` 正常裁剪与绘制，不崩溃。
* `ScrollView` 内容长度小于等于视口长度时，`max_offset == 0.0f`，不绘制滚动条；越界拖拽仍按 `ScrollConfig::max_overscroll` 阻尼并回弹归零。
* `Icon` 传入 `asset == nullptr` 或 `asset->data == nullptr` 时安全跳过，不崩溃、不产生无效绘制指令。
* `bake_icon.py` 遇到非法 PNG 签名、隔行 PNG、非 8-bit 深度、不等宽 JSON 行或非法 C++ 标识符 `--name` 时，必须返回非零退出码并输出明确错误消息。
* 非 `examples/` 全部 C/C++ 文件严格保持 **0 注释**、核心层 **0 动态堆分配**、`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告。

## 5. 验收标准（Acceptance Criteria）

1. **构建与静态检查**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first` 零警告通过。
   * `source .tools/emsdk/emsdk_env.sh && cmake --build --preset wasm` 零警告通过。
   * 非 `examples/` C/C++ 文件 **0 条注释**，核心层 **0 动态堆分配**。
2. **单元测试全绿（`ctest --preset headless --output-on-failure`）**：
   * `test_raster_quality`：覆盖 `Canvas::AlphaMask(..., AlphaMaskAsset, ...)` 在 1/4/8-bit 下的正确渲染与空指针防御。
   * `test_focus_hit`：验证 `focusable = true` 的空矩形条目可注册并参与 `FocusManager` 按键/旋钮导航，同时 `HitTest` 永不命中该条目；`focusable = false` 的空矩形条目仍被 `Register` 拒绝。
   * `test_kit`：
     * `ScrollView` 垂直滚动：验证超过视口高度的多个 `ListItem` 中，滚出视口外的条目**零绘制指令且 `HitTest` 不可命中**，部分可见条目被裁剪到视口内。
     * `ScrollView` 拖滚、中途换向与惯性回弹：验证 `kDragStart` / `kDragMove` / `kDragEnd` 推进 `ScrollState::offset`、`UiStateStore::StepAll` 驱动惯性减速与越界回弹至 `[0, max_offset]`、初始横滑手势不触发垂直 `ScrollView`，以及**纵向起拖后中途横移再横移抬手仍能正常结束拖拽（`dragging == false`）**。
     * `ScrollView` 按键/旋钮跨视口焦点跟随：使用真实 `FocusManager::HandleNavigation`（`kDown` / `kEncoderDelta`）将焦点跨可见边界移至视口下方离屏子项，验证下一帧 `offset` 自动调整使其完整滚入可见视口。
     * `Icon` 与 `ListItem`：验证 `Icon` 固有宽度与着色绘制，`ListItem` 点击触发 `clicked`、禁用态不响应、`show_chevron` / `subtitle` / `trailing_text` 正常输出指令并计入 `PageDiagnostics`。
3. **工具链与示例验证**：
   * 使用 `python3 tools/asset_baker/bake_icon.py` 验证 JSON 与真实生成 PNG（含 RGBA 与 Grayscale）在 `--bpp 1/4/8` 与 `--invert` 下生成合法无注释 C++ 头文件并可编译通过。
   * 运行 `l3_settings_demo` 生成 headless PNG/脏区图/JSON，目视或像素核对滚动视口、图标与列表项渲染无越界。
   * 若 OrbStack 容器可用，验证 `idf.py build`（`esp32`）与 `pio run -e m5stack-core2` 均零警告通过。

## 6. 变更日志（Changelog）

* **2026-11-21（Accepted）**：架构复核通过（`headless` / `wasm` 零警告、`ctest` 11/11 全绿、`test_bake_icon.py` 3/3 全绿、0 注释、核心层 0 堆分配、目视核对 `l3_settings_demo` 滚动与图标渲染无越界）。
* **2026-11-21（Rev 2 — 裁决 3 项 `[SPEC_BLOCKER]`）**：
  1. 离屏焦点导航与命中隔离：采用零新增容器的复用方案——`HitRegistry::Register` 允许 `entry.bounds.Empty() && entry.focusable` 的条目注册，`HitRegistry::HitTest` 跳过空矩形；`PageBuilder` 对滚出视口的已启用子项注册空矩形可聚焦条目，既保证触摸不可命中、零遮挡，又让 `FocusManager` 通过按键/旋钮直接跨视口导航并触发自动滚入。
  2. `StyleHooks` 字段顺序：将 `draw_icon`、`draw_list_item`、`draw_scrollbar` 追加至 `user_data` 之后，保持既有位置式与指定式聚合初始化完全兼容。
  3. `ScrollView` 拖滚主轴过滤：仅在 `kDragStart` 判定主轴；接管后 `kDragMove` 按滚动轴投影处理，`kDragEnd` 始终处理（绕过主轴过滤），并在 §5.2 增加拖拽途中横移后抬手的回归验收。
* **2026-11-21（Rev 1）**：冻结 v0.3 Spec（`ScrollView` 滚动容器、`Icon` / `ListItem` 控件、`AlphaMaskAsset` 与 `bake_icon.py` 图标烘焙工具），状态设为 `Ready`。
