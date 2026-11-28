# Spec 44: L3 重复 ID 诊断缓冲外置（消除 `PageBuilder` 1 KiB 栈开销）

* **Spec 编号**：`44-l3-opt-in-duplicate-id-table`
* **状态**：`Accepted`
* **所属阶段**：v1.12 — L3 Stack Footprint & Diagnostics Ergonomics
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. 本 Spec（`docs/specs/44-l3-opt-in-duplicate-id-table.md`）
* **依赖的已验收 Spec**：Spec 41（L2 `RangeResult` 提交/取消边沿与 L3 `PageDiagnostics` 重复 ID 诊断）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 背景与动机
Spec 41 在 `PageBuilder` 内联了 `core::WidgetId seen_ids_[256]`（1,024 B），导致每个栈上构造的 `PageBuilder` 实例体积翻倍。在 ESP32-S3（C152）真机实战中，同一函数内含两个 `PageBuilder` 的页面（如列表 + 删除确认弹窗）函数栈帧由 2,960 B 暴涨至 5,024 B，导致 10 KiB 任务栈溢出。重复 ID 检测属于调试诊断能力，不应给生产固件的每个 `PageBuilder` 施加常驻 1 KiB 栈税。

### 本阶段范围
1. **移除 `PageBuilder` 内联 1 KiB 诊断数组（`mcui::kit`）**：
   * 从 `PageBuilder` 私有成员中移除 `kSeenIdCapacity` 与 `core::WidgetId seen_ids_[256]`。
2. **`PageContext` 新增可选外部诊断缓冲**：
   * 在 `PageContext` 末尾新增 `core::WidgetId* seen_id_buffer = nullptr;` 与 `std::size_t seen_id_capacity = 0;`。
   * 默认未提供（`seen_id_buffer == nullptr || seen_id_capacity == 0`）时，零栈开销、零内存写入，跳过重复 ID 查重。
   * 提供有效缓冲时，`PageBuilder` 构造时清零 `[0, seen_id_capacity)`，并在非测量态使用开放寻址线性探测完成 O(1) 查重（支持任意正整数容量，无需强制 2 的幂次；支持多个顺序构造的 `PageBuilder` 复用同一块外部缓冲）。
3. **更新与补齐 `tests/unit/test_kit.cc` 单元测试**：
   * 更新既有重复 ID 诊断测试以显式传入外部缓冲，并补充默认关闭、非 2 的幂次容量、顺序复用同一缓冲、`immediate_focus_reveal` 开表零误报以及 `sizeof(PageBuilder)` 上限校验。

### 明确非目标（Non-Goals）
* **不修改** `PageDiagnostics` 公开结构体定义（保留 `duplicate_ids` 与 `last_duplicate_id`）。
* **不修改** `PageBuilder` 布局栈 `layouts_[kMaxLayoutDepth]`、`Theme`、`StyleHooks`、`IdStack` 或 `MeasureScrollView` 的结构布局。
* **不修改** L1（`mcui::render`）或 L2（`mcui::core`）任何文件。
* **不在** `PageBuilder` 内隐式占用 `PageContext::frame_arena` 或隐式触发堆分配。
* **不修改** `docs/ARCHITECTURE.md`、`docs/api/`、`skills/` 或 `AGENTS.md`（由 Architect 在验收后统一同步）。

---

## 2. 目录与文件清单（精确白名单）

仅允许修改以下文件（严禁新增或修改白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `include/mooncake_ui/kit/builder.h` | 修改 | `PageContext` 末尾新增 `seen_id_buffer`、`seen_id_capacity`；`PageBuilder` 移除 `kSeenIdCapacity` 与内联 `seen_ids_[256]`，改为保存外部表指针与容量 |
| `src/kit/builder.cc` | 修改 | `PageBuilder` 构造时按需清零外部表；`ResolveId` 在有表时按任意正容量执行模运算线性探测 |
| `tests/unit/test_kit.cc` | 修改 | 适配既有重复 ID 测试并新增默认关闭、非 2 的幂次容量、顺序复用与体积上限校验 |

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 `include/mooncake_ui/kit/builder.h`

在 `PageContext` 结构体末尾追加以下两个默认初始化字段：

```cpp
struct PageContext {
  render::Canvas* canvas = nullptr;
  render::Rect viewport{};
  core::UiStateStore* state_store = nullptr;
  const core::HitRegistry* prev_hits = nullptr;
  core::HitRegistry* next_hits = nullptr;
  const core::FocusManager* focus = nullptr;
  const core::InputEvent* input = nullptr;
  const core::GestureEvent* gesture = nullptr;
  uint32_t dt_ms = 0;
  uint8_t z_layer = 0;
  const Theme* theme = nullptr;
  const StyleHooks* styles = nullptr;
  uint8_t min_z_layer = 0;
  KitStateStore* kit_state = nullptr;
  render::FrameArena* frame_arena = nullptr;
  core::WidgetId* seen_id_buffer = nullptr;
  std::size_t seen_id_capacity = 0;
};
```

`PageBuilder` 私有成员变更：
* **移除** `static constexpr std::size_t kSeenIdCapacity = 256;` 与 `core::WidgetId seen_ids_[kSeenIdCapacity]{};`。
* **改为**仅保存轻量指针与计数（总计 24 B @ 64-bit / 12 B @ 32-bit）：
  ```cpp
  core::WidgetId* seen_ids_ = nullptr;
  std::size_t seen_id_capacity_ = 0;
  std::size_t seen_id_count_ = 0;
  ```

### 3.2 核心行为与不变量（`src/kit/builder.cc`）

1. **默认关闭（零开销）**：
   * 当 `context.seen_id_buffer == nullptr || context.seen_id_capacity == 0` 时，`seen_ids_` 为 `nullptr`、`seen_id_capacity_` 为 `0`、`seen_id_count_` 为 `0`。
   * 构造时不访问任何缓冲内存；`ResolveId()` 跳过重复 ID 追踪；`diagnostics_.duplicate_ids` 恒为 `0`，`diagnostics_.last_duplicate_id` 恒为 `core::kInvalidWidgetId`。
2. **启用与清零语义**：
   * 当 `context.seen_id_buffer != nullptr && context.seen_id_capacity > 0` 时，`PageBuilder` 构造函数保存 `seen_ids_ = context.seen_id_buffer`、`seen_id_capacity_ = context.seen_id_capacity`，并将 `seen_ids_[0 .. seen_id_capacity_ - 1]` 全部置为 `core::kInvalidWidgetId`（`0`）。
   * 由此，宿主在同一函数或同一帧内**顺序构造**多个 `PageBuilder` 时，可直接复用同一块外部缓冲区（如静态数组或成员数组），不会受到上一个 `PageBuilder` 残留 ID 的污染。
   * 生命周期约定：宿主须保证 `seen_id_buffer` 在 `PageBuilder` 生命周期内有效，且同时存活的嵌套 `PageBuilder` 不共享同一缓冲区。
3. **任意正容量的开放寻址查重**：
   * `ResolveId(WidgetId id, bool track)` 在 `track && !measuring_ && resolved != core::kInvalidWidgetId && seen_ids_ != nullptr && seen_id_capacity_ > 0` 时执行查重：
     * 起始槽：`std::size_t index = (resolved ^ (resolved >> 16)) % seen_id_capacity_;`
     * 线性探测最多 `seen_id_capacity_` 步：
       * 若 `seen_ids_[index] == resolved`：递增 `diagnostics_.duplicate_ids`，置 `diagnostics_.last_duplicate_id = resolved`，立即结束探测。
       * 若 `seen_ids_[index] == core::kInvalidWidgetId && seen_id_count_ < seen_id_capacity_`：写入 `seen_ids_[index] = resolved`，递增 `seen_id_count_`，立即结束探测。
       * 步进：`index = (index + 1 == seen_id_capacity_) ? 0 : index + 1;`
   * 满表行为：表满（`seen_id_count_ == seen_id_capacity_`）时仍能命中已有槽位内的重复 ID；未命中则在 `seen_id_capacity_` 步后安全退出，绝不越界、绝不死循环。
4. **测量预遍历零误报**：
   * `MeasureScrollView()` 仍保持 `ResolveId(props.id, false)` 与 `measuring_ = true`，开启 `ScrollViewProps::immediate_focus_reveal` 且同时传入 `seen_id_buffer` 时，不得产生误报，也不得在测量态向 `seen_ids_` 写入或污染正式遍历。

---

## 4. 边界条件与错误处理

* 严禁使用 C++ 异常与 RTTI（`-fno-exceptions -fno-rtti`）。
* 严禁在 `PageBuilder` 中隐式分配堆内存或占用 `frame_arena`。
* 当 `seen_id_buffer != nullptr && seen_id_capacity == 0` 或 `seen_id_buffer == nullptr && seen_id_capacity > 0` 时，均安全视作未启用（不得解引用 `seen_id_buffer`，不得除零）。
* 当 `seen_id_capacity == 1` 时，可准确追踪 1 个 ID 并检测其重复，满表时后续不同 ID 安全跳过且不死循环。
* 保持 `mcui::kit -> mcui::core -> mcui::render -> HAL` 严格单向依赖。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **构建与全量单测**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure` 零警告编译通过，全部单元测试绿灯。
2. **`test_kit.cc` 覆盖要求**：
   * `static_assert(sizeof(PageBuilder) <= 1600);`（防止 1 KiB 内联表回流）。
   * 既有 `PageDiagnosticsTrackResolvedIds`、`PageDiagnosticsTrackAllWidgetKinds`、`PageDiagnosticsProbeFullIdTable` 传入显式外部缓冲并保持原有覆盖语义。
   * `ImmediateScrollRevealPreservesIdsAndHandlesInputOnce` 传入有效 `seen_id_buffer`，验证开启 `immediate_focus_reveal` 且开启重复 ID 诊断时仍 `duplicate_ids == 0`。
   * 新增用例覆盖：
     * 默认未传缓冲、`seen_id_buffer = nullptr` 搭配非零容量、非空指针搭配 `seen_id_capacity = 0` 三种未启用情形：重复 ID 不报错且不崩溃。
     * 非 2 的幂次容量（如 `capacity = 5` 及 `capacity = 1`）：完整利用全部槽位、满表不死循环、保留项可检出重复、溢出跳过项不误报。
     * 顺序复用同一块 `seen_id_buffer` 构造两个 `PageBuilder`：第二个 `PageBuilder` 使用与第一个相同的 `WidgetId` 时 `duplicate_ids == 0`，且在自身内部重复时正确报告 `duplicate_ids == 1`。
3. **代码与协议红线自检**：
   * Implementer 本轮改动严格落在 §2 白名单 3 个文件内（工作区中由 Architect 预先准备的 `docs/SPEC_PROTOCOL.md` 与 `docs/specs/44-l3-opt-in-duplicate-id-table.md` 保持原样不触碰；核对时排除这两份既有文档改动，确认本任务引入的源码/测试改动仅有白名单 3 个文件）。
   * 所有改动文件遵守 `AGENTS.md` §3.1 极简不变量注释规则（默认不写注释）。

---

## 6. 变更日志（Changelog）

* **2026-11-28**：初稿冻结为 `Ready`。
* **2026-11-28**：裁决 `[SPEC_BLOCKER]`（§5.3）：明确验收口径以开工时的工作区状态为基线，仅核对 Implementer 本轮引入的改动严格落在 §2 白名单 3 个文件内，工作区中 Architect 预先准备的 `docs/SPEC_PROTOCOL.md` 与本 Spec 文件保持原样不触碰。
