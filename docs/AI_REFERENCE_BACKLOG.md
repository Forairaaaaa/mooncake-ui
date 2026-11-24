# AI 友好接口与平台硬件对接参考文档 — 素材备忘（Backlog）

* **定位**：本文件用于暂存实机项目与硬件集成中沉淀出的高频最佳实践与平台对接经验，待后续统一整理为面向人类开发者与编码 Agent 的完整参考手册（不替代 `docs/ARCHITECTURE.md` / `docs/L1_ARCHITECTURE.md` 规范正文）。

## 1. 高速异步双条带 + TE 同步 `IDisplayBackend` 范式（来自 M5Stack StopWatch / C152 实机集成）
* **背景**：466×466 圆屏 AMOLED（如 CO5300 QSPI）在无 PSRAM 或带宽敏感的 MCU 上跑 ~59 FPS 无撕裂。
* **核心流水线时序**（全部板级 GPIO、QSPI 驱动与扫描线参数留在应用侧后端，不进库本体）：
  1. **只在复用在途槽位时等待**：`WaitSurfaceReady(surface)` 仅在即将复用仍在 DMA 传输中的条带槽位时阻塞等待，不提前清空整个流水线；
  2. **首条带渲染完成后再等 TE**：利用第一条带的 CPU 光栅时间与前帧扫描期重叠，待第一条带光栅完成、准备提交首个 `Present` 时再等待 TE 信号，最大化可用绘制窗口；
  3. **末条 DMA 延后收口**：`EndFrame()` 不强制同步等待最后一条带 DMA 传完，允许将末条 DMA 完成检查延后到下一帧启动或空闲周期，减少 CPU 空转（若宿主在空闲期需复用或释放条带内存，须先显式完成收口）。
* **帧时拆解观测**：将总帧时拆为 `render_us`（录制 + 光栅）、`present_wait_us`（条带提交 + 槽位/TE 等待）与 `end_frame_us`（末条 DMA 收口），便于一眼区分“光栅瓶颈”还是“总线/TE 同步瓶颈”。

## 2. ESP32-P4 PPA 硬件加速与 PSRAM 对接范式（来自 M5Stack Tab5 Spec 23 + Spec 24 实机验证）
* **零改库装饰器模式**：通过实现 `IRasterizer::FinishSurface(const Surface&)` 接入异步 2D 加速，不修改 `include/` 与 `src/`。
* **核心红线与避坑点**：
  * 动态查询 `esp_cache_get_alignment(MALLOC_CAP_SPIRAM, &line)`（不写死 64 B，失败则降级纯软件）；
  * 登记父分配并验证像素区 + IDF v5.4 驱动提交期整行缓存窗口均在分配内；禁用 `M2C | UNALIGNED`；
  * 保守 `owner = kCpu | kDevice` 模型 + 读写借用计数（仅读源释放时不冗余 M2C），解决 Effects `CopyPixels` 绕过 `Draw` 的脏缓存行问题；
  * 严格区分 `kStrictExact`（`mismatched_pixels == 0`：Fill、1:1 Blit、`det == +1` 正交旋转）与 `kExperimentalApprox`（Blend / A8 / 双线性缩放，按 R5/G6/B5 报告误差）；
  * 非阻塞 PPA + 有界等待（禁用 `portMAX_DELAY`）；
  * Tab5 `Panel_DSI`（720×1280 单缓冲）横屏 `1280×720` 对应 **PPA 270° CCW**，使用主画布父基址 + `area.x/y` 避免二次偏移。

## 3. 后续待补充主题清单
* 常见 MCU 平台（ESP32 / ESP32-S3 / ESP32-P4 / RP2350 / STM32H7）内存域划分（SRAM 条带 vs PSRAM 全帧 vs DMA 缓冲）选型表；
* L1 / L2 / L3 选层与 `CustomCanvas` 降层逃生舱 AI 提示模板；
* 常见性能瓶颈排查清单（大半径细圆弧、软件双线性采样、大面积 StackBlur、脏区合并阈值调优）。
