# Spec 46: 实机平台参考 — M5Stack StopWatch / C152（`examples/platforms/m5stack_stopwatch_c152/`）

* **Spec 编号**：`46-platform-m5stack-stopwatch-c152`
* **状态**：`Accepted`（已验收并归档）
* **所属阶段**：v1.12 — Examples Many-to-Many Architecture (Phase 2: First Real-Hardware Platform)
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. `docs/specs/archive/45-examples-skeleton-sdl-wasm.md`
  5. `examples/common/example_app.h`
  6. `skills/mooncake-ui/references/hardware/boards/m5stack-stopwatch-c152.md`
  7. 本 Spec（`docs/specs/archive/46-platform-m5stack-stopwatch-c152.md`）
* **依赖的已验收 Spec**：Spec 45（多对多示例骨架与 `l1_hello_world`）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 背景与目标
落地 `examples/platforms/` 下的首个**实机硬件平台对接参考**：`examples/platforms/m5stack_stopwatch_c152/`（面向 M5Stack StopWatch / C152：ESP32-S3 + 80 MHz Octal PSRAM + CO5300 `468×466` 圆形 QSPI AMOLED）。

该平台严格遵循 Spec 45 的多对多解耦原则：
* 由 `m5stack_stopwatch_c152` 平台自身声明支持的 App 列表（`MCUI_M5STACK_STOPWATCH_C152_SUPPORTED_APPS`）并通过 `MCUI_EXAMPLE_APP` 选编（默认 `l1_hello_world`）。
* **零改动** `examples/apps/l1_hello_world/`、`examples/common/example_app.h` 以及库本体源码。
* 展示 C152 最佳实践硬件链路：ESP-IDF 原生 `driver/i2c_master.h` 直接寄存器初始化 `M5PM1`（关 WDT / 保电）与 `M5IOE1`（拉高 `L3B_EN` 与 `OLED_RST`）→ `CO5300` QSPI AMOLED（80 MHz 3-wire，`468×466`，`offset_x = 6`，`align_x = 2, align_y = 2`，`kRgb565Swapped`）→ `RoundScreenMask(468)` + 双 32 行内部 DMA SRAM 条带（`RenderMode::kPartialStrip`）+ `GPIO_NUM_38` TE 同步（scanline `380`）→ `Compositor::RenderFrameSwap` 驱动 `GetExampleApp()`。

### 本阶段范围
1. 新增独立 ESP-IDF 实机工程 `examples/platforms/m5stack_stopwatch_c152/`。
2. 更新 `examples/README.md`，补充 `m5stack_stopwatch_c152` 平台的 Docker 交叉编译与宿主机烧录说明。
3. 在连接的 C152 实机（`/dev/cu.usbmodem101`）上完成真实编译、烧录与串口运行验证（核对启动无崩溃、屏幕初始化成功、持续帧率与栈余量输出正常）。

### 明确非目标（Non-Goals）
* **不修改** `include/`、`src/`、`backends/`、`tests/`、`CMakeLists.txt`（仓库根目录）、`examples/common/`、`examples/apps/`、`docs/`、`AGENTS.md` 或 `skills/`。
* **不接入** 触摸/IMU/音频/Wi-Fi/文件系统等外设（当前默认 `l1_hello_world` 纯自动绘制、零输入依赖；保持首版硬件对接参考极度干净聚焦于电源 + 显示管线）。
* **不引入** `espressif/i2c_bus`、`M5IOE1`、`M5PM1` 组件或任何私有补丁文件（直接使用 ESP-IDF 5.4+ 原生 `driver/i2c_master.h` 完成板级 PM1/IOE1 最小寄存器初始化）。

---

## 2. 目录与文件清单（精确白名单）

仅允许新增或修改以下文件（严禁修改或新增白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `examples/platforms/m5stack_stopwatch_c152/CMakeLists.txt` | 新增 | 独立 ESP-IDF 顶层工程：挂载仓库根为 `EXTRA_COMPONENT_DIRS`、从 `MOONCAKE_UI_DIR` 末级目录名推导 `MCUI_COMPONENT_NAME`、声明 `MCUI_M5STACK_STOPWATCH_C152_SUPPORTED_APPS` 并校验 `MCUI_EXAMPLE_APP`、为 `${MCUI_COMPONENT_NAME}` 开启 `-O2` |
| `examples/platforms/m5stack_stopwatch_c152/sdkconfig.defaults` | 新增 | `esp32s3`、16 MB Flash、80 MHz Octal PSRAM、240 MHz CPU、10 KiB 主任务栈、1000 Hz tick |
| `examples/platforms/m5stack_stopwatch_c152/main/CMakeLists.txt` | 新增 | 注册 `main` 组件，编译 `main.cc` 与 `../../../apps/${MCUI_EXAMPLE_APP}/app.cc`，`INCLUDE_DIRS "." "../../.."`，`REQUIRES ${MCUI_COMPONENT_NAME} M5GFX esp_driver_i2c esp_driver_gpio esp_timer` |
| `examples/platforms/m5stack_stopwatch_c152/main/idf_component.yml` | 新增 | 通过 ESP-IDF Component Manager 仅声明 MIT 依赖：`M5GFX` (`0.2.19`) |
| `examples/platforms/m5stack_stopwatch_c152/main/co5300_display.h` | 新增 | C152 `Panel_CO5300` / `M5StopWatchDisplay`、`RoundScreenMask(468)`、`TearSync(GPIO_NUM_38)` 与 `DmaStripBackend` 独立清晰实现 |
| `examples/platforms/m5stack_stopwatch_c152/main/main.cc` | 新增 | 最小板级启动（原生 I2C 寄存器初始化 PM1 → IOE1 → CO5300 → 双 32 行 DMA SRAM 条带）+ `Compositor::RenderFrameSwap` 驱动 `GetExampleApp()` + 每秒串口遥测输出 |
| `examples/README.md` | 修改 | 补充 `m5stack_stopwatch_c152` 实机平台构建与烧录命令 |

---

## 3. 硬件参数、架构契约与核心不变量

### 3.1 `examples/platforms/m5stack_stopwatch_c152/CMakeLists.txt` & `main/CMakeLists.txt`
* 顶层 `CMakeLists.txt`：
  * `set(MCUI_M5STACK_STOPWATCH_C152_SUPPORTED_APPS l1_hello_world)`，缓存变量 `MCUI_EXAMPLE_APP` 默认 `l1_hello_world`；若不在支持列表中，`message(FATAL_ERROR ...)` 清晰报错并列出支持的 App。
  * 通过 `get_filename_component(MOONCAKE_UI_DIR "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)` 加入 `EXTRA_COMPONENT_DIRS`，并通过 `get_filename_component(MCUI_COMPONENT_NAME "${MOONCAKE_UI_DIR}" NAME)` 推导实际 ESP-IDF 组件名（兼容 Docker `/workspace` 挂载名 `workspace` 与宿主机 `mooncake-ui` 或任意克隆目录名）。
  * `include($ENV{IDF_PATH}/tools/cmake/project.cmake)` + `project(m5stack_stopwatch_c152)`（不超过 ESP-IDF `esp_app_desc_t::project_name` 的 31 字符上限，避免启动日志截断 `c152`）。
  * 为主库组件附加 `-O2`（`idf_component_get_property(mcui_component "${MCUI_COMPONENT_NAME}" COMPONENT_LIB)` + `target_compile_options(${mcui_component} PRIVATE -O2)`）。
* `main/CMakeLists.txt`：
  * 直接编译 `main.cc` 与 `../../../apps/${MCUI_EXAMPLE_APP}/app.cc`（因 ESP-IDF 模式下主库注册为 IDF 组件而非 `mcui::render` ALIAS，此方式可零改动复用 `apps/` 下源码）。
  * `INCLUDE_DIRS "." "../../.."`（确保 `#include "common/example_app.h"` 正常解析），`REQUIRES ${MCUI_COMPONENT_NAME} M5GFX esp_driver_i2c esp_driver_gpio esp_timer`（在脚本展开阶段若需独立求值，可由 `CMAKE_CURRENT_LIST_DIR` 同口径推导或沿用顶层变量 `MCUI_COMPONENT_NAME`）。
  * 对 `main` 自有源码启用 C++20、`-Wall -Wextra -fno-exceptions -fno-rtti`（注意不覆盖第三方组件编译选项，第三方组件告警在 `[HANDOFF]` 中如实说明）。

### 3.2 `examples/platforms/m5stack_stopwatch_c152/main/idf_component.yml`
```yaml
dependencies:
  idf:
    version: ">=5.3.0"
  M5GFX:
    git: "https://github.com/m5stack/M5GFX.git"
    version: "0.2.19"
```
* 注：仅依赖 MIT 许可的 `M5GFX`；完全不引入 `M5IOE1`、`M5PM1`、`espressif/i2c_bus` 或任何私有补丁。

### 3.3 `examples/platforms/m5stack_stopwatch_c152/sdkconfig.defaults`
```ini
CONFIG_IDF_TARGET="esp32s3"
CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y
CONFIG_SPIRAM=y
CONFIG_SPIRAM_MODE_OCT=y
CONFIG_SPIRAM_SPEED_80M=y
CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240=y
CONFIG_ESP_MAIN_TASK_STACK_SIZE=10240
CONFIG_FREERTOS_HZ=1000
```

### 3.4 C152 最小硬件启动与显示管线（`co5300_display.h` & `main.cc`）
1. **I2C 总线（`driver/i2c_master.h`）**：
   * `I2C_NUM_0`，`SDA = GPIO_NUM_47`，`SCL = GPIO_NUM_48`，启用内部上拉，`i2c_new_master_bus(...)`。
   * 速率探测说明：PM1 与 IOE1 上电默认 `100 kHz`，软复位后可能停留在 `400 kHz` 或低功耗休眠；统一先以 `100 kHz` 探测/唤醒（首次读前可做一次短探测重试），若 `100 kHz` 探测失败则回退 `400 kHz`。
2. **PMIC（`M5PM1`，7-bit 地址 `0x6E`，直接寄存器初始化）**：
   * 读取 `REG_DEVICE_ID = 0x00` 确认在线。
   * `REG_I2C_CFG = 0x09`：连续两次 RMW 清除低 4 位（`val &= ~0x0F`，关闭 I2C 自动休眠）。
   * `REG_WDT_CNT = 0x0A`：写入 `0x00`（关闭硬件看门狗防止自动复位）。
   * `REG_HOLD_CFG = 0x07`：RMW 置位 bit 5（`val |= 0x20`，开启 3.3V LDO 保电）。
   * `REG_PWR_CFG = 0x06`：RMW 置位 bit 0（`val |= 0x01`，开启充电使能，保留其余位）。
   * `REG_BTN_CFG_1 = 0x49`：RMW 置位 bit 0（`val |= 0x01`，禁用单击复位）。
3. **IO 扩展芯片（`M5IOE1`，7-bit 地址 `0x4F` 回退 `0x6F`，直接寄存器初始化）**：
   * 先探测 `0x4F`（读取 `REG_UID_L = 0x00` / `REG_REV = 0x02`），失败则回退 `0x6F`（同样支持 `100 kHz` 回退 `400 kHz`）。
   * `REG_I2C_CFG = 0x23`：连续两次 RMW 清除低 4 位（`val &= ~0x0F`，关闭 I2C 自动休眠）。
   * 引脚掩码（低 8 位寄存器 0-based）：`OLED_RST`（PIN_5）= `1 << 4`（`0x10`），`L3B_EN`（PIN_8）= `1 << 7`（`0x80`），组合掩码 `kOledPinsMask = 0x90`：
     * `REG_GPIO_PU_L = 0x09`、`REG_GPIO_PD_L = 0x0B`、`REG_GPIO_DRV_L = 0x13`：RMW 清除 `0x90`（无上下拉、推挽输出）。
     * `REG_GPIO_MODE_L = 0x03`：RMW 置位 `0x90`（设为 `OUTPUT`）。
     * `REG_GPIO_OUT_L = 0x05`：RMW 置位 `0x90`（同时拉高 `OLED_RST` 与 `L3B_EN`）。
   * 回读确认 `REG_GPIO_IN_L = 0x07` 的 bit 7（`(in_l & 0x80) != 0`）：最多重试 15 次、每次间隔 `80 ms`（若仍为 0 则重设 `REG_GPIO_OUT_L |= 0x80`），确认 `L3B_EN == 1` 后 `vTaskDelay(pdMS_TO_TICKS(50))`。
4. **CO5300 QSPI AMOLED（`co5300_display.h`）**：
   * `SPI2_HOST`，80 MHz 写速率（读速率 `10 MHz`），3-wire，`SPI_MODE0`，`SPI_DMA_CH_AUTO`，引脚：`SCLK=40, IO0=41, IO1=42, IO2=46, IO3=45, CS=39, TE=38, RST=NC`。
   * 面板类 `Panel_CO5300` 继承 `M5GFX 0.2.19` 的 `lgfx::Panel_AMOLED`：
     * 构造时设 `_cfg.memory_width = _cfg.panel_width = 480`、`_cfg.memory_height = _cfg.panel_height = 480`、`_write_depth = _read_depth = lgfx::color_depth_t::rgb565_2Byte`。
     * 在设备 `init_impl()` 中将面板配置为：活动画布 **`468×466`**，`offset_x = 6, offset_y = 0`，`readable = false`，`lgfx::pinMode(GPIO_NUM_38, lgfx::pin_mode_t::input_pullup)`。
     * `getInitCommands(uint8_t listno)` 冻结 C152 实机已验证的 `list0` 命令表（其余 `listno` 返回 `nullptr`）：
       ```cpp
       static constexpr uint8_t list0[] = {
           0x11, 0 + CMD_INIT_DELAY, 150,  // Sleep out (150 ms)
           0xC4, 1, 0x80,                  // QSPI / Dual SPI interface
           0x35, 1, 0x80,                  // Tearing Effect Line ON (C152 param 0x80)
           0x44, 2, 0x01, 0xD2,            // Initial Tear Scanline = 466 (0x01D2)
           0x53, 1, 0x20,                  // Write CTRL Display (BCTRL=1)
           0x20, 0,                        // Display Inversion OFF
           0x36, 1, 0x00,                  // MADCTL = 0x00
           0x51, 1, 0xA0,                  // Initial brightness = 0xA0
           0x29, 0,                        // Display ON
           0xFF, 0xFF                      // End
       };
       ```
     * **亮度与 TE scanline 覆盖方式**：
       * 亮度覆盖：`LGFX_Device::init_impl(use_reset, use_clear)` 成功后，在 `init_impl()` 末尾调用 `_panel_instance.setBrightness(128)`（覆盖初始化序列中的 `0xA0`）。
       * TE scanline 覆盖：设备暴露 `setTearScanline(uint16_t scanline)`，通过 `_panel_instance.command_list({0x44, 2, uint8_t(scanline >> 8), uint8_t(scanline), 0xFF, 0xFF})` 发送；`TearSync::Attach()` 成功后立即调用 `setTearScanline(380)`（即 `0x01, 0x7C`）并延时 `34 ms` 等待新扫描线生效。
   * 禁用 M5GFX 内部帧缓冲，由 MooncakeUI 直接渲染至两块 32 字节对齐的内部 DMA SRAM 条带（`468 × 32 × 2 = 29,952 B` × 2，`MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT`）。
   * `DmaStripBackend`：
     * `Caps()` 返回 `{468, 466, 2, 2, PixelFormat::kRgb565Swapped, &mask}`（`RoundScreenMask` 覆盖 466 行圆屏 span）。
     * `device.setSwapBytes(false)`；校验偶数坐标与边界；`WaitSurfaceReady()` 仅等待将要复用的在途条带；整屏首条等待 `TearSync`（`GPIO_NUM_38` 上升沿，静态二值信号量，`25 ms` 有界超时）；尾条 DMA 在 `ReleaseCompletedFrame()` / 下一帧 `BeginFrame()` / 析构时安全收口。
5. **应用循环与串口遥测（`main.cc`）**：
   * 使用 `StaticDisplayList<128>`（主列表 + 历史列表）与 `Compositor::RenderFrameSwap`（`RenderMode::kPartialStrip`）驱动 `GetExampleApp()`。
   * 主循环按 `esp_timer_get_time()` 计算 `dt_ms`，调用 `app.Update(dt_ms, now_ms)`；当 `app.NeedsRedraw()` 为真时录制并提交，随后调用 `backend.ReleaseCompletedFrame()` 与 `vTaskDelay(1)` 喂狗让出时间片。
   * 每 1 秒向串口打印一行结构化遥测日志，包含：`app`、`fps`、`render_us`、`dirty_rects`、`dirty_px`、`free_dma`、`stack_hwm`（单位字节），便于自动化与人工验收。

---

## 4. 边界条件与错误处理

* `examples/platforms/m5stack_stopwatch_c152/` 下自有源码须在 `-Wall -Wextra -fno-exceptions -fno-rtti` 下零警告编译通过（上游 `M5GFX` 组件若产生第三方编译警告，须在 `[HANDOFF]` 中如实注明来源，不计入库本体告警）。
* 严禁提交 `build/`、`managed_components/`、`sdkconfig`、`sdkconfig.old` 或 `dependencies.lock`（确认 `.gitignore` 覆盖或构建目录放在仓库根 `build/examples/m5stack_stopwatch_c152`）。
* 任何硬件初始化失败（I2C、DMA 条带分配、CO5300 初始化、`app.Init`）须输出明确串口错误日志并安全退出/空转，不得空指针解引用触发重启循环。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **核心库与桌面示例零回归**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure`（13/13 通过）。
2. **M5Stack StopWatch (C152) 平台交叉编译（Docker 或本机 ESP-IDF）**：
   * 推荐构建目录置于 `build/examples/m5stack_stopwatch_c152`（避免在 `examples/platforms/m5stack_stopwatch_c152/` 留下 `build/` 或 `sdkconfig`）：
     * 若使用 Docker（`docker/compose.yml`）：`DOCKER_CONTEXT=orbstack ./tools/dev_shell.sh idf.py -C examples/platforms/m5stack_stopwatch_c152 -B /workspace/build/examples/m5stack_stopwatch_c152 -DSDKCONFIG=/workspace/build/examples/m5stack_stopwatch_c152/sdkconfig build`
     * 若本机已安装 ESP-IDF：`idf.py -C examples/platforms/m5stack_stopwatch_c152 -B build/examples/m5stack_stopwatch_c152 -DSDKCONFIG=build/examples/m5stack_stopwatch_c152/sdkconfig build`
   * 成功产出 `build/examples/m5stack_stopwatch_c152/flash_args` 与固件 `.bin`，`main` 及 `mooncake-ui` 自有源码零警告。
   * 验证非法 App 拦截：传入 `-DMCUI_EXAMPLE_APP=nonexistent` 配置失败并列出 `l1_hello_world`。
3. **实机烧录与串口运行验证（`/dev/cu.usbmodem101`）**：
   * 使用 `./tools/flash_host.sh --idf build/examples/m5stack_stopwatch_c152 --port /dev/cu.usbmodem101 --chip esp32s3`（或本机 `idf.py -p /dev/cu.usbmodem101 flash`）烧录至实机。
   * 采集烧录后约 5 秒串口日志，验证：
     * 启动正常，无 Guru Meditation / panic / WDT reset / 栈溢出；
     * CO5300 初始化成功、双 DMA 条带分配成功、TE 挂载成功；
     * 串口持续输出每秒遥测行且 `fps > 0`、`dirty_px > 0`、`stack_hwm > 0`。
4. **白名单与 Git 整洁检查**：
   * 本轮新增/修改文件严格落在 §2 白名单 7 个文件内（严禁在 `examples/platforms/m5stack_stopwatch_c152/` 下残留未跟踪的 `managed_components/`、`dependencies.lock` 或 `sdkconfig` 提交）。

---

## 6. 变更日志（Changelog）

* **2026-11-28**：初稿冻结为 `Ready`。
* **2026-11-28（Blocker 裁决 #1）**：上游 `M5IOE1 1.0.8` 与 `M5PM1 1.0.6` 强制依赖 `espressif/i2c_bus`。裁决直接移除这两个组件依赖，`idf_component.yml` 仅保留 `M5GFX 0.2.19`，改为在 `main.cc` 中使用 ESP-IDF 原生 `driver/i2c_master.h` 完成 `M5PM1 (0x6E)` 与 `M5IOE1 (0x4F/0x6F)` 的最小寄存器初始化，保持 7 文件白名单不变。
* **2026-11-28（Blocker 裁决 #2）**：保留 `M5GFX 0.2.19`（继承 `lgfx::Panel_AMOLED`），在 §3.4 第 4 项冻结 C152 实机已验证的 `Panel_CO5300::getInitCommands()` 完整命令表，并明确 `init_impl()` 末尾调用 `setBrightness(128)` 及 `TearSync::Attach()` 成功后通过 `command_list` 覆盖 TE scanline `380`（`0x01, 0x7C`）+ `34 ms` 延时。
* **2026-11-28（Blocker 裁决 #3）**：Docker 将仓库根挂载为 `/workspace`，ESP-IDF 按 `EXTRA_COMPONENT_DIRS` 末级目录名注册组件。裁决在 §2 与 §3.1 改由 `get_filename_component(MCUI_COMPONENT_NAME "${MOONCAKE_UI_DIR}" NAME)` 动态推导主库组件名，并统一用于 `main/CMakeLists.txt` 的 `REQUIRES` 与顶层 `-O2` 附加，同时兼容 Docker 与宿主机任意目录名。
* **2026-11-28（命名对齐）**：平台目录、工程名、命名空间与日志标签统一对齐 `skills/mooncake-ui/references/hardware/boards/m5stack-stopwatch-c152.md` 与 `AGENTS.md` `snake_case` 规范，规范化为 `m5stack_stopwatch_c152`（CMake `project(m5stack_stopwatch_c152)` 仅 22 字符，避免 ESP-IDF 31 字符 `project_name` 截断）。
