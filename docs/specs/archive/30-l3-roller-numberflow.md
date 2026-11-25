# Spec 30: L3 `KitStateStore`、`Roller` 滚轮选择器与 `NumberFlow` 滚动数字流

## 1. 元信息

* **Spec 编号**：`30-l3-roller-numberflow`
* **状态**：`Accepted`
* **所属 Phase**：v1.7 L3 组件扩展（第一批）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/DESIGN_SYSTEM.md`
* **依赖已验收 Spec**：Spec 26–29（v1.6 基线）

## 2. 范围与非目标（Scope & Non-Goals）

### 2.1 本阶段范围
1. **L3 专属托管状态表 `mcui::kit::KitStateStore`**：
   * 完全位于 `mcui::kit`（L3），按 `core::WidgetId` 托管 L3 复杂组件跨帧状态（`RollerState`、`NumberFlowState`），默认使用标准堆（`std::malloc`/`std::free`，兼容 `-fno-exceptions -fno-rtti`），也支持显式注入 `render::IAllocator*`。
   * `PageContext` 末尾追加可选指针 `KitStateStore* kit_state = nullptr;`。
   * 所有复杂组件 `Props` 严格采用三级状态优先级：`props.state` > `context.kit_state` > 无状态静态降级绘制。
2. **L3 `Roller` 滚轮选择器**：
   * 支持 `const char* const* options` + `option_count`、`core::Binding<int> selected`、`visible_rows`（奇数）、`item_height`、可选 `loop` 首尾循环与文本对齐。
   * 支持触摸纵向拖滚（惯性滑行、越界橡皮筋阻尼与自动弹簧吸附中心槽位）、点按非中心行步进、实体按键（`kUp`/`kDown`）与旋钮（`kEncoderDelta`）步进，并严格遵守模态层 `min_z_layer` 与同轴父 `ScrollView` 优先规则。
   * 默认样式遵循 `docs/DESIGN_SYSTEM.md`（Soft Tonal Studio）：柔和容器底板、中心抬升选中槽、上下选项按距中心偏移平滑衰减文字颜色与透明度，并接入 `StyleHooks::draw_roller`。
3. **L3 `NumberFlow` 滚动数字流**：
   * 参考 `smooth_ui_toolkit::NumberFlow` 与里程表式逐位滚槽交互：支持整数/浮点（`double value`、`precision`、`min_integer_digits`、`show_plus_sign`、`thousands_separator`、`prefix`/`suffix`）。
   * 每位数字按位权（整数位自个位起、小数位自十分位起）独立垂直滚槽，支持 `kAuto`/`kUp`/`kDown` 逐帧单调滚动、可选逐位错峰 `stagger_ms`、弹簧落位、位数变化时整行水平位置平滑过渡，以及等宽数字槽（`tabular` 宽度防抖动）。
   * 完整兼容内置 5×7 点阵字、4-bit `BitmapFont` 与 `#if MCUI_RENDER_TTF` `TtfFont`（严格遵守静态字面量与宿主指针借用期契约），并接入 `StyleHooks::draw_number_flow`。
4. **严格按组件可裁剪的翻译单元隔离、单元测试与无头视觉验收示例**：
   * `PageBuilder::Roller` 与本地默认 `DrawRoller` 独立位于 `src/kit/roller.cc`；`PageBuilder::NumberFlow` 与本地默认 `DrawNumberFlow` 独立位于 `src/kit/number_flow.cc`；`DefaultStyles()` 对应两项保持 `nullptr`、`src/kit/builder.cc` 零引用新组件与 `KitStateStore`；`RollerState::IsActive()` 与 `NumberFlowState::IsActive()` 内联于各自头文件，确保 `state_store.o` 对两组件实现对象零未解析引用。
   * 扩展 `tests/unit/test_kit.cc` 覆盖全部核心契约与边界反例。
   * 新增无头示例 `examples/l3_widgets_showcase/main.cc`（暗/亮双主题多帧 PNG + 脏区图 + JSON 诊断）并完成 `$impeccable` 视觉验收。

### 2.2 非目标（Non-Goals）
* **严禁修改 L1（`include/mooncake_ui/render/`、`src/render/`）与 L2（`include/mooncake_ui/core/`、`src/core/`）任何文件**。
* 本 Spec 不包含 Bencho 风格 `Slider`（`kFilled`）、`RollingCounter` 组合控件、`Toast`/`Dialog` 或 `SlideToConfirm`（留待 Spec 31+）。
* 不引入任何第三方库或 C++ 异常 / RTTI 依赖。

## 3. 目录与文件清单

### 新增文件
* `include/mooncake_ui/kit/roller.h` — `RollerState`（含内联 `IsActive()`）、`RollerProps`、`RollerResult` 声明
* `include/mooncake_ui/kit/number_flow.h` — `NumberFlowDirection`、`NumberFlowDigitSlot`、`NumberFlowState`（含内联 `IsActive()`）、`NumberFlowProps`、`NumberFlowResult` 声明
* `include/mooncake_ui/kit/state_store.h` — `KitStateStore` 声明
* `src/kit/kit_internal.h` — L3 私有内部头文件（不放入 `include/`），声明跨 `.cc` 复用的字体测量、裁剪文本绘制、颜色插值、聚焦框与诊断计数辅助函数
* `src/kit/state_store.cc` — `KitStateStore` 实现（对 `roller.o` / `number_flow.o` 零未解析引用）
* `src/kit/roller.cc` — `RollerState::SnapTo`、`PageBuilder::Roller` 与本地默认 `DrawRoller` 实现（独立翻译单元）
* `src/kit/number_flow.cc` — `NumberFlowState::SnapTo`、`PageBuilder::NumberFlow` 与本地默认 `DrawNumberFlow` 实现（独立翻译单元）
* `examples/l3_widgets_showcase/main.cc` — `Roller` 与 `NumberFlow` 暗/亮双主题多帧无头展示与验收程序

### 修改文件
* `include/mooncake_ui/kit/theme.h` — 将 `enum class MotionMode : uint8_t` 从 `style.h` 迁移至此（保持相同命名空间 `mcui::kit`、底层类型 `uint8_t` 与枚举值 `0/1/2`）
* `include/mooncake_ui/kit/style.h` — 移除已迁移至 `theme.h` 的 `MotionMode` 重复定义，引入 `roller.h`/`number_flow.h`，在 `StyleHooks` 结构体末尾（`draw_backdrop` 之后）追加 `draw_roller` 与 `draw_number_flow`
* `include/mooncake_ui/kit/builder.h` — 前置声明 `class KitStateStore;`；在 `PageContext` 末尾追加 `KitStateStore* kit_state = nullptr;`；在 `PageBuilder` 新增 `Roller(...)` 与 `NumberFlow(...)`（以及必要私有辅助声明供 `roller.cc`/`number_flow.cc` 调用）
* `src/kit/builder.cc` — **不实现** `Roller`/`NumberFlow` 也不引用 `KitStateStore`
* `src/kit/default_styles.cc` — 导出 `src/kit/kit_internal.h` 声明的内部绘制/测量辅助函数；**`DefaultStyles()` 中 `draw_roller` 与 `draw_number_flow` 保持 `nullptr`**
* `CMakeLists.txt` — 在 `ESP_PLATFORM`（`CONFIG_MCUI_ENABLE_KIT`）与桌面 `mcui_kit` 中加入 `src/kit/state_store.cc`、`src/kit/roller.cc`、`src/kit/number_flow.cc`；在 `MCUI_BUILD_HEADLESS` 中注册 `l3_widgets_showcase`
* `tests/unit/test_kit.cc` — 新增 Spec 30 单元测试

> 注：`library.json` 已使用 `"+<src/kit/>"`，`tools/pio_build.py` 基于既有 `srcFilter` 追加可选 render 源，均无需修改即可自动纳入新增 `.cc`。

## 4. 公开 API、数据结构与核心不变量

### 4.1 `include/mooncake_ui/kit/roller.h`

```cpp
#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/core/id.h"
#include "mooncake_ui/core/observable.h"
#include "mooncake_ui/kit/theme.h"
#include "mooncake_ui/render/text_layout.h"
#include "mooncake_ui/render/types.h"

namespace mcui::kit {

struct RollerState {
  static constexpr int kMaxOptions = 100000;

  double visual_offset = 0.0;
  float velocity = 0.0f;
  double drag_start_offset = 0.0;
  int16_t drag_start_y = 0;
  int16_t last_item_height = 0;
  int last_option_count = 0;
  int last_selected = 0;
  int target_row = 0;
  bool last_loop = false;
  bool initialized = false;
  bool dragging = false;
  bool snapping = false;
  bool has_target = false;
  bool active = false;

  void SnapTo(int index, int16_t item_height);
  bool IsActive() const { return active || dragging || snapping; }
};

struct RollerProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* const* options = nullptr;
  std::size_t option_count = 0;
  core::Binding<int> selected{};
  RollerState* state = nullptr;
  int16_t visible_rows = 3;
  int16_t item_height = 0;
  bool loop = false;
  bool enabled = true;
  render::TextAlign align = render::TextAlign::kCenter;
  int16_t width = 0;
  int16_t height = 0;
  MotionMode motion = MotionMode::kInherit;
  core::SpringConfig snap_spring{.stiffness = 220.0f, .damping = 24.0f, .rest_epsilon = 0.01f};
};

struct RollerResult {
  int selected = 0;
  bool changed = false;
  bool dragging = false;
  bool focused = false;
  double visual_index = 0.0;
};

}
```

#### `Roller` 核心不变量
1. **尺寸与行高**：
   * `visible_rows` 规整为奇数 `>= 1`：`rows = props.visible_rows <= 1 ? 1 : (props.visible_rows | 1)`。
   * `item_height`：若 `props.item_height > 0` 取之，否则取 `std::max<int16_t>(28, TextHeight(TextRole::kBody, theme) + 12)`。
   * 自动布局高度：若 `props.height > 0` 取之，否则取 `static_cast<int16_t>(std::clamp<int>(rows * item_height, 34, 32767))`（满足 `docs/DESIGN_SYSTEM.md` 最小触控高度 `>= 34px`，显式 `props.height > 0` 可覆盖）。
2. **索引规整与精度安全上限**：
   * 当 `option_count == 0 || options == nullptr` 时，`PageBuilder::Roller` 直接返回默认 `RollerResult{}`（不注册命中、不绘制、不崩溃）。
   * 有效选项数夹紧为 `n = static_cast<int>(std::min<std::size_t>(props.option_count, static_cast<std::size_t>(RollerState::kMaxOptions)))`；`visual_offset` 与 `drag_start_offset` 持久采用 `double`（binary64 53 位尾数，即使在 `kMaxOptions = 100000` × `item_height = 256` 下仍保持亚像素 1px 拖拽精确不丢失）。
   * `loop == false`：索引夹紧到 `[0, n - 1]`；`loop == true`：索引按欧几里得取模规整到 `[0, n - 1]`：`((idx % n) + n) % n`；`n == 1` 时恒锁索引 `0`。
   * **坐标重建时机**：首次初始化（`!initialized`），或 `item_height != last_item_height || n != last_option_count || props.loop != last_loop` 时，以当前规整 `Binding` 值立即 `SnapTo(binding_selected, item_height)` 并刷新记录字段，清零旧拖拽/滑行/目标态。
3. **目标权威、交互优先级与状态演进**（单帧内通过 `context_.dt_ms` 驱动）：
   * **同轴父 `ScrollView` 优先（以实际认领 `consumes_pointer` 为准）**：保持 L2 零改动与 `builder.cc` 既有路由；当父 `ScrollView` 拥有状态槽并实际认领该次拖拽（`scroll_->consumes_pointer == true`）时阻断子 `Roller` 并按取消规则清理其拖拽态；若父 `ScrollView` 未配置 `UiStateStore` 或槽位耗尽未认领拖拽，手势交由命中的子 `Roller` 处理；若 `route.hit_rect.Empty()` 则不接受指针输入。
   * **模态阻断（`z_layer < min_z_layer`）或 `!props.enabled`**：立即取消一切交互与未落稳运动（`dragging = false`、`velocity = 0.0f`、`snapping = false`、`has_target = false`、`active = false`），并立即将 `visual_offset` 与 `last_selected` 同步对齐到当前可读规整 `Binding` 值（`SnapTo(binding_selected, item_height)`），忽略本帧输入与手势，确保模态关闭后首个正 `dt` 帧绝不提交已取消的拖动。
   * **Binding 写入守卫**：仅当控件主动请求改变选中项且**规整后的新索引 `next != current_selected`** 时，才调用 `props.selected.Set(next)`；仅当 `Set(next)` 返回 `true` 时才置 `result.changed = true` 并更新 `last_selected = next`。连续静止帧、同值落位与无变更帧保证 **0 次 `Binding::Set` 调用**；只读或无效 `Binding`（`Set()` 返回 `false`）不置 `changed = true`，视觉收敛回当前可读值。
   * **四类目标来源的严格区分**：
     1. **外部 `Binding` 变更（`binding_selected != state.last_selected`）**：外部权威覆盖！立即取消旧拖拽/惯性（`dragging = false`、`velocity = 0.0f`），更新 `last_selected = binding_selected`；计算连续目标行 `target_row`（`loop == false` 为 `binding_selected`；`loop == true` 取距当前视觉行 `visual_offset / item_height` 最近的等价行，半圈平局偏向正向 `+`）。若 `animate`，设 `snapping = true`、`has_target = true`、`active = true` 向 `target_row * item_height` 弹簧收敛；若 `!animate`，立即 `SnapTo(binding_selected, item_height)`。**外部值接管的当帧跳过手势与按键/旋钮输入处理，严禁反写回 `Binding`（保证当帧 0 次 `Set`）**。
     2. **触摸拖拽（天然幂等位移）**：
        * `kDragStart`：命中 `route.hit_rect` 且纵向主方向 `|delta.y| >= |delta.x|` 时，进入 `dragging = true`、`snapping = false`、`has_target = false`、`active = true`、`velocity = 0.0f`，记录 `drag_start_offset = visual_offset` 与 `drag_start_y = gesture.start_pos.y`，并按 `raw = drag_start_offset - (gesture.pos.y - drag_start_y)` 更新 `visual_offset`（非循环超界部分乘 `0.35f` 橡皮筋且过冲上限 `item_height`）。
        * `kDragMove`：仅当 `dragging == true` 时按同一公式 `raw = drag_start_offset - (gesture.pos.y - drag_start_y)`（叠加非循环橡皮筋）更新 `visual_offset`；即使同一次物理移动先后送达 `kDragStart` 和 `kDragMove`，位移也天然幂等不重复累加。`loop == true` 拖动中保持 `visual_offset` 在有限周期窗口内避免精度漂移。
        * `kDragEnd`：若 `dragging == true`，先按同一幂等公式用事件最终 `gesture.pos.y` 更新一次 `visual_offset`，再置 `dragging = false`；若 `!animate`，直接取释放时最近格 `target_row = lround(visual_offset / item_height)`（非循环夹紧），按守卫尝试提交规整索引到 `Binding` 并立即 `SnapTo`；若 `animate`，计算释放速度 `v = (elapsed_ms > 0) ? -(pos.y - start_pos.y) * 1000.0f / elapsed_ms : 0.0f`（夹紧至 `[-2400.0f, 2400.0f]` px/s），进入惯性滑行（`has_target = false`、`snapping = false`、`active = true`）。
     3. **点按步进（所见即所得视觉基准，兼容滑行中点按停住）**：`kTap` 命中 `route.hit_rect` 且 `!dragging` 时，以当前连续视觉位置为基准计算目标行：`double tap_row = visual_offset / static_cast<double>(item_height) + (static_cast<double>(tap.y) - center_y) / static_cast<double>(item_height);`，取 `int64_t raw_row = std::llround(tap_row);`（`std::llround` 半格远离零舍入）。若 `loop == false`，先将 `raw_row` 夹紧到 `[0, n - 1]`；规整索引 `next = loop ? WrapIndex(raw_row, n) : static_cast<int>(raw_row)`。若处于自由滑行（`active && !has_target`）或 `next != current_selected`，先清零惯性速度 `velocity = 0.0f`，再经守卫尝试提交 `next`（仅 `next != current_selected` 时调用 `Set(next)`；静止态点按当前中心行 `raw_row == current_selected` 保证 0 次 `Set` 调用且不触发动画）：若 `Set(next)` 返回 `false` 则改锁当前可读值，否则锁定 `target_row = static_cast<int>(raw_row)` 并按 `animate` 置 `snapping = true`、`has_target = true`、`active = true` 平滑吸附或立即 `SnapTo`。
     4. **按键 / 旋钮（以已提交 Binding / 锁定目标为基准）**：`focused && enabled && !dragging` 时，从 `KeyCode::kUp`（`-1`）、`KeyCode::kDown`（`+1`）或 `kEncoderDelta`（`encoder_delta`）计算离散步进 `step`；当 `step != 0` 时：
        * 基准连续行 `base_row`：若 `has_target == true` 取 `target_row`；若 `has_target == false`（含静止态与自由滑行期），`loop == false` 取 `current_selected`，`loop == true` 取与 `current_selected` 同余且距当前 `visual_offset / item_height` 最近的连续行（半圈平局偏向 `+`）。
        * 计算 `int64_t raw_row = base_row + step;`；若 `loop == false` 夹紧至 `[0, n - 1]`；规整索引 `next = loop ? WrapIndex(raw_row, n) : static_cast<int>(raw_row)`。
        * **静止整周期空步进短路与循环同周期重基准防 `int` 溢出**：仅当处于自由滑行（`active && !has_target`）或 `next != current_selected` 时，才继续执行步进与重基准（若静止或已锁定且 `next == current_selected`，属于整周期空步进，直接跳过重基准且不修改 `visual_offset` / `drag_start_offset` / `target_row`）。需要继续步进且 `loop == true && n > 0 && std::abs(raw_row) > n` 时，令 `int64_t shift_cycles = (raw_row >= 0) ? (raw_row / n) : ((raw_row - n + 1) / n)`，同步平移 `raw_row -= shift_cycles * n`、`visual_offset -= static_cast<double>(shift_cycles * n) * item_height`、`drag_start_offset -= static_cast<double>(shift_cycles * n) * item_height`（保持相对视觉偏移与 `raw_row mod n` 严格不变，且 `raw_row` 恒落于 `[0, n - 1]` 永不溢出 `int`）。
        * 清零自由滑行速度 `velocity = 0.0f`，经守卫尝试提交 `next`（仅 `next != current_selected` 时调用 `Set(next)`）：若 `Set` 返回 `false` 则改锁当前可读值，否则锁定 `target_row = static_cast<int>(raw_row)`，并按 `animate` 置 `snapping = true`、`has_target = true`、`active = true` 平滑吸附或立即 `SnapTo`。
   * **惯性与吸附步进（`dt_ms > 0`，单步夹紧防发散）**：
     * **仅当 `active && !dragging && !has_target`**（自由滑行阶段；空闲态 `active == false` 绝不进入此分支）：按 `velocity *= std::exp(-6.0f * dt_s)` 减速并推进 `visual_offset += velocity * dt_s`；非循环越界时加速衰减并触发吸附。当 `std::abs(velocity) <= 40.0f` 或越界时，四舍五入确定 `target_row`（非循环夹紧到 `[0, n - 1]`），经守卫提交规整索引到 `Binding`（若 `Set` 返回 `false` 则改锁当前可读值），置 `snapping = true`、`has_target = true`、`active = true`。
     * **当 `active && !dragging && has_target`**（锁定目标吸附阶段）：用 `snap_spring` 驱动 `visual_offset` 向 `target_row * item_height` 收敛（不重新改写 `target_row`）。
     * **精确落位与停滞保护**：满足 `std::abs(visual_offset - target_px) < 0.25f && std::abs(velocity) < 2.0f`（或正 `dt_ms` 下单步无数值前进且距目标 `< 1.0f`）时精确对齐；若 `loop == true`，将 `visual_offset` 规整回 `[0, n * item_height)` 且 `target_row = WrapIndex(target_row, n)`；置 `snapping = false`、`has_target = false`、`active = false`、`velocity = 0.0f`。
4. **绘制、对比度、稳定 ID 与文本借用契约（Soft Tonal Studio）**：
   * 背景容器：`RoundRect(rect, theme.radius + 2, theme.surface, 1, theme.border)`。
   * 中心选中槽：左右内缩 `4px`、高 `std::max(1, item_height - 4)`、圆角 `theme.radius`，暗色填充 `theme.surface_pressed`（无描边），亮色填充 `theme.surface_pressed` 配 `1px` `theme.border`。
   * 可见行遍历与对比度：仅遍历中心 `floor(visual_index)` 上下 `rows / 2 + 1` 行；`loop == false` 跳过越界行，`loop == true` 取模索引。中心行（`d == 0`）使用 `text_primary`（`alpha = 1.0f`，`>= 7:1` AAA）；紧邻可选行（`0 < d <= 1.0f`）从 `text_primary` 线性插值到 `text_secondary` 且保持 `alpha = 1.0f`（保证明暗双主题下与 `surface` 合成对比度均 `>= 4.5:1` AA 级，完全满足 `docs/DESIGN_SYSTEM.md` §2）；更远边缘预告行（`d > 1.0f`，5 行及以上的最外缘非主选区装饰行）使用 `text_secondary` 且 `alpha = clamp(1.0f - (d - 1.0f) * 0.45f, 0.35f, 1.0f)`（`!enabled` 统一使用 `theme.disabled` 并同比例衰减）。
   * **可见槽位稳定 ID**：每个可见行按相对中心的可见槽位序号分配 `SubDrawId`，避免短列表 `loop == true` 重复显示同一选项发生 `DrawId` 冲突；在 `Roller` 翻译单元内直接选择 `styles_.draw_roller ? styles_.draw_roller : DrawRoller` 绘制（不经 `DefaultStyles()`）。
   * **TTF 文本借用期**：宿主传入的 `options[i]` 指针、主题 `TtfFont` 对象及字体字节须在对应 `DisplayList` 最后一次回放结束前保持有效且不变。

### 4.2 `include/mooncake_ui/kit/number_flow.h`

```cpp
#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/core/id.h"
#include "mooncake_ui/kit/theme.h"
#include "mooncake_ui/render/text_layout.h"
#include "mooncake_ui/render/types.h"

namespace mcui::kit {

enum class NumberFlowDirection : uint8_t {
  kAuto = 0,
  kUp = 1,
  kDown = 2,
};

struct NumberFlowDigitSlot {
  core::SpringState roll{};
  core::SpringState opacity{};
  uint32_t delay_remaining_ms = 0;
  float pending_target = 0.0f;
  int8_t roll_dir = 0;
  bool has_pending = false;
  bool present = false;
  bool exiting = false;

  bool IsActive() const {
    return present && (has_pending || delay_remaining_ms > 0 || roll.active || opacity.active ||
                       exiting);
  }
};

struct NumberFlowState {
  static constexpr std::size_t kMaxIntDigits = 20;
  static constexpr std::size_t kMaxFracDigits = 6;

  NumberFlowDigitSlot int_slots[kMaxIntDigits]{};
  NumberFlowDigitSlot frac_slots[kMaxFracDigits]{};
  core::SpringState content_width{};
  double last_value = 0.0;
  uint8_t active_int_digits = 0;
  uint8_t active_frac_digits = 0;
  bool last_negative = false;
  bool last_valid = false;
  bool initialized = false;
  bool width_initialized = false;
  bool active = false;

  void SnapTo(double value, uint8_t precision = 0, uint8_t min_integer_digits = 1);
  bool IsActive() const {
    if (content_width.active) {
      return true;
    }
    for (std::size_t i = 0; i < kMaxIntDigits; ++i) {
      if (int_slots[i].IsActive()) {
        return true;
      }
    }
    for (std::size_t i = 0; i < kMaxFracDigits; ++i) {
      if (frac_slots[i].IsActive()) {
        return true;
      }
    }
    return false;
  }
};

struct NumberFlowProps {
  core::WidgetId id = core::kInvalidWidgetId;
  double value = 0.0;
  uint8_t precision = 0;
  uint8_t min_integer_digits = 1;
  bool show_plus_sign = false;
  bool thousands_separator = false;
  const char* prefix = nullptr;
  const char* suffix = nullptr;
  TextRole role = TextRole::kTitle;
  render::Color color_override{};
  bool use_color_override = false;
  render::TextAlign align = render::TextAlign::kLeft;
  NumberFlowDirection direction = NumberFlowDirection::kAuto;
  uint16_t stagger_ms = 25;
  core::SpringConfig spring{.stiffness = 220.0f, .damping = 24.0f, .rest_epsilon = 0.005f};
  NumberFlowState* state = nullptr;
  int16_t width = 0;
  int16_t height = 0;
  MotionMode motion = MotionMode::kInherit;
};

struct NumberFlowResult {
  render::Rect rect{};
  bool animating = false;
};

}
```

#### `NumberFlow` 核心不变量
1. **数值规范化与精确无 UB 整数刻度**：
   * `precision` 夹紧到 `[0, 6]`；`min_integer_digits` 夹紧到 `[1, 20]`。
   * **非有限值防御**：若 `!std::isfinite(value)`，即使存在托管或外部 `state`，也立即停止所有动画并清空全部 `has_pending`/`delay_remaining_ms`/`exiting`/`roll.active`/`opacity.active`/`content_width.active`，置 `last_valid = false`、`active = false`，静态渲染 `prefix + "--" + suffix`，返回 `animating = false`。
   * **精确舍入与溢出安全**：记 `scale = 10^precision`，令 `abs_val = std::abs(value)`，将 `abs_val * scale` 夹紧至 `[0.0, 9000000000000000.0]`（`9e15`，IEEE-754 `double` 精确整数范围且远小于 `2^63`），直接调用 **`static_cast<uint64_t>(std::round(clamped))`**（严禁用 `std::floor(x + 0.5)`，确保如 `4503599627370497` 等精确奇整数不被误进位）；绝不对 `INT64_MIN` 取反或向有符号 64 位强转 `>= 2^63` 的 `double`。
   * **负零消除**：仅当 `value < 0.0 && scaled > 0` 时显示 `'-'`；仅当 `show_plus_sign && value >= 0.0 && scaled > 0` 时显示 `'+'`。
2. **按位权对齐、逐帧单调滚动与统一 `has_pending` 启动**：
   * 整数位按位权索引 `int_slots[0]`（个位）、`int_slots[1]`（十位）...；小数位按 `frac_slots[0]`（十分位）...。
   * 首次渲染、无状态（`state == nullptr`）、`!animate`、从无效值恢复或 `precision` 改变时，调用 `SnapTo` 并清空全部 `pending`/`exiting`，同时将 `content_width` 立即 `SnapTo` 当前主题测量目标宽度。
   * 目标数值、符号或有效整数位数（含单独修改 `min_integer_digits`，如 `value = 7` 时 `1 -> 3` 或 `3 -> 1`）发生变化且 `animate == true` 时：
     * 滚动方向 `dir`：`kUp` → `+1`，`kDown` → `-1`，`kAuto` → `(new_value >= last_value ? +1 : -1)`。
     * **严格同向整数目标公式**：设当前连续位置 `cur = slot.roll.value`，目标数字 `dst`（`0..9`），`Mod10(x) = ((x % 10) + 10) % 10`：
       * `dir > 0`：`base = static_cast<int>(std::ceil(cur))`，`target = base + ((dst - Mod10(base) + 10) % 10)`（满足 `target >= cur` 的最小整数）；
       * `dir < 0`：`base = static_cast<int>(std::floor(cur))`，`target = base - ((Mod10(base) - dst + 10) % 10)`（满足 `target <= cur` 的最大整数）。
       * 若新目标方向与当前 `slot.roll.velocity` 符号相反，立即清零 `slot.roll.velocity = 0.0f`；记录 `slot.roll_dir = dir`。
     * **新增高位（含前导零增位）与淡出中重入场（`10 -> 9 -> 10`）**：
       * 若之前 `!present`：初始化 `roll.SnapTo(static_cast<float>(dst - dir))`、`opacity.SnapTo(0.0f)`，`present = true`、`exiting = false`，启动 `roll -> dst`（`roll_dir = dir`）与 `opacity -> 1.0f`。
       * 若之前 `present && exiting`（正在淡出时又恢复为有效位）：立即撤销退出（`exiting = false`），保留当前 `opacity.value` 启动 `opacity.SetTarget(1.0f)`，并按上述同向公式从当前 `roll.value` 滚向新目标 `dst`！
       * 若之前 `present` 现不再需要（含前导零减位）：置 `exiting = true`，清空 `has_pending`/`delay_remaining_ms`，启动 `opacity.SetTarget(0.0f)`；待 `!opacity.active` 且 `opacity.value <= 0.01f` 后置 `present = false`、`exiting = false`。
     * **统一以 `has_pending` 为入口的错峰启动（仅对变化列连续编号，兼容 `delay == 0`）**：
       * 遍历顺序为小数位自最低位（`active_frac_digits - 1` → `0`）再整数位自个位（`0` → `active_int_digits - 1`）；**仅对本轮实际发生目标变化或新入场的列**连续递增 `rank = 0, 1, 2, ...`（未变化列不占位、不递增 `rank`，因此 `100 -> 200` 仅百位变化时其 `rank == 0`、延迟 `0 ms` 当帧立即启动），设置 `delay_remaining_ms = std::min<uint32_t>(300u, rank * props.stagger_ms)`、`pending_target = target`、`has_pending = true`（新目标覆盖旧 `pending`）。
       * 每帧步进时，**统一检查 `if (slot.has_pending)`**：
         * `consume = std::min(dt_ms, slot.delay_remaining_ms);`
         * `slot.delay_remaining_ms -= consume;`
         * `rem_dt = dt_ms - consume;`
         * 若 `slot.delay_remaining_ms > 0`：本帧该列处于等待期，**冻结 `slot.roll`（既不步进也不做 mod-10 归一化，避免破坏 `pending_target` 坐标系）**；
         * 若 `slot.delay_remaining_ms == 0`：立即置 `slot.has_pending = false`，调用 `slot.roll.SetTarget(slot.pending_target)`，并用 `rem_dt` 立即推进 `slot.roll`（`rank == 0` 或 `stagger_ms == 0` 时当帧即启动并消费全部 `dt_ms`）。
     * **双向区间逐帧单调钳制 + 通用数值停滞终止 + 收敛归一化**：
       * 推进 `slot.roll.Step(step_dt, props.spring)` 前记录 `prev_val = slot.roll.value` 与 `prev_vel = slot.roll.velocity`：
         * 若 `slot.roll_dir > 0`：若 `slot.roll.value >= slot.roll.target` 立即 `slot.roll.SnapTo(slot.roll.target)`；否则若 `slot.roll.value < prev_val`（欠阻尼大步长反向摆动）则强制钳制 `slot.roll.value = prev_val` 并置 `slot.roll.velocity = std::max(0.0f, slot.roll.velocity)`（保证任意合法弹簧参数与 `dt_ms` 下每帧均满足 `prev_val <= next_val <= target`）；
         * 若 `slot.roll_dir < 0` 对称：若 `slot.roll.value <= slot.roll.target` 立即 `slot.roll.SnapTo(slot.roll.target)`；否则若 `slot.roll.value > prev_val` 则强制钳制 `slot.roll.value = prev_val` 并置 `slot.roll.velocity = std::min(0.0f, slot.roll.velocity)`；
         * **通用数值停滞终止**：对 `slot.roll`、`slot.opacity` 与 `content_width`，若 `step_dt > 0 && spring.active` 且步进后 `spring.value == prev_val && spring.velocity == prev_vel`（位置与速度的浮点回写均已完全停止数值变化，与量级无关，覆盖 `16374 -> 16384` 等任意大宽度），立即调用 `spring.SnapTo(spring.target)` 结束动画。
       * 收敛判定读 `SpringState::active`（非 `Step()` 返回值）；非退出槽 `!slot.has_pending && !slot.roll.active` 时，调用 `slot.roll.SnapTo(static_cast<float>(Mod10(std::lround(slot.roll.value))))` 同步规整 `value/target/velocity/active` 并置 `roll_dir = 0`。
3. **宽度弹簧、布局尺寸、对齐锚点与退场无重叠占位**：
   * `SnapTo(...)` 只重置数字槽状态，不依赖字体；令 `display_int_digits = std::max<uint8_t>(active_int_digits, highest_exiting_idx + 1)`（无退出列时等于 `active_int_digits`）。
   * 整行目标宽度 `target_width` 由 `PageBuilder::NumberFlow` 用当前 `Theme` 字体实时测量（`prefix` + 符号 + `display_int_digits` 个 `digit_width` + 对应有效千分位逗号 + 小数点 + `active_frac_digits` 个 `digit_width` + `suffix`）。退场期间 `display_int_digits` 保留退场列宽度，保证 `prefix`/`sign` 始终紧贴最左可见整数列左侧且 `x_start >= rect.x`（零重叠、不出左界）；待全部 `exiting` 列淡出完毕（`present = exiting = false`）后，`display_int_digits` 自然回落至 `active_int_digits`，`content_width` 弹簧随之平滑收拢至最终宽度。
   * 首次绘制或 `!animate` 时 `content_width.SnapTo(target_width)` 并置 `width_initialized = true`；动画中 `content_width.SetTarget(target_width)` 并按 `dt_ms` 步进（含通用数值停滞终止）。
   * 自动高度：`props.height > 0 ? props.height : TextHeight(props.role, theme) + 4`；横向容器且 `props.width == 0` 按 `ceil(content_width.value)` 占固有宽，纵向容器 `props.width == 0` 占满父宽并按 `props.align` 以 `content_width.value` 对齐（`x_start` 始终夹紧 `>= rect.x`）。
4. **等宽数字槽、字形纵向偏移与 Alpha 公式、退场列位置、静态字面量与稳定 ID**：
   * 测量当前字体 `'0'..'9'` 的最大字宽作为等宽槽宽 `digit_width`（兼容内置点阵、4-bit `BitmapFont` 与 `#if MCUI_RENDER_TTF` `TtfFont`）。
   * **TTF 借用期安全（CRITICAL）**：绘制单个数字 `'0'..'9'`、符号 `"-"`/`"+"`、`","`、`"."`、占位 `"--"` 时，**必须传入静态只读字符串常量**，严禁传入栈上局部字符数组指针！宿主传入的 `prefix`/`suffix` 及字体对象须在 `DisplayList` 最后一次回放结束前保持有效且不变。
   * **单槽字形位置与 Alpha 公式**：在垂直裁剪盒 `[slot_y, slot_y + line_height]`（与 `canvas.Clip()` 求交）内，令 `base = std::floor(roll.value)`，`frac = roll.value - base`（`[0, 1)`），`d0 = Mod10(static_cast<int>(base))`，`d1 = (d0 + 1) % 10`，`op = clamp(slot.opacity.value, 0.0f, 1.0f)`：
     * `d0` 绘制在 `y0 = slot_y - static_cast<int>(std::lround(frac * line_height))`，`Color.a` 缩放为 `op * (1.0f - frac * 0.65f)`；
     * 当 `frac > 0.001f` 时，`d1` 绘制在 `y1 = y0 + line_height`，`Color.a` 缩放为 `op * (0.35f + frac * 0.65f)`。
   * **多列退出位置**：整数区按 `display_int_digits` 从高位 `display_int_digits - 1` 到个位 `0` 依次排布，`present && exiting` 的高位列自然落在 `prefix`/`sign` 右侧对应原位权槽内原地淡出至 `0`，与 `prefix`/`sign` 及相邻数字槽严格零重叠且不出控件左界。
   * **互不重叠的固定子 ID 段**：`prefix`（`0`）、`sign`（`1`）、`decimal`（`2`）、`suffix`（`3`）、`placeholder`（`4`）、千分位逗号（`10..19`）、整数位 `i` 下/上字形（`100 + 2*i` / `101 + 2*i`）、小数位 `j` 下/上字形（`200 + 2*j` / `201 + 2*j`）。在 `NumberFlow` 翻译单元内直接选择 `styles_.draw_number_flow ? styles_.draw_number_flow : DrawNumberFlow`（不经 `DefaultStyles()`）。

### 4.3 `include/mooncake_ui/kit/state_store.h`

```cpp
#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/core/id.h"
#include "mooncake_ui/kit/number_flow.h"
#include "mooncake_ui/kit/roller.h"
#include "mooncake_ui/render/allocator.h"

namespace mcui::kit {

class KitStateStore {
 public:
  explicit KitStateStore(render::IAllocator* allocator = nullptr);
  ~KitStateStore();
  KitStateStore(const KitStateStore&) = delete;
  KitStateStore& operator=(const KitStateStore&) = delete;
  KitStateStore(KitStateStore&& other) noexcept;
  KitStateStore& operator=(KitStateStore&& other) noexcept;

  void Clear();
  void BeginFrame(uint32_t frame_index);
  void PruneStale(uint32_t max_idle_frames = 1);

  RollerState* GetOrCreateRoller(core::WidgetId id);
  RollerState* FindRoller(core::WidgetId id);
  const RollerState* FindRoller(core::WidgetId id) const;

  NumberFlowState* GetOrCreateNumberFlow(core::WidgetId id);
  NumberFlowState* FindNumberFlow(core::WidgetId id);
  const NumberFlowState* FindNumberFlow(core::WidgetId id) const;

  bool HasActiveAnimations() const;
  std::size_t Count() const;

 private:
  enum class Kind : uint8_t { kRoller = 1, kNumberFlow = 2 };
  struct Entry {
    core::WidgetId id = core::kInvalidWidgetId;
    Kind kind = Kind::kRoller;
    uint32_t last_frame = 0;
    void* state = nullptr;
  };

  void* AllocBytes(std::size_t bytes, std::size_t alignment);
  void FreeBytes(void* ptr, std::size_t bytes, std::size_t alignment);
  void DestroyState(Kind kind, void* state);
  Entry* FindEntry(core::WidgetId id);
  const Entry* FindEntry(core::WidgetId id) const;
  bool EnsureCapacity(std::size_t required);

  render::IAllocator* allocator_ = nullptr;
  Entry* entries_ = nullptr;
  std::size_t count_ = 0;
  std::size_t capacity_ = 0;
  uint32_t current_frame_ = 0;
};

}
```

#### `KitStateStore` 核心不变量
1. **对齐、溢出检查与分配器契约**：
   * 使用 `static_assert` 约束 `Entry`、`RollerState`、`NumberFlowState` 对齐均 `<= alignof(std::max_align_t)`。
   * 注入 `allocator_ != nullptr` 时，`Entry[]` 与具体状态均以真实 `{bytes, alignment, render::MemoryDomain::kDefault}` 调用 `Allocate` 并以完全一致的 `AllocRequest` 释放；扩容前使用 `CheckedAddSize`/`CheckedMulSize` 检查溢出；placement new 构造、按 `Kind` 显式析构。调用方保证 `allocator_` 存活至 `KitStateStore` 析构之后。
   * `src/kit/state_store.cc` 中的 `HasActiveAnimations()` 仅调用头文件内联的 `RollerState::IsActive()` / `NumberFlowState::IsActive()`，**对 `roller.o` 与 `number_flow.o` 零未解析符号引用**。
2. **无效 ID 与跨 Kind 替换强失败安全**：
   * `id == core::kInvalidWidgetId` 一律返回 `nullptr`；`Find*` 错 Kind 返回 `nullptr` 且不刷新 `last_frame`。
   * 同 ID 跨 Kind 替换时，**先分配构造新状态**，成功后再替换条目并按旧 `Kind` 析构释放旧状态；失败返回 `nullptr`，原有旧状态、`Count()` 与其余条目保持不变。
3. **三级状态优先级与诊断**：
   * `props.state != nullptr`（不碰 `kit_state`，不计 `dropped_slots`） → `context.kit_state != nullptr`（仅有效 ID 分配失败返回 `nullptr` 时递增 `diagnostics_.dropped_slots`） → 静态降级（不计 `dropped_slots`）。
4. **回绕回收与移动语义**：
   * `GetOrCreate*` 命中/新建刷新 `last_frame = current_frame_`；`PruneStale(max_idle_frames)` 按 `static_cast<uint32_t>(current_frame_ - entry.last_frame) > max_idle_frames` 回收。`max_idle_frames == UINT32_MAX` 表示永不回收；对有限阈值，宿主须保证 `uint64_t(max_idle_frames) + 最大回收间隔 < (uint64_t{1} << 32)`。
   * 移动赋值处理自移动，先用目标原 `allocator_` 调用 `Clear()`，再接管源成员并将源置空。

### 4.4 `StyleHooks`、`PageContext` 与 `PageBuilder` 增量签名

* **兼容性说明**：以下变更保持源码级兼容（保留位置初始化如 `test_kit.cc:1804` 与全部指定初始化）；因公开结构体大小变化，库与调用方须使用一致的头文件与 `MCUI_RENDER_TTF` 宏配置重新编译。
* `include/mooncake_ui/kit/style.h`（追加在 `StyleHooks` 末尾 `draw_backdrop` 之后）：
  ```cpp
  void (*draw_roller)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                      const RollerProps& props, const RollerResult& state, const Theme& theme,
                      void* user_data) = nullptr;
  void (*draw_number_flow)(render::Canvas& canvas, core::WidgetId id, const render::Rect& rect,
                           const NumberFlowProps& props, const NumberFlowState* state,
                           const Theme& theme, void* user_data) = nullptr;
  ```
* `include/mooncake_ui/kit/builder.h`：
  * `PageContext` 末尾追加：`KitStateStore* kit_state = nullptr;`
  * `PageBuilder` 公开方法新增：
    ```cpp
    RollerResult Roller(const RollerProps& props);
    NumberFlowResult NumberFlow(const NumberFlowProps& props);
    ```

## 5. 边界条件与错误处理

* **无异常 / 无 RTTI**：全链路 `-fno-exceptions -fno-rtti` 零警告编译；分配失败安全降级。
* **`Roller` 极端边界**：`option_count == 0/1`、`options == nullptr`、`options[i] == nullptr`、超上限夹紧 `kMaxOptions`、`item_height/option_count/loop` 动态变化重建坐标、同次物理移动 `kDragStart + kDragMove` 去重、模态取消后不写回、静止帧 0 次 `Binding::Set`、只读/无效 `Binding`、嵌套纵向/横向 `ScrollView` 与裁空。
* **`NumberFlow` 极端边界**：`NaN`/`±Inf` 停止托管动画并渲染 `"--"`、`-0.0` 消负号、`4503599627370497` 精确奇整数舍入、`rank == 0` 与 `stagger_ms == 0` 零延迟立即启动、中途换目标逐帧单调无过冲、淡出中重入场（`10 -> 9 -> 10`）、大宽度浮点停滞终止、`MCUI_RENDER_TTF=OFF/ON` 双配置与离开构建作用域后回放。

## 6. 可执行验收标准（Acceptance Criteria）

1. **双配置独立目录构建与测试（零警告）**：
   * OFF：`cmake --preset headless -DMCUI_RENDER_TTF=OFF && cmake --build --preset headless && ctest --preset headless --output-on-failure`（全绿零警告）。
   * ON：`cmake -S . -B build/ttf_on -DMCUI_RENDER_TTF=ON -DMCUI_BUILD_HEADLESS=ON -DBUILD_TESTING=ON && cmake --build build/ttf_on --target test_kit && ctest --test-dir build/ttf_on -R '^test_kit$' --output-on-failure`（含 TTF 离开构建作用域后回放 `Roller`/`NumberFlow` 的像素断言）。
2. **分层改动、下层零堆、TTF 符号与三探针链接裁剪验证**：
   * 分层检查：以 Spec 29 收官提交 `b2ee29e` 为基线，运行 `git diff --name-only b2ee29e` 与 `git status --porcelain --untracked-files=all`，确认 **0 修改/新增**于 `include/mooncake_ui/render/`、`src/render/`、`include/mooncake_ui/core/`、`src/core/`。
   * 下层零堆符号：对 OFF 与 ON 两套构建的 `libmcui_render.a`、`libmcui_core.a` 分别运行 `nm -u`（结合 `c++filt` 反修饰并兼容平台前导下划线）确认 0 默认堆分配/释放引用（`malloc`/`calloc`/`realloc`/`free`/`operator new`；排除 placement new）。
   * OFF 无 TTF 符号：对 OFF 构建产物的 `nm` 全表（定义与未定义）确认无 TTF 相关符号。
   * **三重最小链接裁剪探针**：分别检查未 strip 最终产物或目标文件符号表——① `l3_settings_demo`（仅旧控件）不含 `KitStateStore`/`Roller`/`NumberFlow` 符号；② `state_store.o` 对 `roller.o`、`number_flow.o` 无未解析引用；③ 仅链接 `Roller` 的最小探针不含 `NumberFlow` 绘制/构建符号，仅链接 `NumberFlow` 的最小探针不含 `Roller` 绘制/构建符号。
   * **PlatformIO / ESP-IDF 冒烟**：运行 `python3 -m unittest tests/unit/test_pio_build.py` 通过；若本机已配齐 IDF/PIO 环境则同步验证 `CONFIG_MCUI_ENABLE_KIT=n/y` 与 PIO 引用新组件链接，否则在 `[HANDOFF]` 中如实说明环境限制。
3. **单元测试（`tests/unit/test_kit.cc` 覆盖全部核心与反例断言）**：
   * `KitStateStore`：创建/查找/同 ID 跨 Kind 成功替换与 **OOM 失败保留旧条目**/计数 `IAllocator` 分配释放闭环（含非空跨分配器移动赋值与自移动）/`PruneStale` `UINT32_MAX -> 0 -> 1` 回绕、等于阈值边界与 `UINT32_MAX` 永不回收/`HasActiveAnimations`/三级状态优先级与 `dropped_slots`。
   * `Roller`：非循环夹紧、循环无缝衔接与跨缝连续吸附、**循环超大累计步进同周期重基准不溢出 `int`（如 `100000` 选项连续多次 `encoder_delta = 32767`、`dt_ms = 0` 后提交索引与 `target_row` 一致）**、大索引高行高（如第 `90000` 行、`item_height = 256`）1px 拖拽精度不丢失（含断言 `draw_roller` 收到 `visual_index` 增量为 `1.0 / 256.0`）、同次移动 `kDragStart+kDragMove` 幂等、点按/按键/旋钮步进（含惯性滑行中点按按视觉位置 `llround(visual_index + (tap.y - center_y) / item_height)` 精准落位、静止点按中心 0 次 setter、以及自由滑行期首个 `kDown`/`kEncoderDelta` 以已提交 `Binding` 为基准步进）、外部 `Binding` 优先且不反写、**模态取消后首个正 `dt` 帧仍不写回**、**连续静止帧 `Binding::Set` 调用数为 0**、只读/无效 `Binding`、`item_height/loop/option_count` 变更重建坐标、嵌套纵向/横向 `ScrollView`（含父 `ScrollView` 无 `UiStateStore` 槽位时未认领拖拽交由子 `Roller`）与裁空、`props.state`/`kit_state`/无状态降级、自定义 `StyleHooks::draw_roller`、`option_count == 0/1` 与自动高度 `>= 34px`。
   * `NumberFlow`：整数/小数/千分位/正负号/前导零/前后缀、`-0.0`/`NaN`/`±Inf`/**精确奇整数 `4503599627370497` 舍入**、`9 -> 10` 与 `10 -> 9` 滚槽与带前缀 `kLeft` 退场零重叠/不出左界、**纯 `min_integer_digits` 变更（`value = 7` 时 `1 -> 3` 高位入场且 `IsActive() == true`、`3 -> 1` 高位退场）**、**`10 -> 9 -> 10` 淡出中重入场**、**仅对变化列计数 `rank`（含 `100 -> 200` 在 `stagger_ms = 25` 下百位 `rank == 0` 当帧立即启动）及 `stagger_ms == 0` 零延迟启动**、**按连续 `roll.value` 断言逐帧单调无反向（含中途换目标 `cur=9.4, dst=9, kUp -> 19` 与欠阻尼大步长 `stiffness=220, damping=1, dt=80ms->261ms` 反例）及落稳后 mod-10 归一化**、**任意大宽度（如 `16374 -> 16384` 每帧 1ms）数值停滞终止**、**重复静止帧同时断言 `!IsActive()` + `RenderStatus::kIdle` + `dirty_pixels == 0`**、`props.state`/`kit_state` 双模式、自定义 `StyleHooks::draw_number_flow`。
4. **无头视觉示例与 `$impeccable` 验收**：
   * 运行 `l3_widgets_showcase` 生成暗色与亮色多帧 PNG（静止帧、`Roller` 滚动中帧、`NumberFlow` 翻滚中间帧、聚焦态）与 JSON 诊断，确认 `dropped_cmds == 0`、`dropped_hits == 0`、`dropped_slots == 0`。
   * 对输出 PNG 执行 `$impeccable` 审查并打磨视觉细节，在 `[HANDOFF]` 中附上截图路径与改进摘要。
5. **注释合规**：
   * 非 `examples/` 新增与改动文件严格遵守 `AGENTS.md` §3.1 极简不变量注释规则。

## 7. 变更日志（Changelog）

* **2026-11-24（Rev 9）**：同步横向审查裁决并关闭 `codex 6.2 sol` 上报的 `[SPEC_BLOCKER]`（静止整周期空步进与 Rev 8 重基准条件冲突）：
  * 明确 §4.1 按键/旋钮仅在自由滑行或 `next != current_selected` 时执行步进与循环同周期重基准，静止整周期空步进直接短路不改写 `visual_offset` / `drag_start_offset`；
  * 同步在 §4.1 明确外部 `Binding` 接管当帧跳过手势与按键/旋钮输入、以及 `kDragEnd` 先按最终 `gesture.pos.y` 更新幂等坐标，使 Spec 与审查修订完全一致。
* **2026-11-24（Rev 8）**：一次性裁决 `codex 6.2 sol` 汇总上报的 4 项 `[SPEC_BLOCKER]`：
  * `Roller` 循环步进新增同周期重基准（`|raw_row| > n` 时同步平移 `raw_row`/`visual_offset`/`drag_start_offset`，保留 `int target_row` 且永不溢出）；
  * 嵌套 `ScrollView` 明确以父视图实际认领 `scroll_->consumes_pointer` 为准（无槽位未认领时交由子 `Roller`）；
  * `NumberFlow` 将纯 `min_integer_digits` 变更纳入高位入场/退场与宽度平滑过渡流程；
  * `NumberFlow` 错峰 `rank` 冻结为仅对本轮实际变化/新入场列连续编号（`100 -> 200` 百位 `rank == 0` 立即启动），并在 §6.3 补齐 4 项反例断言。
* **2026-11-24（Rev 7）**：裁决 `codex 6.2 sol` 上报的 `[SPEC_BLOCKER]`（§4.1 自由滑行期首个按键/旋钮步进基准）：采纳方案 1，离散按键/旋钮在 `has_target == false` 时以已提交 `Binding`（循环模式取同余最近连续行）为基准、在 `has_target == true` 时以 `target_row` 为基准步进，同时清零滑行速度并锁定目标行，并在 §6 补充对应断言。
* **2026-11-24（Rev 6）**：裁决 `codex 6.2 sol` 上报的 `[SPEC_BLOCKER]`（§4.1 点按步进在惯性滑行期的基准行）：采用所见即所得视觉基准 `raw_row = std::llround(visual_offset / item_height + (tap.y - center_y) / item_height)`，同时明确滑行中点按清零惯性并锁定目标行、静止点按当前中心行 0 次 `Set` 调用，并在 §6 补充滑行中点按断言。
* **2026-11-24（Rev 5）**：关闭 `codex 6.2 astra` 最后 1 项 P1：将 `RollerResult::visual_index` 改为 `double`（消除高行数大行高绘制接口精度回退），并在 §6 补充 `draw_roller` 收到 `1.0 / 256.0` 增量断言。全部 P0/P1 清零，正式放行编码。
* **2026-11-24（Rev 4）**：关闭 `codex 6.2 astra` 终审最后 1 项 P0 与 4 项 P1：
  * `NumberFlow` 升级为双向区间逐帧单调钳制（`prev_val <= next_val <= target`，消除欠阻尼大步长帧间反向），数值停滞终止改为与量级无关的 `value == prev_val && velocity == prev_vel` 判据（覆盖 `16374 -> 16384`），退场期按 `display_int_digits` 占位确保带前缀/符号及 `kLeft` 零重叠不出左界；
  * `RollerState::visual_offset`/`drag_start_offset` 改用 `double` 彻底消除高行数大行高 1px 拖拽精度损失，紧邻可选行（`d <= 1`）保持 `alpha = 1.0f` 满足 `DESIGN_SYSTEM.md` AA 对比度；
  * §6 分层检查固定以基线提交 `b2ee29e` 为基准（`git diff --name-only b2ee29e` + `git status --porcelain --untracked-files=all`）并补齐全部反例单测。
* **2026-11-24（Rev 3）**：吸收 `codex 6.2 astra` 二轮复审全部 3 项 P0 与 5 项 P1 意见完成最终冻结：
  * `Roller`：滑行入口严格收紧为 `active && !dragging && !has_target`，模态取消同步对齐可读值，新增同值 `Binding::Set` 守卫（静止帧 0 次 setter），上限收紧至 `kMaxOptions = 100000` 防 `float` 丢行，支持动态属性变化重建坐标，拖拽按 `drag_start_offset - (pos.y - start_pos.y)` 幂等计算，并明确邻近行最小可见 alpha；
  * `NumberFlow`：冻结逐帧单调无过冲钳制（消除弹簧回摆反向）、统一以 `has_pending` 为错峰启动入口（修复零延迟卡死与等待期坐标系漂移）、改用 `std::round` 保护精确奇整数、加入正 `dt` 浮点停滞终止规则（解决大宽度弹簧永久 active）、补全淡出中重入场（`10->9->10`）与单槽字形位置/Alpha 及多列退场规则；
  * 裁剪与验收：将 `RollerState::IsActive()` / `NumberFlowState::IsActive()` 内联于头文件消除 `state_store.o` 反向强引用；补齐 `PruneStale` 回绕宽整数前提与 `UINT32_MAX` 语义、显式 `-DMCUI_RENDER_TTF=OFF/ON` 独立构建、`nm` 全表与反修饰堆符号核对、三重最小链接裁剪探针与全部反例单测。
* **2026-11-24（Rev 2）**：吸收 `codex 6.2 astra` 一轮预审 P0/P1/P2 意见完成架构与 API 修订。
* **2026-11-24（Rev 1）**：初版起草（v1.7 第一批 L3 扩展：L3 专属 `KitStateStore` + `Roller` + `NumberFlow`，零 L1/L2 改动）。
