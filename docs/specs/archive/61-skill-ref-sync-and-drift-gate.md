# Spec 61: Skill API 引用同步修正与漂移门禁

* **Spec 编号**：`61-skill-ref-sync-and-drift-gate`
* **状态**：`Accepted`
* **所属阶段**：v0.1.x — Engineering Hardening & Release Gates
* **前置阅读**：
  1. `AGENTS.md`
  2. `docs/SPEC_PROTOCOL.md`
  3. `tools/sync_skill_refs.py`
  4. `tools/check_gates.py`（`test_python`、`main`）与 `tests/unit/test_check_gates.py`（`PythonGateTest`、`main` 相关用例）
  5. `docs/api/kit.md` 第 3 行与 `skills/mooncake-ui/references/api/kit.md` 第 3 行
  6. 本 Spec（`docs/specs/61-skill-ref-sync-and-drift-gate.md`）
* **依赖的已验收 Spec**：Spec 57（`tools/check_gates.py`）、Spec 59、Spec 60

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 问题（Architect 已复现）
`tools/sync_skill_refs.py` 会把 `docs/api/*.md` 中仓库内的父级链接改写成 skill 内的自包含链接。它**只改写链接目标，不改写链接文字**。以 `docs/api/kit.md` 第 3 行为例：

```text
docs/api : ... documented in [`docs/L3_DEFAULT_THEME.md`](../L3_DEFAULT_THEME.md).
同步结果 : ... documented in [`docs/L3_DEFAULT_THEME.md`](../craft-and-anti-slop.md).   ← 文字和目标不一致
```

Owner 在 `000ad6f` 中手工把 skill 副本改成了 `Styling and craft guidelines are in [`craft-and-anti-slop.md`](../craft-and-anti-slop.md).`。结果是 `python3 tools/sync_skill_refs.py --check` 当前报 `DRIFT_DETECTED: differs: kit.md`，下一次执行同步就会悄悄把 Owner 的修正覆盖掉。漂移检查也没有接入任何门禁，所以这次漂移一直没被发现。

### 1.2 本阶段范围
1. **`tools/sync_skill_refs.py`**：新增"整句替换"规则，在链接改写**之前**执行，使 `docs/api/kit.md` 第 3 行同步后与 `000ad6f` 中 Owner 写的 skill 版本**逐字节一致**。
   * 源句：`` Default skin tokens and geometry are documented in [`docs/L3_DEFAULT_THEME.md`](../L3_DEFAULT_THEME.md). ``
   * 目标句：`` Styling and craft guidelines are in [`craft-and-anti-slop.md`](../craft-and-anti-slop.md). ``
   * 整句规则必须精确匹配；源句不存在时按 §3.1 报错，不得静默跳过。
2. **`tools/check_gates.py`**：在门禁 4 `Python unit tests` 中，在单测**之后**追加执行 `sys.executable -B tools/sync_skill_refs.py --check`；失败时门禁 4 判 `FAIL`，错误信息需包含脚本输出。门禁总数仍为 5，名称不变。
3. **`tests/unit/test_sync_skill_refs.py`（新增）**：覆盖 §3.2 列出的行为。
4. **`tests/unit/test_check_gates.py`**：补充门禁 4 调用漂移检查的用例，覆盖成功与失败两种情况。
5. 完成后，`python3 tools/sync_skill_refs.py` 对 `skills/` **不产生任何改动**（`git status` 保持干净）。

### 1.3 明确非目标（Non-Goals）
* **不修改** `docs/` 与 `skills/` 下任何文档（Owner 在 skill 副本中的措辞即为期望输出）。
* **不改变** 现有 4 条链接改写规则，以及其他 6 个 API 文件的同步结果。
* **不引入**第三方 Python 包；仅依赖 Python 3.9+ 标准库（注意：`dict[str, bytes]` 这类注解在 3.9 下运行时可用，但不得使用 3.10+ 的语法，例如 `match`、`X | Y` 类型联合）。
* **不处理** GCC 下 `test_raster_quality` 的问题（另行立项）。

---

## 2. 目录与文件清单（精确白名单）

| 路径 | 操作 | 变更摘要 |
| :--- | :--- | :--- |
| `tools/sync_skill_refs.py` | 修改 | 整句替换规则（先于链接改写，缺失即报错） |
| `tools/check_gates.py` | 修改 | 门禁 4 追加 `sync_skill_refs.py --check` |
| `tests/unit/test_sync_skill_refs.py` | 新增 | 同步脚本单测 |
| `tests/unit/test_check_gates.py` | 修改 | 门禁 4 漂移检查用例 |

严禁修改或新增白名单以外的文件（允许本 Spec 文件由 Architect 维护且未提交）。

---

## 3. 契约与核心不变量

### 3.1 `tools/sync_skill_refs.py`
* 新增模块级常量（命名由 Implementer 决定，遵循现有风格）：一张 `{文件名: ((源句, 目标句), ...)}` 映射，当前只有 `kit.md` 一条。
* `transform` 的执行顺序：先按文件做整句替换，再执行全局 `LINK_REWRITES`。函数签名可以改为同时接收文件名。
* 任一整句规则的源句在对应源文件中出现的次数不是**恰好 1 次**时：`--check` 与同步模式都返回非零退出码；向 `stderr` 打印 `STALE_REWRITE: <文件名>: <源句前 40 个字符>`；同步模式不写入任何文件。
* 现有的输出格式（`OK: ...`、`SYNCED: ...`、`DRIFT_DETECTED: ...`）与退出码语义保持不变。

### 3.2 `tests/unit/test_sync_skill_refs.py`
用 `tempfile` 构造临时的 `docs/api` 与 `skills/.../api` 目录，并通过 `unittest.mock.patch.object` 替换 `SRC_DIR` / `DST_DIR`。不得读写仓库内的真实文件，唯一例外是下面第 1 条。至少覆盖：
1. 仓库真实状态：`--check` 返回 `0`（这一条直接针对真实目录运行，只读）；
2. 整句替换先于链接改写（源句里的 `../L3_DEFAULT_THEME.md` 不会先被改写成 `../craft-and-anti-slop.md`，导致整句匹配失败）；
3. 源句缺失、或出现 2 次：两种模式都返回非零，打印 `STALE_REWRITE`，同步模式下目标目录保持不变；
4. 4 条链接改写规则对无整句规则的文件照常生效；
5. 漂移、缺失、多余文件仍分别报告 `differs` / `missing` / `extra`。

### 3.3 `tools/check_gates.py` 门禁 4
* `test_python` 依次运行单测和 `sync_skill_refs.py --check`，结果字典保留 `output`，并追加 `skill_refs` 字段（取漂移检查的输出）。
* 漂移检查失败时，经 `run_command` 抛出 `GateError`，门禁 4 判 `FAIL`；`--json` 输出中包含该错误。
* 所有 Python 子进程都带 `-B`，不得产生 `__pycache__`。

---

## 4. 边界条件与错误处理

* 遵守 `AGENTS.md` §3.1：`tools/`、`tests/` 不写废话注释。现有模块 docstring 与 `LINK_REWRITES` 上方的说明注释保持不变；新增常量最多允许 1 行不变量说明（为什么整句替换必须先执行）。
* 所有临时文件都放在 `tempfile.TemporaryDirectory()` 中。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. `python3 tools/sync_skill_refs.py --check` 输出 `OK: 7 API reference files in sync.`，退出码 `0`。
2. 执行 `python3 tools/sync_skill_refs.py` 之后，`git status --short skills/` 为空。
3. `PYTHONDONTWRITEBYTECODE=1 python3 -B tools/check_gates.py` 输出 `5/5 PASS`；`--skip-build --skip-headless --json` 中门禁 4 含有 `skill_refs` 字段。
4. 手动把 `skills/mooncake-ui/references/api/kit.md` 改坏一个字符后，门禁 4 判 `FAIL` 且报 `differs: kit.md`；验证完毕后还原该文件，最终 `git status` 中不得残留该改动。
5. `git diff --name-only` 加上 `git status --short` 中的新增文件，仅包含 §2 白名单内的 4 个文件；`git diff --check` 通过；没有 `__pycache__` / `.pyc` 残留；**不执行 `git commit`**。

---

## 6. 变更日志（Changelog）

* **2026-12-01（Architect 起草并冻结 `Ready`）**：Spec 60 验收期间，执行 `sync_skill_refs.py` 时发现：`kit.md` 第 3 行在同步后链接文字与链接目标不一致，Owner 在 `000ad6f` 中手工修正过 skill 副本，但该修正会被下一次同步覆盖。冻结"整句替换 + 门禁接入漂移检查"方案。
* **2026-12-01（Architect 最终验收 `Accepted` 并归档）**：复核 diff：整句替换在 `LINK_REWRITES` 之前执行；`expected_files()` 会在写入任何文件之前就抛出 `StaleRewriteError`，所以同步模式下源句失效时不会写入。独立复验：`sync_skill_refs.py --check` 输出 `OK: 7`；执行同步后 `skills/` 无变化；把 skill 副本 `kit.md` 改坏 1 个字符后门禁 4 判 `FAIL`（单测与漂移检查各报一次 `differs: kit.md`），还原后恢复干净；完整门禁 `5/5 PASS`；`git diff --check` 通过，无 `__pycache__` 残留。归档至 `docs/specs/archive/61-skill-ref-sync-and-drift-gate.md`。
