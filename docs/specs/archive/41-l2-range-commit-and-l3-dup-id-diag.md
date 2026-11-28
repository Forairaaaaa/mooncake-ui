# Spec 41: L2 `RangeResult` 提交/取消边沿与 L3 `PageDiagnostics` 重复 ID 零堆诊断

* **Spec 编号**：`41-l2-range-commit-and-l3-dup-id-diag`
* **状态**：`Accepted`
* **所属阶段**：v1.11 — L2/L3 Interaction & Diagnostics Hardening
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. 本 Spec（`docs/specs/41-l2-range-commit-and-l3-dup-id-diag.md`）
* **依赖的已验收 Spec**：Spec 31a（输入与滑条命中区域解耦）、Spec 38（`ScrollView` 焦点即时显现与 `KitStateStore` 类型擦除）、Spec 40（v1.11 L1 诊断与热路径收口）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 本阶段范围
1. **L2 `RangeResult` 显式交互提交与取消边沿（`mcui::core`）**：
   * 在 `RangeResult` 末尾新增两个默认 `false` 的单帧边沿标志：`bool committed = false;` 与 `bool cancelled = false;`。
   * 在 `UpdateRange()` 中精确区分拖拽/点按指针会话的**正常完成**（`committed = true`）与**异常中断**（`cancelled = true`），保留 `changed` 的逐帧即时语义，且不自动回滚 `value`。
   * L3 `PageBuilder::Slider()` 自然继承 `RangeResult` 返回值，并在 L3 `PrepareInteraction()` 因模态层阻断（`z_layer < min_z_layer`）或父级 `ScrollView` 接管指针（`scroll_->consumes_pointer`）抢占掉正在进行的指针按下状态时，将 `state.cancelled` 置为 `true`。
2. **L3 `PageDiagnostics` 零堆重复 `WidgetId` 诊断（`mcui::kit`）**：
   * 在 `PageDiagnostics` 末尾新增 `uint32_t duplicate_ids = 0;` 与 `core::WidgetId last_duplicate_id = core::kInvalidWidgetId;`。
   * 在 `PageBuilder` 内使用固定容量、零堆分配的开放寻址哈希表追踪本帧已解析的 `WidgetId`，在 `Card`、`ScrollView`、全部 14 个内置控件（含 `Roller`/`NumberFlow`）及 `CustomCanvas`/`CustomInteractive` 间检测重复 ID，且不因 `ScrollViewProps::immediate_focus_reveal` 的测量预遍历产生误报。

### 明确非目标（Non-Goals）
* **不修改** `UpdateClickable`、`UpdateToggleable`、`GestureRecognizer`、`InputEvent` 或 `HitRegistry` 公开 API。
* **不在** `UpdateRange` 或 `Slider` 中自动回滚数值、记录起始值或硬编码音效/保存策略（均由宿主自行决定）。
* **不在** L3 热路径引入堆分配、字符串路径拼接、标准输出/日志打印或 O(N²) 查重。
* **不修改** `docs/ARCHITECTURE.md`、`docs/api/`、`skills/` 或 `AGENTS.md`（由 Architect 在验收后统一同步）。

---

## 2. 目录与文件清单（精确白名单）

仅允许修改以下文件（严禁新增或修改白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `include/mooncake_ui/core/behaviors.h` | 修改 | `RangeResult` 末尾新增 `committed` 与 `cancelled` 字段 |
| `src/core/behaviors.cc` | 修改 | `UpdateRange` 实现指针拖拽会话的 `committed` / `cancelled` 单帧边沿判定 |
| `include/mooncake_ui/kit/builder.h` | 修改 | `PageDiagnostics` 末尾新增 `duplicate_ids`、`last_duplicate_id`；`PageBuilder` 新增固定容量 `seen_ids_` 表、`Interaction::pointer_cancelled` 及 `ResolveId(WidgetId, bool track = true)` |
| `src/kit/builder.cc` | 修改 | `PrepareInteraction` 传递指针抢占取消标志至 `Slider`；`ResolveId` 在非测量态执行 O(1) 零堆重复 ID 记账；`MeasureScrollView` 预查询传入 `track = false` |
| `tests/unit/test_animator_behaviors.cc` | 修改 | 新增 `UpdateRange` 点按、拖动、拖回原值松手、重复松手、禁用中断、范围失效中断、外部 `kPointerDown` 中断与键盘/旋钮步进单测 |
| `tests/unit/test_kit.cc` | 修改 | 新增 L3 `Slider` 完成/取消（含模态层阻断与 `ScrollView` 接管指针抢占取消）单测，以及 `PageDiagnostics` 重复 ID（含 `Card`+内嵌 `Switch`、`PushId`/`CombineId` 消除冲突、`immediate_focus_reveal` 零误报）单测 |

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 `include/mooncake_ui/core/behaviors.h`

```cpp
struct RangeResult {
  float value = 0.0f;
  float normalized = 0.0f;
  bool dragging = false;
  bool focused = false;
  bool changed = false;
  bool committed = false;
  bool cancelled = false;
};
```

#### `UpdateRange` 边沿状态机不变量（`src/core/behaviors.cc`）
令 `was_dragging = (slot != nullptr && slot->pressed)`（调用 `UpdateRange` 前该控件是否已持有指针拖拽会话）：

1. **互斥与单帧边沿**：`committed` 与 `cancelled` 严格互斥（`!(result.committed && result.cancelled)`），且**仅在 `was_dragging == true` 且调用结束后 `result.dragging == false` 的那一帧触发一次**。
2. **正常完成（`committed = true`）**：
   * 前提：`was_dragging == true`、`config.enabled == true`、`std::isfinite(span) && span > 0`。
   * 触发条件：收到 `input != nullptr && input->type == InputEventType::kPointerUp` 或 `gesture != nullptr && gesture->type == GestureType::kDragEnd`。
   * 即使最终值与拖拽起始值相同（例如拖回原值后松手，本帧 `changed == false`），`committed` 仍为 `true`。
   * 重复收到 `kPointerUp` 或 `kDragEnd`（此时 `was_dragging == false`）时，`committed` 必须为 `false`。
3. **异常中断（`cancelled = true`）**：
   * `was_dragging == true` 且 `!config.enabled || !std::isfinite(span) || span <= 0`：清除 `slot` 按下态，`result.dragging = false`，`result.cancelled = true`。
   * `was_dragging == true` 且 `config.enabled && valid_span`，收到新的 `InputEventType::kPointerDown` 落在 `hit`（`config.hit_bounds ? *config.hit_bounds : config.bounds`）之外导致 `dragging` 变为 `false`：`result.cancelled = true`。
   * **不回滚数值**：`cancelled == true` 时保留 `value` 当前值，由宿主决定是否恢复。
4. **离散按键/旋钮调整**：
   * 键盘方向键与旋钮 `kEncoderDelta` 在非拖拽态下调整数值时仅按既有规则置位 `changed`，`dragging`、`committed`、`cancelled` 均为 `false`。
   * 若 `slot == nullptr`，`was_dragging` 恒为 `false`，`committed` 与 `cancelled` 恒为 `false`。

### 3.2 L3 `Slider` 抢占取消透传（`include/mooncake_ui/kit/builder.h`、`src/kit/builder.cc`）

* 在 `PageBuilder::Interaction` 私有结构新增 `bool pointer_cancelled = false;`。
* 在 `PageBuilder::PrepareInteraction()` 中：
  * 当 `blocked`（`context_.z_layer < context_.min_z_layer`）清除 `existing` 且清除前 `existing->pressed && existing->press_source == core::PressSource::kPointer` 时，置 `route.pointer_cancelled = true`。
  * 当 `scroll_ != nullptr && scroll_->consumes_pointer` 清除 `route.slot` 且清除前 `route.slot->pressed && route.slot->press_source == core::PressSource::kPointer` 时，置 `route.pointer_cancelled = true`。
* 在 `PageBuilder::Slider()` 中：调用 `core::UpdateRange(...)` 后，若 `route.pointer_cancelled` 为 `true`（且 `!state.committed`），将 `state.cancelled = true`。

### 3.3 `PageDiagnostics` 重复 ID 零堆诊断（`include/mooncake_ui/kit/builder.h`、`src/kit/builder.cc`）

```cpp
struct PageDiagnostics {
  uint32_t dropped_cmds = 0;
  uint32_t dropped_hits = 0;
  uint32_t dropped_slots = 0;
  uint32_t duplicate_ids = 0;
  core::WidgetId last_duplicate_id = core::kInvalidWidgetId;
};
```

#### `PageBuilder` 零堆追踪不变量
* 在 `PageBuilder` 私有成员中新增固定容量开放寻址表：
  ```cpp
  static constexpr std::size_t kSeenIdCapacity = 256;
  core::WidgetId seen_ids_[kSeenIdCapacity]{};
  std::size_t seen_id_count_ = 0;
  ```
* `ResolveId` 签名更新为 `core::WidgetId ResolveId(core::WidgetId id, bool track = true);`：
  * 保持既有自动 ID 生成与 `IdStack` 组合逻辑完全不变。
  * 仅当 `track && !measuring_ && resolved != core::kInvalidWidgetId` 时，在 `seen_ids_` 中做开放寻址线性探测（哈希采用简单位混合 `(resolved ^ (resolved >> 16)) & (kSeenIdCapacity - 1)`，空槽哨兵为 `core::kInvalidWidgetId` 即 `0`）：
    * 若命中已有相同 `resolved`：递增 `diagnostics_.duplicate_ids`，并将 `diagnostics_.last_duplicate_id = resolved`。
    * 若未命中且 `seen_id_count_ < kSeenIdCapacity`：写入空槽并递增 `seen_id_count_`。
    * 若表已满（`seen_id_count_ == kSeenIdCapacity`）：仍能命中已有 256 个槽内的重复项；未命中则静默跳过插入，绝不越界、绝不死循环、绝不堆分配。
* `MeasureScrollView()` 入口的预查询（设置 `measuring_ = true` 之前）必须调用 `ResolveId(props.id, false)`，确保开启 `ScrollViewProps::immediate_focus_reveal` 时不会将 `ScrollView` 自身 ID 误记为重复。

---

## 4. 边界条件与错误处理

* 严禁使用 C++ 异常与 RTTI（`-fno-exceptions -fno-rtti`）。
* `libmcui_core.a` 维持零隐式堆分配；`PageBuilder` 重复 ID 追踪严格零堆分配。
* 保持 `mcui::kit -> mcui::core -> mcui::render -> HAL` 严格单向依赖，严禁向 `mcui::core` 引入任何 L3 概念。
* 当页面超过 `kSeenIdCapacity`（256）个控件时，开放寻址探测必须以步数上限 `kSeenIdCapacity` 终止，防止满表死循环。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **构建与测试**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure` 零警告通过，全部 13 项单测绿灯。
2. **新增单测覆盖要求**：
   * `test_animator_behaviors`（L2 `UpdateRange`）：
     * 点按调整（`kPointerDown` 改值后 `kPointerUp`：`committed == true`, `cancelled == false`, `dragging == false`）。
     * 连续拖动后松手（`kDragStart` -> `kDragMove` -> `kDragEnd`：`committed == true` 仅在结束帧触发一次）。
     * 拖回原值后松手（最终帧 `changed == false` 但 `committed == true`）。
     * 重复发送 `kPointerUp` / `kDragEnd`（第二帧 `committed == false`, `cancelled == false`）。
     * 拖拽中被 `!enabled`、无效范围（`min >= max`）或落在 `hit_bounds` 外的 `kPointerDown` 中断（`cancelled == true`, `committed == false`，且不回滚 `value`）。
     * 键盘/旋钮调整在非拖拽态下 `changed == true`、`committed == false`、`cancelled == false`。
   * `test_kit`（L3 `Slider` 与 `PageDiagnostics`）：
     * `Slider` 完整拖拽松手 `committed == true`，重复松手静默。
     * `Slider` 拖拽中被更高 `min_z_layer` 模态层阻断时 `cancelled == true`、`committed == false`。
     * `Slider` 拖拽中被父级 `ScrollView` 接管指针滚动时 `cancelled == true`、`committed == false`。
     * `Card` 与内嵌 `Switch` 复用同一 `WidgetId` 时，`PageDiagnostics::duplicate_ids == 1` 且 `last_duplicate_id == id`；改用 `PushId` 或 `CombineId` 后 `duplicate_ids == 0` 且 `last_duplicate_id == kInvalidWidgetId`。
     * 开启 `ScrollViewProps::immediate_focus_reveal = true` 的正常页面 `duplicate_ids == 0`（无测量预遍历误报）。
     * 超过 `256` 个无重复自动 ID 控件的页面正常构建且 `duplicate_ids == 0`（验证满表不死循环）。
3. **代码与协议红线自检**：
   * `git diff --name-only` 严格落在 §2 白名单内。
   * 所有改动文件遵守 `AGENTS.md` §3.1 极简不变量注释规则。
   * `libmcui_core.a` 无新增隐式堆分配符号。

---

## 6. 变更日志（Changelog）

* **2026-11-28**：初稿冻结为 `Ready`。
