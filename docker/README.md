# OrbStack 开发环境

启动 OrbStack，在仓库根目录运行。以下命令使用 OrbStack 的 Docker context 和共享工作区 `/workspace`。

```sh
export DOCKER_CONTEXT=orbstack
docker compose -f docker/compose.yml build dev
./tools/dev_shell.sh idf.py -C examples/esp_idf_m5unified set-target esp32
./tools/dev_shell.sh idf.py -C examples/esp_idf_m5unified build
./tools/dev_shell.sh pio run -d examples/pio_m5unified -e m5stack-core2
```

运行 `./tools/dev_shell.sh` 可进入容器交互 shell。Linux 上使用当前 Docker context 即可。

## 通道 A · macOS 宿主机烧录

在宿主机的 Python 虚拟环境中运行 `python3 -m pip install 'esptool>=4.8,<5'`。连接设备后，用 `ls /dev/cu.*` 查找串口，并将实际路径填入 `SERIAL_PORT`。两个构建目录都包含全量烧录所需的 `flash_args` 和镜像。

```sh
./tools/flash_host.sh --idf examples/esp_idf_m5unified/build --port "$SERIAL_PORT"
./tools/flash_host.sh --pio examples/pio_m5unified/.pio/build/m5stack-core2 --port "$SERIAL_PORT"
```

烧录 S3 时，将构建目录换成对应的 S3 产物目录，并加上 `--chip esp32s3`。

## 通道 B · 容器经 RFC2217 烧录与监控

在宿主机启动 RFC2217 服务，并保持该终端运行。使用 USB 转 UART 串口，且确保容器能访问宿主机的 4000 端口。 [ESP-IDF Docker 串口文档](https://docs.espressif.com/projects/esp-idf/en/v5.4/esp32/api-guides/tools/idf-docker-image.html)

```sh
esp_rfc2217_server.py -p 4000 "$SERIAL_PORT"
```

在另一个终端设置相同的 Docker context，然后选择 ESP-IDF 或 PlatformIO 流程。PlatformIO 监控 Core2 时将 DTR 和 RTS 设为非活动状态，避免连接时进入下载模式。

```sh
PORT_URL='rfc2217://host.docker.internal:4000?ign_set_control'
./tools/dev_shell.sh idf.py -C examples/esp_idf_m5unified -p "$PORT_URL" flash monitor
./tools/dev_shell.sh pio run -d examples/pio_m5unified -e m5stack-core2 -t upload --upload-port "$PORT_URL"
./tools/dev_shell.sh pio device monitor -d examples/pio_m5unified -e m5stack-core2 \
  --dtr 0 --rts 0 --port "$PORT_URL"
```
