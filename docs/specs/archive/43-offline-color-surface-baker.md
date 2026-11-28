# Spec 43: 离线彩色 `SurfaceView` 资产烘焙工具（`tools/asset_baker/bake_image.py`）

* **Spec 编号**：`43-offline-color-surface-baker`
* **状态**：`Accepted`
* **所属阶段**：v1.11 — Tooling & Asset Pipeline
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `tools/asset_baker/bake_icon.py`（参照现有 CLI 风格、C++ 标识符校验与零依赖标准库 PNG 解码实现）
  4. `tests/unit/test_bake_icon.py`（参照现有 Python 单测风格）
  5. `include/mooncake_ui/render/types.h` 与 `include/mooncake_ui/render/surface.h`
  6. 本 Spec（`docs/specs/43-offline-color-surface-baker.md`）
* **依赖的已验收 Spec**：无硬前置依赖（纯宿主机离线工具）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 背景与动机
`tools/asset_baker/` 目前提供 `bake_font.py`（1/4-bit `BitmapFont`）与 `bake_icon.py`（1/4/8-bit `AlphaMaskAsset`），缺少将彩色位图离线烘焙为 C++20 `mcui::render::SurfaceView`（`kRgb565`、`kRgb565Swapped`、预乘 `kArgb8888`）的标准工具。补齐该工具后，嵌入式项目可在零第三方 Python 依赖的构建环境中直接生成与面板字节序匹配的静态彩色资产。

### 本阶段范围
1. 新增 `tools/asset_baker/bake_image.py`（仅使用 Python 3 标准库，零 `pip` / Pillow 依赖）：
   * 支持输入格式：`png`（8-bit 非交错灰度/RGB/灰+Alpha/RGBA）、`pam`（Netpbm `P7`，`MAXVAL 255`，`DEPTH` 1/2/3/4）、`ppm`（二进制 `P6`，`MAXVAL 255`）。
   * 支持输出像素格式（`--pixel-format`）：`rgb565`、`rgb565_swapped`、`argb8888`（预乘 Alpha），编码公式与 `mcui::render::Color` 比特级一致。
   * 支持可选背景预合成（`--bg RRGGBB`）：将含透明通道图像按四舍五入 `SrcOver` 合成到不透明背景后输出 `rgb565` / `rgb565_swapped`；若图像含 `a < 255` 像素且未提供 `--bg` 而目标为 RGB565，明确报错拒绝静默丢弃透明度。
   * 输出自包含 C++20 头文件（`#pragma once`、`#include <cstdint>`、`#include "mooncake_ui/render/surface.h"`、`inline constexpr uint16_t/uint32_t <name>Data[]` 与 `inline constexpr mcui::render::SurfaceView <name>{...}`）。
2. 新增 `tests/unit/test_bake_image.py`（`unittest` 零外部依赖），覆盖 PNG / PAM / PPM 解析、三种输出格式编码比特级校验、`--bg` 透明预合成、无 `--bg` 拒绝透明转 RGB565、标识符与非法输入校验，以及生成头文件的真实 C++20 编译校验（参照 `test_bake_icon.py`）。

### 明确非目标（Non-Goals）
* **不修改**任何 C++ 库本体（`include/`、`src/`、`backends/`、`CMakeLists.txt`）或现有 `bake_icon.py` / `bake_font.py`。
* **不引入**任何第三方 Python 包依赖（严禁 `import PIL` / `numpy`）。
* **不支持** 16-bit 通道、Adam7 交错 PNG、调色板 PNG（color type 3）或运行期图片压缩格式（如 QOI/JPEG）。
* **不修改** `docs/ARCHITECTURE.md`、`docs/api/`、`skills/` 或 `AGENTS.md`（由 Architect 在验收后统一同步）。

---

## 2. 目录与文件清单（精确白名单）

仅允许新增以下 2 个文件（严禁修改或新增白名单外文件）：

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `tools/asset_baker/bake_image.py` | 新增 | 零外部依赖 Python 3 离线彩色 `SurfaceView` 烘焙工具 |
| `tests/unit/test_bake_image.py` | 新增 | 完整 Python `unittest` 与生成头文件 C++20 编译及像素校验单测 |

---

## 3. CLI 契约、编码公式与生成头文件格式

### 3.1 CLI 参数
```text
python3 tools/asset_baker/bake_image.py <input> <output>
  [--input-format {png,pam,ppm}]
  [--pixel-format {rgb565,rgb565_swapped,argb8888}]   # 默认 rgb565
  [--name <cpp_identifier>]                           # 默认 kBakedImage
  [--bg <RRGGBB>]                                     # 可选 6 位十六进制背景色，用于透明图合成至 RGB565
```

* `--input-format` 省略时根据 `input` 扩展名（`.png` / `.pam` / `.ppm`，大小写不敏感）推断；无法推断时以 `parser.error(...)` 退出。
* `--name` 校验规则与 `bake_icon.py` 的 `validate_name` 对齐：必须为 ASCII 合法标识符、不以 `_` 开头、不含 `__`、非 C++20 关键字/替代运算符（同 `bake_icon.py` 的 `CPP_KEYWORDS`），且不得命中以下显式闭合保留名集合（以本闭合清单为唯一裁决依据）：`mcui`、`std`、`size_t`、`ptrdiff_t`、`nullptr_t`、`max_align_t`、`int8_t`、`int16_t`、`int32_t`、`int64_t`、`uint8_t`、`uint16_t`、`uint32_t`、`uint64_t`、`intptr_t`、`uintptr_t`、`intmax_t`、`uintmax_t`、`NULL`、`INT8_MIN`、`INT8_MAX`、`INT16_MIN`、`INT16_MAX`、`INT32_MIN`、`INT32_MAX`、`INT64_MIN`、`INT64_MAX`、`UINT8_MAX`、`UINT16_MAX`、`UINT32_MAX`、`UINT64_MAX`、`SIZE_MAX`、`PTRDIFF_MIN`、`PTRDIFF_MAX`、`INTPTR_MIN`、`INTPTR_MAX`、`UINTPTR_MAX`、`INTMAX_MIN`、`INTMAX_MAX`、`UINTMAX_MAX`。
* 宽高范围必须满足 `1 <= width <= 32767` 且 `1 <= height <= 32767`（适配 `int16_t` 且满足 `stride_bytes = width * bpp` 不溢出 `int32_t`）。

### 3.2 输入解析契约
所有输入解析后统一规范为行优先 RGBA 字节流（每像素 4 字节 `(r, g, b, a)`，范围 `0..255`）：
1. **PNG**（仅限 `depth == 8`、`interlace == 0`、`compression == 0`、`filter == 0`、`color in {0, 2, 4, 6}`）：
   * 必须校验签名、chunk CRC32、IHDR/IDAT/IEND 完整性与解压缩后字节数；支持全部 5 种行滤波（`0..4`）。
   * 通道映射：`0 (Gray)` -> `(g, g, g, 255)`；`2 (RGB)` -> `(r, g, b, 255)`；`4 (Gray+A)` -> `(g, g, g, a)`；`6 (RGBA)` -> `(r, g, b, a)`。
2. **PAM (`P7`)**：
   * 首行为 `P7`；逐行解析 `WIDTH`、`HEIGHT`、`DEPTH`、`MAXVAL`、`TUPLTYPE`（允许 `#` 注释行），以 `ENDHDR` 结束头部。
   * 要求 `MAXVAL == 255`、`DEPTH in {1, 2, 3, 4}`；若存在 `TUPLTYPE`，须与 `DEPTH` 匹配（`1: GRAYSCALE`, `2: GRAYSCALE_ALPHA`, `3: RGB`, `4: RGB_ALPHA`）；剩余裸像素字节长度必须严格等于 `width * height * depth`。
3. **PPM (`P6`)**：
   * 魔数 `P6`，跳过空白与 `#` 注释解析 `width`、`height`、`maxval`（要求 `maxval == 255`），紧接单个空白字节后剩余裸像素字节长度必须严格等于 `width * height * 3`（`a = 255`）。

### 3.3 像素编码公式（与 `mcui::render::Color` 比特级一致）
* **透明预合成（提供 `--bg RRGGBB` 且输出为 `rgb565` / `rgb565_swapped` 时）**：
  * `r = (r * a + bg_r * (255 - a) + 127) // 255`（`g`、`b` 同理）。
* **未提供 `--bg` 且输出为 `rgb565` / `rgb565_swapped` 时**：
  * 若存在任意像素 `a < 255`，抛出 `ValueError` 并提示使用 `--bg RRGGBB` 或 `--pixel-format argb8888`。
* **`rgb565`**：`v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)`（`uint16_t`）。
* **`rgb565_swapped`**：`((v << 8) | (v >> 8)) & 0xffff`（`uint16_t`）。
* **`argb8888`**（预乘 Alpha，与 `Color::ToPremulArgb8888()` 严格一致）：
  * `pr = (r * a + 127) // 255`、`pg = (g * a + 127) // 255`、`pb = (b * a + 127) // 255`
  * `(a << 24) | (pr << 16) | (pg << 8) | pb`（`uint32_t`）。

### 3.4 生成头文件格式
```cpp
#pragma once

#include <cstdint>

#include "mooncake_ui/render/surface.h"

inline constexpr uint16_t kBakedImageData[] = {
    0xf800, 0x07e0,
};
inline constexpr mcui::render::SurfaceView kBakedImage{
    kBakedImageData, 2, 1, 4, mcui::render::PixelFormat::kRgb565};
```
* `rgb565_swapped` 使用 `uint16_t`、`stride_bytes = width * 2`、`mcui::render::PixelFormat::kRgb565Swapped`。
* `argb8888` 使用 `uint32_t`（`0x{:08x}` 格式）、`stride_bytes = width * 4`、`mcui::render::PixelFormat::kArgb8888`。
* 所有生成文件换行符统一为 `\n`，每行数组元素排列整洁（不超过 100 列）。
* **编译保证前提**：§3.1 的闭合保留名清单为 CLI 层常见冲突防护；生成头文件的 C++20 编译保证以调用方传入的 `--name` 不与 `<cstdint>`、`surface.h` 或宿主工程中的其余宏/声明冲突为前提，CLI 不要求超出 §3.1 闭合清单穷举全部标准库宏。

---

## 4. 边界条件与错误处理

* 坏签名、坏 CRC、截断数据、非法宽高（`<= 0` 或 `> 32767`）、不支持的 PNG 颜色类型/交错/位深、非 `255` 的 PAM/PPM `MAXVAL`、非法 `--bg` 格式（非 6 位十六进制）或非法 C++ 标识符均以非零退出码报错，且不留残缺输出文件（先在内存完成解析与编码后再写输出文件）。
* 严禁在 `tools/asset_baker/bake_image.py` 与 `tests/unit/test_bake_image.py` 中写废话注释（遵守 `AGENTS.md` §3.1）。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **Python 单元测试**：
   * `python3 -m unittest tests/unit/test_bake_image.py` 与 `python3 -m unittest tests/unit/test_bake_icon.py` 全部绿灯。
2. **新增单测覆盖要求（`tests/unit/test_bake_image.py`）**：
   * PNG（Gray/RGB/GrayA/RGBA + 滤波）、PAM（Depth 1/2/3/4 含注释行）、PPM（P6 含注释行）解析与像素精确比对。
   * `rgb565`、`rgb565_swapped`、`argb8888`（含半透明预乘舍入边界）比特级一致校验。
   * `--bg RRGGBB` 合成透明图到 RGB565，以及未提供 `--bg` 时透明图转 RGB565 明确报错且不产生输出文件。
   * 将生成的三种格式头文件包含进临时 C++20 测试程序，用宿主 C++ 编译器（`-std=c++20 -Wall -Wextra -fno-exceptions -fno-rtti -Iinclude`）零警告编译并运行断言：`SurfaceView::Valid()` 为 `true`、宽高/stride/format 正确、像素值与 `mcui::render::Color::ToRgb565()` / `ToRgb565Swapped()` / `ToPremulArgb8888()` 逐像素一致。
3. **代码与协议红线自检**：
   * `git status --short` 仅新增 §2 白名单中的 2 个文件（加本 Spec），无临时产物残留。
   * 遵守 `AGENTS.md` §3.1 极简不变量注释规则。

---

## 6. 变更日志（Changelog）

* **2026-11-28**：初稿冻结为 `Ready`（响应 C152 离线彩色 `SurfaceView` 烘焙需求）。
* **2026-11-28**：采纳 `[SPEC_BLOCKER]` 方案 1，在 §3.1 `--name` 保留名列表中补充 `std`，避免与 `<cstdint>` 引入的 `std` 命名空间冲突。
* **2026-11-28**：采纳二次 `[SPEC_BLOCKER]` 方案 1，在 §3.1 将 `--name` 保留名收口为显式闭合清单（覆盖 `<cstdint>`/`<cstddef>` 全局定宽整数/指针/尺寸类型名与标准极限宏名），并明确以该闭合清单为唯一校验依据。
* **2026-11-28**：采纳三次 `[SPEC_BLOCKER]` 方案 2，在 §3.4 明确编译保证以调用方传入与必含头文件声明/宏兼容的 `--name` 为前提，保持 §3.1 闭合清单不变。
