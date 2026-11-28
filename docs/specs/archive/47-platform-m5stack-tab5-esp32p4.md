# Spec 47: 实机平台参考 — M5Stack Tab5 / ESP32-P4（`examples/platforms/m5stack_tab5_esp32p4/`）

* **Spec 编号**：`47-platform-m5stack-tab5-esp32p4`
* **状态**：`Accepted`（已验收并归档）
* **所属阶段**：v1.12 — Examples Many-to-Many Architecture (Phase 3: ESP32-P4 MIPI-DSI + PPA Hardware Platform)
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`
  4. `docs/specs/archive/45-examples-skeleton-sdl-wasm.md`
  5. `docs/specs/archive/46-platform-m5stack-stopwatch-c152.md`
  6. `examples/common/example_app.h`
  7. `skills/mooncake-ui/references/hardware/boards/m5stack-tab5-esp32p4.md`
  8. 本 Spec（`docs/specs/47-platform-m5stack-tab5-esp32p4.md`）
* **依赖的已验收 Spec**：Spec 45（多对多示例骨架）、Spec 46（首个 ESP-IDF 实机平台参考）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 背景与目标
落地 `examples/platforms/` 下第二块实机硬件平台参考：`examples/platforms/m5stack_tab5_esp32p4/`（面向 M5Stack Tab5：ESP32-P4 @ 360 MHz + 200 MHz Hex PSRAM + MIPI-DSI `720×1280` 视频模式面板，横屏 `1280×720` + 硬件 PPA SRM 旋转）。

该平台严格遵循 Spec 45/46 的多对多解耦原则与命名规范：
* 由平台自身声明支持的 App 列表（`MCUI_M5STACK_TAB5_ESP32P4_SUPPORTED_APPS`）并通过 `MCUI_EXAMPLE_APP` 选编（默认 `l1_hello_world`）。
* **零改动** `examples/apps/l1_hello_world/`、`examples/common/example_app.h` 以及库本体源码。
* **零私有补丁**：直接通过 ESP-IDF Component Manager 拉取上游 MIT 版 `M5GFX`（固定提交 `d91077b9a607b59404e4e4a49f775c792bfae382`，原生支持 `board_M5Tab5` 与 `board_M5Tab5X` 的 MIPI-DSI `Panel_DSI`），采用 **离屏逻辑 PSRAM 缓冲（`1280×720`，`kRgb565` 非字节交换，`RenderMode::kDirectBuffer`）+ 硬件 PPA SRM 旋转提交（`PPA_DATA_BURST_LENGTH_32`、16 像素对齐）** 管线驱动 `GetExampleApp()`。

### 本阶段范围
1. 新增独立 ESP-IDF 实机工程 `examples/platforms/m5stack_tab5_esp32p4/`（含独立 `README.md`）。
2. 在 `examples/README.md` 的 Platforms 索引表中补充 `m5stack_tab5_esp32p4` 一行链接。
3. 完成核心库 `headless` 回归、ESP32-P4 全量交叉编译（及非法 App 拦截验证）与 `1280×720` 无头仿真画面核对；若宿主机当前已连接 Tab5 实机则顺带烧录并采集串口遥测，未连接时以交叉编译 + 镜像元数据校验 + 无头仿真完成本阶段验收（不阻塞）。

### 明确非目标（Non-Goals）
* **不修改** `include/`、`src/`、`backends/`、`tests/`、`CMakeLists.txt`（仓库根目录）、`examples/common/`、`examples/apps/`、`docs/`、`AGENTS.md` 或 `skills/`。
* **不接入** 触摸、音频编解码（`esp_codec_dev`）、USB 串口协议或外部 TTF 字库分区（当前默认 `l1_hello_world` 纯自动绘制、零输入/音频/字库依赖，保持板级显示对接参考极简聚焦）。
* **不引入** 任何私有组件补丁（如 `M5GFX-dsi-framebuffers.patch`、`M5GFX-st7123-touch.patch`）或 `fetch_repos.py`。

---

## 2. 目录与文件清单（精确白名单）

仅允许新增或修改以下 8 个文件（严禁修改或新增白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `examples/platforms/m5stack_tab5_esp32p4/CMakeLists.txt` | 新增 | 独立 ESP-IDF 顶层工程：挂载仓库根为 `EXTRA_COMPONENT_DIRS`、动态推导 `MCUI_COMPONENT_NAME`、校验 `MCUI_EXAMPLE_APP`、`project(m5stack_tab5_esp32p4)`、隔离 `DEPENDENCIES_LOCK` 到构建目录、为主库开启 `-std=gnu++20 -O2` |
| `examples/platforms/m5stack_tab5_esp32p4/sdkconfig.defaults` | 新增 | `esp32p4`、16 MB Flash、200 MHz Hex PSRAM、XIP from PSRAM、256 KiB / 128 B L2 Cache、360 MHz CPU、8 KiB 主任务栈、1000 Hz tick、`-O2` |
| `examples/platforms/m5stack_tab5_esp32p4/README.md` | 新增 | Tab5 平台独立构建、烧录、P4 芯片版本说明（`< v3.0` vs `v3.x`）与串口遥测说明 |
| `examples/platforms/m5stack_tab5_esp32p4/main/CMakeLists.txt` | 新增 | 注册 `main` 组件，编译 `main.cc` 与 `../../../apps/${MCUI_EXAMPLE_APP}/app.cc`，`INCLUDE_DIRS "." "../../.."`，`REQUIRES ${MCUI_COMPONENT_NAME} M5GFX nvs_flash esp_driver_ppa esp_hw_support esp_timer` |
| `examples/platforms/m5stack_tab5_esp32p4/main/idf_component.yml` | 新增 | 仅声明 `idf` (`>=5.4.0`) 与 MIT 版 `M5GFX`（固定提交 `d91077b9a607b59404e4e4a49f775c792bfae382`） |
| `examples/platforms/m5stack_tab5_esp32p4/main/tab5_display.h` | 新增 | Tab5 MIPI-DSI 离屏逻辑缓冲（`1280×720`、`rgb565_nonswapped`）、16 槽脏区合并 `DisplayDamage`、硬件 PPA SRM 旋转提交（`PPA_DATA_BURST_LENGTH_32`、16 像素对齐）与纯 CPU 旋转回退 `Tab5DisplayBackend` |
| `examples/platforms/m5stack_tab5_esp32p4/main/main.cc` | 新增 | `nvs_flash_init()` + `Tab5DisplayBackend` 初始化 + `Compositor::RenderFrameSwap`（`RenderMode::kDirectBuffer`、`full_frame_threshold_percent = 85`）驱动 `GetExampleApp()` + 每秒串口遥测输出 |
| `examples/README.md` | 修改 | 在 Platforms 索引表中新增 `m5stack_tab5_esp32p4` 一行链接 |

---

## 3. 硬件参数、架构契约与核心不变量

### 3.1 `CMakeLists.txt` & `main/CMakeLists.txt`
* 顶层 `CMakeLists.txt`（严格复用 Spec 46 验证通过的模式）：
  * `set(MCUI_M5STACK_TAB5_ESP32P4_SUPPORTED_APPS l1_hello_world)`，缓存变量 `MCUI_EXAMPLE_APP` 默认 `l1_hello_world`；若不在支持列表中，`message(FATAL_ERROR ...)` 清晰报错并列出支持的 App。
  * 通过 `get_filename_component(MOONCAKE_UI_DIR "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)` 与 `get_filename_component(MCUI_COMPONENT_NAME "${MOONCAKE_UI_DIR}" NAME)` 动态推导主库组件名，兼容 Docker `/workspace` 挂载名与宿主机任意目录名。
  * `include($ENV{IDF_PATH}/tools/cmake/project.cmake)` + `idf_build_set_property(DEPENDENCIES_LOCK "${CMAKE_BINARY_DIR}/dependencies.lock")` + `project(m5stack_tab5_esp32p4)`（22 字符，避免 ESP-IDF 31 字符 `project_name` 截断）。
  * 为主库组件附加 `-std=gnu++20 -O2`（`idf_component_get_property(mcui_component "${MCUI_COMPONENT_NAME}" COMPONENT_LIB)`）。
* `main/CMakeLists.txt`：
  * 直接编译 `main.cc` 与 `../../../apps/${MCUI_EXAMPLE_APP}/app.cc`，`INCLUDE_DIRS "." "../../.."`，`REQUIRES ${MCUI_COMPONENT_NAME} M5GFX nvs_flash esp_driver_ppa esp_hw_support esp_timer`。
  * 对 `main` 自有源码启用 C++20、`-Wall -Wextra -fno-exceptions -fno-rtti`，并将 `M5GFX` 头文件目录标记为 `SYSTEM PRIVATE` 以隔离第三方头文件告警。

### 3.2 `examples/platforms/m5stack_tab5_esp32p4/main/idf_component.yml`
```yaml
dependencies:
  idf:
    version: ">=5.4.0"
  M5GFX:
    git: "https://github.com/m5stack/M5GFX.git"
    version: "d91077b9a607b59404e4e4a49f775c792bfae382"
```
* 注：仅依赖 MIT 版上游 `M5GFX`；完全不引入 `espressif/i2c_bus`、`espressif/esp_codec_dev` 或任何私有补丁。

### 3.3 `examples/platforms/m5stack_tab5_esp32p4/sdkconfig.defaults`
```ini
CONFIG_IDF_TARGET="esp32p4"
CONFIG_IDF_EXPERIMENTAL_FEATURES=y
CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y
CONFIG_SPIRAM=y
CONFIG_SPIRAM_MODE_HEX=y
CONFIG_SPIRAM_SPEED_200M=y
CONFIG_SPIRAM_XIP_FROM_PSRAM=y
CONFIG_CACHE_L2_CACHE_256KB=y
CONFIG_CACHE_L2_CACHE_LINE_128B=y
CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_360=y
CONFIG_ESP_MAIN_TASK_STACK_SIZE=8192
CONFIG_FREERTOS_HZ=1000
CONFIG_COMPILER_OPTIMIZATION_PERF=y
```
* 注：默认配置兼容仓库 Docker 中的 ESP-IDF 5.4（默认支持 P4 v0.x/v1.x）。在 `README.md` 中说明：若使用 ESP-IDF 5.5+ 面向早期 Tab5（P4 `< v3.0`），需额外指定 `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` 与 `CONFIG_ESP32P4_REV_MIN_0=y`；面向 P4 `v3.x` 硬件则使用默认 `v3.x` 选项及 `400 MHz`。

### 3.4 Tab5 MIPI-DSI 离屏缓冲 + PPA SRM 旋转管线（`tab5_display.h` & `main.cc`）
1. **NVS 与 M5GFX 板级初始化（规避 `Panel_FrameBufferBase::display()`）**：
   * 先调用 `nvs_flash_init()`（遇 `ESP_ERR_NVS_NO_FREE_PAGES` 或 `ESP_ERR_NVS_NEW_VERSION_FOUND` 时先 `nvs_flash_erase()` 再重试），因为 M5GFX 需借助 NVS 存取板卡检测与校准状态。
   * 定义轻量派生类 `class Tab5Display final : public M5GFX { public: bool initNoClear() { return init_impl(true, false); } };`，调用 `display_.initNoClear()`（保留硬件复位与板卡自动检测 `use_reset = true`，跳过 `use_clear = false`，确保初始化阶段不触发 `Panel_FrameBufferBase::display()` 的指针减法回写分支）。
   * 校验 `display_.getBoard()` 为 `lgfx::board_t::board_M5Tab5` 或 `lgfx::board_t::board_M5Tab5X`。
   * 默认横屏 `rotation = 1`（`1280×720`）：依次调用 `display_.setBrightness(0)`、`display_.setRotation(1)`、`display_.setColorDepth(lgfx::color_depth_t::rgb565_nonswapped)`、`display_.setAutoDisplay(false)`。
   * **关键格式不变量**：必须显式使用 `lgfx::color_depth_t::rgb565_nonswapped`（对应 `mcui::render::PixelFormat::kRgb565` 原生小端 RGB565），严禁使用 `rgb565_2Byte`（在 M5GFX 中为字节交换格式）。
2. **离屏逻辑 PSRAM 渲染表面**：
   * 分配独立离屏逻辑画布：`frame_bytes = width * height * sizeof(uint16_t)`（横屏 `1280×720` 为 `1,843,200 B`），使用 `heap_caps_aligned_alloc(128, frame_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)`，清零初始化。
   * 无需创建 `lgfx::LGFX_Sprite`，也不调用 `display_.display()`。
   * 绝不把 MooncakeUI 直接渲染进 MIPI-DSI 正在扫描输出的 `scanout_buffer`（避免清屏或缓存驱逐造成画面撕裂/闪屏）。
3. **硬件 PPA SRM 旋转提交与纯 CPU 旋转回退（零私有补丁、仅更新首块扫描缓冲）**：
   * 上游无补丁 `M5GFX`（`Panel_DSI::init_dpi()`）固定配置 `num_fbs = 2`（在 Tab5 32 MiB PSRAM 中分配两块物理 DPI 帧缓冲，约 `3.5 MiB`），并通过 `panel->config_detail().buffer` 暴露首块扫描缓冲地址。本示例允许上游分配两块 DPI 缓冲（计入 PSRAM 占用），仅向首块 `scanout_buffer` 提交脏区且不执行双缓冲换页。
   * 从 `static_cast<lgfx::Panel_DSI*>(display_.panel())` 获取 `native_width`、`native_height`、`scanout_buffer = panel->config_detail().buffer`；校验 `scanout_buffer != nullptr` 与 `native_width * native_height == width_ * height_`（否则初始化报错退出）。
   * 校验 `panel->getBusDSI() != nullptr`、`config.offset_rotation == 0`、`native_width % 16 == 0`、`native_height % 16 == 0`，并通过 `esp_cache_get_alignment(MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA, &alignment)` 校验 `scanout_buffer` 地址与 `frame_bytes` 满足缓存行对齐；满足时注册 PPA 客户端：`oper_type = PPA_OPERATION_SRM`、`max_pending_trans_num = 1`、**强制 `data_burst_length = PPA_DATA_BURST_LENGTH_32`**（Tab5 / P4 v1 上 128B/64B 突发会损坏像素）。
   * 脏区收集与合并（`DisplayDamage`，容量 16 槽）：`Present(area, src)` 仅向 `DisplayDamage` 记录并合并脏区；`EndFrame()` 遍历合并后的每个脏区提交到 `scanout_buffer`：
     * 若 `rotation == 0` 且逻辑尺寸等于物理尺寸：使用直接 `memcpy` + `esp_cache_msync(..., ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED)`；
     * 否则优先使用 PPA SRM 阻塞提交（`PPA_TRANS_MODE_BLOCKING`）：将脏区 `x/y/right/bottom` 双向对齐至 **16 像素边界**（RGB565 下为 32 字节），按顺时针→逆时针映射角度（`rot 0 -> 0°`、`rot 1 -> 270°`、`rot 2 -> 180°`、`rot 3 -> 90°`）计算目标偏移并调用 `ppa_do_scale_rotate_mirror`；
     * **纯 CPU 旋转回退（严禁调用 `display_.display()`）**：若 PPA 失败或未启用，安全注销 PPA 客户端后，使用直接 RGB565 CPU 旋转循环将逻辑 `frame_buffer_` 中 `area` 像素写入物理 `scanout_buffer`（覆盖 `rotation = 0/1/2/3` 全部四种映射），再对写入的物理目标行区间执行 `esp_cache_msync(..., ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED)` 回写缓存（确保目标地址与字节长度严格落在 `[scanout_buffer, scanout_buffer + frame_bytes]` 边界内）。
   * **首次全屏清黑**：直接 `std::memset(scanout_buffer, 0, frame_bytes)` + `esp_cache_msync(scanout_buffer, frame_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED)`（不经过 `display_.display()`），完成后调用 `display_.setBrightness(128)` 点亮背光。
4. **应用循环与串口遥测（`main.cc`）**：
   * `Caps()` 返回 `{width_, height_, 1, 1, PixelFormat::kRgb565, nullptr}`。
   * 使用 `static render::StaticDisplayList<128>`（主列表 + 历史列表，不占 8 KiB 主任务栈）与 `Compositor::RenderFrameSwap`（`RenderMode::kDirectBuffer`、`primary_surface = Surface`、`dirty_config.full_frame_threshold_percent = 85`）驱动 `GetExampleApp()`。
   * 主循环按 `esp_timer_get_time()` 计算 `dt_ms`，调用 `app.Update(dt_ms, now_ms)`；当 `app.NeedsRedraw()` 为真时录制并提交，随后 `vTaskDelay(1)` 喂狗让出时间片。
   * 每 1 秒向串口打印一行结构化遥测日志，包含：`app`、`fps`、`render_us`、`present_us`、`dirty_rects`、`dirty_px`、`free_psram`、`stack_hwm`（单位字节）。

---

## 4. 边界条件与错误处理

* `examples/platforms/m5stack_tab5_esp32p4/` 下自有源码须在 `-Wall -Wextra -fno-exceptions -fno-rtti` 下零警告编译通过（上游 `M5GFX` 组件若产生第三方编译警告，须在 `[HANDOFF]` 中如实注明来源）。
* 严禁提交 `build/`、`managed_components/`、`sdkconfig`、`sdkconfig.old` 或 `dependencies.lock`。
* 任何初始化失败（NVS、M5GFX、板卡校验、PSRAM 离屏缓冲分配、`app.Init`）须输出明确串口错误日志并安全返回，不得空指针解引用触发重启循环。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **核心库零回归**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first && ctest --preset headless --output-on-failure`（13/13 通过）。
2. **Tab5 平台 ESP32-P4 交叉编译（Docker ESP-IDF 5.4 或本机 ESP-IDF）**：
   * 推荐构建目录置于 `build/examples/m5stack_tab5_esp32p4`：
     * Docker：`DOCKER_CONTEXT=orbstack ./tools/dev_shell.sh idf.py -C examples/platforms/m5stack_tab5_esp32p4 -B /workspace/build/examples/m5stack_tab5_esp32p4 -DSDKCONFIG=/workspace/build/examples/m5stack_tab5_esp32p4/sdkconfig build`
   * 成功产出 `build/examples/m5stack_tab5_esp32p4/flash_args` 与 `m5stack_tab5_esp32p4.bin`，确认生成的 `sdkconfig` 中 `CONFIG_SPIRAM_SPEED=200` 生效，`esptool image-info` 确认 `Project name` 为完整 `m5stack_tab5_esp32p4`（无截断），`main` 与主库自有源码零编译告警。
   * 验证非法 App 拦截：传入 `-DMCUI_EXAMPLE_APP=nonexistent` 配置失败并列出 `l1_hello_world`。
3. **1280×720 横屏无头仿真与依赖检查**：
   * 确认 `build/examples/m5stack_tab5_esp32p4/dependencies.lock` 中仅包含 `idf` 与 `M5GFX`（无 `espressif/i2c_bus`、`espressif/esp_codec_dev`）。
   * 若宿主机检测到已连接 Tab5 实机，可执行烧录并采集 5 秒串口遥测；若未连接 Tab5 实机，如实注明即可，不作为阻塞项。
4. **白名单与 Git 整洁检查**：
   * 本轮新增/修改文件严格落在 §2 白名单 8 个文件内（工作区中由 Architect 预先创建的 `docs/specs/47-platform-m5stack-tab5-esp32p4.md` 保持原样不触碰；验证完毕后清理 `examples/platforms/m5stack_tab5_esp32p4/managed_components/`，严禁残留构建产物）。

---

## 6. 变更日志（Changelog）

* **2026-11-28**：初稿冻结为 `Ready`。
* **2026-11-28（Blocker 裁决 #1）**：采纳方案 1。保留上游无补丁 `M5GFX` 固定提交 `d91077b9a607b59404e4e4a49f775c792bfae382`，在 §3.4 第 3 项明确允许上游 `Panel_DSI` 分配 `num_fbs = 2` 两块 DPI 帧缓冲（计入 PSRAM 占用），示例仅向首块 `config_detail().buffer` 提交脏区且不换页。
* **2026-11-28（Blocker 裁决 #2）**：采纳方案 2。保留上游固定提交 `d91077b9a607b59404e4e4a49f775c792bfae382`，彻底移除 `LGFX_Sprite` 与 `display_.display()` 调用：初始化通过 `init_impl(true, false)` 跳过 M5GFX 清屏回写，首次全屏清黑直接 `memset + esp_cache_msync(scanout_buffer)`，软件回退改用纯 CPU 旋转循环写入首块 `scanout_buffer` 并对物理目标区间执行 `esp_cache_msync`，零 C++ UB 且更简洁。
* **2026-11-28（Blocker 裁决 #3）**：采纳方案 1。ESP-IDF 5.4 下 `CONFIG_SPIRAM_SPEED_200M` 依赖 `CONFIG_IDF_EXPERIMENTAL_FEATURES=y`；在 §3.3 补充 `CONFIG_IDF_EXPERIMENTAL_FEATURES=y`，并在 §5 第 2 项明确核对生成 `sdkconfig` 中的 `CONFIG_SPIRAM_SPEED=200`。
