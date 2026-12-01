# Spec 58: 多帧生命周期与双字节序/双条带回归门禁

* **Spec 编号**：`58-lifecycle-swapped-strip-regression`
* **状态**：`Accepted`
* **所属阶段**：v0.1.x — Engineering Hardening & Release Gates
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/specs/archive/57-l1-stack-budget-and-release-gates.md`（Spec 57 发版门禁基线）
  4. `examples/platforms/headless/main.cc` 与 `examples/platforms/headless/README.md`
  5. `tests/unit/test_compositor.cc`、`tests/unit/test_kit.cc`
  6. `tools/check_gates.py` 与 `tests/unit/test_check_gates.py`
  7. 本 Spec（`docs/specs/58-lifecycle-swapped-strip-regression.md`）
* **依赖的已验收 Spec**：Spec 48（`l1_benchmark`）、Spec 49（`headless` 宿主与 `--verify-pixels`）、Spec 54（`l3_meters`）、Spec 55/56（圆弧快路径与增量脏区）、Spec 57（`tools/check_gates.py`）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 背景与目标
Spec 57 已在库内落地双矩阵 CTest、零隐式堆与编译器栈帧棘轮门禁；但此前 C152 UserDemo 实机回归所覆盖的另一半高风险场景，尚未完全纳入上游自动门禁：
1. **多帧状态机生命周期 + 确定性工作量上限**：单帧测试无法捕捉「出现 → 拖动/推进 → 停留静止 → 淡出 → 消失 → 静止零提交」完整生命周期中的残影、静止帧误提交或脏区面积静默回退；
2. **双 RGB565 字节序 × 16 行双条带 × 圆屏掩码组合**：真机（如 C152 `468×466`）采用 `PixelFormat::kRgb565Swapped`、`RenderMode::kPartialStrip`（16 行双条带）与圆屏 `IMaskSpanProvider`，而 `examples/platforms/headless` 当前仅支持 `kRgb565` + `kDirectBuffer`，且 `--verify-pixels` 尚未接入 `tools/check_gates.py`。

### 1.2 本阶段范围
1. **L1 多帧生命周期 + 双字节序 + 16 行双条带回归（`tests/unit/test_compositor.cc`）**：
   * 新增 3 组源自实战的多帧状态机回归用例，每组同时运行 **`kRgb565` 与 `kRgb565Swapped`**，并覆盖 **16 行 `kPartialStrip` 双条带**（及与 `kDirectBuffer` 一致性）、**圆屏掩码**、索引化 `RenderFrameSwap`：
     * **场景 A（圆屏弧形滚动条生命周期，50 帧）**：出现 → 拖动（起止角同向小步平移）→ 停留静止（验证 `kIdle`、0 脏区、0 `Present`）→ 淡出（颜色变化）→ 消失 → 静止零提交；
     * **场景 B（厚三环仪表推进与淡出，40 帧）**：模拟 `l3_meters` 三层同心厚弧（`r=156/113/70, stroke=30` 或等比缩放）小步推进、停留静止、颜色淡出，验证增量脏区工作量显著低于全包围盒；
     * **场景 C（小尺寸透明 ARGB8888 贴图旋转，36 帧）**：模拟表盘指针（含全透明与纯色区）连续旋转、停稳静止零提交；
   * 每帧均断言：增量回放帧缓冲与独立 `RenderToSurface` 全帧参考 **逐字节 `memcmp == 0`**；静止帧满足 `status == RenderStatus::kIdle`、`dirty_pixels == 0` 且后端 `PresentCallCount()` 不增加；剔除首帧后的累计 `dirty_pixels` 与 `replayed_pixels` 处于确定性回归上限之内。
2. **L3 8 项列表滚动 + 模态弹窗多帧回归（`tests/unit/test_kit.cc`）**：
   * 新增多帧 L3 `PageBuilder` 生命周期回归（8 项 `ListItem` 滚动 → 停稳静止零提交 → 弹出 `LayerStack` 模态确认框 → 关闭弹窗恢复列表），在 `kRgb565` 与 `kRgb565Swapped`、16 行 `kPartialStrip` 下验证零 `dropped_cmds`、逐帧增量与全帧参考 `memcmp == 0`、停稳后 `kIdle` 零提交。
3. **`examples/platforms/headless` 扩展 `--swapped` 与 `--strip-rows`（`examples/platforms/headless/main.cc`、`examples/platforms/headless/README.md`）**：
   * 新增 `--swapped`（切换至 `PixelFormat::kRgb565Swapped`，默认保持 `kRgb565`）；
   * 新增 `--strip-rows <N>`（`N > 0` 时分配两块 `caps.width × N` 条带表面并以 `RenderMode::kPartialStrip` 运行 `Compositor`；默认 `0` 保持 `kDirectBuffer`）；
   * `--verify-pixels` 兼容上述全部组合（参考缓冲使用相同 `caps.format` 并逐像素比对）；
   * JSON 输出保留全部既有字段，并追加 `format`（`"rgb565"` / `"rgb565_swapped"`）、`mode`（`"direct"` / `"strip"`）、`strip_rows`、`total_dirty_pixels`、`total_replayed_pixels`。
4. **将 Headless 像素门禁接入 `tools/check_gates.py`（`tools/check_gates.py`、`tests/unit/test_check_gates.py`）**：
   * 在 `tools/check_gates.py` 新增第 5 项门禁 **`Headless pixel verification`**（支持 `--skip-headless` 跳过；`--skip-build` 时仅跳过示例构建、直接运行已有二进制并校验存在）：
     * 构建（除非 `--skip-build`）并执行：
       1. `l1_benchmark`：`--width 468 --height 466 --round --swapped --strip-rows 16 --frames 670 --verify-pixels`
       2. `l3_meters`：`--width 468 --height 466 --round --swapped --strip-rows 16 --frames 1313 --verify-pixels`
     * 校验退出码 `0`、`pixel_mismatches=0`、`PIXEL_VERIFY: PASS`、`RESULT: PASS`，并在 JSON 报告中记录两项实测摘要（`rendered_frames`、`idle_frames`、`pixel_mismatches`）。
   * 在 `tests/unit/test_check_gates.py` 中补充第 5 项门禁解析与 `--skip-headless` / `--skip-build` 行为单测。

### 1.3 明确非目标（Non-Goals）
* **不修改** `include/`、`src/` 或 `backends/` 任何库本体与后端源码。
* **不修改** `CMakeLists.txt` 或 `CMakePresets.json`。
* **不引入** 依赖宿主时钟性能阈值的脆性断言（所有回归上限仅针对确定性的 `dirty_pixels`、`replayed_pixels`、`present_calls` 与 `pixel_mismatches == 0`）。

---

## 2. 目录与文件清单（精确白名单）

仅允许修改以下 6 个文件（严禁修改或新增白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `tests/unit/test_compositor.cc` | 修改 | 新增圆屏弧形滚动条、厚三环仪表、小尺寸透明贴图旋转 3 组多帧生命周期回归（双字节序 + 16 行双条带 + 圆屏掩码 + 确定性面积上限） |
| `tests/unit/test_kit.cc` | 修改 | 新增 L3 8 项列表滚动 + 模态弹窗多帧双字节序/16 行双条带回归 |
| `examples/platforms/headless/main.cc` | 修改 | 新增 `--swapped` 与 `--strip-rows <N>` 参数、`kPartialStrip` 双条带支持及扩展 JSON 统计字段 |
| `examples/platforms/headless/README.md` | 修改 | 记录 `--swapped` 与 `--strip-rows` 用法及新增 JSON 字段 |
| `tools/check_gates.py` | 修改 | 新增第 5 项门禁 `Headless pixel verification` 与 `--skip-headless` 参数 |
| `tests/unit/test_check_gates.py` | 修改 | 补充 Headless 像素门禁解析与 CLI 参数单测 |

---

## 3. 公开 API、数据结构与核心不变量

本 Spec 不修改任何 C++ 公开库 API。

### 3.1 `examples/platforms/headless/main.cc` CLI 与渲染契约
* 新增参数校验：
  * `--swapped`：无参数布尔开关，启用 `PixelFormat::kRgb565Swapped`；
  * `--strip-rows <N>`：要求 `N` 为整数且 `1 <= N <= options.height`（在解析完所有参数后校验范围，非法值返回退出码 `1` 并打印 Usage）；
* 条带模式初始化：
  * 当 `options.strip_rows > 0` 时，分别创建两块 `caps.width × options.strip_rows`、格式为 `caps.format` 的 `OwnedSurface`，将 `CompositorConfig::mode` 设为 `RenderMode::kPartialStrip`，传入 `primary_surface` 与 `secondary_surface`；
  * 当 `options.round` 且 `options.verify_pixels` 时，参考缓冲 `pixels->surface` 与 `HeadlessBackend` 帧缓冲的圆外初始清零保持一致，确保圆外区域不产生假性像素差异；
* 统计与 JSON：
  * `Summary` 累加每帧 `stats.dirty_pixels` 与 `stats.replayed_pixels`；
  * `WriteJson` 保留既有全部字段，并追加 `format`、`mode`、`strip_rows`、`total_dirty_pixels`、`total_replayed_pixels`。

### 3.2 多帧生命周期单测不变量（`test_compositor.cc`、`test_kit.cc`）
* 所有场景必须覆盖 `PixelFormat::kRgb565` 与 `PixelFormat::kRgb565Swapped`；
* 所有 `kPartialStrip` 场景使用 `16` 行双条带（`strip_height = 16`），与 C152 实机条带配置对齐；
* **逐帧零偏差**：每帧结束后将实际帧缓冲与独立 `RenderToSurface`（使用同一 `DisplayList`、`clear_color` 与 `caps.mask`）逐字节比对 `std::memcmp == 0`；其中 `test_compositor.cc` 使用 `HeadlessBackend::Framebuffer()`，`test_kit.cc` 因 `test_kit` 目标仅链接 `mcui::kit` 且本 Spec 不修改 `CMakeLists.txt`，允许使用局部实现 `IDisplayBackend` 的内存帧缓冲测试后端（真实接收并写入每次 `Present()` 区域并统计提交次数）；
* **静止零提交**：明确包含连续静止帧阶段，断言 `stats.status == RenderStatus::kIdle`、`stats.dirty_pixels == 0`、后端 `PresentCallCount()` 增量为 `0`；
* **确定性面积上限**：对场景 A（滚动条）与场景 B（厚三环），断言剔除首帧后的累计 `dirty_pixels` 与 `replayed_pixels` 严格小于对应的全包围盒重绘上界（例如至少比全包围盒基线低 20% 以上，既稳健不脆又能捕获 Spec 56 类脏区回退）。

### 3.3 `tools/check_gates.py` 第 5 项门禁契约
* 门禁名称：`"Headless pixel verification"`；
* 支持 `--skip-headless` 参数（开启时该门禁状态为 `"SKIP"`）；
* 未开启 `--skip-headless` 时：
  * 构建目录固定在 `build/examples/headless-bench`（`-DMCUI_EXAMPLE_APP=l1_benchmark`）与 `build/examples/headless-meters`（`-DMCUI_EXAMPLE_APP=l3_meters`）；
  * 未开启 `--skip-build` 时执行 `cmake -S examples/platforms/headless -B <dir> -DMCUI_EXAMPLE_APP=<app>` 与 `cmake --build <dir>`；开启 `--skip-build` 时直接校验可执行文件存在并运行；
  * 运行参数统一模拟 C152 实机配置：`--width 468 --height 466 --round --swapped --strip-rows 16 --verify-pixels`（`l1_benchmark` 670 帧，`l3_meters` 1313 帧），并通过 `--json <tmp_json>`（位于 `tempfile.TemporaryDirectory()` 内）解析结构化结果，断言 `status == "PASS"` 且 `pixel_mismatches == 0` 且 `pixel_verify_enabled == True`；
* 默认执行 `PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py` 汇总输出 `5/5 PASS`。

---

## 4. 边界条件与错误处理

* 严格遵守 `AGENTS.md` §3.1 极简不变量注释规则（`tests/`、`tools/` 默认不写废话注释；`examples/` 保持简洁准确）。
* 严格保持 C++20、`-fno-exceptions -fno-rtti`、`-Wall -Wextra` 零警告（含 `examples/platforms/headless` 与 `headless` / `headless-all` 双矩阵）。
* `examples/platforms/headless` 收到非法 `--strip-rows`（如 `0`、负数、大于 `height`、非数字）必须安全返回退出码 `1`，无崩溃或越界。
* `tools/check_gates.py` 临时 JSON 文件必须放在临时目录自动清理，严禁污染工作区或产生 `__pycache__`。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **一键 5 项发版门禁全绿**：
   * `PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py` 退出码 `0`，输出 `5/5 PASS`（涵盖 `headless` 13/13、`headless-all` 17/17、零隐式堆、C++ 栈帧、Python 工具单测、以及 `l1_benchmark` + `l3_meters` 的 `468×466 --round --swapped --strip-rows 16 --verify-pixels` 均 `pixel_mismatches=0`）。
   * `PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py --skip-build --json` 退出码 `0` 且输出合法 JSON，包含 `Headless pixel verification` 的结构化 `PASS` 摘要。
   * `PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py --skip-build --skip-headless` 退出码 `0` 且第 5 项为 `SKIP`。
2. **Headless CLI 边界验证**：
   * 手动验证 `--strip-rows 0` 与 `--strip-rows 9999` 返回非零退出码；验证 `--swapped --strip-rows 16 --save-png /tmp/...` 正常输出 PNG。
3. **白名单与规范自检**：
   * `git diff --name-only` 仅包含 §2 白名单内 6 个文件（允许 Architect 维护的未提交本 Spec `docs/specs/58-lifecycle-swapped-strip-regression.md` 存在，Implementer 不得修改本 Spec），`git diff --check` 通过，零 `__pycache__`/`.pyc` 残留，无违规注释；**不执行 `git commit`**。

---

## 6. 变更日志（Changelog）

* **2026-11-30（Architect 起草并冻结 `Ready`）**：吸收 C152 UserDemo 回归基准经验，冻结 L1/L3 多帧生命周期（双字节序 + 16 行双条带 + 圆屏掩码 + 确定性面积上限）、`headless` 宿主 `--swapped`/`--strip-rows` 扩展，以及 `tools/check_gates.py` 第 5 项 Headless 像素门禁集成方案。
* **2026-11-30（Architect 裁决 `[SPEC_BLOCKER]` 修订 §3.2）**：维持 §1.3 不修改 `CMakeLists.txt` 与 §2 六文件白名单，明确 `test_kit.cc` 允许使用局部实现 `IDisplayBackend` 的内存帧缓冲测试后端（`test_compositor.cc` 保持使用 `HeadlessBackend`），逐帧 `memcmp == 0` 与静止零提交不变量保持不变。
* **2026-11-30（Architect 最终验收 `Accepted` 并归档）**：独立复验 6 文件白名单、`examples/platforms/headless/main.cc` diff、`PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py`（`5/5 PASS`）、`--skip-build --skip-headless`（第 5 项 `SKIP`）与 `--skip-build --json`（`l1_benchmark` 与 `l3_meters` 均为 `468×466 --round --swapped --strip-rows 16 --verify-pixels` 且 `pixel_mismatches=0`）全部通过；归档至 `docs/specs/archive/58-lifecycle-swapped-strip-regression.md`。
