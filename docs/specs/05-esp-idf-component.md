# Spec 05: ESP-IDF 组件化与 M5Unified 通用真机实测示例

* **Spec 编号**：`05-esp-idf-component`
* **状态**：`Accepted`
* **目标阶段**：Phase 5（硬件组件化与真机实测）
* **依赖的已验收 Spec**：`01-l1-render-core`（`Accepted`）、`02-gfx-and-wasm`（`Accepted`）、`03-l2-core`（`Accepted`）、`04-l3-kit`（`Accepted`）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/specs/02-gfx-and-wasm.md`
* **编码约束提醒**：Google C++20（`-fno-exceptions -fno-rtti`）、**非 `examples/` 严禁写任何注释**、组件本身严禁引入板级硬编码或 M5GFX/ESP-IDF 强耦合依赖、严禁引入 GPL 依赖。

## 1. 范围与非目标

### 本阶段必须交付
1. **顶层 ESP-IDF 组件化改造**：
   * 新增仓库根目录 `idf_component.yml`（MIT License，声明 `idf >= 5.2.0`，**不声明 `m5unified`/`m5gfx` 硬依赖**，保持组件对任意 ESP32 工程通用）。
   * 新增仓库根目录 `Kconfig`，提供两项裁剪开关（默认均开启）：
     * `CONFIG_MCUI_ENABLE_CORE`（默认 `y`，启用 L2 `mcui::core`）
     * `CONFIG_MCUI_ENABLE_KIT`（默认 `y`，依赖 `CONFIG_MCUI_ENABLE_CORE`，启用 L3 `mcui::kit`）
   * 更新顶层 `CMakeLists.txt`：在文件顶部增加 `if(ESP_PLATFORM)` 分支，调用 `idf_component_register` 注册组件源文件与头文件目录（`include` 与 `backends/m5gfx`），按 `Kconfig` 裁剪 L2/L3 源文件，启用 C++20 与 `-Wall -Wextra -fno-exceptions -fno-rtti` 后直接 `return()`；**非 `ESP_PLATFORM` 下（`headless` 与 `wasm` 预设）行为 100% 保持不变**。
2. **`M5GfxBackend` 字节序协同小幅增强（`backends/m5gfx/m5gfx_backend.h`）**：
   * 新增 C++20 Concept `LgfxSwapBytesCapable`（检测 `d.setSwapBytes(bool)`）：若设备支持该方法，在 `BeginFrame` 时调用 `device_.setSwapBytes(!config_.byte_swap_565)`（LovyanGFX / M5GFX 在 `setSwapBytes(false)` 时将 `const uint16_t*` 按预交换 `swap565_t` 直推，在 `setSwapBytes(true)` 时按主机序 `rgb565_t` 交换后推送），避免真机色偏，同时零成本兼容不支持 `setSwapBytes` 的 Mock 设备。
   * 在 `tests/unit/test_m5gfx_backend.cc` 补充红/蓝像素在两种 `byte_swap_565` 配置下（同步与 DMA 推送）的 `setSwapBytes` 联动单测。
3. **通用 M5Unified 真机实测示例工程（`examples/esp_idf_m5unified/`，允许简洁引导注释）**：
   * 标准独立 ESP-IDF 工程（可通过 `idf.py set-target esp32 && idf.py build flash monitor` 直接烧录到 M5Stack Core2，亦通过 `M5.begin()` 自动适配 CoreS3 / Dial / StopWatch 等其他 M5Unified 设备，**禁止写死 Core2 专属引脚或 320×240 常量**）。
   * 通过 `EXTRA_COMPONENT_DIRS` 直接引用仓库根目录作为 `mooncake-ui` 组件；在 `examples/esp_idf_m5unified/main/idf_component.yml` 中声明依赖 `m5stack/m5unified`。
   * 演示完整 **L1 + L2 + L3** 能力并输出实机性能遥测：
     * 使用 `RenderMode::kPartialStrip`（内部 SRAM 条带缓冲，如 `width × 32` 行，零 PSRAM 依赖，`M5GfxBackendConfig::use_dma = false` 严守 Spec 02 条带 DMA 约束），以 `M5.Display.width()` / `M5.Display.height()` 动态适配屏幕。
     * 同时接入触摸输入（`M5.Touch.getDetail()` → `PointerEvent` + `GestureRecognizer`）与实体按键（`M5.BtnA/BtnB/BtnC` → `kLeft`/`kSelect`/`kRight` 驱动 `FocusManager`）。
     * 页面包含：标题、亮度/输出 `Slider`（绑定 `Observable<float>`）、开关 `Switch`（绑定 `Observable<bool>`）、`CustomCanvas` 实时动态指示条、长按确认 `Button`，以及每帧实测遥测显示与串口 `ESP_LOGI` 输出（`render_us`、`dirty_rects`、`dirty_ratio%`、`culled_cmds`、`fps`）。
   * 附 `examples/esp_idf_m5unified/README.md`，给出 Core2（`esp32`）与 ESP32-S3 的 3 行构建烧录命令。

### 本阶段明确不做（Non-Goals）
* 不在仓库内编写任何特定板卡的 `esp_lcd` QSPI/SPI/TE 驱动。
* 不修改 L1/L2/L3 的核心算法逻辑（圆角抗锯齿、`A8` 蒙版图标、PlutoSVG 留待真机实测数据出来后的下一阶段）。

## 2. 目录与文件清单

```text
mooncake-ui/
├── CMakeLists.txt                              (更新: 顶部新增 if(ESP_PLATFORM) 组件注册分支)
├── idf_component.yml                           (新增: ESP-IDF 组件清单)
├── Kconfig                                     (新增: CONFIG_MCUI_ENABLE_CORE / KIT 裁剪开关)
├── backends/m5gfx/
│   └── m5gfx_backend.h                         (更新: 新增 LgfxSwapBytesCapable 联动 setSwapBytes)
├── tests/unit/
│   └── test_m5gfx_backend.cc                   (更新: 补充 setSwapBytes 联动测试)
└── examples/esp_idf_m5unified/
    ├── CMakeLists.txt                          (新增: ESP-IDF 示例工程顶层 CMake)
    ├── sdkconfig.defaults                      (新增: 通用默认配置)
    ├── README.md                               (新增: Core2 / ESP32-S3 构建烧录指南)
    └── main/
        ├── CMakeLists.txt                      (新增)
        ├── idf_component.yml                   (新增: 依赖 m5stack/m5unified)
        └── main.cc                             (新增: L1+L2+L3 真机交互与性能遥测示例)
```

## 3. 冻结的接口与配置细节

### 3.1 根目录 `idf_component.yml`

```yaml
version: "0.1.0"
description: "Three-layer progressive C++20 graphics and UI library for MCUs"
license: "MIT"
dependencies:
  idf: ">=5.2.0"
```

### 3.2 根目录 `Kconfig`

```kconfig
menu "Mooncake UI"

config MCUI_ENABLE_CORE
    bool "Enable L2 mcui::core (headless primitives, input, observable, animations)"
    default y

config MCUI_ENABLE_KIT
    bool "Enable L3 mcui::kit (declarative page builder and widgets)"
    depends on MCUI_ENABLE_CORE
    default y

endmenu
```

### 3.3 `CMakeLists.txt` 的 `ESP_PLATFORM` 分支规则

* 置于 `cmake_minimum_required(VERSION 3.21)` 之后、`project(mooncake_ui LANGUAGES CXX)` 之前。
* 当 `ESP_PLATFORM` 为真时：
  * 始终编入 L1 全部 7 个 `src/render/*.cc`。
  * 若 `CONFIG_MCUI_ENABLE_CORE` 为真，追加 L2 全部 8 个 `src/core/*.cc`。
  * 若 `CONFIG_MCUI_ENABLE_KIT` 为真，追加 L3 全部 3 个 `src/kit/*.cc`。
  * 调用 `idf_component_register(SRCS ${mcui_srcs} INCLUDE_DIRS "include" "backends/m5gfx")`。
  * 对 `${COMPONENT_LIB}` 设置 `cxx_std_20`（`PUBLIC`）与 `-Wall -Wextra -fno-exceptions -fno-rtti`（`PRIVATE`）。
  * 执行 `return()` 结束，避免触发宿主机 `project()` 与测试目标。

### 3.4 `backends/m5gfx/m5gfx_backend.h` 字节序联动

```cpp
template <typename Device>
concept LgfxSwapBytesCapable = requires(Device& d, bool swap) {
  d.setSwapBytes(swap);
};
```

* 在 `M5GfxBackend::BeginFrame` 中（优先在 `device_.startWrite()` 之前）：
  ```cpp
  if constexpr (LgfxSwapBytesCapable<Device>) {
    device_.setSwapBytes(!config_.byte_swap_565);
  }
  ```
* **极性说明**：`config_.byte_swap_565 == true` 时，`Caps()` 声明 `PixelFormat::kRgb565Swapped`（软件光栅器直接输出大端预交换像素），因此通知 LovyanGFX / M5GFX `setSwapBytes(false)` 按 `swap565_t` 零交换直推；`config_.byte_swap_565 == false` 时，`Caps()` 声明主机序 `PixelFormat::kRgb565`，通知 LovyanGFX / M5GFX `setSwapBytes(true)` 按 `rgb565_t` 处理。

### 3.5 `examples/esp_idf_m5unified/main/main.cc` 真机示例约定

* 入口 `extern "C" void app_main(void)`，调用 `M5.begin()` 初始化硬件。
* 动态读取 `width = M5.Display.width()`、`height = M5.Display.height()`；分配单条带内部 SRAM 像素缓冲（例如 `width * 32` 个 `uint16_t`，使用 `heap_caps_malloc(..., MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)` 或静态上限缓冲，按 `RenderMode::kPartialStrip` 与 `M5GfxBackendConfig{.use_dma = false, .byte_swap_565 = true}` 运行）。
* 使用 `esp_timer_get_time()` 测量单帧 `Compositor::RenderFrame` 耗时（微秒），每 1 秒通过 `ESP_LOGI` 打印一次实测摘要（`fps`、`render_us`、`dirty_rects`、`dirty_ratio`、`free_internal_kb`）。
* 触摸支持：`M5.Touch.isEnabled()` 为真时，将 `M5.Touch.getDetail()` 映射为 `InputEvent`（`kPointerDown`/`kPointerMove`/`kPointerUp`）；实体按键 `BtnA`/`BtnB`/`BtnC` 的 `wasPressed()`/`wasReleased()` 映射为 `kLeft`/`kSelect`/`kRight`（含 `kKeyDown`/`kKeyUp` 支持长按确认按钮）。

## 4. 边界条件与错误处理

* **宿主机回归零破坏**：PC 端 `headless` 与 `wasm` 预设编译与全部 10 组单元测试必须 100% 保持通过且零警告。
* **小屏/大屏自适应**：`examples/esp_idf_m5unified/main/main.cc` 根据 `M5.Display.width()/height()` 分配条带缓冲与 `viewport`，若缓冲分配失败打印 `ESP_LOGE` 并安全退出不崩溃。
* **无触摸设备兼容**：若 `M5.Touch.isEnabled()` 为 `false`，仅走实体按键焦点导航，不产生无效触摸事件。

## 5. 验收标准（Acceptance Criteria）

1. **编译与风格**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first` 零警告通过。
   * `ctest --preset headless --output-on-failure` 全部 10 组单测通过（含新增的红/蓝像素在 `byte_swap_565 = true/false`、同步与 DMA 路径下的 `setSwapBytes(!byte_swap_565)` 联动测试）。
   * `source .tools/emsdk/emsdk_env.sh && cmake --build --preset wasm` 零警告通过。
   * 除 `examples/` 外，全部 C++/头文件 **0 条注释**。
2. **ESP-IDF 组件结构与构建验证**：
   * `idf_component.yml`、`Kconfig`、`CMakeLists.txt`（`ESP_PLATFORM` 分支）以及 `examples/esp_idf_m5unified/` 结构完整、无硬编码板级引脚、无 GPL 依赖。
   * 若本机已安装 ESP-IDF（`idf.py` 可用），在 `examples/esp_idf_m5unified/` 下实测 `idf.py set-target esp32 && idf.py build` 通过；若当前沙箱无 `idf.py` 工具链，由 Owner 在本机终端直接对 Core2 执行 `idf.py set-target esp32 && idf.py build flash monitor` 完成最终真机上电验收。

## 6. 变更日志（Changelog）

* **2026-11-21（Accepted）**：架构侧完成 Phase 5 宿主机与 WASM 全项实测验收（`headless` 与 `wasm` 双预设零警告编译、10/10 单元测试全绿含红蓝像素同步/DMA 字节序回归、非 `examples/` 0 注释、ESP-IDF 组件注册与通用 M5Unified 示例审查通过），状态更新为 `Accepted`。
* **2026-11-21（Rev 2 — 裁决 `[SPEC_BLOCKER]`）**：修正 `M5GfxBackend::BeginFrame` 中 `setSwapBytes` 极性为 `device_.setSwapBytes(!config_.byte_swap_565)` 以对齐 M5GFX / LovyanGFX `LGFXBase.hpp` 的 `swap565_t` / `rgb565_t` 解码语义，并在验收标准中补充红/蓝像素同步与 DMA 路径回归单测。
* **2026-11-21（Rev 1）**：冻结 Phase 5 ESP-IDF 组件化（`idf_component.yml`、`Kconfig`、`CMakeLists.txt` 双模式）、`M5GfxBackend` `setSwapBytes` 联动与通用 M5Unified 真机实测示例（适配 Core2 等设备），状态设为 `Ready`。
