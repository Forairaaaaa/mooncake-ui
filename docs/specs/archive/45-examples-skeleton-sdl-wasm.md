# Spec 45: 多对多示例架构骨架（`examples/` 解耦契约 + `l1_hello_world` + `sdl` / `wasm` 宿主）

* **Spec 编号**：`45-examples-skeleton-sdl-wasm`
* **状态**：`Accepted`
* **所属阶段**：v1.12 — Examples Many-to-Many Architecture (Phase 1: Skeleton & Host Simulators)
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. `backends/wasm/wasm_backend.h`
  5. `backends/wasm/web/mcui-screen.js`
  6. 本 Spec（`docs/specs/45-examples-skeleton-sdl-wasm.md`）
* **依赖的已验收 Spec**：L1/L2/L3 现有基线（`mcui::render`、`mcui_wasm`）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 背景与设计目标
建立 `examples/` 的多对多（`apps/` × `platforms/`）解耦骨架：
* **`examples/apps/`（应用参考）**：只写平台无关的 UI 示例逻辑，不感知底层显示后端、构建生态或板卡驱动，也不必被迫适配所有屏幕形态。
* **`examples/platforms/`（对接参考）**：每个平台/实机宿主作为**独立可构建工程**，由自身配置声明所支持的 App 列表（`SUPPORTED_APPS`）与默认运行参数（分辨率、像素格式、显示后端、输入适配），通过单点配置（如 `-DMCUI_EXAMPLE_APP=<name>`）选编对应 App。
* 新增 App 时不改动任何 Platform 源码；新增 Platform 时不改动任何 App 源码。

### 本阶段范围（Phase 1）
1. **极薄握手契约（`examples/common/example_app.h`）**：
   * 定义 `ExampleHostContext`、`IExampleApp` 与静态工厂声明 `GetExampleApp()`，仅依赖 `mcui::render` 头文件与纯头文件 POD `mcui::core::InputEvent`（不强制链接 `mcui::core`）。
2. **首个轻量纯 L1 示例（`examples/apps/l1_hello_world/`）**：
   * 仅依赖 `mcui::render`（无需开启任何 `MCUI_RENDER_*` 可选扩展），零堆分配、无浮点重活，适合低算力 MCU。
   * 经典 2D 渲染引擎风格：固定小槽位池 + 确定性 `xorshift32` PRNG，**纯自动持续随机绘制**彩色基础图元（`FillRect`、`RoundRect`、正方形 `RoundRect` 半径 `side / 2` 绘制的实心圆、`Line`）并在角落显示内置 5×7 字体的 `"MCUI L1"` 文本，**不依赖也不处理任何输入**。
3. **SDL2 桌面平台宿主（`examples/platforms/sdl/`）**：
   * 独立 CMake 工程，通过 `add_subdirectory(../../.. mooncake-ui EXCLUDE_FROM_ALL)` 引入主库；声明 `MCUI_SDL_SUPPORTED_APPS` 并按 `-DMCUI_EXAMPLE_APP=` 选编。
   * 实现轻量 `SdlBackend : mcui::render::IDisplayBackend`（`kRgb565`、`RenderMode::kDirectBuffer`，仅在 `Present(area, src)` 更新脏区纹理），将鼠标/键盘输入归一化为 `mcui::core::InputEvent` 传给 `IExampleApp`。
4. **WASM 浏览器平台宿主（`examples/platforms/wasm/`）**：
   * 独立 CMake 工程，声明 `MCUI_WASM_SUPPORTED_APPS` 并按 `-DMCUI_EXAMPLE_APP=` 选编；复用 `backends/wasm/wasm_backend.h` 与 `backends/wasm/web/mcui-screen.js`。
   * `web/index.html` 保持**绝对简洁**：仅居中展示 `<mcui-screen>` 画布、驱动 `requestAnimationFrame` 步进与指针事件转发，不加任何多余控件、面板或装饰外壳。
   * 当非 Emscripten 原生配置构建 `examples/platforms/wasm` 时，提供内置原生冒烟可执行目标（运行初始化与若干帧 `mcui_step` 校验），确保未安装 `.tools/emsdk` 时仍可实测编译与逻辑闭环。
5. **示例总览文档（`examples/README.md`）**：
   * 简明说明目录职责、如何编译运行 `sdl` / `wasm`，以及新增 App 或 Platform 的最小步骤。

### 明确非目标（Non-Goals）
* **不修改** 仓库根目录 `CMakeLists.txt`、`CMakePresets.json`、`include/`、`src/`、`backends/`、`tests/`、`docs/`、`AGENTS.md` 或 `skills/`。
* **不实现** 实机平台（`esp_idf_*`、`pio_*`）或 L2/L3 复杂示例（留待 Spec 46+ 独立推进）。
* **不在** `examples/platforms/wasm/web/index.html` 引入 `mcui-devtools.js`、伪造设备边框、滑条/按钮面板或外部 CDN 依赖。
* **不在** `examples/common/` 引入状态机、路由框架或隐式堆分配。

---

## 2. 目录与文件清单（精确白名单）

仅允许新增以下文件（严禁修改或新增白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `examples/README.md` | 新增 | 多对多示例架构说明与 `sdl`/`wasm` 构建运行命令 |
| `examples/common/example_app.h` | 新增 | `ExampleHostContext`、`IExampleApp` 与 `GetExampleApp()` 契约 |
| `examples/apps/l1_hello_world/CMakeLists.txt` | 新增 | 定义 `mcui_example_l1_hello_world` 静态库目标（仅链接 `mcui::render`） |
| `examples/apps/l1_hello_world/app.cc` | 新增 | 轻量纯 L1 随机绘制循环实现 |
| `examples/platforms/sdl/CMakeLists.txt` | 新增 | 独立 SDL2 宿主工程（声明 `MCUI_SDL_SUPPORTED_APPS` 并按 `MCUI_EXAMPLE_APP` 选编） |
| `examples/platforms/sdl/main.cc` | 新增 | `SdlBackend` + `Compositor` + 输入归一化 + 主循环 |
| `examples/platforms/wasm/CMakeLists.txt` | 新增 | 独立 WASM 宿主工程（声明 `MCUI_WASM_SUPPORTED_APPS`；支持 Emscripten 构建与原生冒烟构建） |
| `examples/platforms/wasm/main.cc` | 新增 | `WasmBackend` + `Compositor` + C 导出接口（`mcui_init`/`mcui_step`/`mcui_rgba_ptr` 等） |
| `examples/platforms/wasm/web/index.html` | 新增 | 极简页面：仅挂载 `<mcui-screen>` 并驱动帧刷新与指针事件 |

---

## 3. 公开契约、数据结构与核心不变量

### 3.1 `examples/common/example_app.h`

```cpp
#pragma once

#include <cstdint>

#include "mooncake_ui/core/input.h"
#include "mooncake_ui/render/allocator.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/display_backend.h"

namespace mcui::examples {

struct ExampleHostContext {
  mcui::render::DisplayCaps caps{};
  mcui::render::IAllocator* allocator = nullptr;
};

class IExampleApp {
 public:
  virtual ~IExampleApp() = default;
  virtual const char* Name() const = 0;
  virtual bool Init(const ExampleHostContext& host) = 0;
  virtual void Update(uint32_t dt_ms, uint32_t now_ms) = 0;
  virtual void Render(mcui::render::Canvas& canvas) = 0;
  virtual void OnInput(const mcui::core::InputEvent& event) { (void)event; }
  virtual bool NeedsRedraw() const { return true; }
  virtual void Shutdown() {}
};

IExampleApp& GetExampleApp();

}
```

#### 契约不变量
* `example_app.h` 不得引入任何平台/OS 头文件（如 `<SDL.h>`、`<emscripten.h>`、FreeRTOS 等），也不得强制链接 `mcui::core` 或 `mcui::kit` 的 `.a` 目标。
* `GetExampleApp()` 返回单个静态实例引用，零堆分配，兼容 `-fno-exceptions -fno-rtti`。
* `Init(host)` 在 `host.caps.width <= 0 || host.caps.height <= 0` 时返回 `false`；宿主在 `Init` 失败时不得继续调用 `Update` / `Render`。

### 3.2 `examples/apps/l1_hello_world/`

* **`CMakeLists.txt`**：
  * 定义静态库目标 `mcui_example_l1_hello_world`（包含 `app.cc`），`PUBLIC` 包含 `${CMAKE_CURRENT_LIST_DIR}/../..`（使 `#include "common/example_app.h"` 可用）并 `PUBLIC` 链接 `mcui::render`。
  * 启用 C++20、`-Wall -Wextra -fno-exceptions -fno-rtti`。
* **`app.cc`**：
  * 纯整数/轻量几何运算，零堆分配，零 `std::rand`（使用内部确定性 `xorshift32`），零 `MCUI_RENDER_*` 扩展依赖。
  * 固定 `16` 个图元槽位（覆盖矩形 `Canvas::FillRect`、圆角矩形 `Canvas::RoundRect`、实心圆 `Canvas::RoundRect` 配合正方形外接框且 `radius = side / 2`、线段 `Canvas::Line` 四类外观），使用稳定 `DrawId`（背景 `1`、图元 `10..25`、文本 `100`）。
  * `Update(dt_ms, now_ms)`：按累计时间步进（例如每 `40 ms` 或按 `dt_ms` 更新若干槽位位置/边界反弹，并定期随机重生成一个槽位的形状、位置、尺寸与调色板颜色），仅在画面状态实际变化时让 `NeedsRedraw()` 返回 `true`。
  * **不覆写 `OnInput()`**（沿用基类空实现，完全不依赖任何触摸/按键/旋钮输入；平台侧的输入转发仍保留在 `sdl`/`wasm` 宿主中供后续交互型示例复用）。
  * `Render(canvas)`：先填充深色背景，再绘制 16 个图元（全部裁剪/约束在 `caps.width × caps.height` 内），最后在左上角绘制内置 5×7 字体的 `"MCUI L1"`。总命令数固定 `<= 20`，极低内存/算力开销。

### 3.3 `examples/platforms/sdl/`

* **`CMakeLists.txt`**：
  * 独立 `project(mcui_example_sdl LANGUAGES CXX)`，C++20、`-Wall -Wextra -fno-exceptions -fno-rtti`。
  * 声明支持列表 `set(MCUI_SDL_SUPPORTED_APPS l1_hello_world)` 与缓存变量 `MCUI_EXAMPLE_APP`（默认 `l1_hello_world`）；若请求值不在支持列表中，`message(FATAL_ERROR ...)` 清晰报错并列出支持的 App。
  * 禁用 `MCUI_BUILD_HEADLESS`、`MCUI_BUILD_WASM`、`BUILD_TESTING` 后通过 `add_subdirectory(../../.. mooncake-ui EXCLUDE_FROM_ALL)` 引入主库，并通过 `add_subdirectory(../../apps/${MCUI_EXAMPLE_APP} example_app)` 引入选中的 App，链接 `mcui_example_${MCUI_EXAMPLE_APP}`。
  * 通过 `find_package(SDL2 CONFIG QUIET)`（若未找到则回退 `find_package(SDL2 REQUIRED)`）链接 `SDL2::SDL2`（或 `${SDL2_LIBRARIES}`），兼容 macOS Homebrew 与 Linux。
* **`main.cc`**：
  * 默认逻辑分辨率 `320×240`（支持简单命令行参数 `--width W --height H` 可选覆盖，且夹紧在 `[64, 1920]`；并支持 `--frames N` 在运行 N 帧后自动正常退出，便于无人工干预冒烟验证，默认 `0` 表示持续运行至关闭窗口/按 `Esc`）。
  * 实现轻量 `SdlBackend : mcui::render::IDisplayBackend`（`kRgb565`、`RenderMode::kDirectBuffer`，`Present(area, src)` 仅向 `SDL_Texture` 上传 `area` 脏区矩形）。
  * 分配固定容量 `StaticDisplayList<128>`（主列表 + 历史列表），使用 `Compositor::RenderFrameSwap`，当 `!app.NeedsRedraw()` 且无新输入时跳过渲染。
  * 将鼠标左键按下/移动/松开与键盘方向键/Enter/Space 归一化为 `mcui::core::InputEvent` 传给 `app.OnInput(...)`。

### 3.4 `examples/platforms/wasm/`

* **`CMakeLists.txt`**：
  * 独立 `project(mcui_example_wasm LANGUAGES CXX)`，C++20、`-Wall -Wextra -fno-exceptions -fno-rtti`。
  * 声明支持列表 `set(MCUI_WASM_SUPPORTED_APPS l1_hello_world)` 与 `MCUI_EXAMPLE_APP`（默认 `l1_hello_world`）；不在列表内时 `FATAL_ERROR`。
  * 强制 `MCUI_BUILD_WASM=ON`、`MCUI_BUILD_HEADLESS=OFF`、`BUILD_TESTING=OFF` 后引入主库与选中的 `apps/${MCUI_EXAMPLE_APP}`，链接 `mcui_wasm` 与 `mcui_example_${MCUI_EXAMPLE_APP}`。
  * **Emscripten 分支（`if(EMSCRIPTEN)`）**：输出 `mcui_example.js` + `mcui_example.wasm`，导出 C 函数列表（`_mcui_init`、`_mcui_step`、`_mcui_rgba_ptr`、`_mcui_rgba_len`、`_mcui_dirty_count`、`_mcui_dirty_rect`、`_mcui_pointer`、`_mcui_key`），并将 `web/index.html` 与 `../../../backends/wasm/web/mcui-screen.js` 复制到构建输出目录。
  * **原生冒烟分支（`else()`）**：将同一份 `main.cc`（带原生 `main()` 入口）编为 `mcui_wasm_smoke`，调用 `mcui_init(320, 240)`、连续执行 `10` 帧 `mcui_step(16)` 并断言 `mcui_rgba_ptr() != nullptr`、`mcui_rgba_len() == 320 * 240 * 4` 后返回 `0`。
* **`main.cc`**：
  * 使用 `mcui::backend::WasmBackend`、`SoftwareRasterizer`、`StaticDisplayList<128>` 与 `Compositor::RenderFrameSwap` 驱动 `GetExampleApp()`。
  * `extern "C"` 导出接口（Emscripten 下带 `EMSCRIPTEN_KEEPALIVE`）：
    * `int mcui_init(int width, int height)`
    * `int mcui_step(uint32_t dt_ms)`（返回本帧是否渲染了有效变更）
    * `const uint8_t* mcui_rgba_ptr()`、`uint32_t mcui_rgba_len()`
    * `uint32_t mcui_dirty_count()`、`int mcui_dirty_rect(uint32_t index, int32_t* out_xywh)`（供 JS 直接读取脏区数组）
    * `void mcui_pointer(int type, int x, int y)`（`0=down, 1=move, 2=up`）
    * `void mcui_key(int key_code, int pressed)`
* **`web/index.html`**：
  * **绝对简洁**：无外部资源、无侧边栏/开发者工具/边框装饰。
  * 页面仅包含深色背景样式与居中的 `<mcui-screen id="screen" width="320" height="240"></mcui-screen>`。
  * 内联最小 JS：加载 `./mcui-screen.js` 与 `./mcui_example.js`，初始化 `_mcui_init(320, 240)`，在 `requestAnimationFrame` 中调用 `_mcui_step(dt)`，在同一段 WASM 线性内存上构造零拷贝 `new Uint8ClampedArray(Module.HEAPU8.buffer, ptr, len)` 视图（兼容 `ImageData` / `mcui-screen.js` 契约）连同脏区列表传给 `screen.updateFrame(...)`，同时监听 `mcui-pointer` 转发到 `_mcui_pointer`。

---

## 4. 边界条件与错误处理

* 全项目所有新增 C++ 代码必须满足 C++20、`-Wall -Wextra -fno-exceptions -fno-rtti` 零警告。
* `examples/` 目录允许按 `AGENTS.md` §3.1 编写简洁、准确的引导注释，但严禁保留 `TODO`/`FIXME` 或注释掉的废弃代码。
* `l1_hello_world` 不得依赖 `mcui::core` 链接库或任何可选 L1 扩展，确保最小依赖体积。
* Platform 收到未在 `SUPPORTED_APPS` 列表中的 `MCUI_EXAMPLE_APP` 时，CMake 配置阶段必须报错终止。
* 仓库根目录 `build/` 外的临时构建目录（如 `build/examples/sdl`、`build/examples/wasm-smoke`）严禁提交入库（`.gitignore` 已忽略 `build/`）。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **核心库回归不破坏**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure` 零警告、13/13 全部通过。
2. **SDL 平台实测构建与配置校验**：
   * `cmake -S examples/platforms/sdl -B build/examples/sdl -DMCUI_EXAMPLE_APP=l1_hello_world && cmake --build build/examples/sdl --clean-first` 零警告编译通过，产出可执行文件。
   * 验证非法 App 拦截：`cmake -S examples/platforms/sdl -B build/examples/sdl-invalid -DMCUI_EXAMPLE_APP=nonexistent` 返回非零退出码并输出清晰的不支持提示。
3. **WASM 平台实测构建与冒烟校验**：
   * 原生冒烟：`cmake -S examples/platforms/wasm -B build/examples/wasm-smoke -DMCUI_EXAMPLE_APP=l1_hello_world && cmake --build build/examples/wasm-smoke --clean-first && ./build/examples/wasm-smoke/mcui_wasm_smoke` 零警告编译通过且运行退出码为 `0`。
   * 若本机已安装 `.tools/emsdk` 或 `emcc`，补充验证 Emscripten 构建产出 `mcui_example.js`、`mcui_example.wasm`、`index.html`、`mcui-screen.js`；若未安装，在 `[HANDOFF]` 的 `Notes` 中如实注明（严禁私自联网安装 emsdk）。
4. **红线与白名单自检**：
   * 本轮新增/修改的文件严格落在 §2 白名单 9 个文件内（工作区中由 Architect 预先创建的 `docs/specs/45-examples-skeleton-sdl-wasm.md` 保持原样不触碰，不计入白名单违例）。
   * `examples/platforms/wasm/web/index.html` 保持绝对简洁，无多余 UI 控件/装饰。

---

## 6. 变更日志（Changelog）

* **2026-11-28**：初稿冻结为 `Ready`。
* **2026-11-28**：裁决 `[SPEC_BLOCKER]`（§3.4 `web/index.html`）：明确采用零拷贝 `new Uint8ClampedArray(Module.HEAPU8.buffer, ptr, len)` 视图传给 `screen.updateFrame(...)`，满足 `ImageData` 类型契约且保持 9 文件白名单不变。
* **2026-11-28**：裁决 `[SPEC_BLOCKER]`（§1、§3.2）：`mcui::render::Canvas` 无独立 `Circle` 接口，明确实心圆槽位使用 `Canvas::RoundRect`（正方形外接框 + `radius = side / 2`），保持 9 文件白名单与每槽单命令不变。
