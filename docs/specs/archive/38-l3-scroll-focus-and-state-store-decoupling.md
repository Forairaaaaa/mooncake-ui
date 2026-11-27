# Spec 38: L3 ScrollView 同帧焦点滚屏与 KitStateStore 类型擦除解耦（Phase 3 / P2 #1）

* **Spec 编号**：`38-l3-scroll-focus-and-state-store-decoupling`
* **状态**：`Accepted`
* **所属阶段**：v1.10 Field Hardening — Phase 3 (P2: AUD-10 ScrollView 焦点滞后 / AUD-12 KitStateStore 解耦)
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. 本 Spec（`docs/specs/38-l3-scroll-focus-and-state-store-decoupling.md`）
  5. `include/mooncake_ui/kit/builder.h`、`src/kit/builder.cc`、`include/mooncake_ui/kit/state_store.h`、`src/kit/state_store.cc`、`src/kit/roller.cc`、`src/kit/number_flow.cc`、`tests/unit/test_kit.cc`
* **依赖的已验收基线**：`main` 分支提交 `docs(architecture): refresh ARCHITECTURE and L1_ARCHITECTURE baseline to v1.10 (Spec 35-37)`（Spec 01–37 全部归档）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 目标范围（In Scope）

本 Spec 解决审计报告中两项纯 L3（`mcui::kit`）架构与体验问题，零修改 L1/L2，严守三层单向依赖：

1. **`ScrollView` 同帧焦点滚屏消除 1 帧滞后（AUD-10）**：
   * 在 `ScrollViewProps` 末尾新增 `bool immediate_focus_reveal = false;`（100% 向后兼容既有单遍语义与测试）。
   * 当 `props.immediate_focus_reveal == true` 且满足有效聚焦追踪条件（`context_.focus != nullptr && context_.focus->Focused() != core::kInvalidWidgetId && slot != nullptr && !slot->scroll.dragging && context_.z_layer >= context_.min_z_layer`）时，`PageBuilder::ScrollView` 在正式绘制/交互遍之前执行一次**零副作用测量预遍（Measure Pass）**：
     * 预遍中屏蔽绘制（`canvas = nullptr`）、屏蔽输入/手势（`input = nullptr`、`gesture = nullptr`）、屏蔽命中写入（`next_hits = nullptr`）、跳过 `CustomCanvas` / `CustomInteractive` 用户回调（仅执行矩形分配与焦点位置追踪），并在预遍结束后完整恢复 `auto_seq_`、`diagnostics_` 与上下文状态。
     * 预遍结束后立即按测得的 `content_extent` 与 `focused_start`/`focused_end` 更新 `scroll.max_offset` 与 `scroll.offset`（与 `EndScrollView` 公式完全一致），随后执行正式绘制/交互遍，实现**旋钮/按键切焦点当帧即刻滚入可视区域（0 帧滞后）**。
2. **`KitStateStore` 类型擦除重构与 $O(\log N)$ 二分查找（AUD-12）**：
   * 在 `include/mooncake_ui/kit/state_store.h` 新增类型擦除描述符 `KitStateOps` 及通用接口 `GetOrCreateRaw` / `FindRaw` / 模板包装 `GetOrCreate<T>` / `Find<T>`，**完全移除 `Kind::kRoller` / `Kind::kNumberFlow` 硬编码枚举**。
   * 将 `KitStateStore::GetOrCreateRoller` / `FindRoller` 的定义移入 `src/kit/roller.cc`，将 `KitStateStore::GetOrCreateNumberFlow` / `FindNumberFlow` 的定义移入 `src/kit/number_flow.cc`，使 `src/kit/state_store.cc` 对具体控件零依赖，保持链接期自动裁剪能力，且所有既有公开 API 签名 100% 向后兼容。
   * 将 `KitStateStore` 内部 `entries_` 维护为按 `core::WidgetId` 严格升序排列的有序数组，`FindEntry()` 改为 `std::lower_bound` $O(\log N)$ 二分查找，`PruneStale()` 采用单遍原地压缩（保持有序性）。
3. **单元测试与 API / Skill 文档同步**：
   * 在 `tests/unit/test_kit.cc` 新增专项测试：`ScrollView` 开启 `immediate_focus_reveal` 时按键/旋钮切焦点当帧可见（且不重复触发 `CustomCanvas`/`CustomInteractive` 回调、不重复触发点击/状态修改）、嵌套 `ScrollView` 与默认 `false` 兼容；`KitStateStore` 自定义类型注册（`KitStateOps`）、同 ID 切换类型安全析构、`PruneStale` 保序与多条目二分查找。
   * 更新 `docs/api/kit.md`，执行 `python3 tools/sync_skill_refs.py` 同步 `skills/mooncake-ui/references/api/kit.md`。

### 1.2 明确非目标（Non-Goals）

* 本 Spec **不修改** `mcui::render`（L1）或 `mcui::core`（L2）任何文件（严禁向 `WidgetStateSlot` 或 `ScrollState` 塞入 L3 字段）。
* 本 Spec **不在 `PageBuilder` 中实现 Flexbox / `cross_align` / `weight` / `wrap_content` 或引入 Clay**（保持 L3 极简声明式定位）。
* 本 Spec **不实现** `IRasterizer` 硬件加速细粒度钩子（AUD-11 留待独立评估）。
* 本 Spec **不修改** `examples/`、`backends/`、`AGENTS.md`、`docs/ARCHITECTURE.md` 或 `docs/L1_ARCHITECTURE.md`。

---

## 2. 目录与文件清单

| 文件路径 | 操作 | 职责说明 |
| :--- | :--- | :--- |
| `include/mooncake_ui/kit/builder.h` | 修改 | `ScrollViewProps` 新增 `bool immediate_focus_reveal = false;`；`PageBuilder` 支持测量预遍模式 |
| `src/kit/builder.cc` | 修改 | 实现 `ScrollView` 零副作用测量预遍、当帧焦点偏移预计算与状态恢复 |
| `include/mooncake_ui/kit/state_store.h` | 修改 | 新增 `KitStateOps` 与 `GetOrCreateRaw`/`FindRaw`/`GetOrCreate<T>`/`Find<T>`，移除 `Kind` 硬编码枚举 |
| `src/kit/state_store.cc` | 修改 | 基于 `KitStateOps` 实现类型擦除生命周期与按 `WidgetId` 升序二分查找、保序 `PruneStale` |
| `src/kit/roller.cc` | 修改 | 实现 `KitStateStore::GetOrCreateRoller` / `FindRoller`（使用静态 `KitStateOps`） |
| `src/kit/number_flow.cc` | 修改 | 实现 `KitStateStore::GetOrCreateNumberFlow` / `FindNumberFlow`（使用静态 `KitStateOps`） |
| `tests/unit/test_kit.cc` | 修改 | 新增 `ScrollView` `immediate_focus_reveal` 与 `KitStateStore` 类型擦除/自定义类型/二分保序单测 |
| `docs/api/kit.md` | 修改 | 补充 `ScrollViewProps::immediate_focus_reveal` 与 `KitStateOps` / `KitStateStore` 泛型接口 |
| `skills/mooncake-ui/references/api/kit.md` | 同步生成 | 执行 `python3 tools/sync_skill_refs.py` 自动同步 |

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 `ScrollViewProps::immediate_focus_reveal` 契约（`include/mooncake_ui/kit/builder.h`、`src/kit/builder.cc`）

```cpp
struct ScrollViewProps {
  // ... 既有 9 个字段保持顺序与默认值完全不变
  bool immediate_focus_reveal = false;
};
```

* **零副作用测量预遍不变量**：
  * 仅在 `props.immediate_focus_reveal == true && !measuring_ && scroll_ == nullptr`（或外层不在测量态；嵌套 `ScrollView` 同样支持）且 `context_.focus != nullptr && context_.focus->Focused() != core::kInvalidWidgetId && context_.z_layer >= context_.min_z_layer && context_.state_store != nullptr` 时触发。
  * 若对应 `ScrollView` 状态槽已存在且 `slot->scroll.dragging == true`，不执行测量预遍（拖拽期间不抢夺用户滚动偏移）。
  * 进入预遍前，完整快照并暂存：`context_.canvas`、`context_.input`、`context_.gesture`、`context_.next_hits`、`context_.state_store`、`context_.kit_state`、`auto_seq_`、`diagnostics_`、`theme_`、`styles_`、`id_stack_` 深度；将预遍期间的 `canvas`/`input`/`gesture`/`next_hits`/`state_store`/`kit_state` 均置为 `nullptr` 并设 `measuring_ = true`（注意：`ScrollView` 自身的 `slot` 提前查/建好，预遍期间内部子控件不分配/不修改任何 `state_store` 或 `kit_state` 槽位，不发射任何 `DrawCmd`，不注册任何 `HitEntry`）。
  * `CustomCanvas` 与 `CustomInteractive` 在 `measuring_ == true` 时按正式遍顺序执行 `AllocateRect()` 与 `ResolveId()`（及 `CustomInteractive` 的焦点追踪 `TrackFocusedChild()`），**严格跳过用户回调**，既保证自动 ID（`auto_seq_`）序列与正式遍 100% 同步，又保证用户回调每帧严格只执行一次。
  * 预遍结束后，仅当测得有效聚焦子控件（`focused_start < focused_end && !slot->scroll.dragging`）时，才按与 `EndScrollView()` 相同的 `content_extent`、`max_offset` 与 `FocusAdjustment()` 公式调用 `slot->scroll.SetRange(0.0f, max_offset)`、更新 `slot->scroll.offset = std::clamp(current_offset + adjustment, 0.0f, max_offset)` 并调用 `slot->scroll.EndDrag(0.0f)`；若未测得内部聚焦子控件（`focused_start >= focused_end`），预遍不写入 `slot->scroll` 任何字段（不提前调用 `SetRange()`），由正式遍的 `BeginScrollView` → `EndScrollView` 按既有单遍时序发布范围与处理拖拽。随后恢复所有快照字段（含 `measuring_ = false`、`auto_seq_`、`diagnostics_`），再执行正常的 `BeginScrollView` → `body()` → `EndScrollView`。
  * **零堆分配**：预遍全部使用栈上局部状态，不引入任何动态分配。

### 3.2 `KitStateStore` 类型擦除与有序二分契约（`include/mooncake_ui/kit/state_store.h`、`src/kit/state_store.cc`）

```cpp
struct KitStateOps {
  uint32_t type_tag = 0;
  std::size_t size = 0;
  std::size_t alignment = 1;
  void (*construct)(void* mem) = nullptr;
  void (*destroy)(void* mem) = nullptr;
  bool (*is_active)(const void* mem) = nullptr;
};

class KitStateStore {
 public:
  // ... 既有构造/析构/移动/Clear/BeginFrame/PruneStale/HasActiveAnimations/Count 签名不变

  void* GetOrCreateRaw(core::WidgetId id, const KitStateOps& ops);
  void* FindRaw(core::WidgetId id, uint32_t type_tag);
  const void* FindRaw(core::WidgetId id, uint32_t type_tag) const;

  template <typename T>
  T* GetOrCreate(core::WidgetId id, const KitStateOps& ops) {
    return static_cast<T*>(GetOrCreateRaw(id, ops));
  }

  template <typename T>
  T* Find(core::WidgetId id, uint32_t type_tag) {
    return static_cast<T*>(FindRaw(id, type_tag));
  }

  template <typename T>
  const T* Find(core::WidgetId id, uint32_t type_tag) const {
    return static_cast<const T*>(FindRaw(id, type_tag));
  }

  RollerState* GetOrCreateRoller(core::WidgetId id);
  RollerState* FindRoller(core::WidgetId id);
  const RollerState* FindRoller(core::WidgetId id) const;

  NumberFlowState* GetOrCreateNumberFlow(core::WidgetId id);
  NumberFlowState* FindNumberFlow(core::WidgetId id);
  const NumberFlowState* FindNumberFlow(core::WidgetId id) const;
};
```

* **`KitStateOps` 合法性校验不变量**：
  * `ops.type_tag != 0`、`ops.size > 0`、`ops.alignment > 0`、`std::has_single_bit(ops.alignment)`、`ops.alignment <= alignof(std::max_align_t)`（当 `allocator_ == nullptr` 走 `std::malloc` 时满足对齐保证；若外部 `allocator_` 存在则按 `AllocRequest` 校验）、`ops.construct != nullptr`、`ops.destroy != nullptr`（`ops.is_active` 可为 `nullptr`，为空视为非活跃 `false`）。非法 `ops` 或 `id == core::kInvalidWidgetId` 直接返回 `nullptr` 且不修改既有条目。
  * **强异常安全/失败回滚语义**：对同一 `id` 更换不同 `type_tag` 时，必须先成功分配并构造新状态，再销毁旧状态并替换条目；若分配失败，旧条目与旧状态必须保持完好不变（与既有 `KitStateStoreLifetimeAndFailure` 单测严格一致）。
  * **有序数组与保序压缩不变量**：
    * `entries_[0..count_-1]` 始终按 `Entry::id` 严格升序排列；
    * `FindEntry(id)` 使用 `std::lower_bound` 实现 $O(\log N)$ 查找；
    * 新建条目插入到 `lower_bound` 位置（移动尾部元素保持有序）；
    * `PruneStale()` 使用单遍读写双指针原地压缩，保留所有未过期条目且维持升序不变。
  * **链接期解耦不变量**：`src/kit/state_store.cc` 不得包含 `roller.h` 或 `number_flow.h`（也不得引用 `RollerState` / `NumberFlowState` 符号）；`GetOrCreateRoller` / `FindRoller` 定义在 `src/kit/roller.cc`，`GetOrCreateNumberFlow` / `FindNumberFlow` 定义在 `src/kit/number_flow.cc`。

---

## 4. 边界条件与错误处理

1. **`ScrollView` 测量预遍边界**：
   * 聚焦控件不在该 `ScrollView` 内（`Focused() != core::kInvalidWidgetId` 且满足 §3.1 触发条件）：仍执行零副作用测量预遍（`FocusManager` / `HitRegistry` 不记录控件归属），预遍测得 `focused_start == focused_end == 0` 后不写入 `slot->scroll` 任何字段（不提前调用 `SetRange()`、不修改 `offset`、不调用 `EndDrag(0.0f)`），范围发布与拖拽（含同帧 `kDragStart`）完全沿用正式遍单遍时序，正式遍布局与状态结果与既有单遍 100% 一致且用户回调仍严格执行 1 次。
   * 聚焦控件尺寸大于视口：遵循既有 `FocusAdjustment()` 逻辑对齐起始边。
   * 拖拽中（`slot->scroll.dragging == true`）或被模态层遮挡（`context_.z_layer < context_.min_z_layer`）：跳过测量预遍。
   * `PageBuilder` 嵌套 `ScrollView`：内层在 `measuring_ == true` 时不重复触发二级预遍，仅执行普通测量布局；若内层同样开启 `immediate_focus_reveal` 且包含聚焦子控件（`focused_start < focused_end`），外层预遍按内层既有槽（`!slot->scroll.dragging`）或内层尚未建槽时的栈上默认 `core::ScrollState{}` 预测内层即将产生的滚动位移并叠加到外层焦点坐标（严禁为判断槽容量修改 L2 `UiStateStore`；若极端槽满导致正式遍内层建槽失败，属 `dropped_slots > 0` 降级态，外层在正式遍 `EndScrollView()` 兜底收敛）。正式遍进入内层时再按需执行内层自身预遍。
   * `id_stack_` / `auto_seq_`：开启 `immediate_focus_reveal` 时，自动生成 ID 与手动 ID 在正式遍中必须与关闭时 **100% 相同**。
2. **`KitStateStore` 边界**：
   * `FindRaw(id, 0)` 或类型标签不匹配时返回 `nullptr`。
   * 自定义 `KitStateOps`（非 `Roller` / 非 `NumberFlow`，如测试结构体 `CustomWidgetState`）能完整走通创建、查找、`HasActiveAnimations()`、同 ID 替换类型、移动构造/赋值、`PruneStale()`（含 `uint32_t` 帧号回绕）与析构释放计数完全配平。
   * 使用 `IAllocator` 分配器失败预算（`budget == 0` / `budget == 1`）时无内存泄漏、无悬挂指针、旧状态完好。
3. **注释与零堆红线**：
   * `include/`、`src/`、`tests/` 严守 `AGENTS.md` §3.1 极简不变量注释红线；
   * `libmcui_render.a` 与 `libmcui_core.a` 零变动且零隐式堆分配未定义符号。

---

## 5. 可执行验收标准（Acceptance Criteria）

Implementer 交付 `[HANDOFF]` 前必须实测以下全部检查并贴出真实输出：

1. **默认 Headless 全量构建与单测（ALL OFF 扩展）**：
   ```sh
   cmake --preset headless
   cmake --build --preset headless --clean-first
   ctest --preset headless --output-on-failure
   ```
   必须零编译警告，14/14 全部通过。
2. **开启 Vector + Effects + TTF 组合回归**：
   ```sh
   cmake -S . -B build/headless-ext -DCMAKE_BUILD_TYPE=Release -DMCUI_BUILD_HEADLESS=ON -DBUILD_TESTING=ON \
     -DMCUI_RENDER_VECTOR=ON -DMCUI_RENDER_EFFECTS=ON -DMCUI_RENDER_TTF=ON
   cmake --build build/headless-ext --clean-first
   ctest --test-dir build/headless-ext --output-on-failure
   rm -rf build/headless-ext
   ```
   必须零编译警告，17/17 全部通过。
3. **WASM 预设零回归构建**：
   ```sh
   source .tools/emsdk/emsdk_env.sh
   cmake --preset wasm
   cmake --build --preset wasm --clean-first
   ```
   必须零警告编出 `build/wasm/` 全部产物。
4. **专项检查项**：
   * **API 与 Skill 同步校验**：
     ```sh
     python3 tools/sync_skill_refs.py --check
     ```
     必须输出 `OK: 7 API reference files in sync.`。
   * **链接期解耦核查**：确认 `src/kit/state_store.cc` 未包含 `roller.h` / `number_flow.h`，且 `nm` 检查 `state_store.cc.o` 不引用 `RollerState` 或 `NumberFlowState` 符号。
   * **白名单与注释核查**：确认 `git diff --name-only` 仅包含 §2 白名单文件（未触碰 L1/L2 或 `examples/`），且非 `examples/` 改动文件符合 `AGENTS.md` §3.1 注释红线。
   * **横向审查（`codex 6.2 astra`）**：在 `codex 6.2 sol` 交付 `[HANDOFF]` 后、提交主 Architect 终审前，由 `codex 6.2 astra` 执行只读横向审查，重点审计：(1) `ScrollView` 测量预遍是否对所有子控件（含 `Button`/`Switch`/`Slider`/`SegmentedControl`/`Roller`/`NumberFlow`/`CustomCanvas`/`CustomInteractive`/嵌套 `ScrollView`）严格零副作用且 `auto_seq_`/`diagnostics_`/`id_stack_` 完整恢复；(2) `KitStateStore` 类型擦除对齐/分配失败回滚/有序二分与 `PruneStale` 保序正确性；(3) 链接期裁剪与红线合规。

---

## 6. 变更日志（Changelog）

* **2026-11-27**：初版冻结为 `Ready`（Architect）。覆盖 Phase 3 两项 L3 P2 项：AUD-10（`ScrollViewProps::immediate_focus_reveal` 零副作用测量预遍消除焦点滚屏 1 帧滞后）与 AUD-12（`KitStateStore` 类型擦除 `KitStateOps` + 链接期解耦 + 有序数组 $O(\log N)$ 二分查找与保序 `PruneStale`）。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]` #1（Sub-Architect）：维持 §3.1 与 §4.1 契约——当焦点位于 `ScrollView` 外部且满足触发条件时，仍执行零副作用测量预遍，因 `focused_start == focused_end == 0` 不触发焦点滚动调整；禁止为判断归属修改 L2 `FocusManager` / `HitRegistry`。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]` #2（Sub-Architect）：外部焦点场景下预遍不修改 `state.offset`、不调用 `EndDrag(0.0f)`，保留既有惯性滑行与 overscroll 回弹行为。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]` #3（Sub-Architect）：采纳方案 1——预遍结束时仅在测得内部聚焦子控件（`focused_start < focused_end && !slot->scroll.dragging`）时写入 `slot->scroll`（`SetRange` + `FocusAdjustment` 更新 `offset` + `EndDrag(0.0f)`）；若焦点在 `ScrollView` 外部（`focused_start >= focused_end`），预遍不提前调用 `SetRange()`，由正式遍 `EndScrollView()` 按既有单遍时序发布范围，确保外部焦点下同帧 `kDragStart` 与范围收缩场景与既有单遍 100% 一致。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]` #4（Sub-Architect）：采纳方案 1——`CustomCanvas` 与 `CustomInteractive` 在 `measuring_ == true` 时按正式遍顺序执行 `AllocateRect()` 与 `ResolveId()`（及 `CustomInteractive` 的焦点追踪），严格跳过用户回调，确保自动 ID `CustomCanvas` 之后的自动 ID 聚焦控件在预遍中仍可被准确识别。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]` #5（Sub-Architect）：严守 L2 零修改底线（不向 `UiStateStore` 添加 `Capacity()`，也不增加 L3 预算参数）。外层测量预遍中，若内层 `ScrollView` 开启 `immediate_focus_reveal` 且测得内部聚焦，内层尚无既有槽（`slot == nullptr`）时直接使用栈上默认 `core::ScrollState{}` 预测位移并叠加到外层焦点坐标；极端槽满场景属 `dropped_slots > 0` 降级态，由正式遍 `EndScrollView()` 兜底收敛。
* **2026-11-27**：状态更新为 `In Review`（Sub-Architect）。`codex 6.2 sol` 完成实现与首轮审查 2 项 P0 / 2 项 P1 修复，`codex 6.2 astra` 只读横向复检 `ACCEPTED`；Sub-Architect 已实测全部 §5 验收命令（`headless` 0 警告 14/14、`headless-ext` 0 警告 17/17、`wasm` 0 警告、`sync_skill_refs.py --check` 同步、`state_store.cc.o` 零 `RollerState`/`NumberFlowState` 符号、9 文件白名单与零新增注释合规），移交主 Architect 终审与归档。
* **2026-11-27**：主 Architect 终审 `ACCEPTED` 并归档至 `docs/specs/archive/38-l3-scroll-focus-and-state-store-decoupling.md`。独立复核全量源码改动与 `headless`（14/14）、`headless-ext`（17/17）、`wasm`（0 警告）、`state_store.cc.o` 符号解耦、`sync_skill_refs.py --check` 及注释红线，全部通过。
