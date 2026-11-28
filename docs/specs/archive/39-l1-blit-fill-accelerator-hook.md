# Spec 39: L1 SoftwareRasterizer 细粒度 2D 硬件加速委派钩子（Phase 3 / P2 #2）

* **Spec 编号**：`39-l1-blit-fill-accelerator-hook`
* **状态**：`Accepted`
* **所属阶段**：v1.10 Field Hardening — Phase 3 (P2: AUD-11 `IBlitFillAccelerator` 细粒度 2D 硬件加速钩子)
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/ARCHITECTURE.md`、`docs/L1_ARCHITECTURE.md`
  4. `docs/specs/archive/23-l1-hw2d-extension-hook.md`（`IRasterizer::FinishSurface` 同步契约）
  5. 本 Spec（`docs/specs/39-l1-blit-fill-accelerator-hook.md`）
  6. `include/mooncake_ui/render/rasterizer.h`、`include/mooncake_ui/render/software_rasterizer.h`、`src/render/software_rasterizer.cc`、`tests/unit/test_compositor.cc`
* **依赖的已验收基线**：`main` 分支提交 `83afcaa`（Spec 01–38 全部归档）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 目标范围（In Scope）

本 Spec 在纯 L1（`mcui::render`）内为 `SoftwareRasterizer` 引入可选的细粒度 2D 硬件加速委派接口 `IBlitFillAccelerator`，使 ESP32-P4 PPA、STM32 DMA2D 等 2D 硬件引擎无需重写整套 `IRasterizer` 裁剪/圆角拆解逻辑即可按原语粒度接入，同时在未设置加速器（默认 `nullptr`）时保持零行为变化与零堆分配：

1. **新增细粒度 2D 加速委派接口（`include/mooncake_ui/render/rasterizer.h`）**：
   * 新增 `BlitSurfaceRequest` 描述符结构体与 `IBlitFillAccelerator` 接口（全部虚函数提供默认空/回退实现：`TryFillRect` 默认返回 `false`、`TryBlitSurface` 默认返回 `false`、`FinishSurface` 默认空操作）。
2. **`SoftwareRasterizer` 细粒度委派与硬→软自动同步（`include/mooncake_ui/render/software_rasterizer.h`、`src/render/software_rasterizer.cc`）**：
   * `SoftwareRasterizer` 新增 `SetAccelerator(IBlitFillAccelerator* accelerator)`、`Accelerator() const`，并覆盖 `FinishSurface(const Surface& target) override` 将 `Compositor` / `RenderToSurface` 的全部 5 处同步边界转发至 `accelerator_->FinishSurface(target)`。
   * 在满足硬件前置条件（无 `IMaskSpanProvider`、无 `cmd.alpha_mask`、`!cmd.dither`、非空有效裁剪区域）时，在以下 5 个热点路径尝试硬件委派，返回 `false` 时自动无缝回退 CPU 软件光栅：
     1. `FillRectRaw`（纯色清屏/背景填充，`BlendMode::kSrc`；2B RGB565 目标强制 `color.a = 255`，与现有语义完全等价）；
     2. `CmdType::kFillRect`（纯色/半透明矩形填充，透传 `cmd.color` 与 `cmd.blend_mode`）；
     3. `CmdType::kRoundRect`：
        * 当 `radius == 0 && border == 0 && cmd.color.a == 255` 时，整块走 `TryFillRect`；
        * 当 `cmd.color.a == 255 && has_interior` 且存在非空中间实心主体区域 `[bounds.x + border, bounds.x + width - border) × [bounds.y + middle_inset, bounds.y + height - middle_inset)` 与 `clip` 的交集时：**先执行 CPU 绘制上下圆角行带与左右边框（像素严格互斥），再将中间大块实心矩形委托给 `TryFillRect`**；若 `TryFillRect` 返回 `false`，由 CPU 补齐该中间实心矩形。该顺序既避免同帧硬→软撕裂，又允许相邻卡片实心区在硬件侧流水线连续排队。
     4. `CmdType::kBlit`（RGB565 裸图贴图）：仅在源/目标内存区间不重叠且与 `DrawBlitSurface` 逐像素语义严格等价时（即非 2B RGB565 目标，或 `cmd.color.a == 255`，或 `MCUI_RENDER_EFFECTS=ON` 下的 `cmd.blend_mode > BlendMode::kSrc`），封装为等价的 `BlitSurfaceRequest`（`src.format = PixelFormat::kRgb565`、`stride_bytes = blit.src_stride * 2`、`transform = Matrix2D::Translate(blit.dst.x, blit.dst.y)`、`opacity = cmd.color.a`、`blend_mode = cmd.blend_mode`、`sample_mode = SampleMode::kNearest`、`edge_mode = EdgeMode::kClamp`）尝试 `TryBlitSurface`；其余情况（含源/目标内存重叠、2B RGB565 且 `cmd.color.a != 255` 且非 Effects 扩展模式）直接回退 CPU `DrawBlit`；
     5. `CmdType::kBlitSurface`（涵盖 `BlitSurface`、`BlitSubSurface`、`BlitTransform` 及 `BlitNineSlice` 展开后的全部子图块）：透传完整 `BlitSurfaceRequest`（含 `src`、`transform`、`opacity`、`blend_mode`、`sample_mode`、`edge_mode`、`tint_color = cmd.color`）尝试 `TryBlitSurface`。
   * **严格硬→软保序与 Cache 同步不变量**：当 `accelerator_ != nullptr` 时，在 `SoftwareRasterizer` 执行任何 CPU 写 `target` 操作之前（`FillRectRaw` 回退、`Draw` 中 `ClearZeroMask`、`DrawTtfText`、`DrawVector`、`DrawRoundRect` CPU 边角/边框、以及任意未加速或回退图元），必须先调用 `accelerator_->FinishSurface(target)`，确保此前异步提交到 `target` 的硬件写入已完成且对 CPU 可见，严格保持原始绘制顺序。
3. **单元测试与 API / Skill 文档同步**：
   * 在 `tests/unit/test_compositor.cc` 新增专项测试：使用模拟异步延迟执行的 `DeferredBlitFillAccelerator`（仅在 `FinishSurface(target)` 时重放排队任务，并按五元组校验目标视图匹配）验证 `FillRectRaw`、`kFillRect`、`kRoundRect`（含无描边/有描边、有圆角/零圆角、部分裁剪、加速成功与回退）、`kBlit`、`kBlitSurface`（含平移/仿射/九宫格/Alpha8 着色）、`kPartialStrip`（`target_origin.y != 0`）、有 `IMaskSpanProvider` / `alpha_mask` / `dither` 时严格跳过加速、硬→软交错严格保序与逐像素 CRC/像素比对纯软件参考 100% 一致。
   * 更新 `docs/api/render-core.md`，执行 `python3 tools/sync_skill_refs.py` 同步 `skills/mooncake-ui/references/api/render-core.md`。

### 1.2 明确非目标（Non-Goals）

* 本 Spec **不在库本体引入任何具体芯片驱动或平台代码**（如 ESP-IDF `driver/ppa.h` 或 STM32 HAL），保持 L1 零 OS / 零芯片依赖。
* 本 Spec **不修改** `DrawCmd` 布局（`sizeof(DrawCmd)` 保持 arm64 `120 B` / wasm32 `104 B` 不变）、不修改 `Compositor` 既有 5 处 `FinishSurface` 调点，也不修改 L2（`mcui::core`）或 L3（`mcui::kit`）。
* 本 Spec **不修改** `examples/`、`backends/`、`AGENTS.md`、`docs/ARCHITECTURE.md` 或 `docs/L1_ARCHITECTURE.md`。

---

## 2. 目录与文件清单

| 文件路径 | 操作 | 职责说明 |
| :--- | :--- | :--- |
| `include/mooncake_ui/render/rasterizer.h` | 修改 | 新增 `BlitSurfaceRequest` 与 `IBlitFillAccelerator` 接口 |
| `include/mooncake_ui/render/software_rasterizer.h` | 修改 | `SoftwareRasterizer` 新增 `SetAccelerator` / `Accelerator` / `FinishSurface override` 及 `accelerator_` 成员 |
| `src/render/software_rasterizer.cc` | 修改 | 实现 5 处热点硬件委派、圆角矩形实心区拆解及硬→软自动 `FinishSurface` 同步 |
| `tests/unit/test_compositor.cc` | 修改 | 新增 `IBlitFillAccelerator` 延迟异步重放、逐像素等价、条带偏移、回退与保序单测 |
| `docs/api/render-core.md` | 修改 | 补充 `BlitSurfaceRequest`、`IBlitFillAccelerator` 与 `SoftwareRasterizer::SetAccelerator` 文档 |
| `skills/mooncake-ui/references/api/render-core.md` | 同步生成 | 执行 `python3 tools/sync_skill_refs.py` 自动同步 |

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 `BlitSurfaceRequest` 与 `IBlitFillAccelerator`（`include/mooncake_ui/render/rasterizer.h`）

```cpp
struct BlitSurfaceRequest {
  SurfaceView src{};
  Matrix2D transform = Matrix2D::Identity();
  uint8_t opacity = 255;
  BlendMode blend_mode = BlendMode::kSrcOver;
  SampleMode sample_mode = SampleMode::kNearest;
  EdgeMode edge_mode = EdgeMode::kClamp;
  Color tint_color{};
};

class IBlitFillAccelerator {
 public:
  virtual ~IBlitFillAccelerator() = default;
  virtual bool TryFillRect(const Surface& target, const Point& target_origin,
                           const Rect& clip_screen, Color color, BlendMode blend_mode) {
    (void)target;
    (void)target_origin;
    (void)clip_screen;
    (void)color;
    (void)blend_mode;
    return false;
  }
  virtual bool TryBlitSurface(const Surface& target, const Point& target_origin,
                              const Rect& clip_screen, const BlitSurfaceRequest& request) {
    (void)target;
    (void)target_origin;
    (void)clip_screen;
    (void)request;
    return false;
  }
  virtual void FinishSurface(const Surface& target) { (void)target; }
};
```

### 3.2 `SoftwareRasterizer` 扩展接口（`include/mooncake_ui/render/software_rasterizer.h`）

```cpp
class SoftwareRasterizer : public IRasterizer {
 public:
  void SetAccelerator(IBlitFillAccelerator* accelerator);
  IBlitFillAccelerator* Accelerator() const;
  // ... 既有接口保持不变
  void FinishSurface(const Surface& target) override;

 private:
  IBlitFillAccelerator* accelerator_ = nullptr;
  // ... 既有 VECTOR / TTF 私有成员保持不变
};
```

### 3.3 坐标、语义与同步核心不变量

1. **前置裁剪、坐标可表达性与参数保证**：
   * 调用 `TryFillRect` 或 `TryBlitSurface` 前，`SoftwareRasterizer` 必须在 `int` 精度下计算 `clip` 与目标屏幕包围盒 `[target_origin.x, target_origin.x + target.width) × [target_origin.y, target_origin.y + target.height)` 的交集 `[left, right) × [top, bottom)`。
   * 仅当 `target.Valid()`、交集非空（`left < right && top < bottom`）且该矩形可无损表示为不溢出的屏幕 `Rect`（即 `left >= INT16_MIN && top >= INT16_MIN && right <= INT16_MAX && bottom <= INT16_MAX`）时，才允许委派给加速器；若交集非空但超出 `int16_t` 屏幕 `Rect` 表达范围（如大坐标 `origin.x = 32766, width = 8` 导致 `right = 32774 > 32767`），必须跳过委派、先调用 `FinishSurface(target)` 后整体回退 CPU 软件路径。
   * 因此，加速器收到的 `clip_screen` 必定完全落在 `target` 边界之内且无 `int16_t` 截断：`clip_screen.x >= target_origin.x`、`clip_screen.y >= target_origin.y`、`clip_screen.Right() == static_cast<int>(clip_screen.x) + clip_screen.width <= target_origin.x + target.width`、`clip_screen.Bottom() == static_cast<int>(clip_screen.y) + clip_screen.height <= target_origin.y + target.height`，且 `clip_screen.width > 0 && clip_screen.height > 0`。
   * 目标局部坐标为 `local_x = clip_screen.x - target_origin.x`、`local_y = clip_screen.y - target_origin.y`、`w = clip_screen.width`、`h = clip_screen.height`。
2. **禁止委派的条件（直接回退 CPU）**：
   * `mask != nullptr`（圆屏或异形行遮罩）；
   * `cmd.alpha_mask != nullptr`（通用 `Alpha8` 蒙版）；
   * `cmd.dither == true`（需要 4×4 Bayer 抖动）；
   * 有效裁剪区或 `mid_rect` 无法无损表示为不溢出的屏幕 `Rect`（见第 1 条）；
   * `TryFillRect` 中当 `blend_mode == BlendMode::kSrcOver && color.a == 0` 时直接短路返回（既不调加速器也不写像素，与软光栅 `SkipsColor` 一致）；
   * `TryBlitSurface` 中当 `!request.src.Valid() || (request.opacity == 0 && request.blend_mode == BlendMode::kSrcOver)` 时直接短路返回（不调加速器）；
   * `CmdType::kBlit` 中当 `blit.pixels == nullptr || blit.src_w <= 0 || blit.src_h <= 0 || blit.src_stride < blit.src_w` 时直接返回（不调加速器）；当源与目标内存字节区间存在重叠时（`DrawBlit` 为正序逐像素读写而非 `memmove`），或当 `BytesPerPixel(target.format) == 2 && cmd.color.a != 255` 且非 `MCUI_RENDER_EFFECTS=ON` 下的扩展混合模式（`#if MCUI_RENDER_EFFECTS` 时为 `cmd.blend_mode <= BlendMode::kSrc`；`MCUI_RENDER_EFFECTS=OFF` 时为全部 `blend_mode`）时，必须跳过 `TryBlitSurface` 并回退 CPU `DrawBlit`（其中 `kSrcOver && cmd.color.a == 0` 直接短路返回，无需同步或写像素；其余回退前须先 `FinishSurface(target)`）。
3. **圆角矩形（`CmdType::kRoundRect`）中间实心区精确拆解不变量**：
   * 仅在 `accelerator_ != nullptr && mask == nullptr && cmd.alpha_mask == nullptr && !cmd.dither` 且有效区域可无损表示为屏幕 `Rect` 时启用；若无法无损表示（例如大坐标下 `bounds.x + border >= 32768` 或右/下边界超过 `INT16_MAX`），先调用 `accelerator_->FinishSurface(target)` 后整图走 CPU `DrawRoundRect`。
   * 情形 A（`radius == 0 && border == 0 && cmd.color.a == 255`）：整块 `effective_clip` 直接尝试 `TryFillRect(target, target_origin, effective_clip, cmd.color, cmd.blend_mode)`；返回 `true` 则直接结束，返回 `false` 则执行 `FinishSurface(target)` 后回退 CPU `Fill`。
   * 情形 B（`cmd.color.a == 255 && has_interior`，在 `int` 精度下计算中间实心区 `[bounds.x + border, bounds.x + width - border) × [bounds.y + middle_inset, bounds.y + height - middle_inset)` 与有效裁剪区的交集非空且可无损表示为不溢出的 `Rect mid_rect`）：
     * 先对 `target` 调用 `accelerator_->FinishSurface(target)`，再由 CPU 绘制除 `mid_rect` 之外的全部区域（上下圆角行带 `[bounds.y, bounds.y + middle_inset)` 与 `[bounds.y + height - middle_inset, bounds.y + height)`，以及中间行带内的左右边框列 `[bounds.x, bounds.x + border)` 与 `[bounds.x + width - border, bounds.x + width)`）；
     * 随后调用 `accelerator_->TryFillRect(target, target_origin, mid_rect, cmd.color, cmd.blend_mode)` 填充中间实心主体区域；
     * 若 `TryFillRect` 返回 `false`，由 CPU 直接补齐 `mid_rect`（此时刚刚已做过 `FinishSurface` 且 `TryFillRect` 未提交任务，无需重复同步）。
     * **关键不变量**：无论 `TryFillRect` 返回 `true` 还是 `false`，圆角矩形的每个像素仅被写入一次（CPU 区域与 `mid_rect` 严格互斥），且最终结果与纯软件 `DrawRoundRect` 逐像素完全一致。
4. **硬→软保序与 `FinishSurface` 强后置条件（继承 Spec 23）**：
   * 当 `accelerator_ != nullptr` 时，`SoftwareRasterizer::FinishSurface(target)` 必须调用 `accelerator_->FinishSurface(target)`。
   * 在任何 CPU 写入 `target` 的路径执行前（包括 `FillRectRaw` 回退、`Draw` 中 `ClearZeroMask`、`DrawTtfText`、`DrawVector`、`DrawRoundRect` CPU 路径、以及任意不支持硬件或 `Try*` 返回 `false` 后的软件回退），必须先调用 `accelerator_->FinishSurface(target)`。
   * 仅当 `TryFillRect` / `TryBlitSurface` 返回 `true` 时，才允许跳过 CPU 写入并保持异步挂起状态，等待后续硬→软边界或 `Compositor` / `RenderToSurface` 的 `FinishSurface(target)` 统一排空。
   * 加速器实现须遵守 Spec 23 契约：`FinishSurface(target)` 对无挂起任务的 `target` 为 $O(1)$ 幂等空操作；若 `CmdType::kBlitSurface` 触发的 `TryBlitSurface` 遇到源/目标内存地址重叠，加速器须返回 `false` 回退（由软件 `DrawTranslatedSurface` 的 `memmove` 处理）或自行保证重叠安全；源/目标内存重叠的 `CmdType::kBlit` 由 `SoftwareRasterizer` 直接跳过委派并在 `FinishSurface(target)` 后回退 CPU `DrawBlit`；`Try*` 返回 `false` 时不得对 `target` 留存半写污染。
5. **零开销与零堆红线**：
   * 当 `accelerator_ == nullptr` 时，`SoftwareRasterizer` 行为与 Spec 38 基线 100% 一致，无额外分支循环或动态分配；
   * `libmcui_render.a` 维持 0 隐式堆分配未定义符号；`sizeof(DrawCmd)` 维持不变。

---

## 4. 边界条件与错误处理

1. **空矩形、越界坐标与 `int16_t` 大坐标边界**：`clip_screen` 与 `target` 屏幕包围盒求交为空、`target` 无效（`!target.Valid()`）、或 `mid_rect` 为空时，不得调用 `TryFillRect` / `TryBlitSurface`。当有效交集或圆角矩形中间实心区无法无损表示为不溢出的屏幕 `Rect`（如 `target_origin = (32766, 0)`、`8×8`、`bounds` 覆盖整个目标、`radius = 2`、`border = 2` 时实心区起始 `x = 32768`）时，必须跳过委派、先 `FinishSurface(target)` 后整图走 CPU，并纳入单测验证。
2. **`CmdType::kBlit` 的 `src_stride`、字节序、内存重叠与 RGB565 语义等价边界**：`kBlit` 源像素按 `PixelFormat::kRgb565`（主机小端 `uint16_t`）解释，转换为 `SurfaceView` 时 `stride_bytes = static_cast<std::size_t>(blit.src_stride) * 2`；注意检查 `blit.src_stride` 溢出并保证与 `DrawBlit` 语义一致（包括 `target.format == PixelFormat::kRgb565Swapped` 时由加速器处理字节交换或返回 `false` 回退）。源与目标字节区间重叠时（例如同一 RGB565 行将 `[红, 绿]` 右移 1 像素），`kBlit` 必须跳过委派并在 `FinishSurface(target)` 后回退 CPU `DrawBlit`（保持 `[红, 红, 红]`），区别于平移 `kBlitSurface` 的 `memmove` 语义（`[红, 红, 绿]`）。在 2B RGB565 目标上，当 `cmd.color.a != 255` 且非 `MCUI_RENDER_EFFECTS=ON` 下的扩展混合模式时禁止委派 `TryBlitSurface` 而直接回退 CPU `DrawBlit`；单测须显式覆盖反例（1×1 源 `0x2000`、目标 `0xC800`、`kSrcOver`、`opacity = 128`：`kBlit` 跳过加速器产出 `0x7000`，`kBlitSurface` 委派加速器产出 `0x7800`）、2B RGB565 下 `kBlit` + `kSrc` + `a < 255` 回退，以及上述同行重叠反例。
3. **`CmdType::kFillRect` 的 `BlendMode::kSrc` 与 `a == 0`**：当 `blend_mode == BlendMode::kSrc && color.a == 0` 时，不能按 `SkipsColor` 跳过（`kSrc` 会清零透明像素），必须正常委派或回退软件。
4. **`Effects` 扩展启停组合**：在 `MCUI_RENDER_EFFECTS=ON` 构建下，扩展混合模式（`kAdd`、`kMultiply`、`kScreen`、`kDstIn`、`kSrcIn`）正常透传给 `TryFillRect` / `TryBlitSurface`，不支持的加速器返回 `false` 后必须无缝回退 CPU `PutEffectsPixel` 并与纯软件输出逐像素一致；在 `MCUI_RENDER_EFFECTS=OFF` 构建下，上述扩展枚举成员与 `PutEffectsPixel` 不参与编译，仅存在 `kSrcOver` 与 `kSrc` 两种合法混合模式（相关单测以 `#if MCUI_RENDER_EFFECTS` 守卫）。
5. **全流程零堆与零违规注释**：`include/`、`src/`、`tests/` 严守 `AGENTS.md` §3.1 极简不变量注释红线；`libmcui_render.a` 零堆分配符号。

---

## 5. 可执行验收标准（Acceptance Criteria）

Implementer 交付 `[HANDOFF]` 前必须实测以下全部检查并贴出真实输出：

1. **默认 Headless 全量构建与单测（ALL OFF 扩展）**：
   ```sh
   cmake --preset headless
   cmake --build --preset headless --clean-first
   ctest --preset headless --output-on-failure
   ```
   必须零编译警告，14/14 全部通过。
2. **开启 Vector + Effects + TTF 组合回归**：
   ```sh
   cmake -S . -B build/headless-ext -DCMAKE_BUILD_TYPE=Release -DMCUI_BUILD_HEADLESS=ON -DBUILD_TESTING=ON \
     -DMCUI_RENDER_VECTOR=ON -DMCUI_RENDER_EFFECTS=ON -DMCUI_RENDER_TTF=ON
   cmake --build build/headless-ext --clean-first
   ctest --test-dir build/headless-ext --output-on-failure
   rm -rf build/headless-ext
   ```
   必须零编译警告，17/17 全部通过。
3. **WASM 预设零回归构建**：
   ```sh
   source .tools/emsdk/emsdk_env.sh
   cmake --preset wasm
   cmake --build --preset wasm --clean-first
   ```
   必须零警告编出 `build/wasm/` 全部产物。
4. **专项检查项**：
   * **API 与 Skill 同步校验**：
     ```sh
     python3 tools/sync_skill_refs.py --check
     ```
     必须输出 `OK: 7 API reference files in sync.`。
   * **零堆符号与 ABI 核查**：确认 `nm -u build/headless/libmcui_render.a` 无 `malloc`/`calloc`/`realloc`/`free`/`operator new` 未定义符号，`sizeof(DrawCmd)` 未变动。
   * **白名单与注释核查**：确认 `git diff --name-only` 仅包含 §2 白名单文件（未触碰 L2/L3/`examples/`/`backends/`），且改动文件符合 `AGENTS.md` §3.1 注释红线。
   * **横向审查（`codex 6.2 astra`）**：在 `codex 6.2 sol` 交付 `[HANDOFF]` 后、提交主 Architect 终审前，由 `codex 6.2 astra` 执行只读横向审查，重点审计：(1) 所有 CPU 写入路径前是否均已覆盖 `FinishSurface(target)` 硬→软同步，是否存在漏同步导致异步硬件撕裂或画序错乱；(2) `DrawRoundRect` 拆解后的 CPU 区域与 `mid_rect` 是否在所有边界（含 `border > 0`、`radius == 0`、局部 `clip`、奇偶宽高、大坐标、`kPartialStrip`）下严格互斥且逐像素等价；(3) `kBlit` / `kBlitSurface` 参数透传、`kSrc` 透明清零、`IMaskSpanProvider` / `alpha_mask` / `dither` 守卫及红线合规。

---

## 6. 变更日志（Changelog）

* **2026-11-27**：初版冻结为 `Ready`（Architect）。覆盖 Phase 3 P2 项 AUD-11：为 `SoftwareRasterizer` 新增 `IBlitFillAccelerator` 细粒度 2D 硬件加速委派钩子（支持 `FillRectRaw`、`kFillRect`、`kRoundRect` 中间实心主体拆解、`kBlit`、`kBlitSurface`）及严格的硬→软自动 `FinishSurface` 保序同步契约。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]` #1（Sub-Architect）。保持 `BlitSurfaceRequest` 冻结签名不变，明确 `CmdType::kBlit` 在 2B RGB565 目标上当 `cmd.color.a != 255` 且 `cmd.blend_mode` 为 `kSrcOver` 或 `kSrc` 时因与 `DrawBlitSurface` 舍入/`kSrc` 语义不等价，禁止委派 `TryBlitSurface` 并回退 CPU `DrawBlit`（`kSrcOver && a == 0` 直接短路）；同步将该反例（`0x2000` over `0xC800`, `kSrcOver`, `opacity = 128` → `kBlit` `0x7000` / `kBlitSurface` `0x7800`）纳入 §4 与单测验收要求。
* **2026-11-27**：裁决 `[SPEC_BLOCKER]` #2（Sub-Architect）。采纳方案 1（保持冻结接口与软件像素基线不变），明确三项边界：(1) 所有委派矩形（含 `effective_clip` 与 `DrawRoundRect` 的 `mid_rect`）须在 `int` 精度下求交并满足 `int16_t` 屏幕 `Rect` 无损可表达性（`left >= INT16_MIN && top >= INT16_MIN && right <= INT16_MAX && bottom <= INT16_MAX`），超出范围则同步后整图走 CPU；(2) 扩展混合模式透传与 `PutEffectsPixel` 回退仅适用于 `MCUI_RENDER_EFFECTS=ON` 构建；(3) 源/目标内存字节区间重叠的 `CmdType::kBlit` 直接跳过委派并在 `FinishSurface(target)` 后回退 CPU `DrawBlit`，明确 `memmove` 回退仅适用于 `CmdType::kBlitSurface`（`DrawTranslatedSurface`）。三项边界均纳入 §4 与单测验收。
* **2026-11-27**：状态流转为 `In Review`（Sub-Architect）。`codex 6.2 sol` 完成实现与两轮修复，`codex 6.2 astra` 只读横向审查首轮检出 1 个 `[P0-Blocker]`（无效 blit 源提前排空队列）与 1 个 `[P1-Major]`（Effects 下圆角矩形 `kAdd` 用例缺失），修复后复检结论 `ACCEPTED`（仅余 1 条非阻塞 `[P2-Nit]`）。本机独立复测 §5 全部验收项通过：`headless`（0 警告，14/14）、`headless-ext` VECTOR+EFFECTS+TTF（0 警告，17/17，已清理临时目录）、`wasm`（0 警告）、`python3 tools/sync_skill_refs.py --check`（7 份 API 引用同步）、`nm -u build/headless/libmcui_render.a`（0 隐式堆分配符号）、白名单 6 文件与零新增注释红线全部通过。未执行 `git commit` 或归档，移交主 Architect 终审。
* **2026-11-27**：主 Architect 终审 `ACCEPTED` 并归档至 `docs/specs/archive/39-l1-blit-fill-accelerator-hook.md`。独立逐行复核全量源码与 `headless`（14/14）、`headless-ext`（17/17）、`wasm`（0 警告）、`libmcui_render.a` 零堆符号、`sync_skill_refs.py --check` 及注释红线，全部通过。
