# Spec 31E：C152 实战经验沉淀与 Skill 素材归档

- **Spec 编号**：Spec 31E（`docs/specs/31-c152-field-hardening-roadmap.md` 第五切片）
- **状态**：`Accepted`（已验收归档至 `docs/specs/archive/`）
- **所属 Phase**：v1.8 Field Hardening & Agent Skill Crystallization（Slice 31E）
- **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/specs/31-c152-field-hardening-roadmap.md`、`docs/AI_REFERENCE_BACKLOG.md`
- **依赖的已验收 Spec**：Spec 31A–31D（单切片初检已全部通过）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 范围
1. 将 Spec 31 总纲 §4.5 中经 Architect 与 `codex 6.2 astra` 双盲收敛的 **7 条性能调优、内存域与显示链路排查铁律**，正式沉淀入 `docs/AI_REFERENCE_BACKLOG.md` §3，作为 `$MooncakeUI` Skill 与人类开发者性能排查手册的直接素材来源。
2. 明确记录 `BitmapFont` 可选稀疏字偶距表的延期准入条件（默认 `nullptr` 零开销，待出现第二个通用复用场景后再立项），避免过早扩张公开数据结构。

### 1.2 非目标
* 本切片不修改任何 C++ 头文件、业务源码、构建配置或单元测试。
* 不在本切片内引入 `BitmapFont` 稀疏字偶距表或任何板级驱动代码。

---

## 2. 目录与文件清单

本切片仅涉及以下文档文件：
* `docs/AI_REFERENCE_BACKLOG.md`（新增 §3 七条铁律，并在 §4 登记稀疏字偶距表延期评估项）
* `docs/specs/31e-field-lessons-and-skill-backlog.md`（本 Spec）

---

## 3. 核心内容与不变量

`docs/AI_REFERENCE_BACKLOG.md` §3 完整收录并核准以下 7 条实战铁律（含经双盲校准的 C152 实测数据与验收口径）：
1. **先核实真实显示路径，再解释 FPS**（`kPartialStrip` 不等同双缓冲/DMA 直送；拆报 `render_us` / `present_wait_us` / `end_frame_us`）。
2. **先同策略测后端，再测换层收益**（同策略 L3→L1 省 0.65 ms vs 双 SRAM DMA 直送 34.50→15.88 ms / P95 16.77 ms / 提交间隔 17.11 & 17.77 ms，结合留尾与目视撕裂验收）。
3. **SPI / QSPI 三端字节序一致 + 区分内存域**（统一 `kRgb565Swapped`，避免热路径直写慢速 PSRAM 导致合成 12.05→23.18 ms 翻倍）。
4. **离屏缓存只缓存“低频更新 + 高计算回放”，实测缓存粒度**（弧形表盘 37.03→3.38 ms vs PSRAM 纯色按钮 45.98→52.23 ms 负优化）。
5. **按独立变化单元分配稳定 ID，分开报告脏像素 / 条带数 / 送屏像素**（秒表按位拆 ID 12,008→936 px；强合并单脏区反增绘制面积 151k→193k px）。
6. **后端排查完后，允许证据把热点指回 L1 或应用侧特化绘制**（FFT 后端 6.33 ms，区分库侧无损提速与应用侧特化权衡，不污染通用 L1 语义）。
7. **显示交接与跨帧 DMA 生命周期显式验收**（多 `Compositor` 交接须 `InvalidateAll()` + 清理前台触摸；末条留尾 DMA 验收同槽复用、空闲轮询、下一帧与退出释放四条路径）。

---

## 4. 边界条件与约束

* 不与 `docs/ARCHITECTURE.md`、`docs/L1_ARCHITECTURE.md` 既有基线定义冲突；
* 不泄露下游板级私有驱动实现细节，保持库侧与宿主后端职责边界清晰。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. `docs/AI_REFERENCE_BACKLOG.md` 包含全部 7 条铁律，数据与总纲 `docs/specs/31-c152-field-hardening-roadmap.md` §4.5 完全对齐；
2. 无任何非文档源码改动，既有全量构建与单测保持 100% 绿灯。

---

## 6. 变更日志（Changelog）

* **2026-11-25**：完成 Spec 31E 编写与 `docs/AI_REFERENCE_BACKLOG.md` 7 条铁律沉淀，标记 `In Review` 待主 Architect 总验收。
