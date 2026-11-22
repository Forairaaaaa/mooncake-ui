from pathlib import Path
from shutil import copyfile

Import("env")


def export_flash_args(target, source, env):
    output = Path(target[0].get_abspath())
    build_dir = output.parent
    image_dir = build_dir / "flash_images"
    image_dir.mkdir(exist_ok=True)

    board = env.BoardConfig()
    args = [
        f"--flash_mode {env.subst('${__get_board_flash_mode(__env__)}')}",
        f"--flash_freq {env.subst('${__get_board_f_image(__env__)}')}",
        f"--flash_size {board.get('upload.flash_size', 'detect')}",
        f"{env.subst('$ESP32_APP_OFFSET')} {Path(source[0].get_abspath()).name}",
    ]
    for node, (offset, _) in zip(source[1:], env.get("FLASH_EXTRA_IMAGES", [])):
        image = image_dir / f"{offset}.bin"
        copyfile(node.get_abspath(), image)
        args.append(f"{offset} {image.relative_to(build_dir).as_posix()}")

    pending = output.with_suffix(".tmp")
    pending.write_text("\n".join(args) + "\n", encoding="utf-8")
    pending.replace(output)


firmware = env.subst("$BUILD_DIR/${PROGNAME}.bin")
extra_images = [env.subst(str(path)) for _, path in env.get("FLASH_EXTRA_IMAGES", [])]
flash_args = env.Command("$BUILD_DIR/flash_args", [firmware, *extra_images], export_flash_args)
env.AlwaysBuild(flash_args)
env.Default(flash_args)
