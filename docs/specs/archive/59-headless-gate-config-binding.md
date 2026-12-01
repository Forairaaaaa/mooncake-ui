# Spec 59: Headless 像素门禁运行配置绑定（防漏检）

* **Spec 编号**：`59-headless-gate-config-binding`
* **状态**：`Accepted`
* **所属阶段**：v0.1.x — Engineering Hardening & Release Gates
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/specs/archive/58-lifecycle-swapped-strip-regression.md`（第 5 项门禁基线）
  4. `tools/check_gates.py`（`HEADLESS_EXAMPLES`、`read_headless_summary`、`check_headless`）
  5. `tests/unit/test_check_gates.py`（`HeadlessGateTest`）
  6. `examples/platforms/headless/main.cc`（`Options`、`Summary`、`WriteJson`）与 `examples/platforms/headless/README.md`
  7. 本 Spec（`docs/specs/59-headless-gate-config-binding.md`）
* **依赖的已验收 Spec**：Spec 49（`headless` 宿主与 `--verify-pixels`）、Spec 57（`tools/check_gates.py`）、Spec 58（第 5 项门禁与 `--swapped` / `--strip-rows`）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 问题（已复现）
`read_headless_summary` 只校验 stdout 中的 `PIXEL_VERIFY: PASS` / `RESULT: PASS` 标记，以及 JSON 中的 `app`、`status`、`pixel_verify_enabled`、`pixel_mismatches` 和两个计数字段的类型。它**不核对运行配置**。下面这份报告（`64×64`、1 帧、原生 `rgb565`、`direct` 直出、无圆屏）当前会被判为通过：

```json
{"app":"l1_benchmark","width":64,"height":64,"frames_executed":1,"rendered_frames":1,
 "idle_frames":0,"pixel_verify_enabled":true,"pixel_mismatches":0,"status":"PASS",
 "format":"rgb565","mode":"direct","strip_rows":0,"total_dirty_pixels":4096,
 "total_replayed_pixels":4096}
```

所以，只要 `check_headless` 的 argv 与 C152 配置发生漂移（参数被误删、宿主忽略某个参数、默认值变化），第 5 项门禁就会静默退化成一次几乎无覆盖的冒烟测试。另外，headless JSON 目前没有 `round` 字段，门禁无法确认圆屏掩码真的生效。

### 1.2 本阶段范围
1. **`examples/platforms/headless/main.cc`**：`WriteJson` 追加布尔字段 `"round"`（取 `options.round`），既有字段的名称、顺序与取值保持不变。
2. **`examples/platforms/headless/README.md`**：在示例摘要字段说明中补充 `round`。
3. **`tools/check_gates.py`**：
   * 引入单一事实来源的期望运行配置，同时用于**生成 argv** 和**校验 JSON**，二者不得再各自硬编码；
   * `read_headless_summary` 必须逐项核对 JSON 与期望配置一致（见 §3.2）；
   * 门禁摘要（`examples[app]`）在既有 3 个字段之外追加 `frames_executed`、`format`、`mode`、`strip_rows`、`round`。
4. **`tests/unit/test_check_gates.py`**：把夹具更新为真实完整报告，并为 §3.2 的每条规则补充负例，其中必须包含 §1.1 的 1 帧原生 RGB565 直出报告。

### 1.3 明确非目标（Non-Goals）
* **不修改** `include/`、`src/`、`backends/`、`CMakeLists.txt`、`CMakePresets.json`。
* **不改变** 门禁的运行参数与帧数（仍为 `468×466 --round --swapped --strip-rows 16 --verify-pixels`，`l1_benchmark` 670 帧、`l3_meters` 1313 帧）。
* **不钉死** `rendered_frames` / `idle_frames` / `total_*_pixels` 的精确数值（避免示例的正常演进导致门禁脆断），只校验 §3.2 的结构性不变量。
* **不处理** Spec 57 栈帧存量棘轮豁免表（归 Spec 60）。

---

## 2. 目录与文件清单（精确白名单）

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `examples/platforms/headless/main.cc` | 修改 | `WriteJson` 追加 `"round"` 布尔字段 |
| `examples/platforms/headless/README.md` | 修改 | 记录 `round` 字段 |
| `tools/check_gates.py` | 修改 | 单一来源期望配置 + JSON 运行配置逐项校验 + 摘要扩展 |
| `tests/unit/test_check_gates.py` | 修改 | 完整报告夹具 + 每条规则负例 |

严禁修改或新增白名单以外的文件（允许本 Spec 文件由 Architect 维护且未提交）。

---

## 3. 公开 API、数据结构与核心不变量

本 Spec 不修改任何 C++ 公开库 API。

### 3.1 Headless JSON 契约（`examples/platforms/headless/main.cc`）
* 新增字段 `"round": true|false`，与 `--round` 一致。
* 既有字段（`app`、`width`、`height`、`frames_executed`、`rendered_frames`、`idle_frames`、`pixel_verify_enabled`、`pixel_mismatches`、`status`、`format`、`mode`、`strip_rows`、`total_dirty_pixels`、`total_replayed_pixels`）不得改名、删除或改变语义。

### 3.2 `read_headless_summary` 校验规则
期望配置为每个示例给出：`width=468`、`height=466`、`round=True`、`format="rgb565_swapped"`、`mode="strip"`、`strip_rows=16`，以及该示例的 `frames`（`l1_benchmark` 670，`l3_meters` 1313）。函数签名可以调整，以接收该示例的期望配置，`check_headless` 与测试同步调整。

在既有检查（stdout 标记、合法 JSON 对象、`app`、`status == "PASS"`、`pixel_verify_enabled is True`、`pixel_mismatches == 0`）之外，下列任一条件不满足即抛出 `GateError`，错误信息须包含字段名、期望值与实际值（字段缺失时实际值写 `<missing>`）：

1. `width`、`height`、`strip_rows` 为 `int`（`type(v) is int`，排除 `bool`），且等于期望值；
2. `round` 为 `bool`，且等于期望值；
3. `format`、`mode` 为 `str`，且等于期望值；
4. `frames_executed` 为 `int`，且等于期望帧数；
5. `rendered_frames`、`idle_frames` 为非负 `int`，且 `rendered_frames + idle_frames == frames_executed`；
6. `rendered_frames >= 1`（全程空闲的运行没有做任何像素比对，不算通过）；
7. `total_dirty_pixels`、`total_replayed_pixels` 为非负 `int`。

### 3.3 单一来源
`check_headless` 构造的运行 argv（`--width`、`--height`、`--round`、`--swapped`、`--strip-rows`、`--frames`）必须从 §3.2 的同一份期望配置派生。测试须断言：传给可执行文件的 argv 与期望配置一致。修改期望配置中的任一值时，argv 与校验必须同步变化。

---

## 4. 边界条件与错误处理

* 遵守 `AGENTS.md` §3.1：`tools/`、`tests/` 不写废话注释；`examples/` 保持简洁准确。
* `examples/platforms/headless` 在 `headless` / `headless-all` 双矩阵和示例构建下保持 `-Wall -Wextra` 零警告。
* 门禁临时 JSON 仍放在 `tempfile.TemporaryDirectory()` 中；不得产生 `__pycache__` / `.pyc`。
* 仅依赖 Python 3.9+ 标准库。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. `PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py` 退出码 `0`，输出 `5/5 PASS`。
2. `PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py --skip-build --json` 退出码 `0`，两个示例的摘要均包含 `frames_executed`（670 / 1313）、`format: "rgb565_swapped"`、`mode: "strip"`、`strip_rows: 16`、`round: true`。
3. `tests/unit/test_check_gates.py` 至少包含以下负例，并全部判为 `GateError`：
   * §1.1 中 1 帧、`64×64`、`rgb565`、`direct`、`strip_rows 0` 的报告；
   * 分别篡改 `width`、`height`、`round`（含缺失）、`format`、`mode`、`strip_rows`、`frames_executed`；
   * `rendered_frames + idle_frames != frames_executed`；
   * `rendered_frames == 0`；
   * `total_dirty_pixels` / `total_replayed_pixels` 为负数或非 `int`；
   * `width` / `strip_rows` 为 `True`（bool 不能冒充 int）。
4. 手动运行 `build/examples/headless-bench/mcui_example_headless --width 468 --height 466 --round --swapped --strip-rows 16 --frames 670 --verify-pixels --json /tmp/b.json`，产出的 JSON 含 `"round": true`；去掉 `--round` 时为 `false`。
5. `git diff --name-only` 仅包含 §2 白名单内的 4 个文件；`git diff --check` 通过；**不执行 `git commit`**。

---

## 6. 变更日志（Changelog）

* **2026-12-01（Architect 起草并冻结 `Ready`）**：根据 Owner 反馈"门禁漏检：解析器会接受一份只跑了 1 帧、使用原生 RGB565 直出的通过报告"，Architect 复现确认；冻结 headless JSON `round` 字段、门禁期望配置单一来源以及逐项运行配置校验方案。
* **2026-12-01（Architect 最终验收 `Accepted` 并归档）**：独立复验 4 文件白名单与 diff、`PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py`（`5/5 PASS`）、`--skip-build --json`（`l1_benchmark` 670 帧 / `l3_meters` 1313 帧，均为 `rgb565_swapped` + `strip` + `strip_rows 16` + `round: true` + `pixel_mismatches 0`），并确认 §1.1 中 1 帧原生 RGB565 直出报告被拒绝（`width expected 468, found 64`）；`git diff --check` 通过，无 `.pyc` 残留。P2：`test_check_gates.py` 使用了带括号的多重 `with` 语句（3.10 才正式支持的语法），在本机 Python 3.9.6 下实测可运行，不阻塞验收。归档至 `docs/specs/archive/59-headless-gate-config-binding.md`。
