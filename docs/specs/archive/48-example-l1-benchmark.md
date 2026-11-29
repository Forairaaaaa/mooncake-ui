# Spec 48: L1 渲染与合成基准示例（`examples/apps/l1_benchmark` + `ExampleFrameReport` 契约 + 4 平台接入）

* **Spec 编号**：`48-example-l1-benchmark`
* **状态**：`Accepted`
* **所属阶段**：v1.12 — Examples Many-to-Many Architecture (Phase 4: L1 Rendering & Compositing Benchmark)
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. `examples/common/example_app.h`
  5. `examples/apps/l1_hello_world/app.cc`
  6. `examples/platforms/sdl/main.cc`、`examples/platforms/wasm/main.cc`、`examples/platforms/m5stack_stopwatch_c152/main/main.cc`、`examples/platforms/m5stack_tab5_esp32p4/main/main.cc`
  7. 本 Spec（`docs/specs/48-example-l1-benchmark.md`）
* **依赖的已验收 Spec**：Spec 45（`examples/` 骨架 + SDL/WASM）、Spec 46（C152 宿主）、Spec 47（Tab5 ESP32-P4 宿主）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 背景与设计目标
在现有 `examples/apps/ × examples/platforms/` 多对多架构下新增平台无关的纯 L1 渲染与合成基准示例 `examples/apps/l1_benchmark/`，用于跨桌面（SDL2）、浏览器（WASM）与实机（M5Stack StopWatch C152、M5Stack Tab5 ESP32-P4）量化评估 `mcui::render` 的两项核心能力：
1. **光栅化吞吐（Primitives）**：不透明矩形快路径、半透明叠绘混合、SDF 圆角矩形、抗锯齿圆弧与线段、贴图与九宫格缩放、`Alpha8` 遮罩与内置点阵文本。
2. **合成与脏区收益（Compositing & Dirty Rects）**：静止帧零脏区跳过、小面积局部更新、多块离散脏区合并、半透明重叠移动恢复，以及从 `1%` 到 `100%` 的脏区覆盖率阶梯扫描（Coverage Sweep）。

### 本阶段范围
1. **最小向后兼容契约扩展（`examples/common/example_app.h`）**：
   * 新增 POD 结构体 `ExampleFrameReport`（携带当帧 `FrameStats` 与微秒级耗时 `render_us` / `present_us` / `frame_us`）。
   * 在 `IExampleApp` 中新增默认空实现的虚函数 `OnFrameComplete(const ExampleFrameReport& report)`；既有 `l1_hello_world` 零改动兼容。
2. **纯 L1 基准示例（`examples/apps/l1_benchmark/`）**：
   * 仅依赖 `mcui::render` 默认核心（7 个 `MCUI_RENDER_*` 可选扩展全 `OFF` 即可编译运行），零堆分配、零外部资产、单翻译单元 `app.cc` 自包含。
   * 严格按**固定逻辑帧号**驱动全部 15 个合成基准 Case（每个 Case 固定 `4` 预热帧 + `40` 采样帧），确保不同算力设备执行完全一致的绘制负载。
   * 跑完全部 Case 后，一次性通过 `std::printf` 输出结构化汇总报告（含 `p50_us`、`p95_us`、`p99_us`、`max_us`、`render_us`、`present_us`、`dirty_rects`、`dirty_pct`、`replayed_px`、`idle`、`err` 与 `PASS/FAIL` 校验），并在屏幕上停留显示精简汇总结果页；收到指针按下或按键按下后可重跑。
3. **4 个平台宿主最小接入**：
   * 将 `l1_benchmark` 加入 `sdl`、`wasm`、`m5stack_stopwatch_c152`、`m5stack_tab5_esp32p4` 的 `SUPPORTED_APPS` 列表。
   * 4 个宿主的 `main.cc` 在每次 `Compositor::RenderFrameSwap` 返回 `kOk` 或 `kIdle` 后，向 `app.OnFrameComplete(report)` 回传真实的 `FrameStats` 与微秒计时。
4. **文档同步**：
   * 更新 `examples/README.md` 的 `Apps` 表格，加入 `l1_benchmark`。

### 明确非目标（Non-Goals）
* **不修改** 仓库根目录 `CMakeLists.txt`、`CMakePresets.json`、`include/`、`src/`、`backends/`、`tests/`、`docs/`、`AGENTS.md` 或 `skills/`。
* **不做** 展示型“辨识度场景”（如表盘、示波器、媒体面板、仪表盘）或与其他图形库（如 LVGL）的对比代码。
* **不做** Headless 算法微基准（`N=1024` DisplayList 复杂度压测）或逐像素增量/全量比对工具（留待 Spec 49 独立推进）。
* **不开启** 任何 `MCUI_RENDER_*` 可选扩展（Vector / Effects / TTF / Codec）。
* **不修改** `examples/apps/l1_hello_world/` 或 `examples/platforms/wasm/web/index.html`。

---

## 2. 目录与文件清单（精确白名单）

仅允许新增或修改以下 12 个文件（严禁修改或新增白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `examples/common/example_app.h` | 修改 | 新增 `ExampleFrameReport` 与 `IExampleApp::OnFrameComplete` 默认空实现 |
| `examples/apps/l1_benchmark/CMakeLists.txt` | 新增 | 定义 `mcui_example_l1_benchmark` 静态库（仅链接 `mcui::render`） |
| `examples/apps/l1_benchmark/app.cc` | 新增 | 纯 L1 15-Case 确定性基准实现、无堆统计、报告输出与屏幕汇总页 |
| `examples/platforms/sdl/CMakeLists.txt` | 修改 | `MCUI_SDL_SUPPORTED_APPS` 加入 `l1_benchmark` |
| `examples/platforms/sdl/main.cc` | 修改 | 测量 `render_us` / `present_us` / `frame_us` 并在 `kOk`/`kIdle` 后调用 `OnFrameComplete` |
| `examples/platforms/wasm/CMakeLists.txt` | 修改 | `MCUI_WASM_SUPPORTED_APPS` 加入 `l1_benchmark` |
| `examples/platforms/wasm/main.cc` | 修改 | 测量 `frame_us` 并在 `kOk`/`kIdle` 后调用 `OnFrameComplete` |
| `examples/platforms/m5stack_stopwatch_c152/CMakeLists.txt` | 修改 | `MCUI_M5STACK_STOPWATCH_C152_SUPPORTED_APPS` 加入 `l1_benchmark` |
| `examples/platforms/m5stack_stopwatch_c152/main/main.cc` | 修改 | 在 `kOk`/`kIdle` 后回传 `ExampleFrameReport` 给 `app.OnFrameComplete` |
| `examples/platforms/m5stack_tab5_esp32p4/CMakeLists.txt` | 修改 | `MCUI_M5STACK_TAB5_ESP32P4_SUPPORTED_APPS` 加入 `l1_benchmark` |
| `examples/platforms/m5stack_tab5_esp32p4/main/main.cc` | 修改 | 在 `kOk`/`kIdle` 后回传含 `render_us`/`present_us` 的 `ExampleFrameReport` |
| `examples/README.md` | 修改 | 在 `Apps` 表中补充 `l1_benchmark` 条目 |

---

## 3. 公开契约、数据结构与核心不变量

### 3.1 `examples/common/example_app.h`

```cpp
#pragma once

#include <cstdint>

#include "mooncake_ui/core/input.h"
#include "mooncake_ui/render/allocator.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/display_backend.h"

namespace mcui::examples {

struct ExampleHostContext {
  mcui::render::DisplayCaps caps{};
  mcui::render::IAllocator* allocator = nullptr;
};

struct ExampleFrameReport {
  mcui::render::FrameStats stats{};
  uint32_t render_us = 0;
  uint32_t present_us = 0;
  uint32_t frame_us = 0;
};

class IExampleApp {
 public:
  virtual ~IExampleApp() = default;
  virtual const char* Name() const = 0;
  virtual bool Init(const ExampleHostContext& host) = 0;
  virtual void Update(uint32_t dt_ms, uint32_t now_ms) = 0;
  virtual void Render(mcui::render::Canvas& canvas) = 0;
  virtual void OnInput(const mcui::core::InputEvent& event) { (void)event; }
  virtual void OnFrameComplete(const ExampleFrameReport& report) { (void)report; }
  virtual bool NeedsRedraw() const { return true; }
  virtual void Shutdown() {}
};

IExampleApp& GetExampleApp();

}
```

#### 契约不变量
* `ExampleFrameReport` 语义：
  * `frame_us`：从进入本帧 `Canvas` 构建 + `app.Render(canvas)` 到 `Compositor::RenderFrameSwap(list)` 返回的端到端耗时（微秒），不包含宿主限帧休眠（如 `SDL_Delay` 或 `vTaskDelay`）。
  * `present_us`：宿主能独立计量的显示提交耗时（微秒）。当 `stats.status == RenderStatus::kIdle` 时（`Compositor` 跳过 `BeginFrame`/`Present`/`EndFrame`，无显示提交），所有宿主均必须填 `0`（不得读取上一帧残留的后端计时）；仅当 `stats.status == RenderStatus::kOk` 时，`sdl` 读取本帧 `SdlBackend::Present` + `EndFrame` 累计耗时、`tab5` 读取 `backend.present_us()`；`wasm` 与 `c152`（异步条带 DMA 与 CPU 重叠）恒填 `0`。
  * `render_us`：当 `stats.status == RenderStatus::kOk` 且宿主分离计量 `present_us` 时为 `frame_us >= present_us ? frame_us - present_us : 0`，其余情况（包括所有 `kIdle` 帧）等于 `frame_us`。
* 宿主必须在 `Compositor::RenderFrameSwap` 返回 `RenderStatus::kOk` **或** `RenderStatus::kIdle` 时调用 `app.OnFrameComplete(report)`（包括静止帧 0 脏区跳过的情况），严禁仅在 `kOk` 时调用。

### 3.2 `examples/apps/l1_benchmark/`

#### 静态资源与内存红线
* **零堆分配、零大栈数组**：所有状态、采样数组、`FrameArena` 后备缓冲（例如 `2048` 字节）及程序化纹理/遮罩均存放在静态 `BenchmarkApp` 单例成员中（严禁在 `Init`/`Update`/`Render` 栈帧上放置大于 512 B 的局部数组，确保兼容 Tab5 8 KiB / C152 10 KiB 主任务栈）。
* **程序化内建资产（在 `Init` 时按 `caps.format` 生成）**：
  * `32×32` RGB565 贴图（棋盘格 + 边框渐变，当 `caps.format == PixelFormat::kRgb565Swapped` 时按高字节在前写入，匹配 `SurfaceView::FromRgb565(..., caps.format)`，兼容 C152 零转换直刷与 SDL/WASM/Tab5）。
  * `32×32` `Alpha8` 遮罩（径向柔边圆盘渐变，用于 `Canvas::AlphaMask(..., 8, ...)`）。
* **命令数上限**：任意 Case 及汇总页单帧提交至 `DisplayList` 的总 `DrawCmd` 数严格 **`<= 96`**（所有宿主使用 `StaticDisplayList<128>`，含 `BlitNineSlice` 每次最多展开 9 条命令的预算）。
* **文本零截断**：`Render(canvas)` 中调用 `Canvas::Text` 时挂载成员 `FrameArena`（使用前 `arena_.Reset()`，离开 `Render` 前恢复原 `FrameArena*`），保证 `canvas.TruncatedTextCount() == 0` 且 `canvas.IgnoredTransformCount() == 0`。

#### 确定性帧步进与 15 个基准 Case
* **状态机**：`kRunning`（按顺序执行 `0..14` 共 15 个 Case）→ `kSummary`（静态结果页，输出一次完整报告后 `NeedsRedraw()` 返回 `false`）。
* **帧步进规则**：
  * 每个 Case 执行 `kWarmupFrames = 4` 预热帧 + `kSampleFrames = 40` 采样帧（共 `44` 帧，总计 `15 × 44 = 660` 帧）。
  * 帧计数仅在 `OnFrameComplete(report)` 中推进（而非 `Update(dt_ms)`），保证每一帧的提交结果都被准确归入当前 Case 的当前 `case_frame_index`；预热帧不计入统计，采样帧将 `report` 写入当前 Case 的统计结构；若 `OnFrameComplete` 未被外部调用（如独立单测仅调 `Update`/`Render`），不越界不崩溃。
  * **严禁**使用 `dt_ms` 或 `now_ms` 计算任何图元位置、大小或颜色；所有动画位移严格是 `case_frame_index` 的确定性纯函数。
  * 几何尺寸按 `caps.width × caps.height` 自适应缩放并夹紧在屏幕内（同时考虑圆屏安全边距，确保 `320×240`、`468×466`、`1280×720` 均清晰可见且不越界）。
* **15 个 Case 定义（所有 Case 均以 `canvas.Clear(1, kBgColor)` 起手）**：
  1. `P01_SolidRect`：24 个不透明 `FillRect` 网格，每帧按 `case_frame_index` 确定性平移动作（触发真实重绘，测不透明填充快路径）。
  2. `P02_AlphaRect`：16 个较大半透明 `FillRect`（`alpha = 96` 与 `160` 交替）重叠移动，压测 `SrcOver` 混合与 overdraw。
  3. `P03_SdfRoundRect`：16 个 `RoundRect`（一半无边框、一半带 `border_width = 2`，不透明与半透明混合）持续移动，压测 SDF 圆角抗锯齿与快路径。
  4. `P04_ArcLine`：8 个 `Arc` + 12 条斜向 `Line`（`thickness = 2..4`），角度/端点随 `case_frame_index` 变化，压测抗锯齿弧线与线段。
  5. `P05_BlitNineSlice`：12 个 `BlitSurface`（使用 `32×32` 程序化 RGB565 贴图）+ 3 个 `BlitNineSlice`（`insets = {8, 8, 8, 8}`，ID 间隔 `+= 16` 防冲突，总命令数 `<= 1 + 12 + 27 = 40`），随帧位移。
  6. `P06_MaskText`：10 个 `AlphaMask`（`32×32` 8-bit 柔边遮罩，不同着色）+ 12 行内置 5×7 `Canvas::Text`（随帧更新计数文本），验证遮罩与点阵文本吞吐。
  7. `C01_Static`：24 个固定位置/颜色的静态矩形与圆角矩形；采样期间 `NeedsRedraw()` 保持返回 `true`（每帧提交完全一致的 `DisplayList`），验证 `Compositor` 命中 `RenderStatus::kIdle` 与零脏区跳过。
  8. `C02_SmallPatch`：24 个静态背景块 + 1 个面积约占屏幕 `2%–5%` 的移动矩形，验证局部脏区收敛。
  9. `C03_Fragmented`：16 个静态背景块 + 10 个互不重叠的小矩形（约 `12×12` 起按屏缩放）同时小幅移动，压测 `DirtyTracker` 离散脏区合并与 `max_rects` 边界。
  10. `C04_OverlapAlpha`：20 个静态背景块 + 4 个半透明圆角矩形（`alpha = 128`）在背景上交叉移动，压测旧/新区域恢复与半透明 Z-order 重绘。
  11. `C05_Cov01`：Coverage Sweep 档位 1 — 静态背景 + 1 个变化矩形，单帧脏区覆盖率目标约 `1%`（每帧在原位切换颜色，避免双倍位移面积干扰覆盖率标定）。
  12. `C05_Cov10`：Coverage Sweep 档位 2 — 单帧原位变色矩形覆盖率目标约 `10%`。
  13. `C05_Cov25`：Coverage Sweep 档位 3 — 单帧原位变色矩形覆盖率目标约 `25%`。
  14. `C05_Cov50`：Coverage Sweep 档位 4 — 单帧原位变色矩形覆盖率目标约 `50%`。
  15. `C05_Cov100`：Coverage Sweep 档位 5 — 单帧原位变色矩形覆盖率 `100%`（全屏重绘基线）。

#### 统计指标、正确性门禁与报告输出
* **每 Case 统计**（基于 40 个采样帧，原地 `std::sort` `frame_us` 数组）：
  * `p50_us`（`sorted[20]`）、`p95_us`（`sorted[38]`）、`p99_us`（`sorted[39]`，或明确按 `ceil(p * N) - 1`：`p50=sorted[19]`, `p95=sorted[37]`, `p99=sorted[39]`, `max=sorted[39]` — 统一采用 `index = (pct * N - 1) / 100` 且 `max = sorted[N - 1]`）。
  * 平均 `render_us`、`present_us`、`dirty_rects`、`dirty_pct`（`100.0 * mean_dirty_px / (width * height)`）、`replayed_px`。
  * `idle_frames`（`stats.status == RenderStatus::kIdle` 的采样帧数）。
  * `errors`：累计 `stats.status != kOk && stats.status != kIdle`、任意 `Canvas` 绘制返回 `false`、`canvas.TruncatedTextCount() > 0` 或 `canvas.IgnoredTransformCount() > 0` 的帧数。
* **正确性门禁**：
  * 全套件 `errors == 0` 且 `C01_Static` 命中 `idle_frames == kSampleFrames`（或 `mean_dirty_px == 0`）视为 `PASS`，否则输出 `FAIL` 并标注原因。
* **输出时机（严禁采样期刷日志）**：
  * 全部 15 个 Case 结束进入 `kSummary` 时，调用 `std::printf` **一次性**打印带表头的对齐汇总表（含分辨率、像素格式、全部 15 行数据与 `RESULT: PASS|FAIL` 行）。
* **屏幕汇总页与重跑**：
  * `kSummary` 状态下，在屏幕安全区域内用内置 5×7 `Canvas::Text` 绘制标题（`MCUI L1 BENCH PASS/FAIL`）及每条 Case 的精简指标行（如 `P01 p50=xxxus d=xx%`，超出屏幕高度时分两列或展示关键汇总项并确保不溢出 `96` 条命令），渲染 1 帧后将 `needs_redraw_` 置 `false` 停止重绘。
  * 在 `kSummary` 状态下收到 `InputEventType::kPointerDown` 或 `InputEventType::kKeyDown` 时，重置全部统计并重新从 `P01_SolidRect` 开跑。

### 3.3 4 个平台宿主改动规范

* **`examples/platforms/sdl/`**：
  * `CMakeLists.txt`：`set(MCUI_SDL_SUPPORTED_APPS l1_hello_world l1_benchmark)`。
  * `main.cc`：在 `SdlBackend` 中记录单帧 `Present` + `EndFrame` 的微秒耗时 `present_us()`（在 `BeginFrame` 清零）；在 `RunFrames` 中用 `std::chrono::steady_clock` 计时 `Canvas` + `app.Render` + `Compositor::RenderFrameSwap` 得到 `frame_us`，当 `status == kOk || status == kIdle` 且 `backend.ok()` 时构造 `ExampleFrameReport` 调用 `app.OnFrameComplete(report)`（`kOk` 时取 `present_us = backend.present_us()`，`kIdle` 时取 `present_us = 0`、`render_us = frame_us`）。
* **`examples/platforms/wasm/`**：
  * `CMakeLists.txt`：`set(MCUI_WASM_SUPPORTED_APPS l1_hello_world l1_benchmark)`。
  * `main.cc`：在 `WasmHost::Step` 中用 `std::chrono::steady_clock` 计时 `Canvas` + `app_->Render` + `compositor_->RenderFrameSwap` 得到 `frame_us`，当 `stats.status == kOk || stats.status == kIdle` 时调用 `app_->OnFrameComplete({stats, frame_us, 0, frame_us})`（`present_us = 0`）。
* **`examples/platforms/m5stack_stopwatch_c152/`**：
  * `CMakeLists.txt`：`set(MCUI_M5STACK_STOPWATCH_C152_SUPPORTED_APPS l1_hello_world l1_benchmark)`。
  * `main/main.cc`：当 `stats.status == kOk || stats.status == kIdle` 时，用 `esp_timer_get_time() - start_us` 构造 `ExampleFrameReport{stats, elapsed_us, 0, elapsed_us}` 调用 `app.OnFrameComplete(report)`。
* **`examples/platforms/m5stack_tab5_esp32p4/`**：
  * `CMakeLists.txt`：`set(MCUI_M5STACK_TAB5_ESP32P4_SUPPORTED_APPS l1_hello_world l1_benchmark)`。
  * `main/main.cc`：当 `backend.present_ok()` 且 `stats.status == kOk || stats.status == kIdle` 时，用 `elapsed_us` 构造 `ExampleFrameReport` 调用 `app.OnFrameComplete(report)`（`kOk` 时取 `present_us = backend.present_us()` 与 `render_us = frame_us >= present_us ? frame_us - present_us : 0`，`kIdle` 时取 `present_us = 0`、`render_us = frame_us`）。

---

## 4. 边界条件与错误处理

* 所有新增与修改的 C++ 代码必须满足 C++20、`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告。
* `l1_benchmark` 对极小分辨率（如 `64×64`）与大分辨率（`1280×720`）均须做安全夹紧，禁止负宽高、除零或越界访问。
* `C01_Static` 在 `Compositor` 首次切入后，第 1 个预热帧为全量/差异绘制，后续预热帧与全部 40 个采样帧均为完全相同 `DisplayList`，因此 `40` 个采样帧全部应为 `kIdle`（`dirty_pixels == 0`）。
* 严禁在 `examples/apps/l1_benchmark/app.cc` 中引入 `<vector>`、`<string>`、`new`/`malloc` 或第三方依赖。
* 遵守 `AGENTS.md` §3.1 注释规范（`examples/` 允许简洁准确的引导注释，禁止 `TODO`/`FIXME` 或废弃注释代码）。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **核心库零回归**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure` 零警告、全绿灯。
2. **SDL2 平台双 App 构建与完整实跑验收**：
   * `l1_hello_world` 回归构建通过：
     `cmake -S examples/platforms/sdl -B build/examples/sdl-hello -DMCUI_EXAMPLE_APP=l1_hello_world && cmake --build build/examples/sdl-hello --clean-first` 零警告。
   * `l1_benchmark` 零警告构建通过：
     `cmake -S examples/platforms/sdl -B build/examples/sdl-bench -DMCUI_EXAMPLE_APP=l1_benchmark && cmake --build build/examples/sdl-bench --clean-first` 零警告。
   * 若运行环境支持 SDL 视频初始化（或 `SDL_VIDEODRIVER=dummy`），执行：
     `SDL_VIDEODRIVER=dummy ./build/examples/sdl-bench/mcui_example_sdl --frames 670`
     验证退出码为 `0`、标准输出打印全部 15 个 Case 统计行、`C01_Static` 显示 `dirty_pct = 0.0%` 且 `idle = 40`、`C05_Cov01 < C05_Cov10 < C05_Cov25 < C05_Cov50 < C05_Cov100` 覆盖率单调递增，最终输出 `RESULT: PASS`。
3. **WASM 平台原生冒烟（双 App）**：
   * `l1_hello_world`：`cmake -S examples/platforms/wasm -B build/examples/wasm-hello-smoke -DMCUI_EXAMPLE_APP=l1_hello_world && cmake --build build/examples/wasm-hello-smoke --clean-first && ./build/examples/wasm-hello-smoke/mcui_wasm_smoke` 零警告且退出码 `0`。
   * `l1_benchmark`：`cmake -S examples/platforms/wasm -B build/examples/wasm-bench-smoke -DMCUI_EXAMPLE_APP=l1_benchmark && cmake --build build/examples/wasm-bench-smoke --clean-first && ./build/examples/wasm-bench-smoke/mcui_wasm_smoke` 零警告且退出码 `0`。
   * 若 `.tools/emsdk` 已存在，顺带验证 `emcmake` 构建 `l1_benchmark` 零警告；若不存在，在 `[HANDOFF]` 中如实注明（严禁联网下载）。
4. **ESP-IDF 平台编译检查（按本机环境可用性）**：
   * 若本机具备可用 Docker/ESP-IDF 环境，构建 `m5stack_stopwatch_c152` 与 `m5stack_tab5_esp32p4`（`-DMCUI_EXAMPLE_APP=l1_benchmark`）确认零自有源码警告；若无 ESP-IDF/Docker 环境，在 `[HANDOFF]` 中如实注明并确认两份 `CMakeLists.txt` 与 `main.cc` 已静态核对无误。
5. **白名单与 Git 整洁检查**：
   * `git status --short` 确认仅改动 §2 白名单内的 12 个文件（`docs/specs/48-example-l1-benchmark.md` 除外，严禁修改本 Spec），严禁提交 `build/` 或临时文件。

---

## 6. 变更日志（Changelog）

* **2026-11-28**：初稿冻结为 `Ready`。
* **2026-11-28**：裁决 `kIdle` 帧 `present_us` 残留问题（`[SPEC_BLOCKER]` §3.1/§3.3）——明确 `Compositor` 返回 `RenderStatus::kIdle` 时跳过 `BeginFrame`/`Present`/`EndFrame`，所有宿主（含 `sdl` 与 `m5stack_tab5_esp32p4`）均须回传 `present_us = 0`、`render_us = frame_us`，仅 `kOk` 帧读取后端 `present_us()`；12 文件白名单不变。
