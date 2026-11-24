# Spec 27：L2 图层栈、Modal 输入/焦点隔离与快照转场原语

- **Spec 编号**：27
- **状态**：`Accepted`（已验收并归档）
- **所属 Phase**：v1.6 垂直升级（补齐 `AGENTS.md` §2 原定 L2 `mcui::core` 图层栈与快照转场职责）
- **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`include/mooncake_ui/core/hit_test.h`、`include/mooncake_ui/core/focus.h`、`include/mooncake_ui/core/animator.h`、`include/mooncake_ui/core/gesture.h`、`include/mooncake_ui/render/canvas.h`、`include/mooncake_ui/render/matrix.h`、`include/mooncake_ui/render/surface.h`
- **依赖的已验收 Spec**：Spec 01–26（`docs/specs/archive/`），基线提交 `e8d20e9`

## 1. 范围与非目标（Scope & Non-Goals）

### 本阶段目标（In Scope）
1. **L2 零堆图层栈（`LayerStack`）**：
   - 新增 `include/mooncake_ui/core/layer_stack.h` 与 `src/core/layer_stack.cc`，以调用方提供的固定容量存储管理多层级 UI（主页面、模态弹窗、悬浮条/Toast），保持严格递增 `z_layer` 顺序。
   - 自动计算当前最高模态层的 `MinInteractiveZLayer()`，提供层级输入准入判断 `AcceptsLayer(z_layer)`、点击模态外部关闭判定 `ShouldDismissTopModal(gesture)`，以及嵌套模态进出栈/中间移除时的焦点恢复链维护。
2. **L2 命中与焦点层的模态隔离扩展（源码兼容）**：
   - 为 `HitRegistry::HitTest` 与 `FocusManager` 各导航/同步方法增加默认值为 `0` 的 `uint8_t min_z_layer = 0` 参数，使低于顶层模态 `z_layer` 的控件自动退出指针命中与按键/旋钮焦点循环，保持仓库既有直接调用重新编译后的源码兼容。
3. **L2 快照转场原语（`SnapshotTransition`）**：
   - 新增 `include/mooncake_ui/core/transition.h` 与 `src/core/transition.cc`，基于既有 `SpringState` 与 L1 `Canvas::BlitSurface`/`BlitTransform` 提供零堆、零拷贝的离屏快照转场合成器（`kNone`、`kFade`、`kSlideLeft`、`kSlideRight`、`kSlideUp`、`kSlideDown`、`kScaleFade`）。
   - 不绑架宿主页面路由状态机，不内置任何页面栈或帧缓冲分配——离屏快照（如 `OwnedSurface::View()`）完全由调用方管理。
4. **构建集成与全量单元测试**：
   - 在 `CMakeLists.txt`（本机 `mcui_core` + core 单测循环，以及 `ESP_PLATFORM` 分支 `CONFIG_MCUI_ENABLE_CORE` 下的 `mcui_srcs`）加入 `src/core/layer_stack.cc`、`src/core/transition.cc` 并注册新单测目标 `test_layer_transition`（`tests/unit/test_layer_transition.cc`）。

### 非目标（Non-Goals）
- 不修改 L1（`include/mooncake_ui/render/`、`src/render/`）或 L3（`include/mooncake_ui/kit/`、`src/kit/`）任何源码。
- 不引入任何带视觉样式的弹窗/Toast 控件或 `#if MCUI_RENDER_EFFECTS` 毛玻璃遮罩（归入 Spec 28）。
- 不引入应用层路由器、页面生命周期管理器或隐式离屏帧缓冲分配。

## 2. 目录与文件清单（允许修改白名单）

仅允许新增或修改以下 10 个文件：
1. `include/mooncake_ui/core/hit_test.h`（修改）
2. `src/core/hit_test.cc`（修改）
3. `include/mooncake_ui/core/focus.h`（修改）
4. `src/core/focus.cc`（修改）
5. `include/mooncake_ui/core/layer_stack.h`（新增）
6. `src/core/layer_stack.cc`（新增）
7. `include/mooncake_ui/core/transition.h`（新增）
8. `src/core/transition.cc`（新增）
9. `CMakeLists.txt`（修改）
10. `tests/unit/test_layer_transition.cc`（新增）

## 3. 公开 API、数据结构与核心不变量

### 3.1 `HitRegistry` 与 `FocusManager` 最小交互层扩展

1. `include/mooncake_ui/core/hit_test.h`：
   ```cpp
   WidgetId HitTest(render::Point p, uint8_t min_z_layer = 0) const;
   ```
   - 保留既有坐标判定条件（`bounds.x <= p.x && p.x < bounds.Right() && bounds.y <= p.y && p.y < bounds.Bottom()`，不改用 `Rect::Contains` 以保持 `INT16_MAX` 边界兼容），仅过滤 `entry.enabled && !bounds.Empty() && entry.z_layer >= min_z_layer`；多个命中按既有规则取最高 `z_layer`（同层取后注册者）。
2. `include/mooncake_ui/core/focus.h`：
   ```cpp
   bool SetFocus(WidgetId id, const HitRegistry& registry, uint8_t min_z_layer = 0);
   WidgetId Sync(const HitRegistry& registry, uint8_t min_z_layer = 0);
   WidgetId MoveNext(const HitRegistry& registry, uint8_t min_z_layer = 0);
   WidgetId MovePrev(const HitRegistry& registry, uint8_t min_z_layer = 0);
   WidgetId HandleNavigation(const InputEvent& event, const HitRegistry& registry,
                             uint8_t min_z_layer = 0);
   ```
   - 可聚焦判定扩展为 `entry.enabled && entry.focusable && entry.z_layer >= min_z_layer`（保留空矩形可聚焦条目、按注册顺序循环及失败 `SetFocus` 保留原焦点语义）。
   - `HandleNavigation` 的按键、编码器及回退 `Sync` 分支以及 `MoveBy` 的两次扫描均严格透传同一 `min_z_layer`。
   - `Sync(registry, min_z_layer)` 若当前焦点位于 `< min_z_layer` 的下层或不可聚焦，自动清空焦点并返回 `kInvalidWidgetId`。
   - **兼容范围**：默认参数 `min_z_layer = 0` 对仓库既有直接调用重新编译后源码兼容（成员函数指针类型与链接符号随新增形参改变）。
   - **宿主分发契约**：在 L2/L3 组合使用时，宿主负责按 `LayerStack::AcceptsLayer(z_layer)` 向各层（含 L3 `PageBuilder`）分发输入、在层级阻断变化时清理下层指针捕获，并消费触发 `ShouldDismissTopModal` 的该次 Tap 事件，避免下层继续响应。

### 3.2 `include/mooncake_ui/core/layer_stack.h`

```cpp
#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/core/focus.h"
#include "mooncake_ui/core/gesture.h"
#include "mooncake_ui/core/hit_test.h"
#include "mooncake_ui/core/id.h"
#include "mooncake_ui/render/types.h"

namespace mcui::core {

struct LayerEntry {
  WidgetId id = kInvalidWidgetId;
  uint8_t z_layer = 0;
  bool modal = false;
  bool dismiss_on_outside = false;
  render::Rect content_bounds{};
  WidgetId saved_focus = kInvalidWidgetId;
  uint8_t saved_focus_z = 0;
  WidgetId saved_focus_layer_id = kInvalidWidgetId;
};

class LayerStack {
 public:
  LayerStack() = default;
  LayerStack(LayerEntry* storage, std::size_t capacity);

  void Clear();
  bool Push(const LayerEntry& entry, FocusManager* focus = nullptr,
            const HitRegistry* registry = nullptr);
  bool Pop(FocusManager* focus = nullptr, const HitRegistry* registry = nullptr);
  bool Remove(WidgetId id, FocusManager* focus = nullptr, const HitRegistry* registry = nullptr);

  std::size_t Count() const;
  std::size_t Capacity() const;
  bool Empty() const;
  const LayerEntry* Data() const;
  const LayerEntry* Top() const;
  const LayerEntry* TopModal() const;
  const LayerEntry* FindById(WidgetId id) const;

  bool HasModal() const;
  uint8_t MinInteractiveZLayer() const;
  bool AcceptsLayer(uint8_t z_layer) const;
  bool ShouldDismissTopModal(const GestureEvent& gesture) const;

 private:
  LayerEntry* storage_ = nullptr;
  std::size_t capacity_ = 0;
  std::size_t count_ = 0;
};

}
```

#### `LayerStack` 核心不变量
1. **调用方存储与指针有效期**：
   - 调用方提供的 `LayerEntry` 数组必须在 `LayerStack` 整个使用期间保持有效。
   - `Top()`、`TopModal()`、`FindById()` 返回底层数组内指针；调用 `Push`/`Pop`/`Remove`/`Clear`（尤其 `Remove` 压紧数组）后既有指针可能失效或指向不同层，跨栈变更应保存 `WidgetId` 并重新查询。
   - `Clear()` 仅重置 `count_ = 0`，不触碰外部 `FocusManager`。
2. **严格递增 `z_layer` 与唯一 ID**：
   - `Push` 拒绝以下任意情况并返回 `false`（保持栈状态不变，不触碰 `focus`）：
     - `storage_ == nullptr` 或 `count_ == capacity_`；
     - `entry.id == kInvalidWidgetId`；
     - `FindById(entry.id) != nullptr`（ID 重复）；
     - `count_ > 0 && entry.z_layer <= storage_[count_ - 1].z_layer`（新层 `z_layer` 必须严格大于当前栈顶；当栈顶 `z_layer == 255` 时无法继续入栈）。
3. **模态阻断语义**：
   - `TopModal()` 从栈顶（`count_ - 1`）向下扫描返回首个 `modal == true` 的层；无则返回 `nullptr`。
   - `HasModal()` 等价于 `TopModal() != nullptr`。
   - `MinInteractiveZLayer()` 在有模态层时返回 `TopModal()->z_layer`，无模态层时返回 `0`。
   - `AcceptsLayer(uint8_t z_layer)` 返回 `z_layer >= MinInteractiveZLayer()`（允许位于最高模态层之上的非模态 Toast/HUD 仍可交互；宿主须确保交互条目的 `z_layer` 对应存活层）。
4. **焦点所有权、精确归属、恢复链与上层持焦保护**：
   - `saved_focus`、`saved_focus_z` 与 `saved_focus_layer_id` 完全由 `LayerStack` 内部维护：
     - 每次成功 `Push(entry, focus, registry)` 时，**先无条件将新入栈条目的保存字段归零**为 `(kInvalidWidgetId, 0, kInvalidWidgetId)`（忽略任何调用方预填值，包括 `focus != nullptr` 但当前无焦点的情形）。
     - 若 `entry.modal && focus != nullptr`：在入栈前读取 `prev = focus->Focused()` 并调用 `focus->ClearFocus()`；**仅当** `prev != kInvalidWidgetId && registry != nullptr` 且能在 `registry` 中查到 `const HitEntry* hit = registry->FindById(prev)` 时，才保存恢复目标：
       - `saved_focus = prev`、`saved_focus_z = hit->z_layer`；
       - 在入栈前的栈中按 `hit->z_layer` 查找对应层：若找到层 `owner`，记录 `saved_focus_layer_id = owner->id`（标记为**栈内层目标**）；若未找到（例如宿主未将基础页压栈、仅将弹窗压栈），记录 `saved_focus_layer_id = kInvalidWidgetId`（标记为**栈外宿主目标**）。
       - 当 `registry == nullptr` 或 `registry->FindById(prev) == nullptr` 时，不猜测归属，保持保存字段为归零无效状态（同时已清空当前焦点）。
   - **删除中间模态层的恢复链维护**：
     - 当 `Remove(id, focus, registry)` 移除的层 `removed`（原下标 `idx`）为模态层且**不是**移除前的 `TopModal()` 时：从 `idx + 1` 向上找到第一个 `modal == true` 的层 `upper`；若 `upper.saved_focus != kInvalidWidgetId && upper.saved_focus_layer_id == removed.id`（精确按层 ID 归属匹配被删层 `removed`），则将 `removed` 的恢复目标接续给 `upper`（`upper.saved_focus = removed.saved_focus; upper.saved_focus_z = removed.saved_focus_z; upper.saved_focus_layer_id = removed.saved_focus_layer_id;`）；若不匹配（例如属于 `removed` 之上的存活 HUD 或栈外目标），保留 `upper` 原有保存字段不变。此分支不修改当前活跃焦点。
   - **弹出/移除顶层模态层时的焦点恢复与上层持焦保护**：
     - 当 `Pop` 或 `Remove` 移除的层 `removed` 恰好是移除前的 `TopModal()` 且 `focus != nullptr` 时：
       - 首先检查当前焦点是否位于 `removed` 之上的存活层（例如顶层 Toast）：若 `registry != nullptr`、当前 `focus->Focused() != kInvalidWidgetId`、能在 `registry` 找到该焦点条目 `curr` 且 `curr->enabled && curr->focusable && curr->z_layer > removed.z_layer` 且栈中存在 `z_layer == curr->z_layer` 的存活层，则**保留当前焦点不变**；
       - 否则执行恢复：仅当 `registry != nullptr && removed.saved_focus != kInvalidWidgetId` 时，按目标归属验证后调用 `focus->SetFocus(removed.saved_focus, *registry, MinInteractiveZLayer())`：
         - **栈内层目标（`removed.saved_focus_layer_id != kInvalidWidgetId`）**：必须验证 `const LayerEntry* owner = FindById(removed.saved_focus_layer_id)` 仍在栈中存活（即使栈已空也不得绕过存活检查），且 `registry->FindById(removed.saved_focus)` 存在且 `target->z_layer == owner->z_layer`，再调用 `SetFocus`；
         - **栈外宿主目标（`removed.saved_focus_layer_id == kInvalidWidgetId`）**：直接调用 `SetFocus`；
         - 任一校验失败或 `SetFocus` 返回 `false` 时，调用 `focus->ClearFocus()`。
     - **`Pop` 或 `Remove` 任一普通层（非模态层）**：`LayerStack` 不主动改写焦点；若被删普通层曾持有焦点，由宿主在 `registry` 重建后调用 `focus.Sync(registry, layers.MinInteractiveZLayer())` 同步清理。
   - **宿主 `HitRegistry` 与栈的时序一致性契约**：普通持焦层被删除（`Pop`/`Remove`），或已删除层的 `z_layer` 被新层复用后，宿主须在下一次依赖焦点归属判断的 `Push`/`Pop`/`Remove` 操作前，重建 `HitRegistry` 并调用 `focus.Sync(registry, layers.MinInteractiveZLayer())`；若此时 `registry` 尚未重建，调用方须传 `registry = nullptr` 放弃本次自动保存或恢复。仅针对此前已由 `Push` 捕获了 `saved_focus_layer_id` 的栈内恢复链（如 `Remove(A) → Pop(B)` 或先压 `B` 再删 `H` 后 `Pop(B)`），即使传入尚未重建的旧 `registry`，`LayerStack` 仍凭 `saved_focus_layer_id` 精确判定层存活状态。
5. **外部点击关闭判定 `ShouldDismissTopModal(gesture)`**：
   - 令半开点包含判定 `ContainsPoint(r, p)` 为 `!r.Empty() && r.x <= p.x && p.x < r.Right() && r.y <= p.y && p.y < r.Bottom()`（与 `HitTest` 半开边界口径一致）。
   - 仅当同时满足以下全部条件时返回 `true`：
     - `const LayerEntry* modal = TopModal(); modal != nullptr`；
     - `modal->dismiss_on_outside` 为 `true`；
     - `gesture.type == GestureType::kTap`；
     - `!modal->content_bounds.Empty()`；
     - `gesture.start_pos` 与 `gesture.pos` **均不在** `modal->content_bounds` 内（防止“模态内按下、刚越界抬起”误关）；
     - 且位于 `modal` 之上的任意非空 `content_bounds` 层也**均不包含** `gesture.start_pos` 与 `gesture.pos`（避免点击顶层悬浮 Toast 时误关下层 Modal；空 `content_bounds` 的上层不阻挡判定）。

### 3.3 `include/mooncake_ui/core/transition.h`

```cpp
#pragma once

#include <cstdint>

#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::core {

enum class TransitionKind : uint8_t {
  kNone = 0,
  kFade = 1,
  kSlideLeft = 2,
  kSlideRight = 3,
  kSlideUp = 4,
  kSlideDown = 5,
  kScaleFade = 6,
};

struct TransitionConfig {
  TransitionKind kind = TransitionKind::kSlideLeft;
  SpringConfig spring{};
  float scale_from = 0.92f;
  render::SampleMode sample = render::SampleMode::kBilinear;
  bool dither = false;
};

class SnapshotTransition {
 public:
  void Start(const TransitionConfig& config = {});
  bool Step(uint32_t dt_ms);
  void Cancel();
  void Finish();

  bool Active() const;
  float Progress() const;
  TransitionKind Kind() const;
  const TransitionConfig& Config() const;

  bool Compose(render::Canvas& canvas, uint32_t id_base, const render::Rect& viewport,
               const render::SurfaceView& from_snapshot, const render::SurfaceView& to_snapshot,
               uint32_t from_version = 0, uint32_t to_version = 0) const;

 private:
  TransitionConfig config_{};
  SpringState spring_{.value = 1.0f, .velocity = 0.0f, .target = 1.0f, .active = false};
};

}
```

#### `SnapshotTransition` 核心不变量
1. **状态机、`Progress()` 口径与空闲休眠**：
   - 默认构造后处于静止完成态（`Active() == false`，`Progress() == 1.0f`）。
   - `Progress()` 直接返回原始弹簧值 `spring_.value`（与 `SpringState::value` 一致，欠阻尼时可能略超出 `[0, 1]`）。
   - `Start(config)`：保存 `config`；若 `config.kind == TransitionKind::kNone`，立即 `spring_.SnapTo(1.0f)`（`Active() == false`）；否则置 `spring_ = {.value = 0.0f, .velocity = 0.0f, .target = 1.0f, .active = true}`。
   - `Step(dt_ms)`：若 `!spring_.active` 返回 `false`；否则调用 `spring_.Step(dt_ms, config_.spring)` 并返回状态是否变化。
   - `Finish()` 与 `Cancel()` 均调用 `spring_.SnapTo(1.0f)`（立即进入静止态，`Active() == false`）。
2. **局部 `viewport` 坐标系、整数设备裁剪框、零绘制优先与 `ClipGuard` 隔离**：
   - `viewport` 定义在当前 `canvas` 的**局部坐标系**中。
   - 先校验局部 `viewport` 与父变换 `t = canvas.Transform()`：若 `viewport.Empty()` 或 `!t.IsFinite()`，直接返回 `true`（0 命令，不申请 `ClipGuard`）。
   - 计算整数设备裁剪框 `device_clip = t.TransformBounds(viewport)`（隔离边界统一为 L1 `TransformBounds` 返回的整数设备包围盒，对分数平移按 L1 `floor`/`ceil` 取整，对旋转/剪切取轴对齐包围盒）。若 `device_clip.Empty()`（包括 `Scale(0, 0)` 将四角映射至同一点产生空设备框的情形），直接返回 `true`（合法零绘制，不申请 `ClipGuard`）。
   - **先确定实际待发射侧数（0 / 1 / 2）**：计算 `from` 与 `to` 是否有效且 `opacity > 0`。若实际待发射命令数为 **0**（例如两侧均无效、`kNone` 仅有 `from`、或唯一有效侧 `opacity == 0`），直接返回 `true`，**不申请 `EnterClipScope`**（即使裁剪栈已达 8 层仍返回 `true`）。
   - 仅当实际待发射命令数 ≥ 1 时，调用 `canvas.EnterClipScope(device_clip)` 并在返回前严格配对 `canvas.ExitClipScope(guard)`；若 `!guard.active`（裁剪栈满），返回 `false`。
3. **发射顺序、返回值、ID 防回绕、部分录制契约与零拷贝借用**：
   - ID 防回绕：`uint32_t base = std::min<uint32_t>(id_base, std::numeric_limits<uint32_t>::max() - 1u);`，`from` 用 `base`，`to` 用 `base + 1`（仅防算术回绕；`UINT32_MAX` 与 `UINT32_MAX - 1` 映射同一对 ID，调用方应预留连续 2 个不冲突的 ID）。
   - **通用发射顺序与返回值规则**：按先 `from`、后 `to` 的顺序发射；任一已尝试的 `BlitSurface`/`BlitTransform` 返回 `false`（包括 `DisplayList` 满、重复 ID 冲突，或 `device_clip` 非空但合成矩阵奇异不可逆如 `a=b=c=d=1`）时立即停止后续发射、退出 `ClipGuard` 并返回 `false`；全部已尝试命令成功（或合法跳过）时退出 `ClipGuard` 并返回 `true`。
   - **部分录制契约**：若双侧绘制中 `from` 入表成功、`to` 失败，允许 `DisplayList` 中保留已录制的 `from` 命令，调用方收到 `false` 后应丢弃或重建该帧 `DisplayList`。
   - **零拷贝借用契约**：`from_snapshot` 与 `to_snapshot` 指向的像素存储须在录制直至该帧 `DisplayList` 最后一次回放完成前保持有效且内容稳定；若同址快照在跨帧期间被覆写，调用方须递增对应 `from_version` / `to_version` 以驱动 L1 `DirtyTracker` 刷新。
4. **进度钳位、七种转场几何与尺寸约定**：
   - 令 `raw = std::isfinite(spring_.value) ? spring_.value : 1.0f`；
   - `alpha_t = std::clamp(raw, 0.0f, 1.0f)`，`to_alpha = static_cast<uint8_t>(std::lround(alpha_t * 255.0f))`，`from_solo_alpha = static_cast<uint8_t>(255u - to_alpha)`；
   - `motion_t = std::clamp(raw, -0.25f, 1.25f)`（允许轻微弹簧过冲并防止极端发散）。
   - **尺寸与终态约定**：4 种 `kSlide*` 以 `viewport.width`/`viewport.height` 为行程，快照按自身原始像素尺寸从 `(viewport.x, viewport.y)` 绘制（异尺寸快照超出 `viewport` 部分由裁剪框截断，较小快照或过冲时可能露出底色）；`kScaleFade` 的 `to` 始终以 `viewport` 中心为锚点居中（含 `s = 1.0f` 终态）；`kFade` 双侧终态在 `to` 含透明像素时可见 `from`（不透明整页快照可完全覆盖）。
   - 各模式精确参数（`from_valid = from_snapshot.Valid()`，`to_valid = to_snapshot.Valid()`，未注明 `sx`/`sy` 处均为 `1.0f`）：
     - `kNone`：跳过 `from`；`to` 绘于 `(viewport.x, viewport.y)`，`opacity = 255`。
     - `kFade`：两侧均有效时，`from` 于 `(viewport.x, viewport.y)`、`opacity = 255`，`to` 于 `(viewport.x, viewport.y)`、`opacity = to_alpha`；仅 `from` 有效时 `from` 用 `opacity = from_solo_alpha`；仅 `to` 有效时 `to` 用 `opacity = to_alpha`。
     - `kSlideLeft`：`from` 偏移 `dx = viewport.x - viewport.width * motion_t, dy = viewport.y, opacity = 255`；`to` 偏移 `dx = viewport.x + viewport.width * (1.0f - motion_t), dy = viewport.y, opacity = 255`。
     - `kSlideRight`：`from` 偏移 `dx = viewport.x + viewport.width * motion_t, dy = viewport.y, opacity = 255`；`to` 偏移 `dx = viewport.x - viewport.width * (1.0f - motion_t), dy = viewport.y, opacity = 255`。
     - `kSlideUp`：`from` 偏移 `dx = viewport.x, dy = viewport.y - viewport.height * motion_t, opacity = 255`；`to` 偏移 `dx = viewport.x, dy = viewport.y + viewport.height * (1.0f - motion_t), opacity = 255`。
     - `kSlideDown`：`from` 偏移 `dx = viewport.x, dy = viewport.y + viewport.height * motion_t, opacity = 255`；`to` 偏移 `dx = viewport.x, dy = viewport.y - viewport.height * (1.0f - motion_t), opacity = 255`。
     - `kScaleFade`：`from` 位于 `(viewport.x, viewport.y)`（两侧均有效时 `opacity = 255`，仅 `from` 有效时 `opacity = from_solo_alpha`）；`to` 的缩放起点 `s0 = (std::isfinite(config_.scale_from) && config_.scale_from > 0.0f) ? std::clamp(config_.scale_from, 0.1f, 2.0f) : 0.92f`，当前缩放 `s = std::clamp(s0 + (1.0f - s0) * motion_t, 0.1f, 2.0f)`，`sx = sy = s`，`dx = viewport.x + (viewport.width - to_snapshot.width * s) * 0.5f`，`dy = viewport.y + (viewport.height - to_snapshot.height * s) * 0.5f`，`opacity = to_alpha`。
   - **父变换感知快慢路径**：
     - 判定纯整数平移：`parent_int_translate = (t.a == 1.0f && t.b == 0.0f && t.c == 0.0f && t.d == 1.0f && std::isfinite(t.tx) && std::isfinite(t.ty) && t.tx == std::trunc(t.tx) && t.ty == std::trunc(t.ty))`。
     - 当 `parent_int_translate && sx == 1.0f && sy == 1.0f && opacity == 255 && dx == std::trunc(dx) && dy == std::trunc(dy)` 且 `dx, dy` 在 `[INT16_MIN, INT16_MAX]` 内时，调用 `canvas.BlitSurface(cmd_id, view, {int16_t(dx), int16_t(dy)}, version, render::BlendMode::kSrcOver, config_.dither)`；
     - 否则调用 `render::Matrix2D::Multiply(render::Matrix2D::Translate(dx, dy), render::Matrix2D::Scale(sx, sy))` 与 `canvas.BlitTransform(cmd_id, view, matrix, config_.sample, version, render::BlendMode::kSrcOver, opacity, config_.dither, {}, render::EdgeMode::kClamp)`。

### 3.4 全局硬红线
- 严格遵循 `L2 → L1` 单向依赖（`mcui::core` 严禁包含任何 `mooncake_ui/kit/` 头文件）。
- 严格满足 `-fno-exceptions -fno-rtti`、`-Wall -Wextra` 零警告。
- `libmcui_core.a` 零隐式堆分配（`nm -u -C` 零 `malloc`/`calloc`/`realloc`/`free`/`operator new`/`operator delete`）。
- 全部白名单文件位于非 `examples/` 目录，严格遵守**零注释**规范。

## 4. 边界条件与错误处理

- **空存储 `LayerStack(nullptr, N)` 或 `LayerStack(buf, 0)`**：`Capacity() == 0`、`Count() == 0`、`Empty() == true`、`Data() == nullptr`、`Top() == nullptr`、`TopModal() == nullptr`、`FindById(id) == nullptr`、`HasModal() == false`、`MinInteractiveZLayer() == 0`、`AcceptsLayer(z) == true`、`ShouldDismissTopModal(g) == false`，`Push`/`Pop`/`Remove` 均返回 `false`。
- `LayerStack::Pop` 在空栈上返回 `false`；`Remove` 找不到 `id` 或 `id == kInvalidWidgetId` 返回 `false`；栈顶 `z_layer == 255` 时 `Push` 返回 `false`。
- `LayerStack` 嵌套模态与焦点归属边界：
  - Base(`z=0`, focus=`a`) → Modal A(`z=10`, focus=`b`) → Modal B(`z=20`)：`Remove(A)` 按 `saved_focus_layer_id == A.id` 接续恢复链使 `B` 指向 `a`（`owner = Base.id`）；随后 `Pop(B)` 在旧帧与重建后 `registry` 下均恢复 `a`。
  - `Push(B, &focus, nullptr)` 或 `registry` 查不到当前焦点：清空当前焦点且 `B` 保存字段归零（绝不猜测归属）。
  - 仅含普通底层 `H`（focus=`h`）→ `Push(B)` → `Remove(H)` → 以旧 `registry` `Pop(B)`：由于 `H` 已不在栈中，绝不复活 `h`，焦点清空。
  - 若 `B` 入栈前焦点在 `A` 之上的存活 HUD(`z=15`, focus=`h`) 上，`Remove(A)` 保留 `B` 指向 `h`。
  - 若 `B` 之上有持焦 Toast(`z=30`)，`Remove(B)` 保留 Toast 当前焦点不覆写。
- `SnapshotTransition::Start` 传入非法 `SpringConfig`（如 `stiffness <= 0`）：`SpringState::Step` 立即收敛至 `1.0f`。
- `SnapshotTransition` 传入非有限或 `<= 0.0f` 的 `scale_from`（`0`、`-1`、`NaN`、`Inf`）：统一回退至 `0.92f`；其余有限正值钳位至 `[0.1f, 2.0f]`。
- `SnapshotTransition::Compose` 遇到 `Scale(0, 0)`（设备裁剪框为空）：合法零绘制返回 `true`；遇到奇异但设备框非空的父矩阵（如 `a=b=c=d=1`）：实际尝试发射的 blit 返回 `false`，`Compose` 退出 `ClipGuard` 并返回 `false`。
- `DisplayList` 满、重复 ID 或裁剪栈达 8 层（且有 ≥1 条命令待发射）：`Compose` 安全恢复裁剪栈并返回 `false`。

## 5. 可执行验收标准（Acceptance Criteria）

1. **构建配置核对**：
   - `CMakeLists.txt` 中：本机 `mcui_core` 加入 `src/core/layer_stack.cc`、`src/core/transition.cc`，core 单测循环加入 `layer_transition`（`test_layer_transition`）；`ESP_PLATFORM` 分支 `CONFIG_MCUI_ENABLE_CORE` 下的 `mcui_srcs` 同步加入这两个源文件。
2. **ALL OFF 干净构建与全量单测**（默认 7 个 L1 可选开关全关）：
   - `cmake --preset headless` 与 `cmake --build` 零警告通过。
   - `ctest --test-dir build/headless --output-on-failure` 全部通过（**13/13**），且 `test_layer_transition` 覆盖：
     - `LayerStack` 入栈/出栈/按 ID 移除/`Clear()`、空存储各查询返回值与满容量拒收、重复 ID 与非严格递增 `z_layer`（相等、小于及栈顶 `255` 再入栈）拒收；
     - 嵌套模态（Base → Modal A → Modal B → Top Toast）下 `MinInteractiveZLayer`、`AcceptsLayer`、`HitRegistry::HitTest(p, min_z)` 阻断下层命中、以及 `FocusManager`（`Sync`/`SetFocus`/`MoveNext`/`MovePrev`/`HandleNavigation` 含按键/旋钮/回退 `Sync`）仅在 `>= min_z` 控件间循环；
     - 焦点所有权与恢复链：`Push(modal, nullptr)` 与 `Push(modal, &focus, nullptr)` 及 `registry` 查不到当前焦点三条路径均归零保存字段；`Remove(A)` 后 `Pop(B)` 在“旧帧未重建 `registry`”与“新帧已重建 `registry`”两种时序下均恢复 `a`；删除唯一底层 `H` 后以旧 `registry` `Pop(B)` 绝不复活 `h`；栈外宿主焦点合法恢复；`Remove(A)` 保留指向存活 HUD(`z=15`) 的恢复目标；`Remove(B)` 保留顶层持焦 Toast(`z=30`) 焦点；
     - `ShouldDismissTopModal`：外部 Tap 返回 `true`、内部 Tap 返回 `false`、模态内按下+越界抬起返回 `false`、非 Tap 返回 `false`、`dismiss_on_outside=false` 返回 `false`、空 `content_bounds` 返回 `false`、右/下半开边界精确判定、点击上层非空 Toast 不误关下层 Modal、空 `content_bounds` 上层 HUD 不阻挡关闭；
     - `SnapshotTransition` 七种 `TransitionKind` 推进至静止、`Progress()` 原始值与一次弹簧过冲、`Cancel`/`Finish`、非法 `SpringConfig` 兜底、非法 `scale_from`（`0`、`-1`、`NaN` 回退 `0.92f` 与 `0.05f` 钳位 `0.1f` 在中间帧 `to_alpha > 0` 断言矩阵）、单边/双边快照、`kFade` 双边 `from=255` vs 单边 `from=255-to_alpha`、非零原点 `viewport`/异尺寸/半透明快照；
     - 父变换与裁剪/路径契约：父平移 `+100` 及分数平移 `+0.75` 下设备包围盒内有预期像素且盒外邻点无污染、父 2× 缩放强制走 `BlitTransform`（断言合成矩阵仅乘一次、`sample`/`EdgeMode::kClamp` 命令字段及像素）、`Scale(0, 0)` 返回 `true`（0 命令）、奇异矩阵 `a=b=c=d=1`（非空包围盒）返回 `false`；
     - 满裁剪栈（8 层）下 0 条待发射命令返回 `true` vs ≥1 条待发射命令返回 `false`；`DisplayList` 只剩 1 格与 `id_base + 1` 已占用时部分录制并返回 `false`；`id_base == UINT32_MAX` 防回绕；配合 L1 `RenderToSurface` + `SoftwareRasterizer` 的真实像素回放验证。
3. **ALL ON 干净构建与全量单测**（7 个 L1 可选开关全开）：
   - 7 开关全开配置与构建零警告通过，`ctest --output-on-failure` 全部通过（**17/17**）。
4. **Sanitizer 检查**：
   - ASan + UBSan 下运行 `test_layer_transition`、`test_focus_hit`、`test_kit` 全部通过，零报告。
5. **零堆与依赖红线检查**：
   - `nm -u -C` 检查 ALL OFF 与 ALL ON 构建出的 `libmcui_core.a`，零隐式堆分配/释放符号。
   - 确认 `include/mooncake_ui/core/` 与 `src/core/` 无任何 `kit/` 反向引用。
6. **零注释、白名单与格式检查**：
   - 仅新增/修改 §2 所列 10 个文件，无新增注释，`git diff --check` 通过。

## 6. 变更日志（Changelog）

- **2026-11-24**：初稿起草（`Draft`）。
- **2026-11-24**：按 `astra` 第 1 轮只读审查意见完成全部 4 条 P0、6 条 P1 与 2 条 P2 修订。
- **2026-11-24**：按 `astra` 第 2 轮复核意见完成剩余 3 条 P0 与 3 条 P1 修订：新增 `saved_focus_layer_id` 精确区分栈内层目标与栈外宿主目标（仅在 `registry` 可查时保存归属，杜绝无 `registry` 误接续与删除唯一底层后复活旧焦点）；统一 `Scale(0,0)` 空设备框返回 `true`、奇异非空包围盒矩阵（如 `a=b=c=d=1`）由 L1 拒收返回 `false`；明确每次成功 `Push` 先归零保存字段、`Pop`/`Remove` 任一普通层焦点同步职责、空存储各方法精确返回值、整数设备包围盒裁剪口径与 `Compose` 通用发射/返回顺序。
- **2026-11-24**：按 `astra` 第 3 轮复核意见补齐 §3.2 宿主 `HitRegistry` 与栈的时序一致性契约（普通持焦层删除或 `z_layer` 被复用后须重建并 `Sync`，未就绪时传 `nullptr`）。
- **2026-11-24**：`astra` 第 4 轮复核给出 `READY_TO_FREEZE`，正式冻结为 `Ready`。
- **2026-11-24**：验收通过（ALL OFF 13/13、ALL ON 17/17、ASan+UBSan、零堆与 L2→L1 单向依赖），归档至 `docs/specs/archive/`。
