# Spec 06: PlatformIO 库打包与统一 ESP-IDF / PlatformIO Docker 开发环境

* **Spec 编号**：`06-pio-and-docker-dev`
* **状态**：`Accepted`
* **目标阶段**：Phase 6（双生态打包与 OrbStack 统一容器构建环境）
* **依赖的已验收 Spec**：`05-esp-idf-component`（`Accepted`）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/specs/05-esp-idf-component.md`
* **编码约束提醒**：Google C++20（`-fno-exceptions -fno-rtti`）、**非 `examples/` 严禁写任何注释**（C/C++ 源码与头文件保持零注释）、严禁引入 GPL 依赖、不破坏宿主机 `headless` 与 `wasm` 构建。

## 1. 范围与非目标

### 本阶段必须交付
1. **PlatformIO 库清单（根目录 `library.json`）**：
   * 使 `mooncake-ui` 仓库根目录同时作为标准 PlatformIO 库被下游项目直接引用（MIT License，`frameworks: ["arduino", "espidf"]`，`platforms: "*"`）。
   * 配置 `build.includeDir` / `build.flags`（仅 `-Iinclude` 与 `-Ibackends/m5gfx`，**不注入 `-std=gnu++20`**，C++20 标准由示例与下游工程自行配置）与 `build.srcFilter`（仅编入 `src/render/`、`src/core/`、`src/kit/`，排除 `backends/headless/`、`backends/wasm/`、`examples/`、`tests/`）。
2. **统一 ESP-IDF + PlatformIO Docker 环境（`docker/` + `tools/`，适配 macOS OrbStack）**：
   * `docker/Dockerfile`：基于官方 `espressif/idf:v5.4` 镜像；在独立虚拟环境 `/opt/pio-venv` 中安装 `platformio` 并将 `pio` 软链到 `/usr/local/bin/pio`，彻底隔离 ESP-IDF 与 PlatformIO 的 Python 依赖；同步安装 `clang-format` 与基础构建工具。
   * `docker/compose.yml`：将仓库根目录挂载到 `/workspace`，配置持久化缓存卷 `mcui_pio_cache`（`/root/.platformio`）与 `mcui_idf_cache`（`/root/.cache/esp-idf-components`），并配置 `extra_hosts: ["host.docker.internal:host-gateway"]` 以便 OrbStack/Linux 统一支持 RFC2217 串口透传。
   * `tools/dev_shell.sh`：一键进入容器交互 shell 或在容器内执行单条构建命令（如 `./tools/dev_shell.sh idf.py build`、`./tools/dev_shell.sh pio run`）。
   * `tools/flash_host.sh`：面向 macOS 宿主机的极简烧录辅助脚本，统一消费 ESP-IDF `<build_dir>/flash_args` 或 PlatformIO 构建后导出的 `<env_dir>/flash_args`，通过宿主机外部进程 `esptool.py`（或 `python3 -m esptool`）走 `/dev/cu.*` 烧录（支持首次全量烧录，零容器 USB 驱动折腾）。
   * `docker/README.md`：简明说明 OrbStack 下构建、宿主机烧录（通道 A）与 RFC2217 容器内烧录监控（通道 B）步骤。
3. **PlatformIO M5Unified 示例工程（`examples/pio_m5unified/`，允许简洁引导注释）**：
   * `examples/pio_m5unified/platformio.ini`：锁定官方 `platform = espressif32@8.0.0`（GCC 14.2 完整 C++20 支持），提供 `m5stack-core2`（`esp32`）与 `esp32-s3` 两个 env，配置 `extra_scripts = post:export_flash_args.py` 在构建后将完整烧录参数与地址写入 `.pio/build/<env>/flash_args`。
   * `examples/pio_m5unified/src/main.cpp`：Arduino `setup()` / `loop()` 入口，基于 `M5.begin()` 动态适配屏幕尺寸，以 `RenderMode::kPartialStrip` + `M5GfxBackend`（`use_dma = false, byte_swap_565 = true`）运行 L1+L2+L3 交互与串口性能遥测。
   * `examples/pio_m5unified/README.md`：3 行容器构建与烧录说明。
4. **授权修复 ESP32 GCC 13/14 交叉编译兼容性（`src/core/observable.cc`）**：
   * 修复 `ObservableBase::NotifyAll()` 在 ESP-IDF GCC 下的 `-Werror=dangling-pointer` 告警（保留告警检查不关闭诊断，同时保持 `test_observable` 全部重入与双向析构安全行为不变）。

### 本阶段明确不做（Non-Goals）
* 除上述授权修复的 `src/core/observable.cc` 外，不修改 `include/`、`src/`、`backends/` 的其他 C++ 逻辑。
* 不把任何设备串口路径（如 `/dev/cu.usbserial-xxx`）硬编码进 `docker/compose.yml` 或示例源码。
* 不在仓库内提交 `.pio/`、`build/` 或镜像缓存文件（更新 `.gitignore` 补充忽略 `.pio/`）。

## 2. 目录与文件清单

```text
mooncake-ui/
├── .gitignore                              (更新: 补充忽略 .pio/)
├── library.json                            (新增: PlatformIO 库清单)
├── docker/
│   ├── Dockerfile                          (新增: espressif/idf:v5.4 + 独立 /opt/pio-venv)
│   ├── compose.yml                         (新增: 持久化缓存卷 + host.docker.internal)
│   └── README.md                           (新增: OrbStack 构建与双通道烧录指南)
├── tools/
│   ├── dev_shell.sh                        (新增: 一键容器 shell / 命令执行脚本)
│   └── flash_host.sh                       (新增: macOS 宿主机快速烧录脚本)
└── examples/pio_m5unified/
    ├── platformio.ini                      (新增: m5stack-core2 / esp32-s3 构建配置)
    ├── README.md                           (新增)
    └── src/
        └── main.cpp                        (新增: PlatformIO + M5Unified L1+L2+L3 示例)
```

## 3. 冻结的配置与脚本契约

### 3.1 根目录 `library.json`

```json
{
  "name": "mooncake-ui",
  "version": "0.1.0",
  "description": "Three-layer progressive C++20 graphics and UI library for MCUs",
  "license": "MIT",
  "frameworks": ["arduino", "espidf"],
  "platforms": "*",
  "headers": [
    "mooncake_ui/render/compositor.h",
    "mooncake_ui/core/behaviors.h",
    "mooncake_ui/kit/builder.h",
    "m5gfx_backend.h"
  ],
  "build": {
    "includeDir": "include",
    "srcDir": "src",
    "srcFilter": ["+<render/>", "+<core/>", "+<kit/>"],
    "flags": [
      "-Iinclude",
      "-Ibackends/m5gfx"
    ]
  }
}
```

* **注意**：PlatformIO 在库内 `flags` 中使用 `-Ibackends/m5gfx` 暴露通用 `m5gfx_backend.h`，不向 `srcFilter` 混入 `backends/headless/` 或 `backends/wasm/`；C++20 标志由示例工程的 `platformio.ini` 显式配置（避免强制覆盖宿主工程的 `-std` 选项引发冲突）。

### 3.2 `docker/Dockerfile` 与 `docker/compose.yml`

* **Dockerfile**：
  * `FROM espressif/idf:v5.4`
  * 安装 `python3-venv` 与 `clang-format`（清理 apt 缓存控制镜像体积）。
  * 创建独立 venv `/opt/pio-venv`，安装 `platformio`，将 `/opt/pio-venv/bin/pio` 与 `/opt/pio-venv/bin/platformio` 软链至 `/usr/local/bin/`。
  * 设置 `ENV PLATFORMIO_CORE_DIR=/root/.platformio`、`ENV IDF_COMPONENT_CACHE_PATH=/root/.cache/esp-idf-components`、`WORKDIR /workspace`。
* **compose.yml**：
  * 服务名 `dev`，`build: { context: .., dockerfile: docker/Dockerfile }`，`image: mooncake-ui-dev:latest`。
  * `volumes`: `..:/workspace`、`mcui_pio_cache:/root/.platformio`、`mcui_idf_cache:/root/.cache/esp-idf-components`。
  * `extra_hosts: ["host.docker.internal:host-gateway"]`，`stdin_open: true`，`tty: true`。

### 3.3 `tools/dev_shell.sh` 与 `tools/flash_host.sh`

* `tools/dev_shell.sh`：
  * POSIX `sh` 或 `bash`（`set -eu`），自动定位仓库根目录。
  * 无参数时执行 `docker compose -f docker/compose.yml run --rm dev bash`；有参数时执行 `docker compose -f docker/compose.yml run --rm dev "$@"`。
* `tools/flash_host.sh`：
  * 参数：`tools/flash_host.sh --idf <build_dir> --port <serial_port> [--baud 921600] [--chip esp32]` 或 `tools/flash_host.sh --pio <env_dir> --port <serial_port> [--baud 921600] [--chip esp32]`，支持 `--help`。
  * `--idf` 与 `--pio` 两种模式均校验目标目录下 `flash_args` 存在，切换至该目录后调用宿主机外部工具 `esptool.py`（或 `python3 -m esptool`）按 `@flash_args` 烧录（支持首次全量烧录）；未安装 `esptool` 时给出清晰安装提示并非零退出。

### 3.4 `examples/pio_m5unified/platformio.ini`

* 锁定 `platform = espressif32@8.0.0`（GCC 14.2），包含 `[env:m5stack-core2]`（`board = m5stack-core2`、`framework = arduino`）与 `[env:esp32-s3]`（通用 S3 参考配置）。
* 两者均配置 `extra_scripts = post:export_flash_args.py` 生成标准 `.pio/build/<env>/flash_args`（包含 `FLASH_EXTRA_IMAGES` 的 bootloader/partitions/boot_app0 与主应用镜像偏移及 flash 参数），启用 C++20（`build_unflags = -std=gnu++11`、`build_flags = -std=gnu++20 -Wall -Wextra -fno-exceptions -fno-rtti`），`lib_deps = m5stack/M5Unified` 及本地相对路径 `file://../..` 引用 `mooncake-ui`。

## 4. 边界条件与错误处理

* **宿主机回归零破坏**：PC 端 `headless` 与 `wasm` 预设编译、10 组单元测试与零注释红线必须 100% 保持通过。
* **脚本健壮性**：`tools/dev_shell.sh` 与 `tools/flash_host.sh` 通过 `bash -n` / `sh -n` 语法检查，参数缺失或文件不存在时给出明确错误信息而非静默失败。
* **JSON/YAML 合法性**：`library.json` 与 `docker/compose.yml` 必须通过语法解析校验。

## 5. 验收标准（Acceptance Criteria）

1. **宿主机与风格回归**：
   * `cmake --preset headless && cmake --build --preset headless --clean-first` 零警告通过。
   * `ctest --preset headless --output-on-failure` 全部 10 组单测通过。
   * 除 `examples/` 外，全部 C/C++ 源文件与头文件 **0 条注释**。
2. **配置文件与脚本核验**：
   * `python3 -m json.tool library.json` 校验通过。
   * `sh -n tools/dev_shell.sh`、`sh -n tools/flash_host.sh` 与 `./tools/flash_host.sh --help` 通过。
   * `docker compose -f docker/compose.yml config`（若本机 `docker` 可用）校验通过。
3. **容器实测（若当前环境 `docker` / OrbStack 可用）**：
   * 构建 `mooncake-ui-dev:latest` 镜像，在容器内验证 `idf.py --version` 与 `pio --version` 共存无冲突；进一步在容器内对 `examples/esp_idf_m5unified`（`esp32`）或 `examples/pio_m5unified`（`m5stack-core2`）执行真实交叉编译验证。若当前沙箱无 Docker daemon 权限，则由 Owner 在本机 OrbStack 执行上述命令完成最终验收。

## 6. 变更日志（Changelog）

* **2026-11-21（Accepted）**：架构侧完成 Phase 6 全项实测验收（宿主机 `headless` / `wasm` 零警告编译、10/10 单元测试全绿、JSON/脚本/零注释检查全通过、`observable.cc` RAII 修复消除 GCC `-Werror=dangling-pointer`；M5Stack Core2 实机烧录与 RFC2217 遥测实测 48.3–50.4 FPS、单帧渲染 1.3–2.8 ms），状态更新为 `Accepted`。
* **2026-11-21（Rev 2 — 裁决 4 项 `[SPEC_BLOCKER]`）**：
  1. 统一 §1.1 与 §3.1：`library.json` 不注入 `-std=gnu++20`，C++20 标志由示例与下游工程配置。
  2. 统一 `--pio` 与 `--idf` 烧录产物契约：`examples/pio_m5unified/` 通过 `post:export_flash_args.py` 生成标准 `<env_dir>/flash_args`（含完整引导程序/分区表/应用偏移），由 `tools/flash_host.sh` 统一消费。
  3. 同步更新 `AGENTS.md` §4 明确库本体（MIT）与外部独立宿主工具（`esptool`）及可选示例框架（Arduino-ESP32）的协议边界，并将 `examples/pio_m5unified/platformio.ini` 锁定为支持 C++20 的 `platform = espressif32@8.0.0`。
  4. 授权修复 `src/core/observable.cc` 在 ESP-IDF GCC 13/14 下的 `-Werror=dangling-pointer` 告警（不关闭编译告警，保持重入与双向析构安全并回归 `test_observable` 与 ESP32 交叉编译）。
* **2026-11-21（Rev 1）**：冻结 Phase 6 PlatformIO `library.json`、`espressif/idf:v5.4` + 独立 `/opt/pio-venv` 统一 Docker 环境、`dev_shell.sh`/`flash_host.sh` 辅助脚本与 `examples/pio_m5unified/` 示例规格，状态设为 `Ready`。
