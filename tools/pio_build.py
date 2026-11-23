from pathlib import Path

Import("env", "pio_lib_builder")

modules = {
    "MCUI_RENDER_VECTOR": ("vector_path.cc vector_rasterizer.cc", ""),
    "MCUI_RENDER_EFFECTS": ("effects.cc", ""),
    "MCUI_RENDER_TTF": ("ttf_font.cc", "stb"),
    "MCUI_RENDER_CODEC_QOI": ("codec_qoi.cc", ""),
    "MCUI_RENDER_CODEC_PNG": ("codec_png.cc", "pngdec"),
    "MCUI_RENDER_CODEC_JPEG": ("codec_jpeg.cc", "jpegdec"),
    "MCUI_RENDER_CODEC_GIF": ("codec_gif.cc", "animatedgif"),
}

defines = env.get("CPPDEFINES", [])
if isinstance(defines, dict):
    defines = list(defines.items())

active = set()
normalized = []
for define in defines:
    if isinstance(define, (tuple, list)):
        name, value = define
    else:
        name, _, value = define.partition("=")
    if name not in modules:
        normalized.append(define)
        continue
    if value is None or value == "":
        active.add(name)
    else:
        try:
            if int(str(value), 0) != 0:
                active.add(name)
        except ValueError:
            active.add(name)

env.Replace(CPPDEFINES=normalized)
source_filter = pio_lib_builder._manifest["build"]["srcFilter"]
third_party = Path(pio_lib_builder.path) / "third_party"
for name, (sources, vendor) in modules.items():
    if name not in active:
        continue
    env.AppendUnique(CPPDEFINES=[(name, 1)])
    source_filter.extend(f"+<src/render/{source}>" for source in sources.split())
    if vendor:
        include_path = str(third_party / vendor)
        env.AppendUnique(CPPPATH=[include_path], CCFLAGS=[f"-isystem{include_path}"])

if "MCUI_RENDER_CODEC_PNG" in active:
    sources = "adler32 crc32 inffast inflate inftrees zutil"
    source_filter.extend(f"+<third_party/pngdec/{stem}.c>" for stem in sources.split())
    env.AppendUnique(CPPDEFINES=["Z_SOLO", "Z_PREFIX"])

    def build_inflate_object(build_env, source):
        flags = list(build_env.get("CCFLAGS", [])) + ["-w"]
        return build_env.Object(source, CCFLAGS=flags)[0]

    env.AddBuildMiddleware(build_inflate_object, str(Path("**/third_party/pngdec/*.c")))
