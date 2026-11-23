# Spec 22: L1 光栅热路径低复杂度提速优化（Zero-Bloat Hot-Path Optimization）

* **Spec 编号**：22
* **状态**：`Accepted`
* **所属 Phase**：L1 Performance Hardening（v1.5）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/L1_ARCHITECTURE.md`（v1.4 基线）、`docs/specs/archive/21-l1-showcase.md`
* **依赖的已验收 Spec**：Spec 13–21（全部已归档于 `docs/specs/archive/`）
* **性能基线**：commit `75ecdf5`（M5Stack Core2 无 PSRAM `320×240`：`minimal_clock` P95 **109 ms**、`pop_print_poster` P95 **1,716 ms**、`frosted_weather` 首帧 **13,391 ms** / P95 **536 ms**）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 核心原则（严守嵌入式极简红线）
本 Spec 仅执行**零架构负担、零公开 API 改动、零隐式分配、零平台汇编、零画质降级**的纯算法与内循环微优化，让 L1 软件光栅引擎在 ESP32（32 位无硬件 64 位除法器）与高分圆屏（`466×466`）上显著提速，同时保持代码简洁可读：

1. **绝不引入隐式缓存或自动图层合成**，不改变 `IAllocator` 与显式 Scratch 契约；
2. **绝不引入 Xtensa/NEON 平台专用汇编**，全部使用标准可移植 C++20；
3. **不牺牲画质与三路一致性**：所有现有 16/16 单元测试与 `l1_showcase` 逐帧三路一致性（Direct vs Strip vs FullFrameRef）、`kIdle`、零分配门禁必须全绿；
4. **控制代码体积**：`esp32` Flash 与静态 DRAM 占用不得出现异常膨胀。

### 1.2 本期优化范围（4 项高 ROI 热点）

#### 优化 1：`/ 255` 位精确无除法化 + `BlendEffects` 内联化
* **位置**：`src/render/pixel_encoding.h`、`src/render/effects_blend.h`（可新增内部私有头）、`src/render/software_rasterizer.cc`、`src/render/effects.cc`
* **问题**：`ScaleChannel`、`BlendChannel`、`WithCoverage`、`BlendEffects`（`kMultiply` / `kScreen` / `kAdd`）在每像素热点中反复执行 `/ 255` 整数除法，且 `software_rasterizer.cc` 对每个扩展混合像素跨编译单元调用 `detail::BlendEffects`。
* **方案**：
  * 提供内部辅助函数（如 `Div255Round(uint32_t x)`），将 `x ∈ [0, 65025]` 范围内的 `(x + 127) / 255` 替换为数学上**逐值完全等价（bit-exact）**的无除法表达式 `((x + 128) + ((x + 128) >> 8)) >> 8`，应用于 `ScaleChannel`、`BlendChannel`、`WithCoverage` 及 `BlendEffects` 的规范预乘混合；
  * **严禁误用**：`effects.cc` 中 `FilterNoiseOverlay` 的 `(noise % range - amplitude) * pixel.a / 255` 为有符号向零截断除法，不得套用上述无符号公式；`kMultiply` 的 `s * d + s * (255 - dst.a) + d * (255 - src.a)` 在规范预乘色下 `<= 65025`，若面对外部写入的非规范预乘 `kArgb8888` 像素，须先钳位或走防溢出安全保护，确保不发生截断回绕；
  * 将 `detail::BlendEffects` 移入内部内联头（如 `src/render/effects_blend.h`），消除每像素跨 TU 函数调用开销，并保持 `MCUI_RENDER_EFFECTS=0` 时零符号残留；
  * 对 `kMultiply` / `kScreen` / `kSrcOver` 的 RGB565 目标路径减少冗余拆包与分支判断，同时保持 `kArgb8888` / `kAlpha8` / `kRgb565` / `kRgb565Swapped` 全格式结果一致。

#### 优化 2：StackBlur 32 位化、裁剪水平扫描与融合 RGB565 读写
* **位置**：`src/render/effects.cc`（`BlurLine` 与 `Blur`）
* **问题**：
  1. `BlurLine` 使用 `int64_t` 做每像素 `(weighted + divisor / 2) / divisor`，在 32 位 ESP32 上每次均陷入软件 64 位除法 `__divdi3`；
  2. `Blur()` 水平阶段对整行 `input.width` 计算并写入，但垂直阶段仅读取 `[output_offset.x, output_offset.x + output.width)` 列（在分块模糊时多算 2–3 倍无用像素）；
  3. 水平阶段按通道拆成 3 趟循环，每像素重复执行 3 次 `ReadColor`（RGB565 拆包）；垂直阶段每像素执行 3 次 RGB565 读-改-写 + 字节序交换。
* **方案**：
  * **常规半径无除法路径（`radius <= 255`）**：最大累加值 `255 × 256² = 16,711,680 < 2^24`，滑窗累加器（`weighted`、`leading_sum`、`trailing_sum`）使用 `int32_t`（避免无符号减法回绕语义歧义）；除法 `(weighted + divisor / 2) / divisor` 替换为预计算定点数倒数的无除法乘移，**中间乘积显式使用 `uint64_t`**（防止 `uint32_t × uint32_t` 溢出，且 ESP32 可在数拍内完成无除法 64 位乘移）；`radius > 255` 保留原 `int64_t` 安全回退路径防溢出；
  * **水平扫描裁剪与紧凑排布**：水平阶段利用 `BlurLine` 的 `(first, count)` 传参 `(output_offset.x, output.width)`，仅输出垂直阶段实际需要的列，并将水平工作区步长按 `output.width * channels` 紧凑排布（`StackBlurScratchBytes` 公开契约保持不变，只大不小，完全向后兼容既有测试）；
  * **RGB565 / RGB565Swapped 三通道融合单趟读写**：水平阶段每像素仅执行 1 次 RGB565 拆包并同时推进 3 通道滑窗；垂直阶段每像素 3 通道同时出值并执行 1 次打包写回，消除 3 倍冗余内存读写与字节交换。

#### 优化 3：矢量涂色与渐变扫描线增量步进 + 实色/图案快路径
* **位置**：`src/render/software_rasterizer.cc`（`VectorShader` 与 `VectorPaintRows::PaintRow`）
* **问题**：`PaintRow` 对每个像素调用 `shader.Put`，内部每像素完整执行一次 `inverse_.TransformPoint({x + 0.5f, y + 0.5f})`、分支分发与 `WithCoverage`/`PutColor`；纯色不透明内部跨度与线性渐变未能利用扫描线连贯性；径向渐变每像素检查 `std::isfinite` 与 `hypotf`。
* **方案**：
  * 将 `PaintType` 分发与模式判定提升至**行级（per-span）**而非每像素 `switch`；
  * 行首计算一次起点坐标 `p = inverse_.TransformPoint({first + 0.5f, y + 0.5f})`，在确认起止点与步长均有限（`std::isfinite`）时，行内步进 `p.x += inverse_.a; p.y += inverse_.b`；否则回退安全逐像素路径；
  * **实色快路径**：仅当同时满足 `kSolid`、`data.opacity == 255`、`data.paint.color.a == 255`、`kSrcOver`、无 `alpha_mask`、无 `dither`、目标为 `kRgb565` / `kRgb565Swapped` 时，对行内连续全覆盖像素（量化后 `alpha == 255`）直接批量写入预计算好的 RGB565 值；半透明或非全覆盖像素走正常混合；
  * **线性渐变快路径**：在 `linear_scale_ != 0 && std::isfinite(inverse_scale_)` 且行首 `t` 与步长 `dt_dx` 均有限时，行内仅需 1 次浮点加法步进 `t += dt_dx`；可缓存当前有效止点区间（注意 `kRepeat`/`kReflect` 下 `t` 非单调跳变，须正确重置或搜索区间）；
  * **径向渐变快路径**：行首确认端点、步长与 `inverse_radius_` 有限且行内坐标平方不溢出时，行内直接步进 `(rx, ry)` 并用 `sqrtf(rx * rx + ry * ry) * inverse_radius_` 计算；非有限或超大坐标退化输入保留原 `hypotf` 安全分支；
  * **图案快路径（`kPattern`）**：行内步进纹理坐标，对 `kNearest` + `kRepeat` + 2 的幂宽高（如 8×8 网点）用位掩码 `static_cast<int>(floorf(v)) & (size - 1)` 替代取模 `%`，**但进入该快路径前须确认行首尾坐标均有限且严格落在 `[-0x1p31f, 0x1p31f)` 安全整数范围内**，避免 `float → int` 触发 UBSan。

#### 优化 4：`l1_showcase_esp_idf` 可选 PSRAM 配置对比支持（默认保持关闭）
* **位置**：`examples/l1_showcase_esp_idf/main/Kconfig.projbuild`、`examples/l1_showcase_esp_idf/main/main.cc`
* **方案**：
  * 保持默认 `examples/l1_showcase_esp_idf/sdkconfig.defaults` 为 `CONFIG_SPIRAM=n`（无 PSRAM 硬基线不变）；
  * 在 `Kconfig.projbuild` 中新增可选开关 `MCUI_SHOWCASE_USE_PSRAM_EFFECTS`（`bool`，`default n`，`depends on SPIRAM`），用于在开启 `CONFIG_SPIRAM=y` 时将 `StripWorkspace::effects_domain` 切换为 `MemoryDomain::kPsramRequired`（DMA 条带缓冲仍强制保持在 `MemoryDomain::kDmaSram`）；
  * 补齐 `InternalAllocator` 在 `CONFIG_SPIRAM` 开启时的条件路由：`kDmaSram` 始终走 `MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA`；`kPsramRequired` 走 `MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT`（不回退内部 RAM）；`kPsramPreferred` 优先 `MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT`，失败时回退内部 RAM；`kDefault` 走 `MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT`；
  * 默认 `CONFIG_SPIRAM=n` 下 `320×240` 的 `kBoardBudget` 与内部 RAM 门禁（`min_free_ram >= 32768`、`largest_free_block >= 16384`、`stack_high_water_bytes >= 3072`）保持完全不变。

### 1.3 明确非目标
* 不修改 `include/mooncake_ui/` 中的任何公开头文件签名、结构体布局与 ABI（`sizeof(DrawCmd)` 保持不变）；
* 不修改 `l1_showcase` 三个展示页面的视觉设计与动效脚本（确保前后性能对比完全同工作负载）；
* 不放宽任何现有单元测试或 `l1_showcase` 门禁。

---

## 2. 目录与文件清单

允许修改或新增的精确文件范围如下（禁止改动 `include/mooncake_ui/` 公开头文件）：

* **修改**：
  * `src/render/pixel_encoding.h`
  * `src/render/software_rasterizer.cc`
  * `src/render/effects.cc`
  * `examples/l1_showcase_esp_idf/main/Kconfig.projbuild`
  * `examples/l1_showcase_esp_idf/main/main.cc`
  * `tests/unit/test_effects.cc`（补充 `/ 255` 穷举等价性、StackBlur `radius <= 255` 与 `> 255` 及裁剪偏移边界单测）
  * `tests/unit/test_vector.cc`（补充实色半透明/全覆盖快路径、线性/径向渐变步进与 `kPattern` 2 的幂极值坐标边界单测）
* **允许新增（内部私有头）**：
  * `src/render/effects_blend.h`（仅被 `src/render/` 内部包含，受 `#if MCUI_RENDER_EFFECTS` 保护，不纳入公开头与编译源列表）

---

## 3. 公开 API、数据结构与核心不变量

* **公开 API 零变更**：`include/mooncake_ui/render/*.h` 全部保持不动，`sizeof(DrawCmd)` 在 ALL OFF / VECTOR / ALL ON 及各平台 ABI 下维持 v1.4 基线不变。
* **零隐式堆分配不变量**：`nm -u libmcui_render.a` 在 ALL OFF 与 ALL ON 下均保持 0 隐式堆分配符号（`malloc`/`calloc`/`realloc`/`free`/`operator new` 均为 0）。
* **模块物理裁剪不变量**：`MCUI_RENDER_EFFECTS=0` 时，新增的内部私有头不得引入任何未守卫代码或多余符号；`MCUI_RENDER_VECTOR=0` 时，矢量扫描线快路径代码完全被条件编译剔除。
* **三路渲染一致性不变量**：`kDirectBuffer`、`kPartialStrip` 与 `RenderToSurface`（FullFrameRef）在全部 `l1_showcase` 视口与帧序列上逐像素完全一致。

---

## 4. 边界条件与错误处理

* **无除法 `/ 255` 精确性**：`Div255Round(x)` 在全部 `x ∈ [0, 65025]` 上必须与 `(x + 127) / 255` 逐值完全一致（由单元测试全量穷举断言）。
* **`BlurLine` 定点数精度与防溢出**：
  * `radius ∈ [1, 255]` 上 32 位累加 + `uint64_t` 定点数乘移结果须与原始 `int64_t` 精确四舍五入结果误差 `<= 1 LSB`（优先逐值精确一致），且 Direct / Strip / FullFrameRef 三路逐字节完全一致；
  * `radius > 255`（含极端大半径）回退 `int64_t` 安全路径，不得溢出或产生 UB；
  * `output_offset.x > 0` 或 `output.width < input.width` 的分块模糊场景须与整图模糊后再裁剪的结果完全一致。
* **矢量扫描线步进安全回退**：
  * 极值变换矩阵、超大坐标、`NaN`/`Inf`、退化梯度（`linear_scale_ == 0` / `radial_radius_ <= 0`）、非 2 的幂尺寸图案均须保留安全回退，严禁引入 UB 或破坏现有 `test_vector` 边界用例。
* **ESP-IDF 无 PSRAM 退化保护**：当 `CONFIG_SPIRAM` 未定义或为 `n` 时，`InternalAllocator` 仍拒绝 `MemoryDomain::kPsramRequired`（返回 `nullptr`），不得出现编译警告或未定义宏错误。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **全矩阵单测与门禁无回归**：
   * ALL OFF `ctest` **12/12** 全绿、零警告；
   * ALL ON `ctest` **16/16** 全绿、零警告（含本次新增边界单测）；
   * `l1_showcase --self-test`、`320×240 rect`、`240×240 round`、`466×466 round`、`320×240 round`、`240×320 round` 全部 PASS（热路径显式/全局分配均 `0/0`，三路逐像素一致）；
   * ASan + UBSan 下跑通全部单测与 `l1_showcase`（`320×240 rect`、`466×466 round`、`--self-test`），零越界、零 UB、零泄漏；
   * `nm -u libmcui_render.a` 隐式分配符号为 **0**；
   * WASM `l1_showcase_wasm` 零警告构建通过；
   * ESP-IDF `examples/l1_showcase_esp_idf` 在默认 `CONFIG_SPIRAM=n` 下零警告编译通过，并记录优化前后 Flash / 静态 DRAM 体积变化。
2. **量化性能对比报告（必须同环境前后实测）**：
   * **Headless `--mode perf` 前后对比（强制由 Implementer 完成）**：记录 `75ecdf5` 基线 vs 本次优化在 `320×240 rect` 与 `466×466 round` 下三页的 `render_us` / `total_p50` / `total_p95` 与加速比；
   * **M5Stack Core2 无 PSRAM 真机实测对比**：Implementer 仅负责完成 `CONFIG_SPIRAM=n` 固件零警告编译并记录 Flash/DRAM 体积（**不要执行烧录，严禁运行 `idf.py monitor`**，避免串口监控或 `Play()` 死循环挂起）；真机烧录与串口 `showcase_report.json` 采集由 Human Owner 完成后提供给 Architect 执行最终 `ACCEPTED` 验收（对照 `75ecdf5` 基线：`minimal_clock` 109 ms、`pop_print_poster` 1,716 ms、`frosted_weather` 首帧 13,391 ms / P95 536 ms）。
3. **代码整洁与红线检查**：
   * 非 `examples/` 改动遵循 `AGENTS.md` §3.1 极简不变量注释规范；
   * 未破坏 `L3 → L2 → L1 → HAL` 单向依赖；
   * `git diff --check` 通过，不擅自提交 commit、不留临时产物。

---

## 6. 变更日志（Changelog）

* **2026-11-23（Architect 冻结前修订）**：
  * 按 `docs/SPEC_PROTOCOL.md` §4 补全目录与文件清单、公开 API 与不变量及变更日志章节；
  * 明确优化 1 中 `Div255Round` 仅用于无符号 `[0, 65025]`，排除 `FilterNoiseOverlay` 有符号除法并明确 `kMultiply` 防溢出保护；
  * 明确优化 2 中 `BlurLine` 使用 `int32_t` 累加器 + `uint64_t` 无除法定点数乘移，防止 32 位乘法溢出；
  * 补齐优化 3 实色快路径缺失的 `data.opacity == 255 && data.paint.color.a == 255` 守卫、线性/径向渐变有限性守卫及 `kPattern` 位掩码 `[-0x1p31f, 0x1p31f)` 防 UBSan 守卫；
  * 明确优化 4 中 `MCUI_SHOWCASE_USE_PSRAM_EFFECTS` Kconfig 项及 `InternalAllocator` 对 `kDmaSram`/`kPsramRequired`/`kPsramPreferred` 的精确路由；
  * 明确 Core2 真机烧录在无连接硬件时的协作回退条款，避免阻塞 Implementer 交付。
* **2026-11-23（Architect 验收归档）**：
  * 宿主机 ALL OFF（12/12）、ALL ON（16/16）、ASan+UBSan、WASM、ESP-IDF（`CONFIG_SPIRAM=n`，Flash +3.20% / 静态 DRAM 0 B 增量）、`l1_showcase` 全视口三路一致性与零隐式分配符号全部验收通过；macOS arm64 `--mode perf` `frosted_weather` 录得 1.49×–1.57× 加速；归档至 `docs/specs/archive/22-l1-hotpath-optimization.md`。
