# Spec 60: 消化 Spec 57 栈帧存量棘轮豁免表

* **Spec 编号**：`60-stack-ratchet-retirement`
* **状态**：`Accepted`
* **所属阶段**：v0.1.x — Engineering Hardening & Release Gates
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `docs/specs/archive/57-l1-stack-budget-and-release-gates.md`（§3.4 存量棘轮豁免上限表）
  4. `tools/check_gates.py`（`RATCHET_LIMITS`、`check_stack`）与 `tests/unit/test_check_gates.py`
  5. `src/render/canvas.cc`（`Canvas::BlitNineSlice`）
  6. `src/kit/number_flow.cc`（`PageBuilder::NumberFlow`、`DrawNumberFlow`）
  7. `src/render/codec_jpeg.cc`（`ProbeJpegHeader`、`ProbeFrame`、`ReadFrame`）与 `src/render/codec_stream.h`
  8. `src/render/codec_gif.cc`（`GifDecoder::Open`、`ReadHeader`、`PrepareState`、`GifState`）
  9. `src/render/ttf_font.cc`（`detail::RasterizeTtf`）
  10. 本 Spec（`docs/specs/60-stack-ratchet-retirement.md`）
* **依赖的已验收 Spec**：Spec 44、Spec 54（`NumberFlow`）、Spec 57（栈帧门禁与棘轮表）、Spec 59（门禁配置绑定）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 背景（Architect 实测，Apple clang 21，`-O2`）
Spec 57 为 5 个位于白名单之外、栈帧超过 `1024 B` 的存量函数设立了只降不升的豁免上限。根因如下：

| 函数 | `headless` / `headless-all` | 根因（栈上大对象） |
| :--- | :--- | :--- |
| `Canvas::BlitNineSlice` | 1600 / 2080 B | `std::array<DrawCmd, 9> commands`（9 × 120 B = 1080 B） |
| `PageBuilder::NumberFlow` | 1456 / 1456 B | `NumberFlowState fallback`（1176 B 整状态拷贝） |
| `ProbeJpegHeader(ReadStream, …)` | — / 1248 B | 内联的 `ProbeFrame` 中 `uint8_t frame[kFramePayloadBytes]`（771 B），加上 `BufferedStreamReader`（256 B 缓冲） |
| `GifDecoder::Open` | — / 1200 B | 局部 `GifHeader header`（内含 `GifPalette::bytes[768]`），加上局部 `BufferedStreamReader` |
| `detail::RasterizeTtf` | — / 1056 B（门禁报告 1088 B） | 内联的 stb v2 光栅器 `float scanline_data[129]` 等上游栈对象 |

### 1.2 本阶段范围
1. **消除大对象，而不是转移大对象**：对前 4 个函数，删除 §1.1 所列的栈上大对象，使其在双矩阵下的栈帧都 `<= 960 B`（为编译器版本差异预留 64 B），然后从 `RATCHET_LIMITS` 中移除对应条目。
2. **`RasterizeTtf` 尽力而为**：在不修改 `third_party/` 的前提下，削减 mcui 自有局部对象。若降到 `<= 960 B`，就移除该条目；否则保留条目，把上限收紧到双矩阵实测最大值 + 64 B（向上取整到 16 的倍数），并在交付报告中给出栈占用分解。
3. **门禁与测试**：同步更新 `tools/check_gates.py` 的 `RATCHET_LIMITS` 和 `tests/unit/test_check_gates.py`。棘轮机制本身及其单测保留；不再引用已移除的真实函数的测试，改为通过 `unittest.mock.patch.dict` 注入合成条目来覆盖同样的规则。
4. **行为等价回归测试**：按 §3 为每项改动补充单测。

### 1.3 明确非目标（Non-Goals）
* **不修改** `include/` 下任何头文件（公开 API、结构体布局、`PageBuilder` 私有成员都不变）、`backends/`、`examples/`、`third_party/`、`CMakeLists.txt`、`CMakePresets.json`。
* **不改变** 任何可观测行为：返回值、`CodecStatus`、输出结构体、`DisplayList` 内容与顺序、像素、流读取字节数、`IsOpen()` / `IsFailed()` 语义都必须与改动前一致。
* **不放宽** 全局 `--max-frame-bytes 1024` 与 `DirtyTracker::Compute <= 512 B`。
* **不处理** `GifDecoder::Rewind`（848 B）、`GifPlayer::Rewind`（864 B）等未超限函数，但它们不得变大。
* **禁止栈帧搬家**：不得仅靠新增 `noinline` / `[[gnu::noinline]]`、拆分辅助函数或其他手段，把同一个大对象挪到被调函数里以通过逐函数门禁。验收以"大对象在调用链上消失"为准（见 §5.4）。

---

## 2. 目录与文件清单（精确白名单）

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `src/render/canvas.cc` | 修改 | `BlitNineSlice` 两遍"先校验、后提交"，去掉 9 元 `DrawCmd` 缓冲 |
| `src/kit/number_flow.cc` | 修改 | 测量路径与无 store 路径不再拷贝整份 `NumberFlowState` |
| `src/render/codec_jpeg.cc` | 修改 | SOF 探测改为流式有界解析，去掉 771 B 负载缓冲 |
| `src/render/codec_gif.cc` | 修改 | `Open` 把头部直接读入 scratch 中的 `GifState`，或流式跳过调色板 |
| `src/render/ttf_font.cc` | 修改（可选） | 削减 mcui 自有局部对象 |
| `tools/check_gates.py` | 修改 | 移除或收紧 `RATCHET_LIMITS` 条目 |
| `tests/unit/test_check_gates.py` | 修改 | 棘轮规则改用合成条目覆盖 |
| `tests/unit/test_ergonomics.cc` | 修改 | 九宫格原子性与命令等价回归 |
| `tests/unit/test_kit.cc` | 修改 | `NumberFlow` 测量与无 store 路径等价回归 |
| `tests/unit/test_codecs.cc` | 修改 | JPEG / GIF 探测状态码、`out_info` 与流位置回归 |
| `tests/unit/test_ttf.cc` | 修改（可选） | 仅当修改 `ttf_font.cc` 时 |
| `docs/api/render-extensions.md` | 已由 Architect 修改 | `GifDecoder::Open` scratch 与流不重叠的前提（Implementer 不得改动） |
| `skills/mooncake-ui/references/api/render-extensions.md` | 已由 Architect 同步 | `tools/sync_skill_refs.py` 同步上一行的改动 |

严禁修改或新增白名单以外的文件（允许本 Spec 文件由 Architect 维护且未提交）。差分验证用的临时工具只能放在 `build/` 下，不得提交。

---

## 3. 各项实现契约与核心不变量

本 Spec 不修改任何 C++ 公开 API。新增辅助函数一律放在对应 `.cc` 的匿名命名空间中（可以以参数形式接收 `PageBuilder` 的私有状态），不得为此修改头文件。

### 3.1 `Canvas::BlitNineSlice`
* 保持原子语义：任一单元格 `Invert` 失败、容量不足或 ID 重复时返回 `false`，且 `DisplayList` 不发生任何变化。
* 推荐做法：第一遍逐单元格构造单个局部 `DrawCmd`，完成全部校验（参数、逆矩阵、可见性计数、对每个可见单元格执行 `FindById`）；第二遍按相同顺序重新构造并逐条 `list_.Append(&cmd, 1)`。不得写入 `DisplayList` 的 `count_` 之后的未提交存储（`Append` 对自身区间执行 `copy_n` 属于重叠拷贝）。
* 不变量：对任意输入，追加的命令序列（字段逐项相同、顺序相同）和返回值都与改动前一致。`opacity == 0` 时仍需先完成所有单元格的逆矩阵校验，再跳过记录。

### 3.2 `PageBuilder::NumberFlow`
`fallback` 只在两条路径上使用，二者都不得再在栈上持有整份 `NumberFlowState`（以及任何 `>= 512 B` 的对象）：
1. **测量路径（`measuring_ == true`）**：只需得到与正式绘制一致的 `rect`。
   * `height` 与状态无关；`props.width != 0` 或非水平布局时，`width` 也与状态无关。
   * 只有 `intrinsic` 情形需要推演一帧后的 `content_width.value`。推演必须与原实现逐位一致，包括 `reset` / `SnapTo` 分支、`RetargetDigits` 对超出位数的槽位标记 `exiting`、`StepSlot` 在淡出结束时清空槽位对 `DisplayIntegerColumns` 的影响，以及 `content_width` 的 `SnapTo` / `StepSpring`。推荐做法是逐槽位复制单个 `NumberFlowDigitSlot`（36 B）并模拟。
   * 测量路径不得修改 `measurement_kit_state_` 或 `props.state` 指向的状态（与原实现一致：原实现只修改拷贝）。
2. **无 store 路径（`retained == nullptr` 且非测量）**：此时每帧都会 `reset`，状态仅由 `props` 决定。默认绘制须改由一个仅依赖 `Digits` 与 `TextMetrics` 的快照绘制路径完成，产生与原 `DrawNumberFlow(&snapped_state)` 完全相同的命令（ID、矩形、文本、颜色、裁剪）。自定义 `draw_number_flow` 钩子在该路径下仍收到 `state == nullptr`（与现状一致）。
* 返回值 `NumberFlowResult{rect, animating}` 在所有路径上保持不变。

### 3.3 `ProbeJpegHeader(ReadStream, ImageInfo&, JpegScale)`
* 去掉 `uint8_t frame[kFramePayloadBytes]`。SOF 负载改为有界读取：读取前 `min(length, 6 + 3 * 3)` 字节到不超过 16 B 的局部缓冲，再用 `reader.Skip()` 跳过剩余负载，然后执行与 `ReadFrame(Bytes, …)` 相同的校验。
* **错误优先级必须不变**：原实现先完整读取 `length` 字节负载（读取失败返回 `reader.Error()`），再做内容校验。新实现必须在完整读取并跳过负载之后才返回内容校验错误。`length < 6 || length > kFramePayloadBytes` 时仍在读取前返回 `kInvalidData`。
* 校验逻辑须与 `DecodeImage` / `DecodeStreamImage` 使用的 `ReadFrame` 共用，不得复制出第二份规则。允许把 `ReadFrame(Bytes, …)` 重构为接收"头部与前 3 个分量字节 + 声明长度"的共享实现。
* `ProbeJpegHeader(const uint8_t*, std::size_t, …)` 重载随之受益，行为不变。

### 3.4 `GifDecoder::Open`
* 去掉 `Open` 中的局部 `GifHeader` 与第二个局部 `BufferedStreamReader`。
* 推荐做法：
  * 当 scratch 能容纳 `GifState` 时，先 `PrepareState`，再用 `state->reader` 把头部直接读入 `state->header`；
  * 当 scratch 连 `GifState` 都容纳不下时，用一条流式路径读取逻辑屏幕描述符：对全局调色板执行 `Skip`，只读取背景色索引对应的 3 字节，以填充 `out_info`（包括 `background_color`），然后返回 `kScratchExhausted`。
* **不变量（对任意输入）**：
  * 返回的 `CodecStatus`、`out_info`、从流中消耗的字节数，与改动前一致；
  * `state_` / `state_capacity_` / `IsOpen()` 的取值，与改动前一致；
  * 错误优先级（先完整读取或跳过调色板，再校验背景色索引）不变；
  * 失败时 scratch 内容未定义（scratch 是调用方提供的工作内存，原实现在 `PrepareState` 之后同样会写入）。
* **前置条件（Architect 裁决 `[SPEC_BLOCKER]`，选方案 1）**：`scratch` 自 `Open` 入口起即可写，且必须与 `ReadStream` 的未读字节及其回调状态（`user_data`）互不重叠。违反该前提时，行为不受本 Spec 的等价不变量约束。理由：原实现在 `Open` 成功后，`DecodeNextFrame` / `Rewind` 始终通过位于 scratch 中的 `GifState` 读流，任何重叠用法在头部之后都必然出错，因此这里只是把事实上已经存在的约束写成文档，不是收窄可用行为。`Open` 无法探测重叠（回调状态是不透明的），所以不要求运行时检测。差分验证（§5.4）只在不重叠的输入上进行。
* `ReadHeader` 仍被 `Rewind` 使用；`Rewind` 的行为与栈帧不得变差。

### 3.5 `detail::RasterizeTtf`（尽力而为）
* 不得修改 `third_party/stb/stb_truetype.h`，不得更换 `STBTT_RASTERIZER_VERSION`（会改变像素）。
* 允许削减 mcui 自有部分（例如 `stbtt_fontinfo` 副本、`ScratchArena` 的布局）。输出像素与 `LastTtfScratchPeakBytes()` 不得改变。
* 交付报告须给出栈占用分解（mcui 自有对象与内联的 stb 对象各占多少），以及最终处置：移除条目，或按 §1.2 收紧上限。

### 3.6 `tools/check_gates.py`
* 移除达标函数的 `RATCHET_LIMITS` 条目；对于保留的 TTF 条目，按 §1.2 收紧上限。
* `RATCHET_LIMITS` 为空时，门禁逻辑必须照常工作。
* `test_check_gates.py` 中关于签名精确匹配、重载区分、命名空间区分、头文件定义拒绝、32 位与 LP64 `size_t` 区分的覆盖不得减少；若原测试引用已移除的条目，改用 `patch.dict(gates.RATCHET_LIMITS, …)` 注入合成条目。

---

## 4. 边界条件与错误处理

* 遵守 `AGENTS.md`：C++20、`-fno-exceptions -fno-rtti`、Google 风格、非 `examples/` 目录仅允许极少量不变量注释；L1 热路径零隐式堆分配（`nm -u` 门禁保持 0）。
* 新增或修改的任何函数，栈帧都不得超过 `1024 B`；任何新增辅助函数的栈帧不得超过 `512 B`。
* 所有改动在 `headless` 与 `headless-all` 下零警告。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **一键门禁**：`PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py` 退出码 `0`，输出 `5/5 PASS`。
2. **栈帧结果**：`PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py --skip-build --skip-headless --json` 中：
   * `Canvas::BlitNineSlice`、`PageBuilder::NumberFlow`、`ProbeJpegHeader`、`GifDecoder::Open` 已不在 `RATCHET_LIMITS` 中，所在源文件在双矩阵下的 `maxima_bytes` 均 `<= 960`；
   * 交付报告列出这 5 个函数改动前后在双矩阵下的栈帧对照表，以及所有新增辅助函数的栈帧大小（可用 `-fstack-usage` 采集）。
3. **单测**（新增用例并全部通过）：
   * `test_ergonomics.cc`：有效九宫格的命令序列与逐字段期望一致；奇异变换（`Invert` 失败）、容量恰好不足、末个可见单元格 ID 重复，这三种情况下 `DisplayList` 都保持不变（`Count()` 与内容不变）；
   * `test_kit.cc`：在开启 `immediate_focus_reveal` 的水平 `ScrollView` 中，将一个 `intrinsic` 宽度的 `NumberFlow` 置于焦点按钮之前，经历位数增长、位数缩减（含 `exiting` 淡出过程）、非有限值、精度变化等多帧序列，逐帧断言：两遍返回的 `rect` 宽高相同，x 之差恰好等于该帧滚动偏移的变化量（`pass0.x - pass1.x == offset_after - offset_before`，y 同理）；焦点控件在同一帧内完整进入视口；并且测量遍与正式遍的 `rect`、滚动偏移，与 `HEAD` 基线逐帧完全一致（期望值来自 `HEAD` 基线实测，可以硬编码进测试）；对无 store 与"有 store + `MotionMode::kDisabled`"两种情况，断言 `DisplayList` 命令（ID、bounds、文本、颜色）与渲染像素完全一致；
   * `test_codecs.cc`：
     * JPEG SOF：分量数为 2 / 4 / 200、`length` 与 `6 + 3n` 不一致、负载中途截断（覆盖分块大小 1 / 3 / 256 与 IO 故障）；
     * GIF：scratch 为 0、小于 `sizeof(GifState)`、能容纳状态但小于宽度需求、恰好足够这四种情况，断言状态码、`out_info`（含 `background_color`）、`input.pos` 以及 `IsOpen()` 的期望值；背景色索引越界，以及截断位置落在调色板内。
4. **差分验证（不提交）**：在 `build/spec60-baseline/` 下用 `git archive HEAD` 导出改动前的源码，与当前源码分别构建同一份临时差分工具，并对输出做 diff：
   * 对仓库内全部 JPEG / GIF 测试夹具，以及每个夹具的逐字节截断版本和单字节翻转版本，比对 `ProbeJpegHeader`、`GifDecoder::Open` 的状态码、`out_info` 与消耗字节数；
   * 对 `BlitNineSlice` 和 `NumberFlow` 的代表性多帧序列，比对 `DisplayList` 的逐命令转储。`NumberFlow` 序列须同时转储测量遍与正式遍的返回 `rect`，以及每帧的滚动偏移。

   交付报告须写明样本数量与"0 差异"结论。
5. **禁止栈帧搬家（Architect 复核项）**：§1.1 所列的大对象（`std::array<DrawCmd, 9>`、`NumberFlowState fallback`、`uint8_t frame[kFramePayloadBytes]`、`Open` 中的 `GifHeader` 与第二个 reader）在相应调用链上不再存在；新增的 `noinline` 属性须在交付报告中逐个说明理由。
6. **整洁**：`git diff --name-only` 仅包含 §2 白名单内的文件；`git diff --check` 通过；没有 `__pycache__` / `.pyc` 残留；**不执行 `git commit`**。
7. **（可选）GCC 复核**：若本机可用 Linux/GCC（例如 `./tools/dev_shell.sh` 容器内的宿主 `g++`），对改动的 TU 运行 `-fstack-usage` 并报告结果；不可用时注明"未验证 GCC"。

---

## 6. 变更日志（Changelog）

* **2026-12-01（Architect 起草并冻结 `Ready`）**：根据 Spec 57 §3.4 "存量棘轮后续独立 Spec 治理"的约定，Architect 实测定位 5 个豁免函数的栈上大对象根因，冻结"消除而非搬家"的方案、行为等价不变量、差分验证与门禁收口方式。开工顺序排在 Spec 59 之后。
* **2026-12-01（Architect 裁决 `[SPEC_BLOCKER]` 修订 §3.4）**：Implementer 实测发现，scratch-first 解析在流的未读字节与 scratch 重叠时，行为与原实现不同（只读头部的非 seekable 流上，原实现返回 `kOk`，新实现返回 `kInvalidData`）。裁决选方案 1：把 "scratch 自入口起可写，且与流未读字节和回调状态不重叠" 写成 `GifDecoder::Open` 的前置条件，并同步写入 `docs/api/render-extensions.md`。等价不变量与差分验证只覆盖满足前提的输入。
* **2026-12-01（Architect 修订 §5.3）**：Implementer 用 `HEAD` 基线实测确认：开启 `immediate_focus_reveal` 时，测量遍会先调整滚动偏移，再执行正式遍，所以两遍的 `rect` 在滚动轴上本来就相差一个偏移增量（例如 `(0,0,44,18)` 与 `(-16,0,44,18)`，偏移从 0 变为 16）。原验收项"两遍布局的矩形相同"有误，改为：两遍宽高相同、位移等于偏移增量、焦点控件进入视口，并且两遍 `rect` 与滚动偏移都与 `HEAD` 基线逐帧一致。
* **2026-12-01（Architect 验收中修正）**：astra 交叉审查中途提示 GIF 小 scratch 路径存在可疑的指针运算。Architect 用 ASan+UBSan Debug 构建 `headless-all` 复现：`ReadBackground` 中 `rgb + first - offset` 先形成越界指针，UBSan 报 `index 255 out of bounds`。已改为 `rgb + (first - offset)`，消除了这处未定义行为（运行时取值不变）。消毒器下 `ctest` 通过 17/17，门禁 5/5 PASS。同时用 `tools/sync_skill_refs.py` 把 API 文档改动同步到 skill 引用。
* **2026-12-01（Architect 最终验收 `Accepted` 并归档）**：astra 交叉审查（第 2 轮）报告 1 个 P0：`PageBuilder::NumberFlow` 在 `GetOrCreateNumberFlow` 之前就读取了 `props`，而该调用可能替换同 ID 的旧状态并触发其析构回调，回调又可能改写调用方的 `props`。结果是布局与保留状态各自对应不同的取值（HEAD 宽度 50 px、绘制 `12345`，改动后宽度 10 px、只绘制 `5`）。Architect 把正式绘制路径上的 `Normalize` / `ResolveMotion` / 布局方向读取挪回状态获取之后，恢复 HEAD 的顺序，并新增 `NumberFlowReadsPropsAfterReplacingState` 回归单测；astra 的复现程序输出与 HEAD 逐字一致。astra 其余复核全部通过：JPEG/GIF 差分 430,891 行（含流位置与回调请求序列）、绘制差分 1,599 行、NumberFlow 450 帧、TTF 72 组，均 0 差异；四个大对象已从调用链上消失。最终复验：`headless-all` 与 ASan+UBSan 构建的 `ctest` 均 17/17，`PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py` `5/5 PASS`，`RATCHET_LIMITS` 为空，双矩阵下各源文件最大栈帧均 `<= 912 B`，`git diff --check` 通过。GCC 下 TTF 门禁诊断值不变（944 B）；`test_raster_quality` 在 GCC 下的失败在 HEAD 上同样存在，与本 Spec 无关，另行跟踪。归档至 `docs/specs/archive/60-stack-ratchet-retirement.md`。
