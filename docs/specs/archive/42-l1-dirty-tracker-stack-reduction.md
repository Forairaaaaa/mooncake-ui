# Spec 42: L1 `DirtyTracker` 栈帧瘦身（8 槽活跃图层缓存替代 1 KiB 全表）

* **Spec 编号**：`42-l1-dirty-tracker-stack-reduction`
* **状态**：`Accepted`
* **所属阶段**：v1.11 — L1 Embedded Stack Footprint Hardening
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. `docs/L1_ARCHITECTURE.md`
  5. 本 Spec（`docs/specs/42-l1-dirty-tracker-stack-reduction.md`）
* **依赖的已验收 Spec**：Spec 37（线性 `DirtyTracker` 与每图层单调顺序检测）、Spec 40（可见脏区裁剪）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 背景与动机
Spec 37 在 `src/render/dirty_tracker.cc` 的 `AddChanges()` 中使用了 `std::array<int32_t, 256> last_old_index`（1,024 字节栈数组）以按 `z_layer` 追踪上一帧索引。在 ESP32-S3（ESP-IDF 5.5.4）实测中，该数组导致 `DirtyTracker::Compute()` 的栈帧从 `400 B` 增至 `1,296 B`（`+896 B`），在 8 KiB FreeRTOS UI 任务栈下触发栈溢出。

实际嵌入式界面单帧活跃的 `z_layer` 通常仅有 1–4 层。将其改为小型固定容量的活跃图层栈缓存（8 槽，仅 64 字节）即可在 99.9% 的常见场景中保持 O(N) 线性检测，并在超出 8 个不同活跃图层时无损回退至 `AddOrderChanges()`，彻底消除近 1 KiB 栈开销。

### 本阶段范围
1. 将 `src/render/dirty_tracker.cc` 中 `AddChanges()` 的 `std::array<int32_t, 256> last_old_index` 替换为最多追踪 `kMaxTrackedLayers = 8` 个活跃图层的轻量结构体数组。
2. 在 `tests/unit/test_dirty_tracker.cc` 中补充针对 `<= 8` 个活跃图层与 `> 8`（如 12）个活跃图层的顺序变化、增删及暴力参考对照回归单测。

### 明确非目标（Non-Goals）
* **不修改**任何公开头文件（`include/`）、ABI、`DirtyTracker` 外部行为或 `DirtyResult` 输出结果。
* **不引入**任何堆分配或静态/全局状态（严格保持多实例线程安全与热路径零堆）。
* **不修改** `docs/ARCHITECTURE.md`、`docs/api/`、`skills/` 或 `AGENTS.md`。

---

## 2. 目录与文件清单（精确白名单）

仅允许修改以下 2 个文件（严禁新增或修改白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `src/render/dirty_tracker.cc` | 修改 | 将 `AddChanges()` 中 256 项 `int32_t` 栈数组替换为 8 槽活跃图层栈缓存并在超 8 层时置 `order_may_change = true` |
| `tests/unit/test_dirty_tracker.cc` | 修改 | 新增多图层（`<= 8` 与 `> 8` 活跃 `z_layer`）单调/乱序/跨层换序/增删与 `BruteChanges` 对照回归单测 |

---

## 3. 核心实现规格与不变量

### 3.1 `AddChanges()` 8 槽活跃图层缓存（`src/render/dirty_tracker.cc`）

在 `AddChanges()` 中以如下紧凑栈结构替代 `std::array<int32_t, 256> last_old_index`：

```cpp
constexpr std::size_t kMaxTrackedLayers = 8;
struct LayerCursor {
  int32_t last_old_index;
  uint8_t z_layer;
};
std::array<LayerCursor, kMaxTrackedLayers> tracked_layers{};
std::size_t tracked_count = 0;
```

对每条在 `prev` 中找到匹配（`old_index >= 0`）的当前帧命令 `cmd`（对应旧命令 `old = prev.Data()[old_index]`）：
1. 若 `order_may_change` 已为 `true`，无需继续查询/更新 `tracked_layers`。
2. 若 `old.z_layer != cmd.z_layer`，直接置 `order_may_change = true`。
3. 否则在 `tracked_layers[0 .. tracked_count)` 中线性查找 `entry.z_layer == cmd.z_layer`：
   * 若找到：
     * 若 `old_index <= entry.last_old_index`，置 `order_may_change = true`；
     * 否则更新 `entry.last_old_index = old_index`。
   * 若未找到：
     * 若 `tracked_count < kMaxTrackedLayers`，写入 `tracked_layers[tracked_count++] = {old_index, cmd.z_layer}`；
     * 否则（当前帧出现第 9 个及以上不同活跃 `z_layer`），置 `order_may_change = true`（确保后续调用 `AddOrderChanges(prev, curr, add)` 完成精确顺序差集计算）。

### 3.2 严格等价不变量
* 对任意输入 `prev`、`curr`、`caps`（无论活跃 `z_layer` 数量为 `0`、`1`、`8` 还是 `> 8` 乃至 `255`），`DirtyTracker::Compute()` 的输出 `DirtyResult` 必须与原 256 槽实现**100% 比特级一致**。
* `AddChanges()` 内部局部栈数组尺寸严格 `<= 64` 字节（相比原 1,024 字节至少减少 960 字节）。

---

## 4. 边界条件与错误处理

* 严禁使用 C++ 异常与 RTTI（`-fno-exceptions -fno-rtti`），严禁引入任何隐式堆分配或全局/静态变量。
* 当 `tracked_count == kMaxTrackedLayers` 且再次遇到已缓存的图层时，仍正常走单调检测，只有遇到**第 9 个新图层**时才触发 `order_may_change = true`。
* `old_index == 0` 为合法首项索引，初始化/比较逻辑不得把 `0` 误判为空槽（通过 `tracked_count` 界定有效区间）。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **构建与单测**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure` 零警告编译通过，全部 13 项单测绿灯。
   * 额外以 `-DMCUI_RENDER_EFFECTS=ON`（独立临时构建目录，验收前清理）编译并跑通 `test_dirty_tracker` 与 `test_effects`，验证 `MCUI_RENDER_EFFECTS` 路径无回归。
2. **新增单测覆盖要求（`tests/unit/test_dirty_tracker.cc`）**：
   * 覆盖恰好 8 个不同 `z_layer`（含非连续编号如 `0, 3, 7, 15, 64, 128, 200, 255`）下同层单调保序、同层乱序及跨层移动，并与 `BruteChanges` 完全一致。
   * 覆盖超过 8 个（例如 12 个）不同 `z_layer` 下保序无变化（0 脏区）、增删命令、同层换序及跨层换序，并与 `BruteChanges` 完全一致。
3. **代码与协议红线自检**：
   * `git diff --name-only` 严格仅包含 `src/render/dirty_tracker.cc` 与 `tests/unit/test_dirty_tracker.cc`。
   * 改动文件遵守 `AGENTS.md` §3.1 极简不变量注释规则。
   * `libmcui_render.a` 无新增隐式堆分配符号。

---

## 6. 变更日志（Changelog）

* **2026-11-28**：初稿冻结为 `Ready`（响应 C152 ESP32-S3 实测 8 KiB 任务栈溢出反馈）。
