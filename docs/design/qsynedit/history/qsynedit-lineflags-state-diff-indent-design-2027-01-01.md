# C++ lineFlags 缩进与 state diff 级联方案（已完成，2027-01-01）

> 完成时间：2026-12-31 启动、2027-01-01 完成验证并归档。本文记录本次实施的目标、确认的设计规则与方案取舍结论；当前代码现状与长期约定已同步写入 `docs/design/qsynedit/qsynedit-design.md` 4.1/4.5/5.2 与 2.1，具体数值结果见 `docs/profile/qsynedit/qsynedit-lineflags-indent-result.md`。

## 1. 目标与边界

- C++ 词法器（`CppSyntaxer`）不再维护为 auto-indent 服务的 `Statement`/`indents`/`lastUnindent`/`ancestorsForIf` 栈，消除每行状态拷贝/比较里的栈维护开销；其它语法器（GLSL/Lua 等）不在本次范围内。
- 行级 token 缓存 `mTokens` 保持 **lazy token list**（沿用 master 的按需切分模型），不在 `reparseLines` 里物化 token 列表；缩进计算不通过补扫掩盖缓存未命中。
- 用行尾 `lineFlags` 位标志跳过整行注释/字符串（`PureNonCode`）、过滤 `{}`/`()`/`[]` 配对行、识别无花括号控制头（`EndsOpenHeader`）与代码 `if`/`else` 关键字（`HasIfKw`/`HasElseKw`）；auto-indent 直接消费这些位、标量层级和已缓存 token（`kind`）。
- 状态级联中，上一行只发生标量层级变化（词法入口状态未变）的行不重扫文本，用本行原始净差 + 前一行最新结束层级直接算新 state（state diff 级联）。

## 2. 关键确认规则（实施依据）

1. **重解析 token 缓存规则**：`lineText` 未变且前一行词法入口状态未变的行不重新 tokenize；收敛行保留原有 `mTokens`；state diff 级联行（本行文本与入口词法状态未变、仅层级平移）同样原样保留 `mTokens` 的 `shared_ptr` 指针不动（`LineToken` 不存彩虹索引，彩虹颜色由 painter 现场按 `kind` 计算）；仅真实扫描后非收敛的行（及 `parseToEnd=false` 截停未收敛的第一个未处理行）失效本行 `mTokens` 供 lazy 重建。`reparseLines` 内直接写 `lineObj->setSyntaxState`，不走会在 state 变化时连带清 `line+1` 缓存的 `doSetSyntaxState`。`mTokens` 生命周期跟随其文本与词法输入状态，不在收敛行或 diff 行上被提前清空。
2. **锁规则**：`Document` 原有公开 getter 保留 `mMutex` 锁保护；额外在 private 区提供 `lock()`/`unlock()` 与 `NoLock` getter（`friend` 给 `QSynEdit`/`CppFormatter`），由外层编辑/batch 一次拿锁包住多次 `calcIndentSpaces` 调用，`calcIndentSpaces` 内部零锁。
3. **own delta 公式**：C++ `CppSyntaxState` 存本行原始净层级差（每 `{` +1、每 `}` -1，不受本行中途钳 0 影响）和行首归一化 range state（打包 `inAttribute`），diff 时新层级 = `prevNewLevel + ownDelta`。比较对象是 `oldC` 自带的本行起始信息与前一行**最新**结束状态（`prevNewState`），与同一 `beginUpdate` batch 内跑过几个 `reparseLines` pass 无关。
4. **非负层级与钳 0**：`braceLevel`/`blockLevel`/`parenthesisLevel`/`bracketLevel` 保持非负（`blockLevel` 在 `procBraceClose` 与 `#endif` 分支也独立钳 0，修复 `#endif` 及 `braceLevel` 未负而 `blockLevel` 负的分支不一致）；diff 结果同样钳 `>= 0`（`blockLevel` 非负钳制一致）。
5. **`close` 位防钳位保护保留**：含跨行闭合括号（`HasCloseBrace`/`HasCloseParen`/`HasCloseBracket`）的行在扫描中途可能跌破 0 触发钳位（如 `} {` 在起始层级 0 时旧 `end-start` 与真实新终点不符），纯线性 diff 在这类行上不精确，故钩子在这类行返回 `nullptr` 回退正常扫描。

## 3. 被实测否定的中间方案（不保留在代码中）

- **`reparseLines` 顺带物化 painter 全量 `LineTokenList`**：虽无重复扫描（`createInstance` 计数 0、重扫行数与基线逐行相同），但微基准显示全套 `currentTokenScanMeta` + `make_shared` + `squeeze` 物化每行固定多花约 0.44 µs，长级联 `putLine` 反而慢 50%–60%——已改回 lazy `mTokens`。
- **允许层级跌破 0（去掉钳 0）以扩大 diff 覆盖率**：虽然 `putLine` CPU 快，但失去 0 固定点后负偏移会穿过更多后续行才归零，`linesReparsed` 区间与冻结线 `mReparseToLine` 明显变宽（部分用例 `mReparseCounts` 从 2 变 12），收敛更晚——按决定恢复钳 0。
- **diff 算式不限制负值结果（无 `close` 位、无 `>=0` 兜底）**：会把负 `parenthesisLevel` 写进 `SyntaxState`，破坏非负不变量并污染后续行 delta，导致对拍不一致与收敛变宽——已加回非负约束。
- **diff 用“本 pass 的前一行 `prevOld` 与 `prevNew` 差”**：在 `moveSelUp` 等同一 batch 多次 `reparseLines` 场景下，第二次 pass 的 `prevOld` 已是第一次 pass 的新值，而当前行 `oldState` 仍是更早的值，delta 错算为 0 提前收敛导致块 state 失真——已改为对比 `oldC` 自带起始信息与 `prevNewState`。

## 4. 正确性与验收

- 新增/迁移测试：`test_line_state_flags`（10 个 `lineFlags` 位逐位语义断言）、`test_level_diff_cascade_matches_full_reparse`（`test_document`，4 种子 1200 步混合单操作与多操作 batch 的 `putLine`/`insertLine`/`deleteLine`/`moveLine`，每步逐行比对增量 state 与全量 `reparseAll` 的 `equals` 和 `lineFlags`，并断言纯 diff 行 `mTokens` 原指针复用及缓存 token 全字段与全量重切一致）；`test_keyword_slice_lookup_variants` 保留全部原输入场景改为断言关键字 token 与空 `indents`。
- 相对 master 仅 `test_qsynedit_cpp.cpp` 中 **37 行 `mReparseCounts` 期望**更新为重扫报告更少的数值（如 `6→5`、`3→1`、`1,3→1,1`、`8→3`），其余编辑/内容/折叠/undo 断言相对 master 原样通过；非 `mReparseCounts` 断言零失败（37 处差异经非中断收集器核验无其它失败后才更新）。外部临时多随机种子 15,000 步对拍亦 `totalFails = 0`（临时探针已清理，正式断言已固化进 `test_document`）。
- 完整 Release 与 Debug 回归门禁结果及正式基准数字见 `docs/profile/qsynedit/qsynedit-lineflags-indent-result.md`。
