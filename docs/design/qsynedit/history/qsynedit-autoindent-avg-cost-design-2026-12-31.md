# C++ auto-indent 平均耗时优化设计（已完成 2026-12-31）

## 1. 目标与范围

在不改变 `indents` 缩进栈、不改变任何 `calcIndentSpaces` 分支规则与输出结果的前提下，降低单次 auto-indent 平均耗时（尤其是普通 Enter、输入 `}`/`{`/`:`/`else` 与多行粘贴逐行缩进）。

只改 `libs/qsynedit/qsynedit/formatter/cppformatter.cpp` 内部实现；不动 `SyntaxState`、不动 syntaxer 公共接口、不动 `QVector<IndentInfo>` 布局、不触碰视图 `mSyntaxer` 的可变状态。已于 2026-12-31 实施并移入 `history/`，当前设计现状见 `docs/design/qsynedit/qsynedit-design.md` 4.1 节。

## 2. 基线与根因证据（Release Qt 5.15 静态 64 位，MinGW GCC 8.1）

微基准（`shouldRecalcIndent` + `calcIndentSpaces` 完整调用链，多轮平均每次耗时）：

- `miniaudio.h` 普通 Enter 场景平均 ~11.33–11.56 µs/次，输入 `}`/`{`/`:` 均 ~11.0–11.4 µs/次；`cpp.cpp` 平均 ~10.5–11.4 µs/次。
- 单独紧循环测 `syntaxer->createInstance()` 每次 ~8.8–9.2 µs（交错场景）；占整次缩进计算约 80%。其中 `make_shared<CppSyntaxer>` 本体构造（新建整套 `TokenAttribute` 对象）约 4.3 µs，`copySettingsTo` 属性值拷贝约 0.4 µs（交错/堆分配开销放大后更高）。
- `CppSyntaxer::getTokenAttribute()` 与 `attributeForSlot()` 都返回 `const PTokenAttribute &`（引用查询本身 ~0.4 ns），局部 `shared_ptr` 拷贝仅 ~4.7 ns；attr 值拷贝不是热点，每行新建一套 syntaxer 与 attr 对象才是。

## 3. 方案

1. **只读状态谓词零克隆**：`mergeWithNextLine`、`isStringNotFinished`、`isDocstringNotFinished` 等全部直接对 `editor->syntaxer()`（`PConstSyntaxer`，const 引用）调用，不改动 `mSyntaxer` 任何状态。
2. **普通行懒扫首 token + `thread_local` 独立实例**：
   - `addIndent` 内仅当 `trimmedLineText` 预筛可能进入 `#`、`}`、`{`、`else` 或 label 分支时才扫描首 token。未命中预筛的行不可能满足原链中这些分支（首 token 文本是 `trimmedLineText` 前缀），只会落到 `isDocstringNotFinished(rangePreceeding)` 或通用 `rangePreceeding` 栈顶分支——这些分支只依赖 `rangePreceeding` 与 `trimmedLineText`，与原逻辑严格等价。
   - 需要切首 token 时使用函数内 `thread_local` 持有的独立 `CppSyntaxer`（与视图 `mSyntaxer` 和文档 `mSyntaxer` 完全隔离，不触碰 `doEnter` 在 3450 行留给后续 `mSyntaxer->getState()` 的状态）。同步 `handleLastBackSlash` 布尔值与自定义关键字（QSet COW 未变时比较 O(1)），属性比较改用该实例自身的 `preprocessorAttribute()`，与原克隆体内部指针自比较语义一致。
   - label 命中后重扫 `"}"` 的逻辑原样保留。
3. **`findLastParenthesis` 用缓存 token**：`startLine` 为已提交行，直接取 `getLineTokenSnapshot(startLine)`，按 `LineToken.kind`（`LParen`/`RParen`）匹配过滤括号，零语法器克隆与整行重扫；用行首空白字符数偏移换算为原 `leading + trimmedPos` 公式。

## 4. 验证

- 同一基准 A/B 测各场景平均 µs/次，并核对多组输入下 `calcIndentSpaces` 返回值与基线 **100% 一致**。
- 现有 auto-indent 全部单测原样通过（不放宽任何行为断言）。
- 全量 Release 与 Debug `all-test-targets` 和 `ctest --output-on-failure` 各 7/7 通过。
