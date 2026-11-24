# Spec 24: M5Stack Tab5（ESP32-P4）PPA 硬件加速与 PSRAM 对比测试示例

* **Spec 编号**：24
* **状态**：`Accepted`
* **所属 Phase**：L1 Hardware Validation（v1.5）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/L1_ARCHITECTURE.md`（v1.5 基线）、`docs/specs/archive/23-l1-hw2d-extension-hook.md`、`docs/DEVELOPMENT.md`
* **依赖的已验收 Spec**：Spec 23（`IRasterizer::FinishSurface` 扩展同步契约）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 目标、架构裁决与硬件定位
本 Spec 在 `examples/tab5_ppa_benchmark/` 下新增面向 **M5Stack Tab5（ESP32-P4，物理 720×1280 MIPI-DSI 屏、横屏逻辑 1280×720，32 MB PSRAM，768 KB SRAM，内置 PPA 2D 像素处理加速器）** 的独立 ESP-IDF v5.4 示例工程，用于实机验证 Spec 23“零改库”扩展契约并量化 SW vs PPA 性能。

**Architect 两项前置裁决（冻结验收语义）**：
1. **严格等价路径 vs 硬件近似实验路径显式分离**（绝不削弱 Spec 23 §3.3 逐像素契约）：
   * **Spec 23 严格等价模式（`PpaPolicy::kStrictExact`，默认）**：仅分派与 `SoftwareRasterizer` 在原生 `kRgb565` 上**逐字值完全一致（`mismatched_pixels == 0`）** 的操作（`Fill`、1:1 不透明 `kBlit`/`kBlitSurface`、精确 `det == +1` 的 90°/180°/270° 1:1 `kBlitSurface`）；一切存在舍入、镜像或边界差异的操作回退软件；
   * **硬件算法实验模式（`PpaPolicy::kExperimentalApprox`）**：在严格路径基础上额外开启 PPA `Blend`（半透明 RGB565 与 8-bit `kAlphaMask`）与 PPA `SRM` 双线性缩放，**在 HUD、串口表与 JSON 中显式标注 `experimental_approx: true`**，按原生 R5/G6/B5 分通道报告最大绝对差与超阈像素数，**不以实验路径结果宣称 Spec 23 逐像素等价**。
2. **单缓冲 MIPI-DSI 撕裂策略**：锁定版本 `M5GFX 0.3.0` 的 `Panel_DSI` 配置 `num_fbs = 1`（单 PSRAM DPI 帧缓冲持续扫描），硬件上不具备 VSYNC 原子换页能力。实机硬门禁定义为**无花屏、无错位、无越界/缓存花块、触摸坐标准确**；单缓冲下的撕裂仅作现象记录，不作“零撕裂”硬门禁。

### 1.2 明确非目标
* **严禁修改仓库根 `CMakeLists.txt`、`include/`、`src/`、`backends/`、`Kconfig`、`library.json` 或任何既有示例（库本体零改动）**；
* 不在仓库内引入通用多芯片 HAL 抽象，本示例仅面向 `esp32p4`（`board_M5Tab5`）；
* 不启用 L2/L3（`CONFIG_MCUI_ENABLE_CORE=n`、`CONFIG_MCUI_ENABLE_KIT=n`），纯 L1 交付。

---

## 2. 目录与文件清单

仅允许在 `examples/tab5_ppa_benchmark/` 下新增以下文件（交付前须按本白名单核对暂存、未暂存及未跟踪项；禁止提交 `build/` 或 `managed_components/`）：

* `examples/tab5_ppa_benchmark/CMakeLists.txt`（动态解析上级 `mooncake-ui` 为 `EXTRA_COMPONENT_DIRS`）
* `examples/tab5_ppa_benchmark/sdkconfig.defaults`（锁定 ESP32-P4 + 200 MHz PSRAM + `PERF` 优化 + `CONFIG_HEAP_USE_HOOKS=y` + L1 裁剪开关）
* `examples/tab5_ppa_benchmark/dependencies.lock`（组件管理器在工程根目录生成的锁文件，须与 `main/idf_component.yml` 一致）
* `examples/tab5_ppa_benchmark/main/CMakeLists.txt`（动态取得 `mooncake-ui` 组件名，兼容 Docker `/workspace` 挂载；`PRIV_REQUIRES "${mcui_component_name}" esp_driver_ppa esp_mm esp_timer`）
* `examples/tab5_ppa_benchmark/main/idf_component.yml`（精确锁定 `m5stack/m5unified: "==0.2.29"` 与 `m5stack/m5gfx: "==0.3.0"`）
* `examples/tab5_ppa_benchmark/main/ppa_rasterizer.h` / `ppa_rasterizer.cc`（外部 `PpaRasterizer` 装饰器、注册分配表、非阻塞同步与 Cache 维护）
* `examples/tab5_ppa_benchmark/main/tab5_dsi_backend.h` / `tab5_dsi_backend.cc`（MIPI-DSI 呈现后端：非阻塞 PPA SRM + 有界等待 270° CCW 旋转直写 DPI 帧缓冲 + `M5GfxBackend` 回退）
* `examples/tab5_ppa_benchmark/main/benchmark_scenes.h` / `benchmark_scenes.cc`（4 组 1280×720 上屏场景 + 离屏 `RenderToSurface` ④⑤ / 哨兵 / 队列满 / 降级自检 + PSRAM 资产生成 + 多帧一致性校验）
* `examples/tab5_ppa_benchmark/main/main.cc`（启动自动检验/基准、串口表 + JSON 报告、实机 HUD 与触屏交互）

---

## 3. 架构设计、硬件契约与核心不变量

### 3.1 ESP-IDF v5.4 构建配置、Cache Line 查询与降级分配
* **`sdkconfig.defaults` 必选配置**：
  ```ini
  CONFIG_SPIRAM=y
  CONFIG_IDF_EXPERIMENTAL_FEATURES=y
  CONFIG_SPIRAM_SPEED_200M=y
  CONFIG_COMPILER_OPTIMIZATION_PERF=y
  CONFIG_HEAP_USE_HOOKS=y
  CONFIG_MCUI_ENABLE_CORE=n
  CONFIG_MCUI_ENABLE_KIT=n
  CONFIG_MCUI_RENDER_VECTOR=y
  CONFIG_MCUI_RENDER_EFFECTS=y
  CONFIG_MCUI_RENDER_TTF=n
  CONFIG_MCUI_RENDER_CODEC_QOI=n
  CONFIG_MCUI_RENDER_CODEC_PNG=n
  CONFIG_MCUI_RENDER_CODEC_JPEG=n
  CONFIG_MCUI_RENDER_CODEC_GIF=n
  CONFIG_ESP_MAIN_TASK_STACK_SIZE=32768
  CONFIG_FREERTOS_HZ=1000
  CONFIG_ESP_TASK_WDT_TIMEOUT_S=15
  ```
* **运行时 Cache Line 查询与降级路径（严禁写死 64 B）**：
  * 在示例内封装对 `esp_private/esp_cache_private.h` 中 `esp_cache_get_alignment(MALLOC_CAP_SPIRAM, &ext_cache_line)`（及内部 SRAM 对应对齐）的调用（绑定 `espressif/idf:v5.4`）；
  * 若查询失败或返回值非 2 的幂 / `< 16`：
    * **同时禁用光栅 PPA 与显示 SRM 快路径**（`display_backend = "m5gfx_fallback"`，`status = "DEGRADED"`）；
    * 所有 PSRAM 缓冲改用满足像素自然对齐（`16 B`）的普通 `heap_caps_aligned_alloc(16, raw_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)`，**跳过 PPA 注册与 PPA 专用 `esp_cache_msync`**，以纯软件路径继续运行与呈现；
    * 若主画布本身分配失败，则单独输出致命错误并终止。
* **PPA 可用时的 PSRAM 缓冲分配**（`heap_caps_aligned_alloc(ext_cache_line, aligned_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)`，使用 `CheckedMulSize`/`CheckedAddSize` 防溢出，`aligned_bytes` 向上取整至 `ext_cache_line` 整数倍）：
  * 主画布：`1280 × 720` `kRgb565`（`1,843,200 B` 向上取整分配，记录真实 `alloc_bytes`），供 `Compositor` 以 `RenderMode::kDirectBuffer` 直写；
  * 软件参考画布（独立增量对比）与独立全刷参考画布：各 `1280 × 720` `kRgb565`；
  * 离屏自检画布：`256 × 128` `kRgb565`（已注册父缓冲，验证 ④⑤）与专用带行 padding + 尾部哨兵字节的离屏分配（如 `stride_px = 264` 且尾部保留哨兵页，验证越界/padding 保护）；
  * 预生成只读资产：大尺寸 `kRgb565` 背景/卡片贴图（`640×360`、`320×240`、`128×128`）与 `kAlpha8` 图标蒙版（`128×128`），全部注册为只读父缓冲并在生成后执行一次检查返回值的 C2M 刷入 PSRAM；
  * Effects 工作区：`2 MiB` PSRAM `EffectsScratch`（不注册进 PPA 表，专门验证未注册平面自动回退与上屏 `CopyPixels` 同步）。

### 3.2 `PpaRasterizer` 外部装饰器契约（严格遵循 Spec 23 §3.3 与 IDF v5.4 驱动行为）

1. **父分配注册表与布局相容性证明（固定容量 16 槽，热路径零堆）**：
   * `RegisteredAllocation` 记录：`alloc_base`、`alloc_bytes`、`memory_domain`、`format`、`parent_width`、`parent_height`、`parent_stride_bytes`、`writable`、`owner`（`kCpu` | `kDevice`）、`read_borrows`、`write_borrows`、`needs_m2c` 及借用期限标记；
   * 注册校验：`alloc_base % cache_line == 0`、`alloc_bytes % cache_line == 0`、`parent_stride_bytes >= parent_width * bpp`（RGB565 须被 2 整除），宽整数防溢出校验 `parent_stride_bytes * parent_height <= alloc_bytes`；
   * 每次提交前须分别证明：
     1. 传入 `target`/`source` 视图与父分配布局相容：匹配 `format`、`EffectiveStrideBytes() == parent_stride_bytes`、首地址偏移落在父有效像素网格内且子矩形不越过 `[0, parent_width) × [0, parent_height)`；`target` 必须 `writable == true`；
     2. 像素区 **与 ESP-IDF v5.4 PPA 驱动在取事务槽前实际执行缓存维护的对齐整行窗口** 均严格落在 `[alloc_base, alloc_base + alloc_bytes)` 内；
   * 未注册源/目标、非法/不相容子视图或注册表满均在提交前透明回退 `SoftwareRasterizer`。
2. **保守所有权、源读借用释放与 Cache 维护（消除 `CopyPixels` 漏标脏与窄脏区失效同物理行 CPU 像素）**：
   * 因 ESP-IDF v5.4 的 `ppa_fill`（输出整行 `C2M | INVALIDATE`）、`ppa_blend`（FG/BG 整行 `C2M`，输出整行 `M2C`）、`ppa_srm`（源整行 `C2M`，输出整行 `M2C`）均在入队前操作整行缓存窗口，且 `M2C | UNALIGNED` 会报错；同时在零改库约束下，`Compositor` 的 Effects `CopyPixels` 直接 `memcpy` 写父画布，不经 `IRasterizer::Draw`：
     * **保守 CPU 所有权规则**：已注册可写父分配在初始化以及归还 CPU 后，一律处于 `owner = kCpu`（保守视为“CPU 可能已写”）；
     * 当 `owner == kCpu` 的可写父分配下次移交 PPA（作写目标或读源，进入 `owner = kDevice`）前，必须先执行**检查返回值的** `esp_cache_msync(alloc_base, alloc_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M)`（失败则回退 SW 或报错）；一旦进入 `owner == kDevice` 独占批处理期间，连续 PPA 事务可复用 clean 状态而无需重复全缓冲 C2M；
     * **每笔事务完成时的读写借用释放规则**：每笔 PPA 事务提交时为其源/目标父分配递增 `read_borrows` / `write_borrows`（写目标同时置 `needs_m2c = true`）；事务完成（在排空等待或 `FinishSurface` 消费完成事件）时，释放该事务持有的全部 `read_borrows` 与 `write_borrows`；**当某个可写源分配的最后一笔借用结束（`read_borrows == 0 && write_borrows == 0`）且 `needs_m2c == false`（仅被设备读取、未被设备写入）时，立即恢复 `owner = kCpu` 且无需执行 M2C**（确保调用方随后 CPU 改写该源后，下次再取图会自动触发 C2M）；
     * 设备独占期间（`owner == kDevice`）禁止 CPU 读写该分配；
     * `FinishSurface(const Surface& target)` 按 Spec 23 五元组 `(BytesData(), width, height, EffectiveStrideBytes(), format)` 匹配**原提交视图**并定位父分配：若存在挂起借用或 `needs_m2c == true`，等待全部相关事务完成（同步释放对应源/目标借用）并对 `needs_m2c == true` 的目标执行检查返回值的对齐 `esp_cache_msync(alloc_base, alloc_bytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C)`，清 `needs_m2c = false` 并置 `owner = kCpu` 交还；若 `owner == kCpu` 且无挂起借用与 `needs_m2c == false` 则为 O(1) 幂等空操作；
     * 任何回退 `SoftwareRasterizer::Draw` / `FillRectRaw` 之前，必须先对 `target` 调用 `FinishSurface(target)`，**同时收回 `cmd` 引用的任何处于 `owner == kDevice` 的已注册源分配的设备借用**（执行等待，若 `needs_m2c == true` 则 M2C 并清之，最终置 `owner = kCpu`），确保软件读取看到最新像素。
3. **单提交任务、双引擎保序、限流与强后置条件故障路径**：
   * 仅由单一渲染任务提交。注册 3 个 PPA Client（`FILL`、`BLEND`、`SRM`，各 `max_pending_trans_num = 4`、`PPA_DATA_BURST_LENGTH_128`），统一绑定 `on_trans_done` ISR 回调；
   * **保守保序规则**：跨引擎切换（`Fill/Blend` ↔ `SRM`）一律先排空前序在途事务；同引擎下若新事务读取任一 `write_borrows > 0` 的父分配（写后读依赖）或与在途缓冲存在别名冲突，同样先排空再提交；
   * **槽位与 ISR 竞态处理**：每个 Client 独立追踪在途数（上限 4），提交前先预留槽位、事务序号与读写借用（满则先等待排空）；使用原子/临界区完成计数 + 二值信号量/任务通知循环等待，正确处理 ISR 早于 `ppa_do_*` 返回、多次通知合并及有界超时（`1000 ms`）；
   * **严格遵循 Spec 23 §4 与原版 ESP-IDF v5.4 可观测故障边界（不打补丁修改 Docker 镜像）**：
     * 已证明未入队（如 `ESP_ERR_INVALID_ARG` 或预检失败）：回滚预留槽、序号状态与读写借用，再透明回退 `SoftwareRasterizer`；
     * 所有**原版 ESP-IDF v5.4 驱动可观测的提交后故障**（包括 `1000 ms` 有界等待超时、提交后 `ppa_do_*` 返回非 `ESP_OK` 或完成后的 `esp_cache_msync` 返回非 `ESP_OK`）：**严禁从 `void FinishSurface` 或 `Present` 正常返回渲染调用链**，必须转入**不返回的致命故障路径 `PpaFatalFault(reason)`**，输出诊断日志与失败原因，保持缓冲与 ISR 上下文存活直至安全复位；
     * **上游驱动已知限制声明**：原版 `espressif/idf:v5.4` 的 `dma2d.c`/`ppa_core.c` 将 `RX_DESC_ERROR` 与正常完成并入同一空 `ppa_event_data_t` 回调，应用层公开 API 不可观测单笔描述符错误。本示例坚持兼容原版未修改的 `espressif/idf:v5.4`（不维护补丁镜像），通过提交前 `RegisteredAllocation` 对齐/范围/步进强预检预防描述符错误，并以启动阶段逐像素 SW vs PPA 校验兜底验证实机正确性；
   * 转发 `PrepareFrame` 至 `SoftwareRasterizer`；严禁保存 `&cmd` 指针。
4. **精确加速分派矩阵**：
   * **共用坐标换算、原生色彩与面积门限（Fill / Blend / SRM 统一适用）**：
     * 屏幕坐标到父画布坐标的统一换算：`dst_parent = clip_screen_rect - target_origin + target_offset_in_parent`（其中 `target_offset_in_parent` 为 `target` 在其 `RegisteredAllocation` 中的像素偏移，保证带非零 `target_origin` 与非零子视图偏移的离屏普通瓦片 ④ 坐标精确无误）；
     * 平移类（`kBlit`、1:1 平移 `kBlitSurface` / `Blend` / `kAlphaMask`）按 `clip_screen_rect` 裁切量同步推进源块起点并叠加 `source_offset_in_parent`；旋转/缩放类 SRM 由**屏幕坐标下的裁后半开目标矩形**通过精确逆变换反推源块，再叠加 `source_offset_in_parent`；
     * 原生 `kRgb565` 始终保持 `byte_swap = false`、`rgb_swap = false`；`pic_w = parent_stride_bytes / bpp`；所有 PPA 路径按**裁后面积**（`clip.width * clip.height >= min_ppa_area_px`，默认 `1024 px`）判定，空块跳过。
   * **Spec 23 严格等价模式（`kStrictExact`）允许分派**：
     1. **`FillRectRaw`（独立条目，无 `cmd`）**：取 `clip = clip_screen ∩ target_screen_bounds`，按上述公式换算 `dst_parent`，对 `kRgb565` 强制不透明（`a = 255`），`mask == nullptr`、目标为已注册 `kRgb565` → `ppa_do_fill`（`out.fill_cm = PPA_FILL_COLOR_MODE_RGB565`、`fill_argb_color = {b, g, r, 255}`）；
     2. **`Draw(kFillRect)`**：取 `clip = clip_screen ∩ cmd.clip ∩ cmd.bounds ∩ target_screen_bounds`，按上述公式换算 `dst_parent`，要求 `cmd.color.a == 255`、`!cmd.dither`、`cmd.blend_mode ∈ {kSrcOver, kSrc}`、`cmd.alpha_mask == nullptr`、`mask == nullptr`、目标为已注册 `kRgb565` → `ppa_do_fill`；
     3. **`Draw(kBlit)`（独立条目）**：要求 `cmd.color.a == 255`、`!cmd.dither`、`cmd.blend_mode ∈ {kSrcOver, kSrc}`、`cmd.alpha_mask == nullptr`、`mask == nullptr`、源与目标均为已注册 `kRgb565` 且父分配无重叠、整数 `dst` 1:1 拷贝 → `ppa_do_scale_rotate_mirror`（`scale = 1.0f, PPA_SRM_ROTATION_ANGLE_0`）；
     4. **`Draw(kBlitSurface)`（SRM 共用门禁 + 严格 1:1 平移/旋转）**：
        * **SRM 共用门禁**（严格与实验 SRM 均必须满足）：`opacity == 255`、`!cmd.dither`、`cmd.blend_mode ∈ {kSrcOver, kSrc}`、`cmd.alpha_mask == nullptr`、`mask == nullptr`、源与目标均为已注册 `kRgb565` 且父分配无重叠、变换矩阵有限可逆无剪切、目标落点为精确整数；
        * **严格 1:1 / 旋转附加门禁**：仅接受 4 个 **`det == +1`** 的纯旋转矩阵（`0°`: `(1,0;0,1)`、`90° CCW`、`180°`、`270° CCW`，**显式拒绝 `det == -1` 的镜像矩阵如 `diag(-1, 1)`**）；由屏幕坐标裁后半开矩形经精确逆变换反推源块并加 `source_offset_in_parent`，核验完全落在源有效边界内，90°/270° 交换输出宽高 → `ppa_do_scale_rotate_mirror`（`scale = 1.0f`）。
   * **硬件算法实验模式（`kExperimentalApprox`，在 `kStrictExact` 基础上额外开启）**：
     5. **`Draw(kBlitSurface)`（SRM 双线性缩放）**：须先满足上述 **SRM 共用门禁**（含 `opacity == 255`、`!cmd.dither`、`kSrcOver`/`kSrc`），且仅接受上述 4 个 `det == +1` 旋转与正 `n/16` 轴缩放（`n >= 1`）的组合、`sample_mode == SampleMode::kBilinear`（`kNearest` 严禁走硬件双线性）、`edge_mode == EdgeMode::kClamp`、两轴均满足 `(src_block_w * n) % 16 == 0 && (src_block_h * n) % 16 == 0`，且未被脏区二次裁切（或可精确逆映射保留滤波邻点、采样相位与边界规则） → `ppa_do_scale_rotate_mirror`；
     6. **`Draw(kBlitSurface)`（半透明 RGB565 混合）**：`0 < opacity < 255`、`!cmd.dither`、`cmd.blend_mode == BlendMode::kSrcOver`、整数 1:1 平移、`cmd.alpha_mask == nullptr`、`mask == nullptr`、非重叠已注册 `kRgb565`（BG 为目标原位、FG/BG 等大、输出与 BG 同位） → `ppa_do_blend`（`fg_alpha_update_mode = PPA_ALPHA_FIX_VALUE`、`fg_alpha_fix_val = opacity`）；
     7. **`Draw(kAlphaMask)`（8-bit 着色蒙版）**：`bpp == 8`、`!cmd.dither`、`cmd.blend_mode == BlendMode::kSrcOver`、`cmd.alpha_mask == nullptr`、`mask == nullptr`、非重叠已注册 `kAlpha8` 源与 `kRgb565` 目标；`color.a == 0` 跳过、`color.a == 255` 用 `PPA_ALPHA_NO_CHANGE`、`1 <= color.a <= 254` 用 `PPA_ALPHA_SCALE` 且固定 `fg_alpha_scale_ratio = static_cast<float>(color.a) / 255.0f`（满足 v5.4 开区间 `(0, 1)`），`fg_fix_rgb_val = {b, g, r}` → `ppa_do_blend`。
   * **其余由 `IRasterizer::Draw` 处理的命令**（预乘 `kArgb8888` 贴图、`RoundRect`、`Line`、`Arc`、`Text`、`VectorPath`、带 `AlphaMaskDesc` 或 `IMaskSpanProvider`、镜像/半透明缩放、未注册平面、小于门限面积）一律先同步收回目标及源设备写借用，再回退 `SoftwareRasterizer`。（`CustomPixelPass` 由 `Compositor` 直接调用，不经 `IRasterizer::Draw`，单独统计 `custom_pass_ops`。）

### 3.3 `Tab5DsiBackend`（MIPI-DSI 呈现、坐标与触摸映射）
* 逻辑画布固定横屏 **`1280 × 720`（`kRgb565`，`byte_swap_565 = false`）**；**快路径与回退路径初始化时均执行 `M5.Display.setRotation(1)`**。
* **快路径启用条件（全部满足方可启用，否则降级至 `M5GfxBackend`）**：
  1. 锁定 `M5Unified == 0.2.29` / `M5GFX == 0.3.0`，且缓存行对齐查询成功；
  2. 仅接受本镜像 IDF v5.4 支持的 **`m5::board_t::board_M5Tab5`**（不接管超出 v5.4 芯片修订上限 `199` 的 `board_M5Tab5X`）；**校验实际内屏显示对象 `M5.Display` 本身**的板型与初始化结果（不仅是主机 `M5.getBoard()`）及物理面板尺寸 `720 × 1280`、`rgb565_nonswapped`（stride `1440 B`）；
  3. 确认上述条件后再向下转型为 `lgfx::Panel_DSI*`，取得 `void* dpi_fb = panel->config_detail().buffer` 非空且按 `ext_cache_line` 对齐，使用已证明容量 **`1,843,200 B`**（不信任默认 `buffer_length == 0`，严禁虚增）；
  4. 首次接管前完成 `M5.Display.waitDisplay()` / 结束写事务并对 DPI 帧缓冲做一次检查返回值的 C2M 清理。
* **绑定主画布校验、防二次偏移与同步等待**：
  * `Tab5DsiBackend` 显式绑定当前运行中的主画布父分配（SW 参考画布与 PPA 主画布各自绑定自身父基址）；
  * `Present(area, src)` 按完整五元组核对 `src` 与 `bound_primary_.SubSurface(area)` 一致，然后统一以**主画布父基址**、`in.pic_w = 1280`、`in.block_offset_x = area.x`、`in.block_offset_y = area.y` 提交（绝不二次偏移）；
  * 结合 Tab5 面板 `offset_rotation = 0` 与 `setRotation(1)`：逻辑点 `(x, y)` → 物理 `(719 - y, x)`，逻辑半开矩形 `(x, y, w, h)` → 物理 `(720 - y - h, x, h, w)`，对应 **`PPA_SRM_ROTATION_ANGLE_270`（270° CCW）**；
  * `Present` 采用**非阻塞 SRM 提交（先设 `config.mode = PPA_TRANS_MODE_NON_BLOCKING`，再调用 `ppa_do_scale_rotate_mirror(client, &config)`）+ 有界等待（`1000 ms`）**（绝不使用 `portMAX_DELAY` 的 IDF 阻塞模式），等待该笔搬运完成后再返回 `Present`（对调用方保持同步，确保 `kDirectBuffer` 下一脏区不与显示 SRM 读冲突）；超时走 `PpaFatalFault`；
  * PPA 直写 PSRAM 完成后 DPI DMA 直接可读（仅切回 CPU/`M5GfxBackend` 时先对 DPI 帧缓冲做 M2C 失效）；`M5.Touch` 已内部 `convertRawXY`，直接消费逻辑 `(x, y)`。

### 3.4 性能归因、四组场景、完备自检与 JSON 契约
* **精确计时与热路径零分配观测**：
  * `present_us` = 单帧内 `Tab5DsiBackend` 全部调用的累计墙钟微秒；`render_us = total_render_frame_us - present_us`；
  * `PpaFrameCounters` 按算子细粒度分项统计：`raster_fill_ops`、`raster_srm_copy_ops`、`raster_srm_rotate_ops`、`raster_srm_scale_ops`、`raster_blend_rgb565_ops`、`raster_blend_a8_ops`、`display_srm_ops`、`sw_fallback_ops`、`custom_pass_ops`、`finish_calls`、`finish_waits`、`ppa_submit_us`（含驱动内缓存维护）、`ppa_wait_us`、`explicit_cache_sync_calls`、`explicit_cache_sync_bytes`、`explicit_cache_sync_us`；
  * **可观测热路径分配钩子**：启用 `CONFIG_HEAP_USE_HOOKS=y`，实现 `esp_heap_trace_alloc_hook` / `esp_heap_trace_free_hook`（ISR 安全原子计数），在基准计时窗口内开启观测并统计 `hot_alloc_count`；启动时注入一次已知小块分配/释放做阳性对照，验证钩子计数 `>= 1` 后清零；
  * 固定同一显示后端、同一 200 MHz PSRAM 时钟与同一帧序列；拒绝将 `RenderStatus::kIdle` 帧计入计时样本；校验与计时帧严格剥离 HUD、串口与触屏轮询。
* **四组 1280×720 确定性上屏场景**（固定资产、稳定 `DrawId`、固定帧号动画参数）：
  1. **`fill_heavy`（`kStrictExact`）**：1280×720 背景清屏 + 多层大尺寸 RGB565 卡片（含红/绿/蓝/不对称色）+ 局部 `RoundRect` 与 `Text`（断言 `raster_fill_ops > 0`）；
  2. **`blit_blend`（`kStrictExact` & `kExperimentalApprox` 双测）**：640×360 背景贴图 + 移动不透明 1:1 卡片 + 半透明（`opacity ∈ {1, 127, 128, 254}`）卡片 + 8-bit `kAlphaMask`（覆盖 `0/1/127/128/254/255` 梯度及 `color.a ∈ {128, 255}`）；严格模式断言 `raster_srm_copy_ops > 0`，实验模式分别断言 `raster_blend_rgb565_ops > 0` 且 `raster_blend_a8_ops > 0`；
  3. **`srm_transform`（`kStrictExact` & `kExperimentalApprox` 双测）**：严格模式测非方形卡片精确 90°/180°/270° 旋转（含非零源偏移裁切，断言 `raster_srm_rotate_ops > 0`）；实验模式测 `EdgeMode::kClamp` 双线性缩放，使用 `128×128` 源贴图覆盖 `{8, 12, 16, 17, 24}/16`（输出 `64×64` 至 `192×192`，含 `128×128 × 17/16 = 136×136` 验证不可约 1/16 步进精度且全部远大于 `min_ppa_area_px`，断言 `raster_srm_scale_ops > 0`）；
  4. **`mixed_ui_effects`（`kStrictExact`）**：底层大图填充/贴图 + 固定 `radius = 6`、区域 `{240, 120, 800, 480}` 的 `EffectsPassStackBlur`（2 MiB 未注册 PSRAM `EffectsScratch`，期望 `RenderStatus::kOk`）+ 顶层文字/圆角控件 + 一张**严格位于模糊区外（留出 `> radius` 边距，例如 `x ∈ [16, 200]`、面积 `>= min_ppa_area_px`）的移动不透明卡片**。命中门禁按记录分别绑定：**`full` 记录**断言 `custom_pass_ops > 0` 与 `mismatched_pixels == 0`（全屏 4 块 `640×360` 瓦片均与模糊区相交，`raster_fill_ops == 0` 合法）；**`dirty` 记录**（仅模糊区外卡片增量移动，绕过 Effects 走主画布 `DrawTile`）断言 `raster_fill_ops > 0` 与 `mismatched_pixels == 0`。
* **启动契约自检套件（独立于 30 帧计时，结果单独汇总于顶层 `self_checks`）**：
  1. **独立全刷参考多帧核对**：每个场景以独立 `Compositor` 历史先全刷 1 帧再跑连续 4 帧增量脏区（共 5 帧，覆盖多脏区、右下边界、跨 Cache Line 非对齐窄块）；**每帧均与同一帧的独立 SW 全刷参考逐像素比对**，并断言脏区外像素与前帧完全一致；
  2. **严格 vs 实验门禁**：`kStrictExact` 要求 5 帧合计 `mismatched_pixels == 0`；`kExperimentalApprox` 按原生 R5/G6/B5 报告跨 5 帧最大绝对差、5 帧合计超阈像素数与首个差异 `[frame, x, y]`，硬门禁为 Blend `max_r5 <= 1, max_g6 <= 1, max_b5 <= 1`、SRM 缩放 `max_r5 <= 2, max_g6 <= 2, max_b5 <= 2`（任一超阈即该记录 `FAIL`）；
  3. **必跑专项反例与边界用例**：
     * **CPU Effects 瓦片 → 同父普通 PPA 瓦片 → 整幅读回（P0-1 反例）**：验证前序 CPU `CopyPixels` 写入的像素在后续 PPA 瓦片 M2C 后完好无损；
     * **可写源读借用释放与改写再取图（`SRM(B→A) → FinishSurface(A) → CPU 改写 B → 再次 SRM(B→A)`）**：验证 `B` 的读借用在事务完成时释放并恢复 `kCpu`（无冗余 M2C），随后 CPU 改写 `B` 在下次 `SRM(B→A)` 前自动触发 C2M 且目标 `A` 读回与新内容一致；
     * **离屏 `RenderToSurface` ④ 与 ⑤**：在已注册 `256×128` 画布上，④ 使用受限 scratch 子区强制水平双瓦片（瓦片 1 含 pass，瓦片 2 为面积达门限且具非零 `target_origin` / 非零子视图偏移的普通 PPA Fill），⑤ 使用无 pass 列表；分别断言原视图五元组匹配、边界命中计数 `> 0`、返回即读与 SW 零差且 `read_borrows == 0 && write_borrows == 0`；
     * **带 padding/尾哨兵离屏分配**：验证 PPA 写入不破坏行 padding 与尾部哨兵字节；
     * **SRM 正负例**：非方形非零源偏移裁切旋转正例（`raster_srm_rotate_ops > 0`、`mismatched_pixels == 0`）；镜像矩阵 `diag(-1, 1)` 负例与半透明 `1.5×` 缩放负例（均须回退 SW，`raster_srm_*_ops == 0` 且与 SW 零差）；
     * **`Fill → Blend → SRM → SW → PPA` 交替 + 4 槽队列满限流**：使用无冲突 Fill 配合可控完成通知消费门控，断言高水位 `== 4`、第 5 笔进入限流排空分支且最终全部有序完成；
     * **显示快路径 + 强制 `M5GfxBackend` 回退 + 注入对齐查询失败自检**：四角不对称色 + 非零原点窄块及邻域核对；注入对齐查询失败验证降级 `SW` 可呈现且 `raster_srm_*_ops == 0`、`display_srm_ops == 0`。
* **30 帧基准统计与 JSON 冻结格式（含明确多帧聚合口径）**：
  * 每组（场景 × 策略 × `{full, dirty}`）执行 **5 帧预热 + 30 帧有效计时**（`full` 每帧 `InvalidateAll()`，`dirty` 推进动画并断言非 `kIdle`）；排序取 `p50 = samples[14]`、`p95 = samples[28]`、`fps = 1e6 / total_p50_us`、`speedup_x = sw_render_p50_us / ppa_render_p50_us`。
  * **多帧聚合口径**：
    * `mismatched_pixels` 与 `over_threshold_pixels`：对该场景×策略对应 **5 帧校验帧求和**；
    * `max_r5_diff` / `max_g6_diff` / `max_b5_diff`：取该 **5 帧校验帧的跨帧最大值**；
    * `first_mismatch`：记录首个出现差异的 `[frame, x, y]`（无差异则为 `null`）；
    * `ops`：对该条记录的 **30 个有效计时帧求和**（预热 5 帧与专项自检不混入，专项自检另计于顶层 `self_checks`）。
  * **每条记录冻结 JSON Schema 样例**（未测字段输出 `null` 或 `status: "SKIP"`，实测为零输出 `0`）：
    ```json
    {
      "scene": "srm_transform",
      "policy": "experimental_approx",
      "refresh_mode": "dirty",
      "experimental_approx": true,
      "status": "PASS",
      "valid_frames": 30,
      "verify_frames": 5,
      "sw_render_p50_us": 14200,
      "ppa_render_p50_us": 3100,
      "ppa_render_p95_us": 3400,
      "present_p50_us": 1800,
      "fps": 204.1,
      "speedup_x": 4.58,
      "dirty_pixels_p50": 147456,
      "hot_alloc_count": 0,
      "mismatched_pixels": 42,
      "max_r5_diff": 1,
      "max_g6_diff": 1,
      "max_b5_diff": 1,
      "over_threshold_pixels": 0,
      "first_mismatch": [1, 240, 120],
      "ops": {
        "fill": 30, "srm_copy": 0, "srm_rotate": 0, "srm_scale": 60,
        "blend_rgb565": 0, "blend_a8": 0, "display_srm": 30,
        "sw_fallback": 30, "custom_pass": 0
      },
      "first_failure_reason": null
    }
    ```
  * **总体 `status` 汇总规则**：任一 `self_checks` 或基准记录 `FAIL` → 总体 `FAIL`；无 `FAIL` 但处于对齐/初始化降级 → `DEGRADED`；全部通过 → `PASS`。顶层同时输出 `board`、`m5unified_version`、`m5gfx_version`、`cache_line_bytes`、`display_backend`、`psram_free_bytes`、`internal_ram_free_bytes`、`self_checks`、`first_failure_reason`。
* **实机触屏交互**：基准完成后进入实时循环，顶部简洁 HUD 显示模式/FPS/耗时/算子占比，触屏按钮切换 `SW / PPA-Strict / PPA-Approx`、`下一场景`、`Full / Dirty` 与 `重跑基准`（切换/重跑时重置历史并先全刷）。

---

## 4. 边界条件与错误处理

* **PPA 初始化或对齐不可证**：自动降级纯软件（同时关闭光栅 PPA 与显示 SRM），跳过 PPA 注册与专用 `esp_cache_msync`，报告 `status: "DEGRADED"`。
* **提交后可观测不可恢复故障**：原版 ESP-IDF v5.4 下凡出现 `1000 ms` 等待超时、提交后 `ppa_do_*` 异常或 `esp_cache_msync != ESP_OK`，严禁从 `FinishSurface`/`Present` 正常返回，一律走不返回的 `PpaFatalFault(reason)` 保护后续消费者（原版 v5.4 驱动未向 `ppa_event_data_t` 暴露的底层 `RX_DESC_ERROR` 不要求改镜像打补丁，由提交前强预检与逐像素校验兜底）。
* **无异常与热路径零分配**：启用 `-Wall -Wextra -fno-exceptions -fno-rtti`；渲染循环内 `hot_alloc_count == 0`。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **库本体零侵入与白名单核对**：核对暂存、未暂存与未跟踪文件，确认全部改动严格落在 §2 白名单内（根 `CMakeLists.txt`、`include/`、`src/`、`backends/` 及既有示例零改动）；本机库回归门禁 `ctest` ALL OFF（12/12）与 ALL ON（16/16）全绿。
2. **ESP32-P4 交叉编译零警告**：在统一 Docker 环境（`espressif/idf:v5.4`）下执行：
   ```sh
   ./tools/dev_shell.sh idf.py -C examples/tab5_ppa_benchmark set-target esp32p4
   ./tools/dev_shell.sh idf.py -C examples/tab5_ppa_benchmark build
   ```
   核对生成 `sdkconfig` 中 `CONFIG_SPIRAM=y`、`CONFIG_SPIRAM_SPEED_200M=y`、`CONFIG_HEAP_USE_HOOKS=y`、`CONFIG_MCUI_ENABLE_CORE`/`KIT` 未启用、`CONFIG_MCUI_RENDER_EFFECTS=y`；示例自有源码与 `mooncake-ui` 库源码零编译警告通过，成功生成 `flash_args` 与 `.bin`。
3. **代码整洁**：`examples/tab5_ppa_benchmark/` 允许简洁准确的引导与不变量注释，无废话注释/废弃代码；`git diff --check` 通过，不提交 `build/` 或 `managed_components/`。
4. **实机验收清单（Owner 在 M5Stack Tab5 烧录验证）**：
   * 使用 `./tools/flash_host.sh --idf examples/tab5_ppa_benchmark/build --port "$SERIAL_PORT" --chip esp32p4` 烧录启动；
   * 横屏 `1280×720` 显示无花屏、无错位、无缓存花块，四角颜色与四角触摸准确（单缓冲撕裂如实记录）；
   * 串口报告总 `status == "PASS"`：全部专项反例/边界自检通过、`kStrictExact` `mismatched_pixels == 0`、`kExperimentalApprox` 误差在阈值内、各声称算子计数 `> 0`、`hot_alloc_count == 0`（经阳性对照验证）；
   * 触屏流畅切换模式与场景，无看门狗复位或崩溃。

---

## 6. 变更日志（Changelog）

* **2026-11-23（Architect 起草 `Draft`）**：
  * 完成初稿并提交 `codex 6.2 astra` 横向审查。
* **2026-11-23（吸收 `6.2 astra` 首轮全部 5 P0 / 7 P1 / 2 P2 意见）**：
  * 确立 `kStrictExact` vs `kExperimentalApprox` 分离与单缓冲 DPI 撕裂裁决；补齐 `RegisteredAllocation`、跨引擎排空、锁版、200 MHz PSRAM、270° CCW 映射及多帧统计口径。
* **2026-11-23（吸收 `6.2 astra` 第二轮全部 3 P0 / 5 P1 / 2 P2 意见，保持 `Draft` 待最终确认）**：
  * `[P0-1]` 改用保守 `owner = kCpu | kDevice` 模型（交还 CPU 即视为可能已写，再次移交 PPA 前做检查返回值的 C2M），补齐父布局相容校验、软件回退前收回源设备写借用，及“CPU Effects 瓦片 → 同父普通 PPA 瓦片 → 整幅读回”反例；
  * `[P0-2]` 显示 SRM 改为非阻塞 + 有界等待（禁用 `portMAX_DELAY`）；预检/未入队失败完整回滚槽位与借用；提交后不可恢复故障走不返回的 `PpaFatalFault` 严格兑现 Spec 23 §4；
  * `[P0-3]` 抽取 SRM 共用门禁（含 `opacity == 255`、`!dither`、`kSrcOver`/`kSrc`），严格旋转仅接受 `det == +1` 矩阵并通过逆变换计算裁切源块，补充非方形裁切旋转正例与镜像/半透明缩放负例，固定 A8 `fg_alpha_scale_ratio = color.a / 255.0f`；
  * `[P1-4..8]` 补齐对齐查询失败时的自然对齐纯软件降级与注入自检；收窄至 `board_M5Tab5` 并校验内屏显示对象与五元组 `src`；离屏 ④ 强制受限 scratch 双瓦片与队列满门控高水位 4 断言（移出 `CustomPixelPass` 的 SW 转发描述）；引入独立 SW 全刷参考、带 padding/尾哨兵离屏、细粒度算子命中与 `17/16` 不可约缩放；启用 `CONFIG_HEAP_USE_HOOKS=y` 观测 `hot_alloc_count`（含阳性对照）并冻结 JSON 记录样例与总状态汇总规则；
  * `[P2-1..2]` 修正锁文件路径为 `examples/tab5_ppa_benchmark/dependencies.lock`，分列 `FillRectRaw` 与 `Draw(kFillRect)`，准确标注 IDF Fill 的 `C2M | INVALIDATE` 行为。
* **2026-11-23（吸收 `6.2 astra` 第三轮 1 P0 / 3 P1 意见，保持 `Draft` 待最终确认）**：
  * `[P0]` 明确事务完成时释放全部 `read_borrows`/`write_borrows`；最后一笔借用结束且 `needs_m2c == false` 的可写源立即恢复 `kCpu`（无冗余 M2C），新增 `SRM(B→A) → FinishSurface(A) → CPU 改写 B → 再次 SRM(B→A)` 专项校验；
  * `[P1]` 恢复 Fill/Blend/SRM 共用屏幕坐标到父画布坐标换算公式 `dst_parent = clip_screen_rect - target_origin + target_offset_in_parent`，并明确旋转/缩放源块由屏幕坐标裁后矩形逆映射后叠加 `source_offset_in_parent`；
  * `[P1]` 拆分 `mixed_ui_effects` 的 `full`（仅门禁 `custom_pass_ops > 0` 与零差）与 `dirty`（模糊区外卡片增量移动门禁 `raster_fill_ops > 0`）命中断言；
  * `[P1]` 冻结 JSON 多帧聚合口径（`mismatched_pixels`/`over_threshold_pixels` 按 5 帧求和、通道差跨 5 帧取最大、`first_mismatch` 为 `[frame, x, y]` 或 `null`、`ops` 按 30 有效计时帧求和、`self_checks` 独立上报）。
* **2026-11-23（Architect 冻结为 `Ready`）**：
  * 经 `6.2 astra` 终审确认 `READY_TO_FREEZE`，正式冻结进入实现阶段。
* **2026-11-23（Architect 裁决 `[SPEC_BLOCKER]` 修订 §3.3）**：
  * 采纳方案 1，明确 §3.3 显示 SRM 提交先设置 `config.mode = PPA_TRANS_MODE_NON_BLOCKING`，再调用 `ppa_do_scale_rotate_mirror(client, &config)`，匹配 ESP-IDF v5.4 两参数签名，其余 1000 ms 有界等待与 `PpaFatalFault` 契约不变。
* **2026-11-23（Architect 裁决第 2 次 `[SPEC_BLOCKER]` 修订 §3.2(3) 与 §4）**：
  * 明确本示例必须兼容原版未打补丁的 `espressif/idf:v5.4`（拒绝维护私有补丁镜像与更换 SDK）；将 `PpaFatalFault` 精确界定为原版 v5.4 驱动可观测的全部提交后故障（`1000 ms` 等待超时、提交后 `ppa_do_* != ESP_OK`、`esp_cache_msync != ESP_OK`），如实记录上游 `ppa_event_data_t` 为空导致无法观测底层 `RX_DESC_ERROR` 的限制，由提交前 `RegisteredAllocation` 强预检与逐像素校验兜底；同步将 §3.2(3) 残余 `ppa_pending > 0` 统一为 `write_borrows > 0`。
* **2026-11-23（基于 Tab5 首轮实机看门狗反馈修订 §3.1 与 §3.4）**：
  * 将 `srm_transform` 缩放源贴图由 `256×256` 调整为 `128×128`（仍完整覆盖 `{8, 12, 16, 17, 24}/16` 与不可约 `17/16 → 136×136`，将纯软件双线性像素量降低 4× 以避免单轮 SW 参考耗时过长）；`sdkconfig.defaults` 增加 `CONFIG_ESP_TASK_WDT_TIMEOUT_S=15`，并在校验/基准循环中每次单帧渲染之间 `vTaskDelay(1)` 喂狗，以及在非计时阶段间隙打印简洁阶段进度日志。
* **2026-11-23（Architect 验收 `Accepted` 并归档）**：
  * 库本体零侵入、12 文件白名单、本机 ALL OFF 12/12 与 ALL ON 16/16 回归、原版 `espressif/idf:v5.4` 零警告交叉编译及 M5Stack Tab5 实机全项通过（总 `status == "PASS"`，13/13 专项自检 PASS，12/12 基准记录 PASS，360 帧 `hot_alloc_count == 0`，Fill 4.12×–4.19×、Blend/A8 4.85×–7.70×、严格正交 SRM 7.44×–9.10×、双线性缩放 SRM 78.68×–100.98×）；归档至 `docs/specs/archive/24-tab5-ppa-benchmark-example.md`，并同步更新 `docs/L1_ARCHITECTURE.md` 与 `docs/ARCHITECTURE.md`。
