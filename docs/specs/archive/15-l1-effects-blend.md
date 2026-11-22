# Spec 15: L1 高阶混合模式、内置滤镜、真毛玻璃与 `CustomPixelPass`（`MCUI_RENDER_EFFECTS`）

* **Spec 编号**：15
* **状态**：`Accepted`
* **所属 Phase**：L1 v2 Phase 3（v0.9）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/L1_ARCHITECTURE.md`（Rev 2）、`docs/ARCHITECTURE.md`（v0.8）
* **依赖的已验收 Spec**：`docs/specs/archive/13-l1-v2-foundation.md`（v0.7 基线）；独立于 `MCUI_RENDER_VECTOR`（可单独开启，也可与 Spec 14 组合开启）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 本期范围
在 Spec 13 冻结的多格式 `Surface`、`RenderToSurface`、`RenderStatus` 与模块裁剪开关之上，实现完全可选、零堆分配、纯 MIT 许可的 L1 混合与像素后处理模块（由 `MCUI_RENDER_EFFECTS` 控制编译与链接）：

1. **高阶混合模式扩展（`BlendMode`）**：
   * 在 `kSrcOver` / `kSrc` 基础上新增 `kAdd`、`kMultiply`、`kScreen`、`kDstIn`、`kSrcIn`，统一支持 `BlitSurface` / `BlitTransform` / `AlphaMaskTransform`（以及在 `MCUI_RENDER_VECTOR=ON` 时同步支持 `FillPath` / `StrokePath`）。
   * 覆盖 `kRgb565`、`kRgb565Swapped`、预乘 `kArgb8888` 与 `kAlpha8` 四种目标像素格式，并冻结精确的整数化预乘混合公式。
2. **内置零堆滤镜工具库（`include/mooncake_ui/render/effects.h`）**：
   * **`FilterStackBlur`**：O(1)/像素可分离 StackBlur（支持 `kRgb565`、`kRgb565Swapped`、预乘 `kArgb8888`、`kAlpha8`，边界夹紧，使用调用方固定 `EffectsScratch`），直接支撑**显式局部离屏真毛玻璃**（`RenderToSurface` → 可选降采样 + `FilterStackBlur` → `BlitTransform` 双线性铺回 + 半透明叠色 + 高光边 + 颗粒噪点）。
   * **`FilterColorMatrix`**：4×5 浮点颜色矩阵变换（含 `Identity`、`BrightnessContrast`、`Saturation` 便捷构造，支持 `kRgb565`/`kRgb565Swapped`/`kArgb8888`）。
   * **`FilterNoiseOverlay`**：以设备绝对坐标 `(screen_origin.x + x, screen_origin.y + y)` 锚定的确定性单色微粒噪点（零条带接缝）。
3. **`CustomPixelPass` 可编程后处理管线与二维扩边契约**：
   * `Canvas::CustomPixelPass` 录制带 `read_radius`、`user_data` 与 `content_version` 的后处理指令。
   * **只读输入快照 + 中心输出隔离**：回调接收严格反映“本指令之前画面”的只读 `input` 快照（含二维扩边 halo）与仅限写入中心区的 `output`，严禁直接读可能已被污染的整帧缓冲。
   * **双向脏区传播**：`DirtyTracker` 在正向沿绘制顺序将背景脏区经 `read_radius` 传播到受影响的后处理输出区；`Compositor` 在反向为每个输出子块重放 `Expand(tile, R_total) ∩ screen` 的下层画面。
   * **DMA 所有权与条带一致守恒**：在 `kPartialStrip` 模式下，所有二维扩边工作面均从 `CompositorConfig::effects_scratch` 切分，最终仅将中心区紧密打包写入空闲 DMA 条带并执行 `Present`，绝不向 `IDisplayBackend` 传递带 halo 的子视图；同质量设置下 `kDirectBuffer` 与任意 `kPartialStrip` 逐字节一致。
   * **内置 `CustomPixelPass` 算子 `EffectsPassStackBlur`**：开箱即用的内联毛玻璃/背景模糊 Pass 回调，配合 `StackBlurPassParams` 直接接入 `Canvas::CustomPixelPass`。
4. **端到端验收示例（`examples/l1_effects_showcase/main.cc`）**：
   * **仅依赖 Core + `MCUI_RENDER_EFFECTS=ON`**（不依赖 `MCUI_RENDER_VECTOR` 或 Spec 16 TTF），在 `320×240` 上同屏展示：显式局部离屏真毛玻璃卡片、内联 `CustomPixelPass` 真毛玻璃卡片、`kAdd` 发光粒子、`kDstIn` 圆角裁切与 `kMultiply`/`kScreen` 混合标本；验证卡片外背景移动正确传入卡片内、4 帧直写与 `320×16` 双条带逐字节一致及第 4 帧稳态 `kIdle`。

### 1.2 明确非目标
* **不依赖 `MCUI_RENDER_VECTOR`**：`MCUI_RENDER_EFFECTS=ON` 且 `MCUI_RENDER_VECTOR=OFF` 必须独立编译、测试与运行全部滤镜与 `l1_effects_showcase`；同时开启两者时协同工作。
* **不实现运行时 TTF 字体与 PNG/JPEG/QOI 解码**（留待 Spec 16）。
* **不引入任何外部第三方滤镜库**，全部为原创纯 MIT C++20 实现，核心热路径零堆分配。
* **不改动 `MCUI_RENDER_EFFECTS=OFF` 时的 `DrawCmd` 体积、旧 API 签名及既有 L1/L2/L3 像素输出**。

---

## 2. 目录与文件清单

### 2.1 新增文件
* `include/mooncake_ui/render/effects.h` — `EffectsScratch`、`ColorMatrix`、`PixelPassContext`、`PixelPassFn`、`StackBlurPassParams` 及内置滤镜/Pass 函数声明（`#if defined(MCUI_RENDER_EFFECTS)`）
* `src/render/effects.cc` — `FilterStackBlur`、`FilterColorMatrix`、`FilterNoiseOverlay`、`EffectsPassStackBlur` 与高阶混合辅助实现（仅 `MCUI_RENDER_EFFECTS` 开启时编入）
* `tests/unit/test_effects.cc` — 混合模式、内置滤镜、双向脏区传播、二维扩边、DMA 契约与 scratch 耗尽专项单测（仅 `MCUI_RENDER_EFFECTS=ON` 时编译并注册至 CTest）
* `examples/l1_effects_showcase/main.cc` — 真毛玻璃 + 加法发光粒子 + 高阶混合 Headless 验收示例（仅 `MCUI_BUILD_HEADLESS=ON` 且 `MCUI_RENDER_EFFECTS=ON` 时构建）

### 2.2 修改文件
* `CMakeLists.txt` — `MCUI_RENDER_EFFECTS` 开启时将 `src/render/effects.cc` 加入 `mcui_render`（及 ESP-IDF `mcui_srcs`）；开启时注册 `test_effects` 与 `l1_effects_showcase`；关闭时彻底排除 `src/render/effects.cc`
* `include/mooncake_ui/render/types.h` — `#if defined(MCUI_RENDER_EFFECTS)` 下扩展 `BlendMode`（`kAdd`、`kMultiply`、`kScreen`、`kDstIn`、`kSrcIn`）
* `include/mooncake_ui/render/draw_cmd.h` — `#if defined(MCUI_RENDER_EFFECTS)` 下扩展 `CmdType::kCustomPass` 与 `DrawCmd::payload.custom_pass`
* `include/mooncake_ui/render/canvas.h` — `#if defined(MCUI_RENDER_EFFECTS)` 下增加 `Canvas::CustomPixelPass`
* `include/mooncake_ui/render/compositor.h` — `#if defined(MCUI_RENDER_EFFECTS)` 下在 `CompositorConfig` 增加 `effects_scratch`、`FrameStats` 增加 `effects_scratch_peak_bytes`（或在 `Compositor` 提供 `LastEffectsScratchPeakBytes()`），`RenderToSurface` 增加可选 `EffectsScratch` 重载/默认参数
* `src/render/display_list.cc` — `DrawCmdContentEquals` 支持 `kCustomPass`（绝不解引用上一帧 `user_data`）
* `src/render/dirty_tracker.cc` — 实现 `kCustomPass` 变更全边界刷新与**正向双向脏区传播**（含连续多个重叠 `kCustomPass`）
* `src/render/canvas.cc` — 实现 `Canvas::CustomPixelPass` 与扩展 `BlendMode` 合法性校验
* `src/render/compositor.cc` — 实现 `kCustomPass` 帧前 `effects_scratch` 容量预检（超限在首个 `BeginFrame`/`Present`/清屏前返回 `RenderStatus::kScratchExhausted`）、二维扩边工作面切块重放、中心区紧密打包提交 DMA 条带、`Covers()` 对 `kCustomPass` 与扩展 `BlendMode` 保守返回 `false`
* `src/render/software_rasterizer.cc` — 支持全部 5 种扩展 `BlendMode`（覆盖 `BlitSurface`/`BlitTransform`/`AlphaMaskTransform` 及 `MCUI_RENDER_VECTOR=ON` 时的 `FillPath`/`StrokePath`）

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 模块裁剪隔离不变量
* **`MCUI_RENDER_EFFECTS` 关闭时（默认）**：
  * `src/render/effects.cc` **不得编入** `mcui_render`（CMake 与 ESP-IDF 均须物理排除）。
  * `DrawCmd`、`CompositorConfig`、`Canvas` 内存布局与 v0.8 保持完全一致；`libmcui_render.a` 中**零 effects 符号**（`FilterStackBlur`、`FilterColorMatrix`、`FilterNoiseOverlay`、`CustomPixelPass`、`EffectsPassStackBlur` 等）。
* **`MCUI_RENDER_EFFECTS` 开启时（`MCUI_RENDER_EFFECTS=1`）**：
  * 无论 `MCUI_RENDER_VECTOR` 为 ON 或 OFF，均能零警告编译通过，且核心静态库保持**零堆分配符号**。

### 3.2 扩展 `BlendMode` 精确数学定义（`#if defined(MCUI_RENDER_EFFECTS)`）

```cpp
// include/mooncake_ui/render/types.h
enum class BlendMode : uint8_t {
  kSrcOver = 0,
  kSrc = 1,
#if defined(MCUI_RENDER_EFFECTS)
  kAdd = 2,
  kMultiply = 3,
  kScreen = 4,
  kDstIn = 5,
  kSrcIn = 6,
#endif
};
```

设源像素经覆盖度与 `opacity` 调制后的**预乘 RGBA8888** 通道为 `(sr, sg, sb, sa)`（均在 `[0, 255]` 且 `sr, sg, sb <= sa`），目标像素为预乘 `(dr, dg, db, da)`（对于不透明 `kRgb565` / `kRgb565Swapped` 目标，`da = 255`，`(dr, dg, db)` 为 5/6/5 通道高位回填展开的 8-bit 值）：

| `BlendMode` | RGB 预乘输出公式（`c ∈ {r, g, b}`） | Alpha 输出公式 `out_a` |
| :--- | :--- | :--- |
| `kAdd` | `min(255, sr + dr)` | `min(255, sa + da)` |
| `kMultiply` | `(sr * dr + sr * (255 - da) + dr * (255 - sa) + 127) / 255` | `sa + da - (sa * da + 127) / 255` |
| `kScreen` | `sr + dr - (sr * dr + 127) / 255` | `sa + da - (sa * da + 127) / 255` |
| `kDstIn` | `(dr * sa + 127) / 255` | `(da * sa + 127) / 255` |
| `kSrcIn` | `(sr * da + 127) / 255` | `(sa * da + 127) / 255` |

* **目标格式约定**：
  * `kArgb8888`：直接按表计算并写回预乘 `ARGB8888`。
  * `kRgb565` / `kRgb565Swapped`：按 `da = 255` 计算 `(out_r, out_g, out_b)`，再按 `dither` 开关（绝对坐标 4×4 Bayer 抖动）量化写回 16-bit（`kRgb565Swapped` 量化后字节交换）。
  * `kAlpha8`：直接按 `out_a` 列计算并写回单通道 `uint8_t`。
* **特殊零覆盖度注意**：对于 `kDstIn` 与 `kSrcIn`，若绘制命令覆盖某像素且该像素源覆盖度 `sa == 0`（如旋转/矢量/蒙版区域内但源透明的像素），按公式 `kDstIn` 会将目标该像素乘 0 置黑/清透明，`kSrcIn` 会将输出置 0；而在命令 `bounds` 之外的像素不受影响。

### 3.3 `effects.h` 公开数据结构与内置滤镜 API

```cpp
#pragma once

#if defined(MCUI_RENDER_EFFECTS)

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

struct EffectsScratch {
  void* data = nullptr;
  std::size_t size_bytes = 0;

  constexpr bool Valid() const { return data != nullptr && size_bytes > 0; }
};

struct ColorMatrix {
  float m[20] = {
      1, 0, 0, 0, 0,
      0, 1, 0, 0, 0,
      0, 0, 1, 0, 0,
      0, 0, 0, 1, 0,
  };

  static constexpr ColorMatrix Identity() { return {}; }
  static ColorMatrix BrightnessContrast(float brightness, float contrast);
  static ColorMatrix Saturation(float saturation);
};

struct PixelPassContext {
  SurfaceView input{};
  Rect input_rect{};
  Surface output{};
  Rect output_rect{};
  EffectsScratch scratch{};
  const void* user_data = nullptr;
  bool validate_only = false;
};

using PixelPassFn = RenderStatus (*)(const PixelPassContext& ctx);

struct StackBlurPassParams {
  uint16_t radius = 0;
  Color tint = Color::FromHex(0x000000, 0);
  uint8_t noise_amplitude = 0;
  uint32_t noise_seed = 0;
};

std::size_t StackBlurScratchBytes(int16_t width, int16_t height, uint16_t radius,
                                  PixelFormat format);

RenderStatus FilterStackBlur(const Surface& surface, uint16_t radius, EffectsScratch scratch);

RenderStatus FilterColorMatrix(const Surface& surface, const ColorMatrix& matrix);

RenderStatus FilterNoiseOverlay(const Surface& surface, Point screen_origin, uint8_t amplitude,
                                uint32_t seed = 0);

RenderStatus EffectsPassStackBlur(const PixelPassContext& ctx);

}

#endif
```

#### 内置滤镜精确语义
1. **`FilterStackBlur(surface, radius, scratch)`**：
   * `surface.Valid()` 为假返回 `kInvalidConfig`；`radius == 0` 立即返回 `kOk`（不要求 `scratch`）。
   * 仅当 `scratch.Valid() && scratch.size_bytes >= StackBlurScratchBytes(surface.width, surface.height, radius, surface.format)` 时执行，否则立即返回 `kScratchExhausted` 且**绝不改写 `surface`**。
   * 使用确定性整数可分离 StackBlur（水平 + 垂直两遍），越界索引夹紧到 `[0, width-1]` / `[0, height-1]`；预乘 `kArgb8888` 在预乘空间四通道同步模糊（防透明边缘黑边），`kAlpha8` 仅模糊单通道，`kRgb565`/`kRgb565Swapped` 解包至 8-bit 模糊后回写。
2. **`FilterColorMatrix(surface, matrix)`**：
   * 校验 `surface.Valid()` 且 `matrix.m[0..19]` 全部有限浮点，非法返回 `kInvalidConfig`。
   * `kAlpha8` 返回 `kInvalidConfig`（无 RGB 通道）。
   * 对每个像素应用 `out = M * [r, g, b, a, 1]^T`（行主序，第 5 列偏移量单位为 `[0..255]` 像素值域），夹紧至 `[0, 255]`；`kArgb8888` 先反预乘（`a == 0` 时 RGB 视作 0）变换后再预乘写回。
   * `BrightnessContrast(b, c)`：`out_rgb = (in_rgb - 128) * c + 128 + b * 255`，Alpha 不变；`Saturation(s)`：按 Rec.709 亮度系数 `(0.2126, 0.7152, 0.0722)` 在灰度与原色间插值，Alpha 不变。
3. **`FilterNoiseOverlay(surface, screen_origin, amplitude, seed)`**：
   * 校验 `surface.Valid()`（`kAlpha8` 返回 `kInvalidConfig`）；`amplitude == 0` 立即返回 `kOk`。
   * 对局部像素 `(lx, ly)`，以绝对坐标 `gx = screen_origin.x + lx`、`gy = screen_origin.y + ly` 和 `seed` 经确定性无状态 32-bit 整数哈希（如 SplitMix32 / MurmurHash3 finalizer）映射至 `delta ∈ [-amplitude, +amplitude]`，同步叠加至 R/G/B 并夹紧 `[0, 255]`（`kArgb8888` 下按 `delta * a / 255` 缩放以保护透明像素）。
4. **`EffectsPassStackBlur(ctx)`**：
   * `ctx.user_data` 指向 `StackBlurPassParams`（为空返回 `kInvalidConfig`）。
   * 当 `ctx.validate_only == true` 时，仅执行 O(1) 参数与容量预检（校验 `user_data` 合法、`ctx.output_rect` 合法且 `ctx.scratch.size_bytes` 满足 `input_rect` 所需 StackBlur 临时缓冲），**不读写任何像素**，通过返回 `kOk`，不足返回 `kScratchExhausted`。
   * 当 `ctx.validate_only == false` 时，读取 `ctx.input`（覆盖 `ctx.input_rect`），在 `ctx.scratch` 内完成水平/垂直 StackBlur，将中心区 `ctx.output_rect` 写入 `ctx.output`；若 `tint.a > 0` 叠加 `kSrcOver` 半透明底色；若 `noise_amplitude > 0` 以 `ctx.output_rect` 左上角为 `screen_origin` 叠加确定性噪点。
   * 任一阶段 `ctx.scratch` 不足必须返回 `kScratchExhausted` 且不得越界。

### 3.4 `DrawCmd`、`Canvas` 与 `Compositor` 扩展（`#if defined(MCUI_RENDER_EFFECTS)`）

```cpp
// draw_cmd.h
enum class CmdType : uint8_t {
  ...
#if defined(MCUI_RENDER_EFFECTS)
  kCustomPass = 10,
#endif
};

// DrawCmd::payload 联合体新增：
#if defined(MCUI_RENDER_EFFECTS)
    struct {
      PixelPassFn fn;
      const void* user_data;
      uint16_t read_radius;
    } custom_pass;
#endif
```

```cpp
// canvas.h
#if defined(MCUI_RENDER_EFFECTS)
  bool CustomPixelPass(uint32_t id, const Rect& rect, PixelPassFn fn,
                       const void* user_data = nullptr, uint16_t read_radius = 0,
                       uint32_t content_version = 0, const Rect& dirty_hint = {});
#endif
```

```cpp
// compositor.h
struct CompositorConfig {
  ...
#if defined(MCUI_RENDER_EFFECTS)
  EffectsScratch effects_scratch{};
#endif
};

// Compositor 新增查询：
#if defined(MCUI_RENDER_EFFECTS)
  std::size_t LastEffectsScratchPeakBytes() const;
#endif

// RenderToSurface 扩展（向后兼容旧 5/6 参调用）：
#if defined(MCUI_RENDER_EFFECTS)
RenderStatus RenderToSurface(IRasterizer& rasterizer, const Surface& target,
                             const DisplayList& list, Color clear_color, bool clear,
                             const IMaskSpanProvider* mask, EffectsScratch effects_scratch);
#endif
```

#### `CustomPixelPass` 核心不变量
1. **绝不解引用上一帧 `user_data`**：`DrawCmdContentEquals(a, b)` 对 `kCustomPass` 仅比较 `bounds`、`clip`、`z_layer`、`content_version`、`custom_pass.fn`、`custom_pass.user_data` 指针值与 `custom_pass.read_radius`。外部原地修改 `user_data` 指向的参数结构体时，调用方必须递增 `content_version`。
2. **`Canvas::CustomPixelPass` 校验**：`fn == nullptr` 返回 `false`；`bounds` 由 `rect` 经当前 `transform_`（仅允许整数平移或任意有限矩阵取外接设备矩形）与 `ClipBounds()` 求交得到，为空返回 `true` 不写入命令。
3. **遮挡剔除**：`Compositor` 的 `Covers()` 对 `kCustomPass` 始终返回 `false`。
4. **双向脏区传播（`DirtyTracker`）**：
   * 完成常规增删改与顺序变更脏区收集后，若 `curr` 中存在 `kCustomPass`（按绘制顺序 `z_layer` 升序、同层按列表下标升序扫描）：
     * 对每条 `kCustomPass` 命令 `P`（设半径 `R = P.payload.custom_pass.read_radius`），检查当前脏区集合中所有矩形 `D`：凡 `D` 与 `Expand(P.bounds, R)` 相交者，将 `Expand(D, R).Intersect(P.bounds)` 并入脏区集合（支持连续叠加的多条 `kCustomPass` 逐级传递）。
   * 当 `kCustomPass` 自身属性或 `content_version` 变化时，强制将 `old.bounds` 与 `curr.bounds` 全部纳入脏区（忽略窄 `dirty_hint`）。
5. **二维扩边切块、帧前容量预检与 DMA 所有权守恒（`Compositor` & `RenderToSurface`）**：
   * 若本帧待绘区域内**无可见 `kCustomPass`**，`effects_scratch` 零占用且允许为空。
   * 若存在可见 `kCustomPass`：
     * 设与某输出区域相交的可见 `kCustomPass` 链的累计读取半径为 `R_total`（按相交链叠加；无重叠单 Pass 时为 `R`）。
     * **中心区与扩边工作面计算**：给定输出块中心尺寸 `(cw, ch)`（`kPartialStrip` 下受 `primary_surface` 尺寸与 `align_x`/`align_y` 约束），扩边矩形为 `W = Expand(tile, R_total) ∩ screen`，尺寸 `(ww, wh)`。
     * 工作面内存全部从 `effects_scratch` 划拨（2 块 `ww × wh × bpp` 乒乓缓冲：1 块作只读 `input` 快照 + 1 块作渲染/输出目标，外加剩余字节作为 `ctx.scratch` 传入回调）。
     * 若整块脏区或默认条带尺寸下 `effects_scratch` 装不下，自动按 `align_x`/`align_y` 对齐缩小中心块尺寸 `(cw, ch)` 进行二维切块；切块方案确定后，**在首次 `BeginFrame` / `Present` / 清屏之前**，对每个可见 `kCustomPass` 针对将要执行的最大分块尺寸与对应剩余 `ctx.scratch.size_bytes` 调用一次 `fn(ctx)`（置位 `ctx.validate_only = true`，不渲染像素、不重复执行实际滤镜计算）。
     * 若连最小对齐块 `(align_x, align_y)` 加 `R_total` 扩边都无法容纳，或任一 `PixelPassFn` 在 `validate_only == true` 预检阶段返回 `kScratchExhausted` / `kInvalidConfig`，则：
       * **`Compositor::RenderFrame` 必须在调用 `backend_.BeginFrame()` / `Present()` 之前返回对应错误状态**（且不清除未提交的脏区状态）；
       * **`RenderToSurface` 必须在清屏或修改 `target` 之前返回对应错误状态**。
     * **单遍执行、位置无关与单调覆盖契约**：预检全部通过后，每个输出块仅执行**一遍**实际渲染与 `fn(ctx)`（`validate_only == false`），避免 MCU 端双倍像素开销。合标 `PixelPassFn` 须满足：① 参数合法性（`user_data`、`format`）**不依赖分块绝对位置 `(x, y)`**；② 内部 scratch 需求随 `(input_rect.width, input_rect.height)` **单调非减**；③ 同一参数下对最大计划块（含最小剩余 `ctx.scratch.size_bytes`）执行 `validate_only == true` 返回 `kOk` 即覆盖该 Pass 全部计划子块（任意 `w <= max_w, h <= max_h` 在 `validate_only == false` 时必须成功且无外部副作用）。
     * **`RenderToSurface(clear = false)` 旧底图快照契约**：当 `RenderToSurface` 以 `clear == false` 执行且存在空间 Pass（`R_total > 0`）时，为防止先写回的分块污染后续分块 halo 需要读取的旧底图：① 若单块即可覆盖整个 `target`（`effects_scratch` 容纳两块完整 `target` 尺寸工作面 + 回调 scratch），直接整块一次性执行并写回；② 若必须分多块，`effects_scratch` 须额外容纳一份与 `target` 等大的只读旧底图快照（`target.width × target.height × bpp` 字节，于首块写入前拷贝，各块扩边区从此快照初始化）；③ 若两者均无法容纳，在**未修改 `target` 任何字节前**返回 `RenderStatus::kScratchExhausted`。（若 `clear == false` 但全部可见 Pass 均为逐像素 `R_total == 0`，无需旧底图快照，按常规双缓冲切块执行。）
     * **多 Pass 顺序语义**：在同一扩边工作面中按真实绘制顺序执行：先重放第一条 Pass 之前的所有命令（含清底色）→ 将当前工作面作只读 `input`、回调写出中心区到另一缓冲（仅更新该 Pass 覆盖的子区域，其余区域保留原画面）→ 继续重放后续命令与后续 Pass。
     * **DMA 紧密打包**：在 `kPartialStrip` 模式下，全部命令与 Pass 完成后，仅将最终中心块 `tile` 的像素复制到经 `WaitSurfaceReady` 确认空闲的 DMA 条带（`primary`/`secondary` 起始地址，紧密行步长），调用 `backend_.Present(tile, strip)`，**绝不提交带 halo 的子视图**。
     * **记录峰值**：记录本次渲染使用的最大 `effects_scratch` 字节数至 `LastEffectsScratchPeakBytes()`。

---

## 4. 边界条件与错误处理

* **无异常（`-fno-exceptions`）**：所有滤镜、Pass 与构建接口均通过 `bool` 或 `RenderStatus` 显式报错。
* **非有限矩阵/参数**：`ColorMatrix` 含 `NaN`/`Inf` 返回 `kInvalidConfig`；`CustomPixelPass` 传 `fn == nullptr` 返回 `false`。
* **大半径扩边与屏幕边界**：`Expand(tile, R)` 必须先在 32-bit 整数域运算防 `int16_t` 溢出，再与 `screen` 求交。屏幕边缘外不存在真实像素，`EffectsPassStackBlur` 对越界访问使用边界夹紧（与整帧 `FilterStackBlur` 语义完全一致）。
* **`effects_scratch` 不足或为空**：只要本帧存在可见 `kCustomPass` 且 `effects_scratch` 无法满足最小对齐中心块 + `2R` 扩边 + 回调最小 scratch，`Compositor::RenderFrame` 必须在 `BeginFrame` / `Present` 零调用前提下返回 `RenderStatus::kScratchExhausted`，`RenderToSurface` 必须在不修改 `target` 任何字节前提下返回 `RenderStatus::kScratchExhausted`。
* **Pass 回调返回错误**：帧前 `validate_only == true` 阶段返回非 `kOk` 时，直接中止并透传该 `RenderStatus`（保证 `BeginFrame`/`Present` 零调用且离屏 `target` 零写入）。若非合标自定义回调在通过预检后仍于 `validate_only == false` 执行期返回非 `kOk`，立即中止后续块并透传该状态（若已进入 `BeginFrame` 须配对调用 `EndFrame` 并标记 `InvalidateAll()`）。
* **读写别名**：`RenderToSurface` 除检查常规命令源外，还须保证 `effects_scratch` 字节区间不得与 `target.ByteSpan()` 重叠（重叠返回 `kInvalidConfig`）。
* **直写与条带一致性**：对于含 `CustomPixelPass`（含 `EffectsPassStackBlur` + `noise_amplitude > 0`）的画面，改变 `kPartialStrip` 条带尺寸（如 `320×16`、`320×32`、`80×16`）或局部脏区切分顺序，最终 framebuffer 必须与 `kDirectBuffer` **逐字节完全一致**。

---

## 5. 端到端验收示例（`examples/l1_effects_showcase/main.cc`）

作为 Spec 15 的视觉、功能覆盖与真机性能载体，构建 `320×240` Studio 暗色验收页（**仅依赖 Core + `MCUI_RENDER_EFFECTS=ON`，零依赖 `MCUI_RENDER_VECTOR` 与 Spec 16 TTF**）：
1. **画面元素**：
   * **高对比彩色几何背景**：彩色条纹/圆环/色块，清晰衬托毛玻璃折射模糊感。
   * **左卡 — 显式局部离屏真毛玻璃**：将卡片后方背景区域 `RenderToSurface` 到局部离屏面 → `FilterStackBlur` → `BlitTransform` 铺回 + 半透明底色 + `FilterNoiseOverlay` 确定性微粒 + 1px 高光描边。
   * **右卡 — 内联 `CustomPixelPass` 真毛玻璃**：直接使用 `Canvas::CustomPixelPass(..., EffectsPassStackBlur, &params, radius=6)`，实时模糊其下方动态背景。
   * **下方展示区**：
     * **`kAdd` 加法发光粒子群**：多颗柔和径向透明辉光精灵交叠，展示高光叠加效果；
     * **`kDstIn` 离屏圆角蒙版裁切**（在 `kArgb8888` 离屏面用 `Alpha8` 圆角蒙版 `kDstIn` 裁切彩色纹理后合成）+ **`kMultiply` / `kScreen` 混合对比色块**。
2. **4 帧状态与一致性验收**：
   * **Frame 1**：全帧首绘（`status = ok`、`full_frame = true`）。
   * **Frame 2**：移动一个位于右卡**边界外 1–4 像素处**（在 `read_radius = 6` 范围内）的背景色块，验证**双向脏区传播**自动刷新右卡内部边缘像素，且 `kDirectBuffer` 与 `320×16` 双条带逐字节一致。
   * **Frame 3**：仅移动下方 `kAdd` 发光粒子位置，验证局部脏区仅覆盖粒子区。
   * **Frame 4**：与 Frame 3 完全一致，验证稳态返回 `RenderStatus::kIdle`（0 脏像素）。
   * 输出 Headless PNG、脏区可视化图与 JSON 诊断（含 `status`、`dirty_pixels`、`replayed_pixels`、`effects_scratch_peak_bytes`、`direct_strip_equal`）。

---

## 6. 可执行验收标准（Acceptance Criteria）

### 6.1 构建与模块裁剪验证
1. **默认配置（`MCUI_RENDER_EFFECTS=OFF`）**：
   * `cmake --preset headless` 与 `cmake --build --preset headless` 零警告，`ctest --preset headless --output-on-failure` 全部 11 个既有测试全绿。
   * 既有 3 个示例输出与 v0.8 基线逐字节一致。
   * `nm -C build/headless/libmcui_render.a` 检查：**0 个** effects 符号，且核心库零堆分配符号。
2. **仅开启特效模块（`MCUI_RENDER_EFFECTS=ON`, `MCUI_RENDER_VECTOR=OFF`）**：
   * Headless 构建零警告，`ctest` 全绿（含 `test_effects`），`l1_effects_showcase` 4 帧全部通过且直写/条带逐字节一致。
   * ASan + UBSan 构建并跑通全部单测（含 `test_effects`）。
   * WASM 构建（OFF 与 ON）零警告。
   * ESP-IDF `esp32`（无 PSRAM 配置）分别以 `CONFIG_MCUI_RENDER_EFFECTS=n` 与 `=y` 构建零警告，并在 `[HANDOFF]` 中报告 **Flash 增量（`.text` + `.rodata`）**、**静态 RAM 增量（`.bss` + `.data`）** 以及 `l1_effects_showcase` 的 **`LastEffectsScratchPeakBytes()`**。
   * `nm` 检查 `libmcui_render.a`：**零堆分配符号**。
3. **双模块同时开启（`MCUI_RENDER_VECTOR=ON` + `MCUI_RENDER_EFFECTS=ON`）**：
   * Headless 构建零警告，`ctest` 全部 **13/13** 通过（含 `test_vector` 与 `test_effects`），并验证矢量 `FillPath` 配合 `BlendMode::kAdd` / `kMultiply` / `kScreen` 正常工作。

### 6.2 `test_effects` 单元测试必测项
1. **五种扩展 `BlendMode` 数值精确校验**：逐项验证 `kAdd`、`kMultiply`、`kScreen`、`kDstIn`、`kSrcIn` 在 `kRgb565`、`kRgb565Swapped`、预乘 `kArgb8888`（含半透明源与半透明目标）与 `kAlpha8` 下的输出像素精确匹配 §3.2 公式。
2. **内置滤镜**：
   * `FilterStackBlur` 在 4 种格式下的模糊对称性、边界夹紧、`radius == 0` 无操作、`scratch` 不足返回 `kScratchExhausted` 且原图未被改写。
   * `FilterColorMatrix`（`Identity` 零变化、`BrightnessContrast`、`Saturation(0)` 去色、非法 `NaN` 拒绝）。
   * `FilterNoiseOverlay` 确定性与绝对坐标分块一致性（整图 vs 拆分成子块传 `screen_origin` 逐字节一致）。
3. **`CustomPixelPass` 双向脏区传播**：
   * 背景对象位于 Pass 卡片外部但在 `read_radius` 内发生变化 → 断言 `DirtyTracker` 产出的脏区自动覆盖卡片内部受影响像素，且卡片内部边缘像素实际更新。
   * 连续两个重叠 `CustomPixelPass`（`R1 + R2`）链式传播正确。
   * 修改上一帧 `user_data` 内存释放后进行 Diff，在 ASan 下零 UAF；原地修改参数并递增 `content_version` 触发完整刷新。
4. **二维扩边条带一致性与 DMA 契约**：
   * 同一含 `EffectsPassStackBlur`（含 `tint` 与 `noise`）的场景，分别用 `kDirectBuffer`、`320×16` 双条带、`64×16` 二维小块（同时触发 x/y 双向切块）渲染，断言三者最终帧**逐字节完全一致**。
   * 使用记录回调的 Mock Backend 断言：`kPartialStrip` 下传给 `Present` 和 `WaitSurfaceReady` 的 `Surface` 始终紧密打包且首地址严格等于 `primary` 或 `secondary` 基址（绝无带 halo 的子视图）。
5. **容量耗尽与别名拦截**：
   * `effects_scratch` 不足时，`Compositor::RenderFrame` 返回 `RenderStatus::kScratchExhausted` 且 `BeginFrame`/`Present` 调用次数为 **0**，且未清除待刷新脏区（扩大 scratch 后下一帧正常完整渲染）；
   * `RenderToSurface` 在 `effects_scratch` 不足时返回 `kScratchExhausted` 且目标表面逐字节未改；`effects_scratch` 与 `target` 重叠时返回 `kInvalidConfig`。

### 6.3 代码红线
* 全部非 `examples/` C/C++ 文件**零注释**（包括新增的 `effects.h`、`effects.cc`、`test_effects.cc`）。
* 严格保持单向依赖：`mcui::kit -> mcui::core -> mcui::render -> HAL/Backend`。
* `git diff --check` 无尾随空白错误；全部新增源码为原创纯 MIT。

---

## 7. 变更日志（Changelog）

* **2026-11-22 (Accepted)**：通过 Architect 独立验收（Headless OFF/EFFECTS/VECTOR+EFFECTS、ASan/UBSan、WASM、ESP-IDF esp32 无 PSRAM 与视觉/双向脏区复核全绿，归档至 `docs/specs/archive/`）。
* **2026-11-22 (Rev 3)**：采纳 `[SPEC_BLOCKER]` 方案 1，在 §3.4 第 5 项明确 `PixelPassFn` 位置无关与尺寸单调契约（单次最大块预检覆盖全部计划子块），并冻结 `RenderToSurface(clear = false)` 配合空间 Pass 时的整块/旧底图快照容量与 `kScratchExhausted` 兜底规则。
* **2026-11-22 (Rev 2)**：解决 `[SPEC_BLOCKER]`：在 `PixelPassContext` 增加 `bool validate_only = false`，冻结“帧前 O(1) 预检 + 单遍实际执行”契约，在保持最小切块内存预算与提交前零副作用失败保证的同时，避免 MCU 端成功帧重复执行两遍滤镜。
* **2026-11-22 (Rev 1)**：初版冻结为 `Ready`，落实 `docs/L1_ARCHITECTURE.md`（Rev 2）§3.5 与 §5 的 Spec 15 全部契约。
