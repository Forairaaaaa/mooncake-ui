# Spec 37: L1 热路径线性化、Compositor Ping-Pong 交换与 PushTransform 防呆（Phase 2 / P1 清零）

* **Spec 编号**：`37-l1-linear-diff-pingpong-and-transform-guard`
* **状态**：`Accepted`
* **所属阶段**：v1.10 Field Hardening — Phase 2 (P1: AUD-06 / AUD-07 / AUD-08 Ping-Pong / AUD-09 / AGENTS.md 对齐)
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. `docs/L1_ARCHITECTURE.md`
  5. 本 Spec（`docs/specs/37-l1-linear-diff-pingpong-and-transform-guard.md`）
  6. `include/mooncake_ui/render/display_list.h`、`src/render/display_list.cc`、`src/render/dirty_tracker.cc`、`include/mooncake_ui/render/compositor.h`、`src/render/compositor.cc`、`include/mooncake_ui/render/canvas.h`、`src/render/canvas.cc`、`backends/headless/headless_backend.h`、`backends/headless/headless_backend.cc`、`backends/wasm/wasm_backend.h`、`backends/wasm/wasm_backend.cc`
* **依赖的已验收基线**：`main` 分支提交 `81272f9`（Spec 01–36 全部归档）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 目标范围（In Scope）

本 Spec 清零审计报告中的全部 Phase 2（P1）热路径复杂度与 API 防呆问题，并修正文档与现状偏差：

1. **`DisplayList` 零堆 $O(1)$ 开放寻址 ID 索引表与 `StaticDisplayList<N>`（AUD-06）**：
   * 保留既有无参及 2 参数构造函数 100% 兼容，新增 4 参数构造函数接收外部 `int32_t* index_slots` 与 `index_slot_capacity`，并提供 `DisplayList::RecommendedIndexCapacity(std::size_t)` 及 `StaticDisplayList<Capacity>` 模板包装。
   * 当索引表有效（非空、2 的幂、且严格大于 `capacity_`）时，`TryPush()`、`FindIndexById()`、`FindById()` 降为均摊 $O(1)$；`Clear()`、`Append()`（含 `BlitNineSlice` 路径）、`CopyFrom()` 必须同步维护索引表一致性。
2. **`DirtyTracker` 列表插删偏移 $O(N)$ 单调性快路径重构（AUD-07）**：
   * 在 `AddChanges()` 中按 `z_layer`（0..255）追踪已匹配命令在 `prev` 中的单调性（`last_old_index[256]` + `order_may_change`），当无跨层变更且同层相对顺序未翻转时直接跳过 `AddOrderChanges()`——当前后两帧均启用索引（`HasIndex() == true`）时，列表头部/中部/尾部任意插删保持均摊 $O(N)$；若任一帧未启用索引（回退线性查找），仍跳过 `AddOrderChanges()` 消除 $O(N^3)$ 退化，`AddChanges()` 本身按线性查找退化为 $O(N^2)$。
   * 发生真实 Z-order 变更或同层逆序时，进入 `AddOrderChanges()`（搭配 `prev` 索引表降为 $O(N^2)$ 而非 $O(N^3)$），与既有算法在全部场景（含 `MCUI_RENDER_EFFECTS` 下 `kCustomPass` 的 `read_radius` 扩展）保持 **100% 脏区等价**。
3. **`Compositor` 可选内部索引表与 Ping-Pong 双 `DisplayList` 交换（AUD-08）**：
   * `CompositorConfig` 末尾新增可选 `int32_t* prev_cmd_index_slots = nullptr;` 与 `std::size_t prev_cmd_index_capacity = 0;`，透传给内部 `prev_`。
   * 新增 `FrameStats Compositor::RenderFrameSwap(DisplayList& curr);`：渲染完成后以 $O(1)$ 交换 `prev_` 与 `curr` 底层状态并清空 `curr` 供下一帧录制，消除每帧数十 KB 的 `memmove`；出错、无历史缓冲或缓冲别名时安全回退且不破坏 `prev_`。
4. **`Canvas::PushTransform` 纯整数平移全图元生效 + 非平移诊断告警（AUD-09）**：
   * 当 `!transform_.IsIdentity() && detail::IsIntegerTranslation(transform_)` 时，将整数平移 `(tx, ty)` 自动应用于全部 8 类核心几何/文本/贴图原语（`FillRect`、`RoundRect`、`Line`、`Arc`、`Text` 两重载、`TextTtf`/`TextTtfN`、`Blit`、`AlphaMask` 两重载，以及其非空 `dirty_hint`）；`Clear()` 始终覆盖视口不受变换影响。
   * 当 `!transform_.IsIdentity() && !detail::IsIntegerTranslation(transform_)`（含旋转、缩放、错切或非整数平移）调用上述 8 类不支持仿射变换的原语时，递增 `Canvas::IgnoredTransformCount()` 并按原未变换坐标提交（保持既有不静默失败行为同时显式暴露诊断）。
   * `HeadlessBackend::ExportStatsJson` 与 `WasmBackend::ExportStatsJson` 同步新增默认参数 `uint32_t ignored_transform_cmds = 0`，对称输出 `"ignored_transform_cmds":<N>` 字段。
5. **文档与单测对齐**：
   * 修正 `AGENTS.md` §2 表格中 L2 的过时描述（移除仓库未实现的“节点/布局（可选 Clay）”字样）。
   * 同步更新 `tests/unit/test_kit.cc`（两处 `Backdrop` 整数平移断言）与 `tests/unit/test_ergonomics.cc`（旧假设核心原语无视整数平移的断言），并在 `test_dirty_tracker.cc`、`test_compositor.cc`、`test_wasm_backend.cc` 补齐全部 P1 专项回归测试。
   * 更新 `docs/api/render-core.md`、`docs/api/backends.md` 并执行 `python3 tools/sync_skill_refs.py` 同步 `skills/mooncake-ui/references/api/`。

### 1.2 明确非目标（Non-Goals）

* 本 Spec **不重构** `DrawCmd` 内部 `union` 大载荷外移至 `FrameArena`（`sizeof(DrawCmd)` 必须保持 ALL OFF 基线不变：arm64 `120 B`、wasm32 `104 B`）。
* 本 Spec **不修改** `PageBuilder` 布局/裁剪/命中坐标空间模型（含外部 `Canvas::PushTransform` 下的 L3 控件平移对齐）、`ScrollView` 焦点滚屏滞后、`IRasterizer` 硬件加速钩子或 `KitStateStore`（均归属 Phase 3 / Spec 38+）。
* 本 Spec **不修改** `examples/`、`docs/ARCHITECTURE.md` 或 `docs/L1_ARCHITECTURE.md`。
* **严禁破坏 `L3 -> L2 -> L1 -> HAL` 单向依赖与 `libmcui_render.a` / `libmcui_core.a` 零隐式堆分配红线**。

---

## 2. 目录与文件清单

| 文件路径 | 操作 | 职责说明 |
| :--- | :--- | :--- |
| `AGENTS.md` | 修改 | 仅修正 §2 L2 表格中“节点/布局（可选 Clay）”过时描述 |
| `include/mooncake_ui/render/display_list.h` | 修改 | 新增带索引槽构造函数、`RecommendedIndexCapacity()`、`StaticDisplayList<N>` 与 `Swap()` |
| `src/render/display_list.cc` | 修改 | 实现零堆开放寻址哈希索引维护（`Clear`/`TryPush`/`Append`/`CopyFrom`/`FindIndexById`/`Swap`） |
| `src/render/dirty_tracker.cc` | 修改 | `AddChanges()` 按 `z_layer` 单调性检测跳过无逆序 `AddOrderChanges()` |
| `include/mooncake_ui/render/compositor.h` | 修改 | `CompositorConfig` 增加可选历史索引槽；`Compositor` 新增 `RenderFrameSwap(DisplayList&)` |
| `src/render/compositor.cc` | 修改 | 透传历史索引槽、实现 `RenderFrameSwap()` 与 `RenderFrame()` 共享渲染逻辑 |
| `include/mooncake_ui/render/canvas.h` | 修改 | 新增 `uint32_t IgnoredTransformCount() const;` 与私有诊断计数及平移辅助声明 |
| `src/render/canvas.cc` | 修改 | 8 类核心原语支持纯整数平移；非平移变换递增 `ignored_transform_cmds_` |
| `backends/headless/headless_backend.h` | 修改 | `ExportStatsJson` 新增默认参数 `uint32_t ignored_transform_cmds = 0` |
| `backends/headless/headless_backend.cc` | 修改 | JSON 报告输出 `"ignored_transform_cmds"` 字段 |
| `backends/wasm/wasm_backend.h` | 修改 | `ExportStatsJson` 对称新增默认参数 `uint32_t ignored_transform_cmds = 0` |
| `backends/wasm/wasm_backend.cc` | 修改 | JSON 报告对称输出 `"ignored_transform_cmds"` 字段 |
| `tests/unit/test_dirty_tracker.cc` | 修改 | 新增索引表 $O(1)$、`Append`/九宫格索引一致性、$N=256$ 头删/头插/乱序等价性专项测试 |
| `tests/unit/test_compositor.cc` | 修改 | 新增 `RenderFrameSwap` Ping-Pong 零拷贝、别名/错误不交换、`PushTransform` 纯平移与 `IgnoredTransformCount` + Headless JSON 测试 |
| `tests/unit/test_wasm_backend.cc` | 修改 | 补充 `ExportStatsJson` `ignored_transform_cmds` 字段校验 |
| `tests/unit/test_kit.cc` | 修改 | 同步两处 `Backdrop` 在 `PushTransform(Translate(6, 5))` 下的期望 `bounds` 断言 |
| `tests/unit/test_ergonomics.cc` | 修改 | 同步 `PushTransform` 纯整数平移下的核心原语坐标与 `Clear()` 设备坐标断言及 `RestoresTransformsAcrossClipScopes` 平移后 `FillRect` 坐标 |
| `docs/api/render-core.md` | 修改 | 补充 `DisplayList` 索引表/`StaticDisplayList`、`Compositor::RenderFrameSwap`、`Canvas::PushTransform` 平移与 `IgnoredTransformCount()` |
| `docs/api/backends.md` | 修改 | 补充 `HeadlessBackend` / `WasmBackend::ExportStatsJson` 的 `ignored_transform_cmds` 参数与 JSON 字段 |
| `skills/mooncake-ui/references/api/*.md` | 同步生成 | 执行 `python3 tools/sync_skill_refs.py` 自动同步 |

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 `DisplayList` 零堆哈希索引与 `StaticDisplayList<N>`（`include/mooncake_ui/render/display_list.h`）

```cpp
class DisplayList {
 public:
  static constexpr std::size_t RecommendedIndexCapacity(std::size_t cmd_capacity) {
    if (cmd_capacity == 0) {
      return 0;
    }
    std::size_t slots = 4;
    const std::size_t target = cmd_capacity > (std::numeric_limits<std::size_t>::max() / 2)
                                   ? std::numeric_limits<std::size_t>::max()
                                   : cmd_capacity * 2;
    while (slots < target && slots <= (std::numeric_limits<std::size_t>::max() / 2)) {
      slots <<= 1;
    }
    return slots;
  }

  DisplayList() = default;
  DisplayList(DrawCmd* storage, std::size_t capacity);
  DisplayList(DrawCmd* storage, std::size_t capacity, int32_t* index_slots,
              std::size_t index_slot_capacity);
  DisplayList(const DisplayList& other) noexcept;
  DisplayList& operator=(const DisplayList& other) noexcept;
  DisplayList(DisplayList&& other) noexcept;
  DisplayList& operator=(DisplayList&& other) noexcept;

  // ... 既有公开方法完全不变
  bool HasIndex() const;
  void Swap(DisplayList& other) noexcept;
};

template <std::size_t N>
class StaticDisplayList {
 public:
  static constexpr std::size_t kIndexCapacity = DisplayList::RecommendedIndexCapacity(N);

  StaticDisplayList() : list_(storage_, N, index_slots_, kIndexCapacity) {}
  StaticDisplayList(const StaticDisplayList&) = delete;
  StaticDisplayList& operator=(const StaticDisplayList&) = delete;

  DisplayList& List() { return list_; }
  const DisplayList& List() const { return list_; }
  operator DisplayList&() { return list_; }
  operator const DisplayList&() const { return list_; }

 private:
  DrawCmd storage_[N > 0 ? N : 1]{};
  int32_t index_slots_[kIndexCapacity > 0 ? kIndexCapacity : 1]{};
  DisplayList list_;
};
```

* **索引启用与防死循环不变量**：
  * 仅当 `storage_ != nullptr && capacity_ > 0 && index_slots != nullptr && index_slot_capacity >= 2 && std::has_single_bit(index_slot_capacity) && index_slot_capacity > capacity_` 时启用哈希索引（严格 `> capacity_` 保证至少保留 1 个 `-1` 空槽，线性探测必终止）；否则静默忽略索引槽并安全回退线性扫描（`HasIndex() == false`）。
  * 构造及 `Clear()` 必须将 `index_slots_[0..index_slot_capacity_ - 1]` 全部置 `-1`。
  * 哈希混淆：`uint32_t h = id; h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;`，起始槽位 `h & (index_slot_capacity_ - 1)`。
  * `TryPush()`、`Append()`（`BlitNineSlice` 调用）与 `CopyFrom()` 均必须同步写入/重建索引表，保证 `FindIndexById(id)` 结果与线性扫描 **100% 一致**。
  * `Swap(DisplayList& other)` 交换 `storage_`、`capacity_`、`count_`、`index_slots_`、`index_slot_capacity_` 五个成员，复杂度 $O(1)$。
  * **独占借用与拷贝/移动语义**：启用索引（`HasIndex() == true`）时，`storage_` 与 `index_slots_` 均由当前 `DisplayList` 实例独占借用（调用方严禁通过别名列表并发写入同一 `storage_`）；拷贝构造与拷贝赋值保留既有浅拷贝 `storage_`/`capacity_`/`count_` 的兼容性，但**不复制索引槽**（目标副本置 `index_slots_ = nullptr`、`index_slot_capacity_ = 0`，回退线性扫描，`HasIndex() == false`，自赋值时保持原状态不变），避免副本 `Clear()` 污染源列表的 `index_slots_`；移动构造与移动赋值转移全部 5 个成员并将源对象置空（`nullptr`/`0`/`0`/`nullptr`/`0`，自移动保持原状态不变），完整保留 $O(1)$ 索引独占权。

### 3.2 `DirtyTracker` $O(N)$ 单调性快路径不变量（`src/render/dirty_tracker.cc`）

* 在 `AddChanges()` 中：
  * 声明局部栈数组 `std::array<int32_t, 256> last_old_index;` 并 `fill(-1)`，以及 `bool order_may_change = false;`。
  * 遍历 `curr[0..curr.Count()-1]` 时，对每个在 `prev` 中找到 `old_index >= 0` 的命令：
    * 若 `old.z_layer != cmd.z_layer`：`order_may_change = true;`
    * 否则：若 `old_index <= last_old_index[cmd.z_layer]`，`order_may_change = true;`；否则更新 `last_old_index[cmd.z_layer] = old_index;`。
  * 仅当 `order_may_change == true` 时调用 `AddOrderChanges(prev, curr, add)`。
* **数学等价不变量**：
  * 若所有共有命令均满足 `old.z_layer == cmd.z_layer` 且各 `z_layer` 内 `old_index` 严格递增，则任意共有命令对 `(a, b)` 的 `DrawsBefore` 关系在 `prev` 与 `curr` 中必然相同，跳过 `AddOrderChanges()` 零漏脏。
  * 发生真实逆序时进入 `AddOrderChanges()`，结果与原逻辑（含 `MCUI_RENDER_EFFECTS` 的 `kCustomPass` 扩展相交）严格一致。
* **复杂度适用边界**：
  * 头部/中部/尾部任意插删的均摊 $O(N)$ 承诺仅适用于 `prev.HasIndex() && curr.HasIndex()` 均成立的场景；若任一列表回退线性查找（`HasIndex() == false`），单调性快路径依然跳过 `AddOrderChanges()`，但 `AddChanges()` 内的双向 ID 查找按线性扫描计为 $O(N^2)$。

### 3.3 `Compositor::RenderFrameSwap` 与历史索引契约（`include/mooncake_ui/render/compositor.h`、`src/render/compositor.cc`）

```cpp
struct CompositorConfig {
  // ... 既有字段保持顺序与默认值不变
  int32_t* prev_cmd_index_slots = nullptr;
  std::size_t prev_cmd_index_capacity = 0;
};

class Compositor {
 public:
  // ... 既有公开方法不变
  FrameStats RenderFrame(const DisplayList& curr);
  FrameStats RenderFrameSwap(DisplayList& curr);
};
```

* `Compositor` 构造时将 `config.prev_cmd_storage`、`config.prev_cmd_capacity`、`config.prev_cmd_index_slots`、`config.prev_cmd_index_capacity` 传入 `prev_`。
* `RenderFrame(const DisplayList& curr)` 内部容量检查改以 `prev_.Data() != nullptr && curr.Count() > prev_.Capacity()` 为准，行为与原实现完全兼容。
* `RenderFrameSwap(DisplayList& curr)` 契约：
  * 执行与 `RenderFrame` 完全相同的校验、脏区计算、`PrepareFrame`、`EffectsPlan`、渲染与呈现流程。
  * **同址别名即时失效**：在任何可能早退的预检（含容量检查、`CanRender`、`PrepareFrame`、`EffectsPlan::Prepare`）之前，只要检测到 `prev_.Data() != nullptr && prev_.Data() == curr.Data()`，立即对 `dirty_tracker_` 持久化调用 `InvalidateAll()`，确保即便本帧预检失败早退、下一帧改用独立缓冲提交相同命令时也不会误判 `kIdle`；失败早退时仍不得交换或清空 `curr`。
  * **失败不交换与扩展 `kIdle` 映射**：`RenderFrameSwap` 仅在正常完成收尾并消费/清空 `curr` 后才向调用方返回 `kOk` 或 `kIdle`；若 `PrepareFrame`、`EffectsPlan::Prepare` 或 `RenderEffectsFrame` 提前中止并返回非 `kOk`（含扩展回调非法返回 `RenderStatus::kIdle`），`RenderFrameSwap` 必须保留 `curr` 未交换且未清空，并将扩展返回的 `kIdle` 映射为 `RenderStatus::kInvalidConfig` 返回（执行期中止仍须配对 `EndFrame()` 并调用 `InvalidateAll()`）；既有 `RenderFrame` 保持 Spec 15 §4 透传语义不变。
  * **成功交换**：当渲染正常结束（`kOk` 或 `kIdle`）：
    * 若 `prev_.Data() != nullptr && curr.Data() != nullptr && prev_.Data() != curr.Data()`：
      * 若 `dirty.count == 0 && SameCommands(prev_, curr)`：直接 `curr.Clear()`（无需拷贝也无需交换，或交换后 `curr.Clear()` 保持等价，推荐不交换直接 `curr.Clear()` 以免无谓变动外部缓冲指针；若 `dirty.count != 0` 或 `!SameCommands(prev_, curr)` 则调用 `prev_.Swap(curr)` 后 `curr.Clear()`）。
    * 若 `prev_.Data() == nullptr` 或 `prev_.Data() == curr.Data()`：不交换，保持既有 `InvalidateAll()` 语义并调用 `curr.Clear()`。

### 3.4 `Canvas::PushTransform` 平移透传与诊断契约（`include/mooncake_ui/render/canvas.h`、`src/render/canvas.cc`）

```cpp
class Canvas {
 public:
  // ... 既有公开方法不变
  uint32_t IgnoredTransformCount() const;
};
```

* 8 类核心原语（`FillRect`、`RoundRect`、`Line`、`Arc`、`Text` 两重载、`TextTtf`/`TextTtfN`、`Blit`、`AlphaMask` 两重载）：
  * `transform_.IsIdentity()`：零额外开销，与现行实现完全一致。
  * `!transform_.IsIdentity() && detail::IsIntegerTranslation(transform_)`：
    * `dx = static_cast<int64_t>(transform_.tx)`，`dy = static_cast<int64_t>(transform_.ty)`（注意先校验 `transform_.tx` / `transform_.ty` 在安全整型范围内，防 float 转 `int64_t` UB）。
    * 对原语几何坐标（`rect.x/y`、`p0/p1`、`center`、`origin`、`dst`）与非空 `dirty_hint` 应用 `(+dx, +dy)` 平移：
      * `FillRect`：通过 `GeometryBounds(rect.x + dx, rect.y + dy, rect.x + dx + rect.width, rect.y + dy + rect.height)` 计算；若完全越出 `int16_t` / 视口且为空，返回 `false`（与原 `!rect.Empty()` 语义一致）。
      * `RoundRect`、`Blit`、`AlphaMask`：需保持形状局部原点精确，若平移后的 `x`/`y` 超出 `[INT16_MIN, INT16_MAX]` 返回 `false`；否则平移 `bounds`/`dst`。
      * `Line`、`Arc`、`Text`（两重载）、`TextTtfN`：平移 `p0`/`p1`/`center`/`origin`（若超出 `[INT16_MIN, INT16_MAX]` 返回 `false`），按平移后坐标计算 `bounds`；其中 `TextTtfN` 若平移后 `bounds.Empty()` 返回 `true`（与既有逻辑一致）。
      * 非空 `dirty_hint`：平移后若超出 `int16_t` 则清空 `dirty_hint`（安全退化为全 `bounds` 脏区）。
  * `!transform_.IsIdentity() && !detail::IsIntegerTranslation(transform_)`：
    * 递增 `ignored_transform_cmds_`，仍按未变换坐标继续执行提交（不静默丢弃绘制，且可通过 `IgnoredTransformCount()` 与 Headless/WASM JSON 捕获告警）。
* **L1 / L3 坐标边界说明**：本契约作用于 L1 `Canvas` 8 类核心原语与非空 `dirty_hint`；L3 `PageBuilder` 的布局、控件设备裁剪（`SetClip`）与 `HitRegistry` 命中框在本阶段仍按视口设备坐标工作，调用 `PageBuilder` 应使用单位变换（通过 `PageContext::viewport` 偏移定位），外部 `Canvas::PushTransform` 下的 L3 全链路坐标统一留待 Phase 3 / Spec 38+。
* `HeadlessBackend::ExportStatsJson(const render::FrameStats& stats, uint32_t ignored_transform_cmds = 0) const` 与 `WasmBackend::ExportStatsJson(const render::FrameStats& stats, uint32_t ignored_transform_cmds = 0) const` 均在 `"full_frame":...` 之后、`"dirty_rects":[` 之前对称输出 `,"ignored_transform_cmds":<ignored_transform_cmds>`。

---

## 4. 边界条件与错误处理

1. **`DisplayList` 索引边界**：
   * `index_slot_capacity == capacity`（无空哨兵）、非 2 的幂（如 `10`）、`index_slots == nullptr`、`capacity == 0`：均不得死循环或越界，必须安全回退线性扫描（`HasIndex() == false`）。
   * 重复 ID 插入（含 `BlitNineSlice` 批量 `Append` 前查重）：行为与原实现完全一致。
2. **`DirtyTracker` 边界**：
   * $N = 256$ 命令列表执行头部插入 1 项、头部删除 1 项、中部增删（无相对逆序）、同层两项交换、跨 `z_layer` 翻转、以及混合 `kCustomPass`（`MCUI_RENDER_EFFECTS=ON`）时，输出结果必须与参考暴力算法逐矩形一致。
3. **`Compositor::RenderFrameSwap` 边界**：
   * 连续 3+ 帧 Ping-Pong 交换后，`curr` 与 `prev_` 的底层指针交替切换、`DirtyTracker` 正确识别脏区与 `kIdle`、`HasIndex()` 随交换保留。
   * 当 `curr` 的容量大于 `prev_` 或 `curr.Count() > prev_.Capacity()` 时，`RenderFrameSwap` 仍须先做容量一致性防御或安全交换（若 `prev_.Data() != nullptr && curr.Count() > prev_.Capacity()`，建议在交换模式或统一入口上明确：`RenderFrameSwap` 仅在 `prev_.Data() != nullptr && curr.Data() != nullptr && prev_.Data() != curr.Data()` 时交换且不依赖 `prev_.Capacity() >= curr.Count()`，只要 `prev_.Capacity() > 0`；但为保持与 `RenderFrame` 对 `kScratchExhausted` 语义一致，若 `prev_.Data() != nullptr && curr.Count() > prev_.Capacity()` 且非交换或容量不匹配时应明确测试覆盖，最简洁契约：`RenderFrameSwap` 要求 `curr.Capacity() == prev_.Capacity()` 才执行 $O(1)$ `Swap`，否则按 `RenderFrame` 拷贝路径回退并在结束后 `curr.Clear()`，确保调用方拿回的 `curr` 容量永不意外缩水！）。
4. **`Canvas::PushTransform` 边界**：
   * `ClipScope`（`EnterClipScope` / `ExitClipScope`）保存/恢复 `transform_` 不受影响。
   * 极大浮点平移（如 `1e10f`）不得触发 float-to-int UB。
   * 同步更新 `tests/unit/test_kit.cc` 中 `BackdropLayoutTintAndStyleOverride` 与 `BackdropBlurRecordsParametersAndFallsBackUnderTransform` 在 `PushTransform(Translate(6, 5))` 下的期望 `bounds`（变为 `{6, 5, 20, 16}`）。
   * 同步更新 `tests/unit/test_ergonomics.cc` 中 `KeepsBasicDrawingInDeviceCoordinates`（改为验证 `Clear()` 保持设备坐标，8 类核心原语在 `Translate(23, 17)` 下与手动偏移 `(+23, +17)` 的未变换命令等价且 `IgnoredTransformCount() == 0`）与 `RestoresTransformsAcrossClipScopes`（`FillRect` 在 `Translate(20, 12)` 下使用 `{-20, -12, kView.width, kView.height}` 保持平移后 `bounds == kView` 与遮罩像素断言不变）。
5. **注释与零堆红线**：
   * `include/`、`src/`、`backends/`、`tests/` 严守 `AGENTS.md` §3.1 极简不变量注释红线；
   * `libmcui_render.a` 与 `libmcui_core.a` 保持零隐式堆分配未定义符号；`sizeof(DrawCmd)` 保持 arm64 `120 B` / wasm32 `104 B`。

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
   * **零隐式堆分配符号校验**：
     ```sh
     nm -u build/headless/libmcui_render.a | grep -E '\b(malloc|calloc|realloc|free|_Znwm|_Znam|_ZdlPv|_ZdaPv)\b' || true
     nm -u build/headless/libmcui_core.a | grep -E '\b(malloc|calloc|realloc|free|_Znwm|_Znam|_ZdlPv|_ZdaPv)\b' || true
     ```
     必须无新增默认堆分配未定义符号。
   * **`sizeof(DrawCmd)` 零膨胀校验**：确认 ALL OFF 下 arm64 为 `120 B`、wasm32 为 `104 B`。
   * **白名单与注释核查**：确认 `git diff --name-only` 仅包含 §2 白名单文件，且非 `examples/` 改动文件符合 `AGENTS.md` §3.1 注释红线。
   * **横向审查（`codex 6.2 astra`）**：在 `codex 6.2 sol` 交付 `[HANDOFF]` 后、提交主 Architect 终审前，由 `codex 6.2 astra` 执行一次只读横向审查，重点审计：(1) `DisplayList` 哈希索引在 `Append`/`CopyFrom`/`Swap` 下的所有一致性与边界；(2) `DirtyTracker` 单调性快路径在混合 `z_layer` 与 `MCUI_RENDER_EFFECTS` `kCustomPass` 下的数学等价性；(3) `RenderFrameSwap` 在出错/别名/容量不等时的安全回退；(4) `Canvas::PushTransform` 8 类原语的整数平移溢界保护与非平移诊断计数准确性。

---

## 6. 变更日志（Changelog）

* **2026-11-27**：初版冻结为 `Ready`（Architect）。覆盖审计项 AUD-06（`DisplayList` 零堆 $O(1)$ 开放寻址索引与 `StaticDisplayList<N>`）、AUD-07（`DirtyTracker` 分层单调性 $O(N)$ 快路径）、AUD-08（`Compositor::RenderFrameSwap` Ping-Pong 零拷贝交换）、AUD-09（`Canvas::PushTransform` 纯整数平移透传与非平移诊断计数 + Headless/WASM JSON 输出）及 `AGENTS.md` Clay 描述修正。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]`（Sub-Architect）。修订 §3.1 冻结 `DisplayList` 索引版的独占借用及拷贝/移动契约：拷贝构造与拷贝赋值保留无索引浅拷贝兼容但目标副本放弃 `index_slots_`（回退线性扫描，防止副本 `Clear()` 污染源索引）；移动构造与移动赋值转移全部 5 个成员并将源置空；`Swap()` 仍 $O(1)$ 交换全部 5 个成员。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]`（Sub-Architect）。修订 §1.1.2 与 §3.2 明确复杂度边界：单调性快路径下的头/中/尾插删均摊 $O(N)$ 保证适用于 `prev.HasIndex() && curr.HasIndex()` 场景；任一列表无索引回退线性扫描时仍跳过 `AddOrderChanges()`，`AddChanges()` 自身按线性查找计为 $O(N^2)$。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]`（Sub-Architect）。将 `tests/unit/test_ergonomics.cc` 加入 §2 白名单并修订 §1.1.5 与 §4.4，同步其锁定旧未平移行为的两处单测断言以匹配 §3.4 整数平移新契约。
* **2026-11-27**：裁决 `codex 6.2 astra` 横向审查发现（Sub-Architect）。修订 §1.2、§3.3 与 §3.4：(1) 要求在任何早退预检前识别 `prev_.Data() == curr.Data()` 同址别名并对 `dirty_tracker_` 持久化调用 `InvalidateAll()`；(2) 冻结 `RenderFrameSwap` 中扩展回调返回 `kIdle` 映射为 `kInvalidConfig` 且保留 `curr` 不清空（`RenderFrame` 保持 Spec 15 透传语义）；(3) 明确 L3 `PageBuilder` 外部平移裁剪/命中统一归属 Phase 3 / Spec 38+，不在 Spec 37 修改 `src/kit/*`，同步记录于 API 文档。
* **2026-11-27**：更新状态为 `In Review`（Sub-Architect）。`codex 6.2 astra` 只读横向复审结论为 `ACCEPTED`（0 P0 / 0 P1 / 0 P2），且 Sub-Architect 亲自实测 Spec 37 §5 全部构建、单测（Headless 14/14、Vector+Effects+TTF 17/17、WASM 零警告）、API/Skill 同步、零堆符号、`sizeof(DrawCmd)`（arm64 120 B / wasm32 104 B）、白名单与注释红线全部通过，移交主 Architect 终审验收与归档。
* **2026-11-27（Accepted / Architect）**：完成终审源码走查与全套实测验证（`headless` ALL OFF 14/14 零警告、`headless-ext` VECTOR+EFFECTS+TTF 17/17 零警告、`wasm` 零警告、`sizeof(DrawCmd)` arm64 `120 B` / wasm32 `104 B`、`sync_skill_refs.py --check` 7/7 同步、`nm -u` 零隐式堆符号、21 文件白名单与极简不变量注释红线全部合规），标记 `Accepted` 并归档至 `docs/specs/archive/`。
