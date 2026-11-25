# 开发、仿真与真机烧录指南（DEVELOPMENT）

本文档统一收纳本机单元测试、WASM 网页仿真工作台、OrbStack Docker 交叉编译以及真机烧录监控流程。

## 1. 本机无头构建与单元测试

无需任何外部依赖，在仓库根目录直接运行：

```sh
cmake --preset headless
cmake --build --preset headless --clean-first
ctest --preset headless --output-on-failure
```

各无头示例（如 `l1_basic_dial`、`l1_nineslice_demo`、`l1_showcase`、`l2_headless_panel`、`l3_settings_demo`、`l3_widgets_showcase` 等）均生成于 `build/headless/`，可传入输出目录导出渲染 PNG、脏区标注 PNG 与 JSON 诊断报告。

## 2. WASM 交互式网页工作台（项目内隔离 Emscripten）

Emscripten 仅安装于仓库内 `.tools/emsdk/`，不污染全局环境：

```sh
./tools/setup_emsdk.sh
source .tools/emsdk/emsdk_env.sh
cmake --preset wasm
cmake --build --preset wasm
python3 -m http.server 8080 -d build/wasm
```

浏览器打开 `http://localhost:8080` 即可交互调试 `l1_wasm_dial`（支持圆屏外壳、实体侧键、输出滑块、脏区红框开关与 `window.__mcui` 自动化接口）。

## 3. 统一 ESP-IDF + PlatformIO Docker 环境（macOS OrbStack）

启动 OrbStack，在仓库根目录构建并运行统一容器镜像（内置 ESP-IDF v5.4 与独立 `/opt/pio-venv` 中的 PlatformIO，Linux 上直接使用默认 Docker context 即可）：

```sh
export DOCKER_CONTEXT=orbstack
docker compose -f docker/compose.yml build dev

# ESP-IDF 构建（Core2 用 esp32，CoreS3/Dial/StopWatch 用 esp32s3）
./tools/dev_shell.sh idf.py -C examples/esp_idf_m5unified set-target esp32
./tools/dev_shell.sh idf.py -C examples/esp_idf_m5unified build

# PlatformIO 构建（Core2 用 m5stack-core2，S3 用 esp32-s3）
./tools/dev_shell.sh pio run -d examples/pio_m5unified -e m5stack-core2
```

直接运行 `./tools/dev_shell.sh` 可进入容器交互 shell。若本机已直接导出 ESP-IDF 5.2+ 环境，也可直接在 `examples/esp_idf_m5unified/` 下执行 `idf.py set-target esp32 && idf.py build flash monitor`。

## 4. 真机烧录与串口监控（双通道）

### 通道 A · macOS 宿主机直接烧录（推荐）

在宿主机 Python 环境中安装 `esptool`：

```sh
python3 -m pip install 'esptool>=4.8,<5'
```

连接设备后用 `ls /dev/cu.*` 确认串口并赋值给 `SERIAL_PORT`（ESP-IDF 与 PlatformIO 构建目录均包含全量烧录所需的 `flash_args`）：

```sh
./tools/flash_host.sh --idf examples/esp_idf_m5unified/build --port "$SERIAL_PORT"
./tools/flash_host.sh --pio examples/pio_m5unified/.pio/build/m5stack-core2 --port "$SERIAL_PORT"
```

烧录 ESP32-S3 时切换为对应 S3 构建目录并追加 `--chip esp32s3`。

### 通道 B · 容器经 RFC2217 烧录与串口监控（可选）

在宿主机终端启动 RFC2217 服务并保持运行（参考 [ESP-IDF Docker 串口文档](https://docs.espressif.com/projects/esp-idf/en/v5.4/esp32/api-guides/tools/idf-docker-image.html)）：

```sh
esp_rfc2217_server.py -p 4000 "$SERIAL_PORT"
```

在另一个终端中执行（PlatformIO 监控 Core2 时需加 `--dtr 0 --rts 0`，避免打开串口时触发下载模式复位）：

```sh
export DOCKER_CONTEXT=orbstack
PORT_URL='rfc2217://host.docker.internal:4000?ign_set_control'

./tools/dev_shell.sh idf.py -C examples/esp_idf_m5unified -p "$PORT_URL" flash monitor
./tools/dev_shell.sh pio run -d examples/pio_m5unified -e m5stack-core2 -t upload --upload-port "$PORT_URL"
./tools/dev_shell.sh pio device monitor -d examples/pio_m5unified -e m5stack-core2 \
  --dtr 0 --rts 0 --port "$PORT_URL"
```

## 5. 真机示例操作说明

`examples/esp_idf_m5unified` 与 `examples/pio_m5unified` 均通过 `M5.begin()` 自动识别板型与屏幕分辨率，默认采用内部 SRAM 32 行条带渲染并在屏幕与串口每秒输出 `fps`、`render_us`、`dirty_rects`、`dirty_ratio` 与剩余内部 SRAM：

* **触屏设备**：拖动输出滑条、点按开关、按住 Confirm 按钮 600 ms 确认。
* **实体按键**：`BtnA` / `BtnC` 移动焦点；`BtnB` 切换开关、进入/退出滑条调节或长按确认（调节滑条模式下 `BtnA` / `BtnC` 增减数值）。
