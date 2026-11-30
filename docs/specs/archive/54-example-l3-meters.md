# Spec 54: L3 仪表盘与 `NumberFlow` 自动轮播示例（`l3_meters`）

## 1. 元信息

- **Spec 编号**：Spec 54
- **状态**：`Accepted`
- **所属阶段**：Examples — L3 CustomCanvas + NumberFlow Showcase
- **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/L3_DEFAULT_THEME.md`
  4. `examples/common/example_app.h`
  5. `include/mooncake_ui/kit/builder.h`、`include/mooncake_ui/kit/number_flow.h`、`include/mooncake_ui/kit/theme.h`
  6. `include/mooncake_ui/render/canvas.h`
  7. `examples/apps/l1_thinking_orb/CMakeLists.txt`、`examples/apps/l1_thinking_orb/prepare_assets.py`（构建期字体烘焙与全 5 平台接线参考）
- **依赖已验收基线**：Spec 37（`examples/` 解耦架构）、Spec 48（`ExampleFrameReport`）、Spec 49（`headless` 宿主与 `--verify-pixels` 门禁）、Spec 52/53（构建期 `Inter Tight` 字体烘焙与全 5 平台集成模式）。

---

## 2. 范围与非目标（Scope & Non-Goals）

### 2.1 范围（In Scope）

1. **新增 L3 示例 `examples/apps/l3_meters/`**：
   - 结合 `mcui::kit::PageBuilder`（`CustomCanvas` + `NumberFlow`）与 `mcui::core::SpringState` 物理动画，实现 **5 页独立仪表盘自动轮播**，每页按自身图形内容组织文字层次与对齐方式：
     - **纯净极简画布**：统一使用浅色全屏背景（`#F8F8F8`），**不要卡片容器外框、不要左上角标题栏**，整组图形与文字在视口及圆形安全区（`host.caps.mask`）内自适应居中排布。
     - **参考配色**（高饱和清晰语义色 + 浅灰轨道）：
       - 背景 `#F8F8F8`、未激活轨道 `#E8E8E8`、数字主色 `#181818`、辅助小字 `#686868`（或同阶浅灰）
       - 蓝 `#2F74FF`、绿 `#27C459`、紫粉 `#D766E8`、橙 `#FF741F`、黄 `#FFB81C`
     - **5 页仪表与文字层次设计（按序无限循环）**：
       1. **Page 1 — 半圆弧形表（Semi-Circle Arc Gauge）**：上半圆 180° 粗圆弧浅灰底轨，仅绘制一条从左端连续增长的蓝色进度弧（弧长直接对应百分比，随数值平滑动画，剩余部分统一显示浅灰轨道）；弧内下方居中采用粗体大数字 `NumberFlow` 百分比读数 + 下方浅灰小字 `Usage`。
       2. **Page 2 — 径向刻度弧表（Radial Tick Gauge）**：约 240° 上半圆周均匀排布约 24 根径向粗圆角短刻度线，激活段亮绿色 `#27C459`、未激活段浅灰 `#E8E8E8`，随目标值平滑增减点亮刻度数；圆弧中心采用粗体大数字 `NumberFlow` 读数 + 下方浅灰小字 `Score`。
       3. **Page 3 — 三层同心圆环（Concentric Rings）**：外环蓝 `#2F74FF`、中环紫粉 `#D766E8`、内环橙 `#FF741F`，每层配浅灰完整圆环底轨且**每条轨道只绘制一条连续进度弧**（严禁在同一圆环轨道上拆出两段分离的弧），三环各自独立弹簧平滑变化；**本页纯图形居中展示，不放置文字**。
       4. **Page 4 — 竖向胶囊分格条（Segmented Vertical Pill Bar）**：一排等距竖直圆角胶囊条（约 20~22 根），从左到右分为纯蓝色 `#2F74FF` 段、纯紫粉色 `#D766E8` 段与浅灰 `#E8E8E8` 未用段（常态与数据动画下严禁分段渐变或段间混色；允许切页时整页统一向背景色淡出/淡入），各段占比随数据变化平滑增减；带小数 `NumberFlow` 读数（如 `72.4%`，`precision = 1`）位于条形**左上方**并与左端对齐，条形下方两端分别对齐 `0` 和 `100` 浅灰刻度小字。
       5. **Page 5 — 横向多段堆叠条（Stacked Storage Bar）**：一条粗圆角横向分段条，带均匀小间隙，依次为纯色蓝、紫粉、橙、黄、绿、浅灰 6 段（常态与数据动画下严禁分段渐变；允许切页时整页统一向背景色淡出/淡入），各段宽度随数据平滑变化；主数字 `NumberFlow`（如 `175.6K`，`precision = 1`）与小一号的浅灰 `of 200K` 位于同一基线，整组位于条形**左上方**并与条形左端对齐。
     - **自动轮播与数据变化动画**：
       - 每页停留约 `4.2s`（严格基于 `Update(dt_ms, now_ms)` 的 `dt_ms` 确定性推进）；
       - 每页停留期间至少触发 2 个关键帧目标值变化（例如进页初值 → 约 `1.3s` 处切到新目标值 → 约 `2.7s` 处切到下一目标值），同步驱动图形弹簧（`core::SpringState`）与 `NumberFlow` 数字滚轮动画；
       - 切页时带简洁的淡出/淡入或缩放淡入过渡，确保 5 页循环衔接自然，且单帧 `DisplayList` 命令数严格控制在 `<= 96` 条（保留 `headless`/`sdl`/`wasm` 现有 `StaticDisplayList<256>` 与硬件宿主现有 `StaticDisplayList<128>` 不变，并以 `128` 作为兼容性验证容量，无需扩容硬件命令列表）。
   - **构建期动态拉取并烘焙 `Inter Tight` 字体（仓库零资源存储）**：
     - 沿用 `examples/apps/l1_thinking_orb/prepare_assets.py` 模式，提供 `examples/apps/l3_meters/prepare_assets.py`：构建期从 Google Fonts（SIL OFL 1.1）拉取 `Inter Tight` Medium TTF 至 `${CMAKE_CURRENT_BINARY_DIR}/downloads/`，调用 `tools/asset_baker/bake_font.py`（`--format ttf --bpp 4 --charset 32-126`）烘焙适合 `NumberFlow` 的两档数字字号（如 `28px` 常规/大屏与 `18px` 紧凑屏）到 `${CMAKE_CURRENT_BINARY_DIR}/generated/l3_meters_assets.h`（内附 OFL 协议注释）。
     - 提供 `option(MCUI_EXAMPLE_FETCH_ASSETS ... ON)`，自动探测 `python3 + PIL` 或回退 `uv run --with pillow`；离线/无 Pillow 或 `MCUI_EXAMPLE_FETCH_ASSETS=OFF` 时优雅生成 fallback 头文件（字体返回 `nullptr`），App 自动回退至内置 5×7 字体，不中断构建。
     - **源码树严禁存放任何 `.ttf` 或生成的 `.h` 文件**。
2. **接入全部 5 个平台宿主**：
   - `examples/platforms/headless/`（`CMakeLists.txt`、`README.md`）
   - `examples/platforms/sdl/`（`CMakeLists.txt`、`README.md`）
   - `examples/platforms/wasm/`（`CMakeLists.txt`、`README.md`）
   - `examples/platforms/m5stack_stopwatch_c152/`（`CMakeLists.txt`、`main/CMakeLists.txt`、`README.md`）
   - `examples/platforms/m5stack_tab5_esp32p4/`（`CMakeLists.txt`、`main/CMakeLists.txt`、`README.md`）
   - 全部 5 个平台默认 `MCUI_EXAMPLE_APP` 保持 `l1_benchmark` 不变。
3. **更新 `examples/README.md`**：
   - Apps 表格新增 `l3_meters` 行（简洁克制，风格与现有条目一致），并在下方字体说明段一并涵盖 `l3_meters`。

### 2.2 非目标（Non-Goals）

- **不修改核心库与烘焙工具**：禁止修改 `include/`、`src/`、`backends/`、`tests/`、根 `CMakeLists.txt`、`tools/asset_baker/`。
- **不开启可选 L1 扩展**：7 个 `MCUI_RENDER_*` 扩展保持默认 `OFF`。
- **不绘制卡片外框或左上角页面标题**：仅保留 §2.1 规定的各页主读数与辅助标签/刻度/容量单位。
- **不引入输入交互**：纯自动轮播展示，无需触摸或按键驱动。
- **不修改 `l1_benchmark`、`l1_confetti`、`l1_thinking_orb`、`l3_settings` 行为**。

---

## 3. 目录与文件清单

### 3.1 新增文件

- `examples/apps/l3_meters/CMakeLists.txt` — 定义 `mcui_example_l3_meters` 静态库（桌面/WASM 链接 `mcui::kit`，`ESP_PLATFORM` 链接 `${mcui_component}`；触发构建期字体烘焙脚本，私有包含 `${CMAKE_CURRENT_BINARY_DIR}/generated`）。
- `examples/apps/l3_meters/prepare_assets.py` — 构建期下载并烘焙 `Inter Tight` Medium 字体到构建目录（支持 `python3` / `uv run --with pillow` / 离线 `--fallback`，幂等缓存）。
- `examples/apps/l3_meters/app.cc` — `l3_meters` 主实现（实现 `IExampleApp`，导出 `GetExampleApp()`，`Name()` 返回 `"l3_meters"`）。如需拆分 5 页绘图逻辑，可在同目录拆分内部 `.h`/`.cc`。

### 3.2 修改文件

- `examples/README.md`
- `examples/platforms/headless/CMakeLists.txt`、`examples/platforms/headless/README.md`
- `examples/platforms/sdl/CMakeLists.txt`、`examples/platforms/sdl/README.md`
- `examples/platforms/wasm/CMakeLists.txt`、`examples/platforms/wasm/README.md`
- `examples/platforms/m5stack_stopwatch_c152/CMakeLists.txt`、`examples/platforms/m5stack_stopwatch_c152/main/CMakeLists.txt`、`examples/platforms/m5stack_stopwatch_c152/README.md`
- `examples/platforms/m5stack_tab5_esp32p4/CMakeLists.txt`、`examples/platforms/m5stack_tab5_esp32p4/main/CMakeLists.txt`、`examples/platforms/m5stack_tab5_esp32p4/README.md`

---

## 4. 公开 API、数据结构与核心不变量

### 4.1 示例应用契约与内存不变量

- 严格实现 `mcui::examples::IExampleApp`，通过 `GetExampleApp()` 暴露单个静态（BSS）应用实例（符合 `AGENTS.md` §4 示例入口例外），`Name()` 返回 `"l3_meters"`。
- 严禁大栈数组、严禁热路径隐式堆分配：
  - `kit::NumberFlowState` 直接作为应用成员变量持有并显式传入 `NumberFlowProps::state`（不依赖 `KitStateStore` 默认堆分配）；
  - `render::FrameArena`（小定容成员缓冲，例如 `2048B` 双缓冲）作为应用成员管理，确保 `NumberFlow` 与文本绘制零悬垂指针、零截断；
  - 图形各维度状态采用 `core::SpringState` 成员平滑插值，在 `Update(dt_ms, now_ms)` 中确定性步进，同时向 `PageContext::dt_ms` 传递本帧 `dt_ms` 以驱动 `NumberFlow` 内部数字滚轮动画。
- 单帧 `DisplayList` 命令数在全部 5 页下均须严格满足 `<= 96` 且 `Diagnostics().dropped_cmds == 0`；保留各宿主现有 `DisplayList` 容量（桌面/WASM 为 `256`、硬件宿主为 `128`）不变，并额外通过独立的 `StaticDisplayList<128>` 容量验证确认兼容性与零命令丢弃。

### 4.2 自适应布局与圆屏安全区不变量

- 全部几何尺寸（圆弧半径、线宽、刻度长度、胶囊宽高、堆叠条宽高与间距）均基于当前 `viewport` 与 `host.caps.mask`（若非空）动态计算：
  - 在方屏（`320×240`）、圆屏（`468×466 --round` / C152）、竖屏大屏（`720×1280` / Tab5）下，每页图形与 `NumberFlow` 整体居中、无裁切、无重叠；
  - 极小视口（如 `64×64`）不得在 `Init()` 拒绝：按比例缩小图形与间距，若极端放不下 `NumberFlow` 文本，则省略数字仅居中绘制自适应仪表，不得出现负宽高或越界绘制。
- 切换页面时重置或 `SnapTo` 新页初值并触发平滑过渡，保证 5 页无限循环无跳变、无残影、无长时间运行浮点溢出。

### 4.3 构建期字体资源契约

- CMake 选项 `MCUI_EXAMPLE_FETCH_ASSETS`（默认 `ON`），Python 探测顺序：`python3`（含 PIL）→ `uv run --with pillow` → `--fallback`。
- 生成头文件 `${CMAKE_CURRENT_BINARY_DIR}/generated/l3_meters_assets.h` 暴露：
  - `namespace mcui::examples::l3_meters::assets`
  - `inline constexpr bool kHasBakedFont`
  - 主数字字体与辅助小字字体访问器（如 `ValueFontLarge()`、`ValueFontCompact()` 及可选 `CaptionFont()` / `SubLabelFont()`，允许按需拉取 `Inter Tight` SemiBold/Bold/Medium + Regular TTF 烘焙 4-bit 字体，未烘焙时均返回 `nullptr`）。
- 增量构建幂等不重复下载；源码树零下载/生成文件。

### 4.4 编码与编译红线

- C++20，`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告。
- 桌面/WASM 仅链接 `mcui::kit`，ESP-IDF 链接 `${mcui_component}`。

---

## 5. 边界条件与错误处理

- **极小视口（如 `64×64`）**：`Init()` 返回 `true`，图形按安全区缩小，必要时隐藏 `NumberFlow` 文本，不得崩溃或丢弃命令。
- **离线 / 无 Pillow 降级**：字体指针为 `nullptr` 时自动回退到内置 5×7 字体（`title_scale = 2` 或按视口自适应 `1/2`），正确居中且不越界。
- **确定性时间推进**：全动画仅依赖 `Update(dt_ms, now_ms)` 的 `dt_ms` 累计与模运算，无挂钟依赖，确保 `headless --verify-pixels` 100% 确定性。

---

## 6. 可执行验收标准（Acceptance Criteria）

交付前必须全部实测通过，并在 `[HANDOFF]` 中如实报告命令与关键输出：

1. **核心库回归零破坏**：
   ```bash
   cmake --preset headless && cmake --build --preset headless && ctest --preset headless --output-on-failure
   ```
   13/13 通过，核心库零改动。

2. **Headless 5 页像素门禁与截图验证**：
   - 使用 `-DMCUI_EXAMPLE_APP=l3_meters` 零警告构建 `examples/platforms/headless`，确认成功烘焙 `Inter Tight` 字体（非 fallback）。
   - 方屏（`320×240`）、圆屏（`468×466 --round`）、竖屏（`720×1280`）与极小屏（`64×64`）均通过 `--verify-pixels`（`pixel_mismatches=0 | PIXEL_VERIFY: PASS | RESULT: PASS`），并覆盖 5 个页面及数据滚动过渡帧，导出 5 页汇总截图及圆屏截图以供视觉核验：
     - 每页均无卡片外框、无左上角 title；
     - 5 种仪表形态与配色还原参考图；
     - `NumberFlow` 数字与图形数据动画同步变化，无裁切、无重叠、无命令丢弃。
   - 离线降级验证：`-DMCUI_EXAMPLE_APP=l3_meters -DMCUI_EXAMPLE_FETCH_ASSETS=OFF` 零警告编过并通过 `--verify-pixels`。

3. **SDL 与 WASM 宿主验证**：
   - `examples/platforms/sdl` 以 `-DMCUI_EXAMPLE_APP=l3_meters` 零警告构建通过。
   - `examples/platforms/wasm` 以 `-DMCUI_EXAMPLE_APP=l3_meters` 零警告构建并运行 `mcui_wasm_smoke`，输出 `WASM smoke passed`。

4. **硬件宿主配置检查**：
   - 核对 `m5stack_stopwatch_c152` 和 `m5stack_tab5_esp32p4` 的 `CMakeLists.txt`、`main/CMakeLists.txt`、`README.md` 均正确注册 `l3_meters`（默认维持 `l1_benchmark`，且 `l3_meters` 不启用触控宏、沿用默认 `StaticDisplayList<128>`）。

5. **仓库纯净与红线检查**：
   - `git diff --check` 通过；
   - `git status --short --untracked-files=all` 确认源码树零下载/生成资源文件；
   - `include/`、`src/`、`backends/`、`tests/`、根 `CMakeLists.txt`、`tools/asset_baker/` 零改动；7 个 `MCUI_RENDER_*` 默认值保持 `OFF`。

---

## 7. 变更日志（Changelog）

- **2026-11-30**：初版起草并冻结为 `Ready`。
- **2026-11-30**：裁决 `[SPEC_BLOCKER]`，采纳方案 1，明确保留 `headless`/`sdl`/`wasm` 现有 `StaticDisplayList<256>` 与硬件宿主现有 `StaticDisplayList<128>` 不变，将 `128` 定义为兼容性验收容量并要求在交付自检中独立验证 `StaticDisplayList<128>` 下单帧命令数 `<= 96` 且 `dropped_cmds == 0`。
- **2026-11-30**：裁决 `[SPEC_BLOCKER]`，采纳方案 1，撤销 Page 1 右侧尾弧要求，改为单条从左端连续增长的蓝色进度弧（剩余部分统一为浅灰底轨）。
- **2026-11-30**：修订 §2.1 Page 3–5：Page 3 外环撤销独立副弧（每层圆环轨道仅保留单条连续进度弧）；Page 4 与 Page 5 明确纯色分段、严禁渐变或过渡混色。
- **2026-11-30**：修订 §2.1、§2.2、§4.3：升级 5 页差异化文字层次与排版（Page 1/2 粗体大数字 + 浅灰小字 `Usage`/`Score`；Page 3 纯图形无文字；Page 4 左上方 `72.4%` + 底端两端对齐 `0`/`100`；Page 5 左上方 `175.6K` + 同基线小号 `of 200K`），并放开 `prepare_assets.py` 按需烘焙粗体主数字与小号辅助字体。
- **2026-11-30**：裁决 `[SPEC_BLOCKER]`，采纳方案 1，明确 Page 4/5 的纯色约束仅针对仪表常态与数据动画，允许切页过渡时整页统一向背景色淡出/淡入（`Fade(color)`）。
