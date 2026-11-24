# Spec 23: L1 2D 硬件加速免改库扩展同步契约（Zero-Bloat HW2D Extension Hook）

* **Spec 编号**：23
* **状态**：`Accepted`
* **所属 Phase**：L1 Hardware Extensibility（v1.5）
* **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/L1_ARCHITECTURE.md`（v1.4 基线）、`docs/specs/archive/22-l1-hotpath-optimization.md`
* **依赖的已验收 Spec**：Spec 13–22（全部已归档于 `docs/specs/archive/`）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 设计动机与核心原则
`mooncake-ui` 的目标硬件涵盖 ESP32-P4（PPA）、STM32H7/U5（DMA2D / Chrom-ART）、NXP PXP、ESP32-S3（PIE SIMD）等平台。本 Spec 的目标**不是**在库本体引入驱动代码、SIMD 宏或重型异步调度器，而是补齐 `IRasterizer` 上唯一缺失的**异步画布完成同步点**，并明确光栅器、显示后端与宿主之间的三方内存可见性契约，使外部用户或编码 Agent 能够**零改库**以装饰器模式接入任意同步或异步 2D 加速单元：

1. **零引擎膨胀**：不引入 `draw_unit`、异步任务队列、多线程锁、能力协商状态机或跨脏区延迟呈现；
2. **零驱动红线**：库本体（`include/`、`src/`）严禁引入任何芯片 SDK/HAL 头文件（如 `driver/ppa.h`、`stm32h7xx_hal_dma2d.h`）或平台汇编；
3. **最小接口代价**：`IRasterizer` 仅新增 1 个默认空实现虚函数；纯软件同步实现无需覆写、无新增队列或堆分配、`sizeof(DrawCmd)` 维持不变（新增虚表槽仅要求既有外部二进制子类重新编译；实测记录软件路径体积与耗时变化）；
4. **严格同步与三方责任清晰**：在所有“光栅写 → CPU 读回 / 显示呈现 / 离屏返回”边界保证精确同步，同时明确区分 2D 加速侧、显示后端侧与宿主入口的 Cache/所有权责任。

### 1.2 本期交付范围
1. **公开接口扩展**：在 `include/mooncake_ui/render/rasterizer.h` 的 `IRasterizer` 中增加 1 个默认空实现虚函数 `virtual void FinishSurface(const Surface&) {}`；
2. **合成器同步点接线**：在 `src/render/compositor.cc` 的全部 5 处精确边界调用 `rasterizer.FinishSurface(...)`；
3. **强可证伪契约单测（Mock 延迟/异步光栅器）**：在 `tests/unit/test_compositor.cc` 与 `tests/unit/test_effects.cc` 新增按完整视图五元组严格匹配的零堆 `DeferredRasterizer`，逐点验证 5 处同步边界、`Present` 当场取样、乒乓缓冲与 mask 回写、`clear=false`、运行期失败恢复、硬→软→硬交替顺序及 `kIdle`/预检失败零调用；
4. **架构文档同步（验收归档阶段）**：由 Architect 同步更新 `docs/L1_ARCHITECTURE.md`，补充外部 2D 加速单元免改库对接契约，并明确修订原则 5（区分“极简单点同步钩子 `FinishSurface`”与“重型公共异步队列框架”，后者仍坚持需实机端到端收益验证）。

### 1.3 明确非目标
* 不修改 `DrawCmd`、`Surface`、`DisplayCaps` 或 `IDisplayBackend` 的结构体布局与既有方法签名；
* 不在仓库内编写具体芯片的 PPA / DMA2D / PXP / PIE 硬件驱动或平台汇编；
* 不在 `Compositor` 中管理 CPU D-Cache（Cache Clean/Invalidate 属于外部硬件加速装饰器与显示后端职责）；
* 不修改 `l1_showcase` 任何页面逻辑或现有性能门禁（若代理类仅包装纯软件光栅器可保持原状，文档注明包装异步光栅器的代理须转发 `FinishSurface`）。

---

## 2. 目录与文件清单

允许修改的精确文件范围如下：

* **公开头文件**：
  * `include/mooncake_ui/render/rasterizer.h`（仅在 `IRasterizer` 增加 `virtual void FinishSurface(const Surface&) {}`）
* **渲染层实现**：
  * `src/render/compositor.cc`（在全部 5 处写后读/呈现边界调用 `rasterizer.FinishSurface(...)`）
* **单元测试**：
  * `tests/unit/test_compositor.cc`（新增强可证伪 `DeferredRasterizer` 测试，覆盖调用点 ①、⑤、硬→软→硬交替、模拟显示 DMA 交接、`kIdle` 与预检失败）
  * `tests/unit/test_effects.cc`（新增强可证伪 `DeferredRasterizer` 测试，覆盖调用点 ②、③、④、`Draw → pass → Draw → pass → Draw`、有/无 mask、`clear=false` 有/无快照与运行期失败恢复）
* **文档（验收归档阶段由 Architect 更新）**：
  * `docs/L1_ARCHITECTURE.md`（补充外部 2D 加速免改库对接契约并同步修订原则 5）

---

## 3. 公开 API、数据结构与核心不变量

### 3.1 公开接口变更（`include/mooncake_ui/render/rasterizer.h`）

```cpp
class IRasterizer {
 public:
  virtual ~IRasterizer() = default;
  virtual RenderStatus PrepareFrame(const DisplayList&, const Rect&) { return RenderStatus::kOk; }
  virtual void FillRectRaw(const Surface& target, const Point& target_origin,
                           const Rect& clip_screen, Color color, const IMaskSpanProvider* mask) = 0;
  virtual void Draw(const Surface& target, const Point& target_origin, const Rect& clip_screen,
                    const DrawCmd& cmd, const IMaskSpanProvider* mask) = 0;
  virtual void FinishSurface(const Surface&) {}
};
```

* 与 `IDisplayBackend::WaitSurfaceReady(const Surface&)` 保持对称的单参数风格：装饰器在 `Draw`/`FillRectRaw` 时已获得 `clip_screen`、`target_origin` 与 stride，可自行以固定容量追踪本地写入范围，无需向 `FinishSurface` 传入 `Rect` 或新增 `BeginFrame`/`EndFrame` 帧钩子。
* **合批上限**：由于 `kDirectBuffer` 每个脏区与 `kPartialStrip` 每块条带均紧接 `Present`，硬件加速可在**同一消费边界内**对连续可加速命令合批，不支持跨脏区延迟到帧末统一呈现。

### 3.2 `Compositor` / `RenderToSurface` 精确同步边界（5 处）

`src/render/compositor.cc` 必须在以下全部 5 处边界调用 `rasterizer.FinishSurface(...)`，且传参须与该路径实际绘制的目标视图一致：

1. **① `DrawTile` 末尾**（统一覆盖 `kDirectBuffer`、`RenderTiles` 即 `kPartialStrip`、以及 `RenderEffectsFrame` 中 `!center.Valid()` 的普通瓦片）：
   * 在 `FillRectRaw` + `Replay` 完成后、`backend.Present(...)` 调用之前，调用 `rasterizer.FinishSurface(target)`（传本次 `DrawTile` 的 `target`，而非后续 `Present` 才切出的子面）。
2. **② `EffectsPlan::RenderTile` 执行 `kCustomPass` 之前**：
   * 在确认 `region` 非空后、整块 `CopyPixels(input, output, work)` **之前**（绝不可放在复制之后），调用 `rasterizer.FinishSurface(input)`，确保 `output` 保留像素与回调读取的 `ctx.input` 均已落盘。
3. **③ `EffectsPlan::RenderTile` 返回 `center` 之前**：
   * 在瓦片命令循环结束后、借出 `center = LocalSurface(input, work, tile)` 并返回 `RenderStatus::kOk` 之前，调用 `rasterizer.FinishSurface(input)`（完成循环结束时的当前完整 `input`；若最后一条命令是 pass 导致交换后的 `input` 未经光栅器写入，此次空完成合法）。
4. **④ `RenderToSurface`（`MCUI_RENDER_EFFECTS` 激活分支中 `!center.Valid()` 的普通瓦片）**：
   * 在可选 `ClearPixels` + `Replay` 直接写入 `output = target.SubSurface(tile)` 之后、返回 `RenderStatus::kOk` 之前，调用 `rasterizer.FinishSurface(output)`（覆盖 `clear=true` 与 `clear=false` 两种情况）。
5. **⑤ `RenderToSurface`（无 Effects 直出分支）**：
   * 在可选清屏 `Draw` + `Replay` 完成后、返回 `RenderStatus::kOk` 之前，调用 `rasterizer.FinishSurface(target)`。

### 3.3 核心不变量与三方内存可见性契约

1. **视图匹配、重叠视图与幂等性不变量**：
   * `FinishSurface(target)` 的语义是“完成提交到该有效视图的工作；允许该视图没有待完成工作”。
   * 视图等价性按五元组 **`(BytesData(), width, height, EffectiveStrideBytes(), format)`** 判定（不得仅按 `Surface` 对象地址、`pixels` 或裸首地址匹配）。
   * **重叠视图前提**：调用者必须先对原提交视图调用 `FinishSurface`，再通过与该区域重叠的其他视图（如 `SubSurface` 或父画布）发起冲突访问。
   * 若硬件已触发完成中断、但 CPU 侧尚未完成必要的 D-Cache Invalidate，仍视为存在待完成工作，不得作为空操作跳过；无任何挂起任务及待完成缓存维护时，调用必须为幂等 O(1) 空操作。
2. **三方内存可见性（Cache）责任划分**：
   * **2D 加速装饰器（光栅侧）**：启动 2D DMA/外设前，保证源像素与参与混合的旧目标对设备可见，**且保证任何受影响的目标缓存行（包括纯覆盖 DMA 对应的旧脏缓存行）都不会以旧内容回写覆盖设备结果，并在设备交还前排除冲突访问**（具体缓存维护方式留给平台）；`FinishSurface(target)` 等待设备完成并执行必要的 D-Cache Invalidate，使写入结果对 CPU 可见；
   * **显示后端（`IDisplayBackend`）**：`Present(area, src)` 负责保证实际提交的 `src` 对显示 DMA 可见（如对写回缓存执行 D-Cache Clean，或使用一致性/非缓存内存）——这一步同时覆盖了 `CopyPixels(center, output, ...)` 或纯软件回退最后由 CPU 写像素的场景；`WaitSurfaceReady(surface)` 负责在显示 DMA 释放条带后安全归还；
   * **调用方入口所有权**：进入 `Compositor::RenderFrame` 或 `RenderToSurface`（含 `clear=true` 与 `clear=false`）前，调用方须交付目标画布的独占可写所有权与合法借用资源（`clear=false` 时还须保证旧底图已完成且 CPU 可读），复用 `EffectsScratch` 前须已收回所有权；`PrepareFrame` 与 `validate_only` 不得留下在途异步像素任务。
3. **静默帧与预检失败零调用不变量**：
   * 当 `Compositor::RenderFrame` 返回 `RenderStatus::kIdle`（`dirty.count == 0`）或 `PrepareFrame` / `EffectsPlan::Prepare` 预检失败提前返回时，不得调用 `FinishSurface`。
4. **外部 2D 加速装饰器规范（面向人类与编码 Agent 的免改库指南）**：
   * **严禁保存 `&cmd` 指针**：`ClearPixels` 与 `RenderToSurface` 清屏传入的是栈上临时 `DrawCmd`，延迟队列必须以固定容量**按值保存**目标视图、原点、裁剪与实际所需参数；借用的贴图/字形/蒙版像素缓冲在设备最后一次访问前须保持有效且稳定；队列满时先按序排空；
   * **严格保序与精确回退**：仅接管能逐像素复现语义的命令，逐项核对 `IMaskSpanProvider`（屏幕坐标逐行跨度，圆屏各行不同）、顶层 `cmd.alpha_mask`、格式、预乘、字节交换、抖动、混合与采样语义；不能兑现时在透传给同一 `SoftwareRasterizer` 之前先对 `target` 调用 `FinishSurface(target)`，维持硬→硬、硬→软、软→硬原始顺序；同时必须转发 `PrepareFrame` 以保留 VECTOR/TTF 预检与字形准备；
   * **派生视图对齐安全**：`SubSurface` 与 `EffectsPlan` 双平面不保证按芯片 Cache Line（如 32 B / 64 B）对齐，`ByteSpan()` 仅保证有效像素区间而不保证尾随 padding 可写；装饰器不得盲目把视图长度向上取整做 DMA/Cache 操作，应结合宿主真实分配基址、容量与内存域以“父画布 + 偏移”校验提交，无法证明安全时使用预分配对齐中转区或回退软件；
   * **`CustomPixelPass` 边界**：`CustomPixelPass` 由 `Compositor` 直接调用，不经 `IRasterizer::Draw`；宿主若用硬件实现 pass，须在回调成功或失败返回前自行完成输入、输出与 scratch 的硬件同步及交还。

---

## 4. 边界条件与错误处理

* **`void FinishSurface` 的提交后故障强后置条件**：
  * `FinishSurface` 保持 `void` 返回，冻结强后置条件：**正常返回即意味着目标视图像素正确、CPU 可读，且相关硬件访问已完全结束**；
  * 提交前可拒绝的命令应直接回退软件；提交后若发生设备/总线错误（如 AXI 读写错误），仅当该操作可无副作用恢复正确结果时（如停止设备后重做幂等覆盖填充）允许透明重试；对不可恢复的提交后半写错误（如半透明混合中途报错），不得静默返回半成品让 `Present` 消费，此类操作须走软件路径或由宿主执行明确的致命故障策略。
* **`CustomPixelPass` 回调失败提前返回**：第 ② 处 `FinishSurface(input)` 在 `CopyPixels` 与 `fn(...)` 之前执行，已排空此前光栅任务；回调自身启动的硬件访问必须在报错返回前结束；`Compositor` 保持现有 `EndFrame` 配对与 `InvalidateAll()` 全帧失效语义。
* **外部代理转发**：既有仅包装纯软件 `SoftwareRasterizer` 的 `IRasterizer` 子类源码级 100% 兼容；凡包装异步光栅器的外部代理类（如计时代理）必须转发 `FinishSurface`。
* **无异常与零隐式堆**：库本体维持 `-fno-exceptions`、`-fno-rtti`，`nm -u libmcui_render.a` 维持 0 隐式堆分配符号。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **强可证伪 `DeferredRasterizer` 契约单测全绿（每处调用点均可独立证伪）**：
   * 在 `test_compositor.cc` 与 `test_effects.cc` 构造零堆固定容量 `DeferredRasterizer : public IRasterizer`（包装 `SoftwareRasterizer`）：
     * `FillRectRaw` / `Draw` 仅按值入队完整视图五元组 `(BytesData(), width, height, EffectiveStrideBytes(), format)`、原点、裁剪与命令参数，**不写入目标 `Surface`**；
     * `FinishSurface(target)` **仅重放与该五元组完全匹配的队列项**并清除之；
   * 必须覆盖以下 4 组验收场景，且 5 处调用点中**任意删除一处或替换成不同视图，对应用例必须当场失败**：
     1. **基础合成与 `Present` 当场取样（验证 ①、⑤）**：覆盖非零原点 `kDirectBuffer` 脏区、带行 padding 的普通 strip、紧密打包 strip、双缓冲复用与末尾窄块，`Present` 回调内当场断言像素已落盘；连续两次 `RenderToSurface`（第二次以第一次输出作贴图源）校验 ⑤；
     2. **特效分块与乒乓/蒙版回写（验证 ②、③）**：强制分块执行 `Draw → pass → Draw → pass → Draw`，分别测试无 mask 的平面交换与有 mask 的复制回写；无 mask 场景须确保**至少一个瓦片执行奇数次有效 pass 交换（例如让第二个 pass 仅覆盖部分瓦片），随后在 plane 1 上发生延迟 `Draw`**，并在消费 `center` 时逐像素比对软件参考（防止错误实现 `FinishSurface(Plane(work, 0))` 逃逸）；pass 仅修改局部区域，校验未修改保留像素、halo 与 padding 哨兵；
     3. **离屏 `clear=false` 与上屏错误恢复（拆分为两个入口，验证 ④ 及入口/错误语义）**：
        * **`RenderToSurface(clear=false)` 离屏用例**：使用非均匀旧底图，分别触发有整屏快照与无快照路径，混入含实际绘制的普通瓦片，核对普通瓦片写回、成功时与软件参考逐像素一致及返回时队列为空；
        * **`Compositor::RenderFrame` 上屏错误恢复用例**：在第二个特效瓦片注入 pass 运行期失败，核对已呈现块数、失败块未被 `Present`、队列无残留、`EndFrame` 配对调用及下一帧全量恢复正常；
     4. **硬→软→硬交替、模拟显示 DMA 与零调用验证**：
        * 构造外层测试装饰器（或独立混合模式）验证硬→软→硬交替流：首条与末条进入延迟队列，中间一条立即交给 `SoftwareRasterizer` 执行依赖首条结果的半透明混合，并在进入软件绘制入口时断言首条前序任务已完成（使删除回退前 fence 当场失败）；
        * 在测试后端用独立设备可见缓冲模拟 `Present` 侧 DMA 可见性交接；
        * 分别注入 `PrepareFrame` 失败、`EffectsPlan::Prepare`（`validate_only` 拒绝）失败与 `kIdle` 帧，断言 `FinishSurface` 调用次数为 **0** 且返回后未刷出队列项为 **0**。
2. **全矩阵构建、体积/耗时与回归门禁**：
   * ALL OFF `ctest` **12/12** 全绿、零警告；
   * ALL ON `ctest` **16/16** 全绿、零警告；
   * ASan + UBSan 下跑通全部单测与 `l1_showcase --self-test`、`320×240 rect`、`466×466 round`，零越界、零 UB、零泄漏；
   * `nm -u libmcui_render.a`（ALL OFF 与 ALL ON）隐式堆分配符号为 **0**；
   * WASM `l1_showcase_wasm` 零警告构建通过；
   * `sizeof(DrawCmd)` 维持基线不变，并在 `[HANDOFF]` 中记录同一构建配置、同一工作负载下纯软件路径的代码体积与耗时前后变化。
3. **代码整洁与红线检查**：
   * 非 `examples/` 改动严格遵守 `AGENTS.md` §3.1 极简不变量注释规范；
   * 未引入任何硬件驱动头、未破坏 `L3 → L2 → L1 → HAL` 单向依赖；
   * `git diff --check` 通过，不提交 commit、不留临时产物。

---

## 6. 变更日志（Changelog）

* **2026-11-23（Architect 起草 `Draft`）**：
  * 初稿完成，提交横向架构审查。
* **2026-11-23（吸收 `6.2astra` 首轮横向审查意见，保持 `Draft` 待复审）**：
  * `[P0-1]` 补齐光栅装饰器、显示后端（`Present`/`WaitSurfaceReady`）与调用方入口的三方 Cache 可见性责任契约，并明确未完成 D-Cache Invalidate 时不得视为无事可做；
  * `[P0-2]` 明确保留 `void FinishSurface` 并冻结提交后故障强后置条件（不可恢复半写故障不得静默返回半成品）；
  * `[P1-1]` 重写视图匹配规则为五元组 `(BytesData(), width, height, EffectiveStrideBytes(), format)`，明确允许无待完成工作的空完成；
  * `[P1-2]` 补齐 `clear=false` 入口所有权、`PrepareFrame`/`validate_only` 零在途任务与回调报错退出同步要求；
  * `[P1-3]` 补齐派生 `SubSurface` 与 `EffectsPlan` 双平面的 Cache Line 对齐风险与安全提交规范；
  * `[P1-4]` 补齐外部装饰器按值保存（禁存 `&cmd`）、精确回退、`PrepareFrame` 转发与 `CustomPixelPass` 边界说明；
  * `[P1-5]` 升级 §5 `DeferredRasterizer` 为按五元组严格匹配、5 处调用点逐点可证伪的 4 组高强度验收场景；
  * `[P2-1/P2-2]` 明确块内合批上限、将“零开销/ABI 兼容”改写为可验证条款，并明确归档时同步修订 `docs/L1_ARCHITECTURE.md` 原则 5。
* **2026-11-23（吸收 `6.2astra` 第二轮复审意见，保持 `Draft` 待最终确认）**：
  * `[P0]` 补齐纯覆盖 DMA 目标旧脏缓存行防逐出回写所有权要求；
  * `[P1-1]` 明确重叠视图必须先完成原提交视图再冲突访问，并将入口可写所有权覆盖至 `RenderToSurface(clear=true)`；
  * `[P1-2]` 第 ③ 处测试增加无 mask 奇数次 pass 交换后在 plane 1 延迟 `Draw` 的防逃逸用例；
  * `[P1-3]` 第 ④ 处拆分为 `RenderToSurface(clear=false)` 离屏与 `Compositor::RenderFrame` 上屏错误恢复两个入口断言，并补齐 `validate_only` 拒绝零调用检查；
  * `[P1-4]` 第 4 组硬→软→硬测试改为外层混合装饰器（中间软件绘制立即执行并断言前序硬件任务已完成）；
  * `[P2]` §5.2 补齐同一配置/工作负载下纯软件路径耗时前后对比记录。
* **2026-11-23（Architect 冻结为 `Ready`）**：
  * 经 `6.2astra` 复审确认 `READY_TO_FREEZE`，正式冻结进入实现阶段。
* **2026-11-23（Architect 验收 `Accepted` 并归档）**：
  * 源码逐行核对与全矩阵实测通过（ALL OFF 12/12、ALL ON 16/16、ASan+UBSan、WASM `l1_showcase_wasm` 零警告、`nm -u libmcui_render.a` 0 隐式堆符号、0 新增注释）；归档至 `docs/specs/archive/23-l1-hw2d-extension-hook.md`，并同步更新 `docs/L1_ARCHITECTURE.md` 与 `docs/ARCHITECTURE.md`。
