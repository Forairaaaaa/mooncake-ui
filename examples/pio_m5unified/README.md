1. 在仓库根目录运行 `DOCKER_CONTEXT=orbstack docker compose -f docker/compose.yml build dev` 构建镜像。
2. 运行 `DOCKER_CONTEXT=orbstack ./tools/dev_shell.sh pio run -d examples/pio_m5unified -e m5stack-core2`，S3 将环境名换为 `esp32-s3`。
3. 参照 [烧录指南](../../docker/README.md) 设置 `SERIAL_PORT`，运行 `./tools/flash_host.sh --pio examples/pio_m5unified/.pio/build/m5stack-core2 --port "$SERIAL_PORT"`，S3 换用对应目录并追加 `--chip esp32s3`。
