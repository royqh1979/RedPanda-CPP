# 作用域列级查询、关键字表清理与重构覆盖方案

> 已于 2026-12-29 完成实施并归档；当前设计现状见 `../cppparser-design.md`、`../cpptype-evaluation-design.md` 与 `../../search/search-replace-design.md`。本文保留根因分析与逐使用点核对记录，实施细节与最终代码的差异已在 §4.4 注明。

## 1. 背景与已确认决策

本次同时收敛三件事，均来自用户明确指令：

1. 修复参数重命名漏掉参数声明的问题，并补齐 `CppRefactor` 覆盖测试矩阵：所有可改语法元素类型、光标位置（标识符各字符位置、词后空白边界、标点/关键字/字面量等不可改位置）、global/local、`public`/`protected`/`private`、各种嵌套/类/命名空间/循环/参数作用域、`{`/`}` 同行边界与同名遮蔽（重名）、重载子集、operator 函数参数、复杂连续重命名场景，要求“该改的都改了、不该动的没动”。
2. 不可重命名目标显式拒绝、不改动任何文本：析构函数自身发起重命名必须拒绝；operator 固定符号名/关键字/标点/字面量不可改名；而**从类名或构造函数发起必须连带改类名、所有构造函数和析构函数**（保留 `~`），operator 函数的参数名正常可改。
3. 清理遗留表与接口：`CppKeywords` 旧表删除、扶正真正的关键字表并改名；`SDCCKeywords` 保留其专用关键字；`findScopeAtLine` 废弃删除，改用 line/ch 的 `findScopeAt`。`__attribute__` 这类 GCC 内部名要避开。先逐使用点分析并记录文档，再改代码。

## 2. 关键字相关表与函数逐使用点分析

### 2.1 `CppKeywords`（`QMap<QString, KeywordType>`，删除）

- 定义与填充：`parserutils.cpp:30` 全局可变对象，在 `initializeParserGlobals()`（`parserutils.cpp:67–171`）中插入约 50 项；声明在 `parserutils.h:786`。
- 原设计用途：Dev-C++/DParser 移植期旧解析器的“关键字 → 跳过动作”表，`KeywordType` 是 `SkipItself`/`SkipNextSemicolon`/`SkipNextColon`/`SkipNextParenthesis`/`If` 等动作枚举。
- **现状核实**：全仓库没有任何代码读取 `CppKeywords` 的 `KeywordType` 值；新解析器（`CppTokenizer`/`CppDeclarationParser`/`CppSyntaxParser`）完全不用它做跳过。仅剩两个读取点：
  1. `editor.cpp:3412–3414`（关键字补全 `KeywordsOnly` 分支，`Editor` 关键字补全构造处）：遍历 `it.key()` 拼 `QSet<QString>`。缺陷是表内混有 `"delete[]"`、`"__attribute"` 等非纯关键字键，又缺 `class`、`for`、`struct`、`public` 等标准关键字，且依赖 `initializeParserGlobals()` 被调用。
  2. `isCppKeyword(const QString &word)`（`parserutils.cpp:603–606`，`return CppKeywords.contains(word)`）。`isCppKeyword` 自身调用点共 4 处：
     - `cpprefactor.cpp:70` `validNewIdentifier`（重命名新名字校验）：导致 `"class"` 能通过关键字检查成为新名字；
     - `cpprefactor.cpp` `identifierCursorPos` 两处光标关键字判断；
     - `mainwindow.cpp:8641` 重命名对话框 `word.isEmpty() || isCppKeyword(word)` 过滤。
- **隐蔽缺陷实锤**：`initializeParserGlobals()` 只在 `main.cpp:347` 与部分测试 `main`（如 `test-cppparser-main.cpp:62`）或个别测试槽里显式调用；`test-refactor` 从未调用它，整张全局表为空。实测 `test-refactor` 中 `isCppKeyword("if")` 返回 `false`，光标落在 `if` 关键字上时 `renameSymbol` 误改了相邻的 `count`。可变全局懒初始化表在不同测试目标/工具链下结果不一致，正是必须删表的原因。
- 处理：**删除 `CppKeywords` 全局变量、extern 声明及全部插入代码**；`isCppKeyword` 不再读它。

### 2.2 `KeywordType` 枚举（删除）

- 定义：`parserutils.h:69–96`。注意与 `StatementKind::KeywordType`（枚举值名，`StatementKind` 作用域内，表示语法高亮类型关键字）同名不同物；`StatementKind::KeywordType` 及其配色/着色用途**不动**。
- `KeywordType::` 使用点统计：全仓库共 125 处，全部在 `parserutils.cpp` 给 `CppKeywords`（约 96 处）和 `SDCCKeywords`（29 处）做 `.insert(key, KeywordType)`；无任何外部读取 `.value()` 或 `KeywordType::` 的位置。
- `CppKeywords` 删除后，只需把 `SDCCKeywords` 转为 `QSet<QString>`，`KeywordType` 枚举即无任何引用 → **整体删除 `enum class KeywordType`**。

### 2.3 `SDCCKeywords`（转 `QSet<QString>`，保留专用关键字）

- 定义与填充：`parserutils.cpp:32`（`#ifdef ENABLE_SDCC`）、`parserutils.cpp:174–195` 共 22 个 SDCC 专用关键字键（`__sfr`、`__data`、`__at`、`__interrupt`、`__reentrant`、`__critical` 等）。
- 使用点仅 2 处，均只读键名：
  - `editor.cpp:3422`（SDCC 语言关键字补全集，`keywords.insert(it.key())`）；
  - `editor.cpp:5637–5638`（SDCC 自定义类型关键字语法高亮 `setCustomTypeKeywords`）。
- 处理：改为 `#ifdef ENABLE_SDCC` 下的 `extern QSet<QString> SDCCKeywords`（`QSet` 自带静态初始化无需懒初始化也可在 `initializeParserGlobals` 填充或改为静态初始化函数），`insert(k, type)` 改为 `insert(k)`，键名集合一个不少；`editor.cpp` 两处循环改为遍历 `QSet` 元素（如 `for (const QString &kw : SDCCKeywords) ...`）。`isCppKeyword` 不混入 SDCC 关键字。

### 2.4 `CKeywords` 与 `CppControlKeyWords`（保留不动）

- `CKeywords` 已是 `QSet<QString>`（`parserutils.cpp:254–287`，38 个 C 关键字），仅被 `editor.cpp:3417/3421` C 语言关键字补全读取，保留现状（不在本次扩大范围）。
- `CppControlKeyWords`/`isCppControlKeyword` 与 `KeywordType` 无关，保持现状。

### 2.5 真正有用的表扶正（用户已定命名规则）

- **旧表让名**：旧 `QMap` 全局表 `CppKeywords` 删除后，把 `CppKeywords` 这个名字留给 parser 真正有用的 512 槽哈希表实例（在 `lookupCppKeyword` 内为 `static const CppKeywordTable CppKeywords = makeCppKeywordTable();`）。`CppKeywordTable` 类型名与 `makeCppKeywordTable()` 构造函数名保持现状。
- **查询函数名不动**：`lookupCppKeyword` 是查询函数名、不是表名，**保持原名不改**（现有全部 11 处出现——`preprocessedtoken.h` 2 处、`sourcetokencursor.h:277`、`macroengine.cpp:1096`、`test_tokenmodel.cpp` 5 处、`test_macroengine.cpp` 2 处——均不改动）。它返回 `enum class CppKeyword` 枚举值，不依赖 `initializeParserGlobals()`，自初始化一次后只读。
- `isCppKeyword` 继续保留函数名供 MainWindow 与 refactor 使用，但实现改为查询这张真正的哈希表 `lookupCppKeyword`，不再 `CppKeywords.contains`（旧 QMap）。

### 2.6 parser 关键字表与 syntaxer 关键字表：是否同一张、各用谁的

核实两者是**两张不同的表，位于不同库**：

| 维度 | parser 表（`CppKeywordTable` / `lookupCppKeyword`） | syntaxer 表（`CppSyntaxer::Keywords` / `keywordHashTable()`） |
| --- | --- | --- |
| 位置与库 | `RedPandaIDE/src/parser/preprocessedtoken.h/.cpp`，属上层 IDE 库 | `libs/qsynedit/qsynedit/syntaxer/cpp.h:121`（`public static const QSet<QString> Keywords`）与 `cpp.cpp:59` 的 512 槽 `QVector<KeywordSlot>`，属底层 `qsynedit` 库 |
| 词集范围 | 标准关键字（含 `char8_t`、`concept` 等）+ `_Pragma` + **GNU/MS 扩展关键字**（`__attribute__`、`__inline__` 等映射到 `GnuAttribute`/`GnuInline` 等枚举值）；**刻意不含** `final`/`override`/`import`/`module`（`test_tokenmodel.cpp:608` 断言 `final`、`override` 返回 `None`） | 标准关键字（含类型/`class`/`public` 等）+ **上下文关键字** `override`、`final`、`import`、`module` 及组合串 `"delete[]"`；**不含** `__attribute__` 等 GNU/MS 内部扩展名 |
| 槽载荷与哈希 | 槽存 `hash`（`hashIdentifierText` = `qHashBits`）、`const char *name`、`length`、`CppKeyword` 枚举值，供语法解析分支用 | 槽存 `hash`（`sliceHash` 同样为 `qHashBits`）、`QString word`、`KeywordKind`（`Regular`/`Else`/`If`/`Statement`，`KeywordKind` 供 `else`/`if` 缩进树逻辑，非语法枚举） |
| 初始化 | 函数内 `static const` 一次构造 | 函数内 `static const QVector<KeywordSlot>` 一次构造，但遍历全局静态 `QSet` 初始化顺序在静态初始化期内 | 

为什么它们不同且不该强行合成一张：

1. **上下文关键字语义不同**：`override`/`final` 在 C++ 里除特定位点外就是普通标识符（可以定义名为 `override`/`final` 的变量/函数），所以 parser 的 `lookupCppKeyword` 刻意返回 `None` 让 token 保持 `Identifier`；syntaxer 为了语法高亮要把它们标为关键字色。若 parser 直接用 syntaxer 表，`final`/`override` 会被标成关键字 token，破坏上下文解析和既有断言。`import`/`module` 同理。
2. **扩展关键字用途不同**：parser 需要把 `__attribute__`、`__inline__`、`__cdecl` 等映射到具体 `CppKeyword` 枚举值供声明解析识别扩展语法；syntaxer 高亮表刻意不把这些内部名当普通高亮关键字，反而符合“避开 gcc 内部名”。
3. **依赖方向不允许底层反向引用上层**：`qsynedit` 是底层库，不能 `#include` 上层 `RedPandaIDE/src/parser/preprocessedtoken.h`。硬要共用就得把整张含语法枚举值的表下沉到 `qsynedit`/`redpanda_qt_utils`，会把纯高亮需求（`KeywordKind` 缩进标签、`override`/`final`）和语法关键字枚举耦合，违背 KISS。

结论——按使用点各用各的表，职责归位：

1. **词法 token `keyword` 字段、表达式/声明语法解析、重命名的关键字判断**：用 parser 的 `lookupCppKeyword`（返回 `CppKeyword`）。
2. **语法高亮关键字识别与 `CppSyntaxer` 内部哈希**：继续用 `CppSyntaxer` 自己的 `Keywords` 与 `keywordHashTable()`（`KeywordKind` 缩进标签保留在 syntaxer 内）。注意 `CppSyntaxer::isKeyword` 与 `keywords()` 目前会并上 `mCustomTypeKeywords`，保持不动。
3. **`editor.cpp:3412` 的 C++ 关键字补全候选列表（`KeywordsOnly`）**：这是编辑器补全职责，**改用 `CppSyntaxer::Keywords`**（public 静态常量，`editor.cpp` 已包含 `CppSyntaxer` 头或直接 include `syntaxer/cpp.h`；它包含 `override`/`final` 等补全合理候选，且不含 `__attribute__` 等 GCC 内部名，也不再依赖 `initializeParserGlobals()` 的懒初始化表）。C 分支继续用 `CKeywords`，SDCC 分支继续 `CKeywords` + 转 `QSet<QString>` 后的 `SDCCKeywords`（专用关键字保留）。
4. **`__attribute__` 在重命名处的避开规则**：
   - `isCppKeyword(word)`：只把标准关键字判为 true，实现为 `lookupCppKeyword(hashIdentifierText(word), word)` 非 `None` 且枚举值 `<= CppKeyword::PragmaKeyword`（`PragmaKeyword` 即 `_Pragma`，其后从 `GnuInline` 起全部是 GNU/MS 扩展枚举段），因此 `isCppKeyword("__attribute__") == false`（避开 GCC 内部名），而 `"class"`、`"for"`、`"int"`、`"if"` 恒为 true 且不依赖 `initializeParserGlobals()`。
   - `validNewIdentifier(newWord)` 与 `identifierCursorPos` 光标关键字 token 判断：除了标准关键字外也不应把 `__attribute__` 这种扩展关键字 token 当普通标识符改掉，因此这两处直接用 `lookupCppKeyword(hashIdentifierText(text), text) != CppKeyword::None` 拦截一切关键字/扩展关键字 token（`__attribute__` 不可作为新变量名，光标点在 `__attribute__` 上也拒绝改名）。
   - `parserutils.cpp` 的 `isCppKeyword` 实现与 `parserutils.h` 声明保持签名不变；`parserutils.cpp` 需 include `preprocessedtoken.h`（同目录头文件，无循环依赖问题——`preprocessedtoken.h` 仅 include `cpptokenizer.h`，`cpptokenizer.h` 不 include `parserutils.h`，已核实）。

## 3. `findScopeAtLine` 删除与 line/ch 查询迁移逐使用点分析

### 3.1 `findScopeAtLine` 全部 10 处位置

- 声明：`cppscopes.h:32`（`CppScopes::findScopeAtLine(int line)`）。
- 定义：`cppscopes.cpp:77–98`（按 `range.start.line <= line <= range.end.line` 行走父索引）。
- `ParsedFileInfo` 内联转发：`parserutils.h:674`（`PStatement findScopeAtLine(int line) const { return mScopes.findScopeAtLine(line); }`）。
- 内部调用（3 处，均在 `cppparser.cpp`）：
  1. `:613` `CppParser::findScopeStatement(const QString &filename, int line)`；
  2. `:701` `doFindStatementOf(const QString &fileName, const QString &phrase, int line)`（经 `findStatementOf(file, phrase, line)`）；
  3. `:796` `doFindStatementOf(const QString &fileName, const QStringList &expression, int line)`（经 `findStatementOf(file, expression, line)`）。
- 测试直接调用（4 处）：`test_cppparserinvalidation.cpp:455,456,467,468`（`rootInfo->findScopeAtLine(0)`、`innerInfo->findScopeAtLine(0)`；文件第 0 行为 `"namespace Root { void rootFunction() {} }"` / `"namespace Inner { ... }"`）。

### 3.2 删除与调用方迁移

- **删除 `CppScopes::findScopeAtLine` 与 `ParsedFileInfo::findScopeAtLine`**，作用域位置查询唯一底层接口为 `CppScopes::findScopeAt(const SourcePosition &)`（`range` 完整 line/column 包含判断 + 父索引回退，O(log N + 深度)）。
- `cppparser.cpp` 内部 3 处行级入口（公开 `findScopeStatement(file, line)`、`findStatementOf(file, phrase, line)`、`findStatementOf(file, expression, line)`）改为显式 line/ch：
  - 增加/改为 `findScopeStatement(const QString &filename, int line, int ch)`、`findStatementOf(..., int line, int ch)`，**不给 `ch` 默认值**，避免新代码又隐式退回行粒度；
  - 内部统一 `info->findScopeAt({line, ch})`。
  - 上层 `CppParser` 调用点规模：`findScopeStatement(file, line)` 共 71 处匹配（其中 2 处是声明/定义，生产调用 8 处：`editor.cpp` 5 处、`codecompletionpopup.cpp` 1 处、`cpprefactor.cpp` 2 处，全部手头已有列号如 `pos.ch`/`caretPos`；测试调用 61 处）。`findStatementOf` 的 `int line` 重载用**直接去掉旧 `int line` 签名靠编译器列全所有调用点**的方式逐处补真实列号（生产点传光标/候选 token 列，测试点传该语句作用域内列），不保留任何悄悄回退的行级旁路。
  - `test_cppparserinvalidation.cpp` 4 处改为 `findScopeAt(SourcePosition{0, ch})`（`ch` 取 `{` 内位置，如 `{0, 16}`，确保在 `namespace Root {` 体内）。

## 4. 参数与作用域问题根因汇总（均已用最小复现/AST trace 证实）

### 4.1 参数 `definition.range` 指错位置（已改并验证有效）

- `parseParameter`（`cppdeclarationparser.cpp`）原把 `result.position` 存为参数类型起点（`Device` 的 27 列），`createParameter`（`cppstatementbuilder.cpp`）写成零长度区间 `{pos, pos}`，参数名在第 35 列，导致 `declarationNamePosition` 兜底匹配失败。
- 已改：`parseParameter` 存 `declarator.namePosition`（删除无用局部 `position`），`createParameter` 的 `definition.range` 用参数名区间 `[nameStart, nameStart + name.length() - 1]`。`ParameterInfo::position` 全仓库仅 `createParameter` 一处读取，无其它副作用。

### 4.2 `finishRanges` 把后一个 `{...}` 块吞进前一个变量声明（已改，根因确认）

- 原代码 `cppsyntaxparser.cpp:466` `finishRanges` 对**所有** `DeclarationInfo` 只要 `currentText() == "{"` 就调用 `parseBlock(result)` 再 `consume(";")`。
- `parseSimpleDeclaration` 在 `int dev = 1;` 已消费 `;` 后返回，若紧接着是独立块 `{ int dev = 2; ... }`（且 `{` 与 `;` 相邻或跨行紧邻），`finishRanges` 把该块当作 `int dev = 1` 的 body 吞入 `result.children` 并把 `result.range.end` 拉到块尾。
- AST trace 证据：`{ int dev = 2; ... }` 没有产生 `DeclarationKind::Block` 和 `addScope`，内层 `dev` 没有独立 statement，外层 `f::dev` 的 `definition.range` 横跨 `[2,4 - 3,28]`，`mScopes` 全文件只有函数 `f`/`g` 两个 scope。
- 已改为仅当声明为函数定义（declarator 首个 derivation `kind == TypeDerivationKind::Function`）且光标停在 `{` 时调用 `parseBlock(result)`（类/命名空间/枚举的 body 均已在 `parseClass`/`parseNamespace`/`parseEnum` 内部消费完并越过 `}` 与 `;`，不依赖 `finishRanges`）。修复后内层块独立成 `block` statement 并注册精确 `[{pos, }pos]` scope（实测 `f::block` 与 `f::dev` 区间和父子链正确分离，同行 `}` 后外层 `dev` 与块内 `dev` 可区分）。

### 4.3 表达式求值层两处既有缺陷（致 `this->member`、裸继承成员、析构名查找失败）

探针实测（`test-refactor` 最小类继承片段）：

1. `this->item`：提取表达式为 `["this", "->", "item"]`，词法 `scope` 为 `Base::act`（函数），`findStatementOf` 返回 **NULL**；而按名字查成员在作用域内能找到 `Base::item`。
   - 根因：`cppexpressionevaluator.cpp:650` `evaluatePrimary` 对 `initial.text == "this"` 调 `createResult(context, evaluation)`，`context` 是词法 `currentScope`（函数 statement `Base::act`）；`createResult` 的 `case Function`（`cppexpressionevaluator.cpp:841–846`）把 `result.type` 设为 `function->typeInfo`（返回类型 `void` 或函数类型），随后 `this` 前面拼上指针 `derivation` 变成 `void*`，postfix `->` 在 `void` 上找不到成员。
   - 根因修复：`this` 分支沿 `context` 的 `parentScope` 向上找最近的 `StatementKind::Class` 类 statement（若找不到返回 `{}`），以该类 statement 生成实例类型并前置指针 derivation（`result.baseStatement`/`result.statement` 语义与 `createResult` 保持一致），使 `this` 成为“当前类指针”，`this->member`/`this->method()` 走正常成员解析（含基类成员）。
2. 派生类方法体内裸用继承成员（如 `protVal = 5`、`protAct()`）：`findStatementOf` 返回 **NULL**；而 `d->protVal`（经指针类型成员解析）能返回 `Base::protVal`。
   - 根因：`findVisibleStatement`/`findVisibleFunction`（`cppexpressionevaluator.cpp:1089/1115`）沿 `scope = scope->parentScope.lock()` 走词法父链调 `findDirectStatement`/`findDirectFunction`，后者（`:1142/1148`）只查 `mModel.childrenStatements(scope)` 直接子节点。类的 `parentScope` 是命名空间而非基类，继承成员不在直接 `children` 中，所以裸查永远漏基类；`d->protVal` 走 `mResolver` 成员解析会查 `baseClasses` 所以能找到。
   - 根因修复：`findDirectStatement`/`findDirectFunction` 在 `scope` 为类（`StatementKind::Class`）时，除直接 `children` 外通过 `mResolver.resolveMembersOfClass(scope, scope)`（或 `membersOf`）查含继承链的成员列表，先直接成员再基类成员、同名按派生优先（override/遮蔽不串）；非 class 作用域保持原有直接查表开销。
3. 析构声明 `~Widget()` 中 `Widget` token：`CppExpressionExtractor` 提取为 `["Widget"]`（丢了 `~`），`findStatementOf` 在类作用域解析失败返回 NULL，`prepareRename` 因 `oldStatement == null` 提前返回 `SymbolNotFound` 而不是析构拒绝码 `NotRenameable`。
   - 处理：`findStatementOf` 对纯 `Widget` 名字在类作用域匹配到的是构造/类而非析构，不应靠字符串猜。对光标前紧邻 `~`（忽略空白）的标识符 token，直接在词法父链的类 `ScopeStatement::children`（键为 `"~Widget"`，`kind == Destructor`，实测类 `children` 里键就是 `"~Widget"`、`k=9`）按 `parentScope` 链精确解析析构 statement，使发起位置稳定返回 `NotRenameable` 拒绝码；同样从 `Widget::~Widget` 的类外定义处或 `p->~Widget()` 调用处（若解析为 Destructor）统一走 `nonRenameableKind` 拒绝。

### 4.4 `CppRefactor` 入口解析统一（消除各入口各走一套导致的不一致）

现状四个入口解析位置不一致：`overloadsOf` 仍调 `findStatementOf(file, expression, pos.line)`（走行粒度 `findScopeAtLine`），实测 `overloadsOf({5,0})` 在函数定义声明行返回 0 个重载，而调用处 `{5,4}` 返回 3 个；`findOccurrences` 和 `prepareRename` 已走部分新逻辑但 `prepareRename` 光标列调整与 `findOccurrences` 需完全一致。

最终实施规则（已落地）：

- 位置解析辅助拆为 `identifierCursorPos`（光标合法性）与 `findStatementAtTokenScope`（给定已提取 expression 与行列解析 Statement）两个内部静态函数；`findOccurrences` 光标版、`prepareRename`、`overloadsOf(editor, pos)` 先调 `identifierCursorPos` 再提取 `expression`（含调用括号补全）后调 `findStatementAtTokenScope`，`matchFileIdentifiers` 在已提取候选 token 后直接调 `findStatementAtTokenScope`（并保留原 `parser->findStatement` 外部全局兜底）。`findStatementAtTokenScope` 内部用 `info->findScopeAt({line, ch})` 取列级作用域，在 Class/Namespace/Enum 作用域先扫描 `info->statements()` 命中 `Parameter` 的 `definition.range`；再处理 `~` 前缀析构、带 `currentScope` 的 `findStatementOf` 与 `findFunctionAt` 兜底；若结果为 Function 且当前光标不在其 `definition.range`/`declarations` 区间内，遍历同文件同 `command` 的其它 Function Statement 匹配真正包含光标的重载声明。`MainWindow` 菜单发起处在 `findStatementOf(file, expression, line, ch)` 为空时再回退 `findFunctionAt` 作用域查一次，避免参数声明行误判为未定义局部变量。
- `CppParser` 的 `findScopeStatement`/`findStatementOf`（按行重载）/`getListOfFunctions` 的 `ch` 均**无默认值**，强制所有调用方显式传列；标签补全 `getCompletionListForLabels` 改用 `findFunctionAt(fileName, line)`。
- `parseControlBlock` 额外把紧跟 `if` 的 `else {` 消费并作为独立 `DeclarationKind::Block` 子节点加入 `result.children`（父作用域为 if Block，使 `if` init 变量在 `else` 中可见且 then/else 局部变量隔离），并把 `result.range.end` 延展到 else 块末尾；非花括号 else/`else if` 走原路径。转换运算符类型名随类改名已实测通过。
- 光标 token 校验 `identifierCursorPos`：用 `CppTokenizer` 对当前行分词，`pos.ch` 在标识符字符上时必须是 `TokenKind::Identifier` 且 `lookupCppKeyword(...) == CppKeyword::None`（`class`/`if`/`int`/`operator`/`__attribute__` 均拦截）；`pos.ch` 在非标识符字符/空白边界时仅当紧邻前一个 token 是非关键字 `Identifier` 且 `pos.ch == tokenEnd + 1` 才允许。关键字、字面量、运算符符号、`{`/`}`/`;` 等在 `prepareRename` 返回 `InvalidInput`；表达式为空的非关键字位置返回 `NotRenameable`；解析到 `nonRenameableKind` 返回 `NotRenameable`。
- 显式拒绝码：
  - 新增 `RenameResult::NotRenameable`，`MainWindow::showRenameError` 加 `case` 提示 `tr("This symbol cannot be renamed.")`（全仓库 `RenameResult` 的 switch 仅 `showRenameError` 一处，已核实）。
  - `prepareRename` 在解析出 `oldStatement` 后先判 `nonRenameableKind(oldStatement->kind)`（含 `Destructor`、`Operator`、`OverloadedOperator`、`LiteralOperator`、`Keyword`、`KeywordType`、`Preprocessor`、`Block`、`Unknown`、`UserCodeSnippet`）→ `NotRenameable`；参数 kind 是 `Parameter` 不在拒绝列，operator 的参数照常可改。
  - 类 / 构造函数发起不在拒绝列，仍走 `collectClassTargets`（已包含 `Class` + 所有 `Constructor` + 所有 `Destructor`），从构造/类声明/类外限定名/对象类型/`new` 等位置发起均连带改析构名；从析构发起一律 `NotRenameable` 且 `editor`/磁盘字节不变。
  - `prepareRename` 失败返回前清空 `results.files`（防止部分结果残留被误 apply，编码失败处已有，现统一覆盖所有失败路径）。

## 5. 测试矩阵设计（`test-refactor` + 关联套件）

使用正式测试资源 `RedPandaIDE/test/resources/DeviceManagerDemo.c`（已复制入库；`.c` 保持原始字节），测试文件内用 `__FILE__` 定位资源，测试内临时 `.c` 副本跑 C 语言解析。

1. **真实 C 文件参数场景**（`DeviceManagerDemo.c` 多行签名、`handle_running` 参数 `dev`）：
   - 从函数体用法（行 102 `dev->battery` 的 `dev`）与从第 99 行参数声明处分别发起，覆盖参数名首/中/尾字符及词后边界光标；
   - 断言 `findOccurrences` 恰好返回 7 处（参数声明 1 + 函数体 6），`prepareRename`+`applyRename` 与 `renameSymbol` 后整文件与显式期望 `QStringList` 完全相等——只改行 99 和 101–106（1 基），其它所有含 `dev` 的函数（`device_add_listener`、`device_notify`、`handle_idle`、`device_set_state`、`device_init`、`logger_listener`、`alarm_listener`、`main` 的局部 `dev`）逐字不变。
2. **控制语句内部声明的变量与边界泄漏矩阵**（用户明确补充：for / foreach(range-for) / switch / if / except(catch) 等里面定义的变量都得测）：
   - `for (int i = 0; i < N; ++i)` 初始化变量、`for (auto &elem : container)`（及 `foreach`/`Q_FOREACH` 宏循环变量的普通变量语义）range 循环变量：在循环体内声明处与使用处发起重命名均可改，块外同名外层变量不受影响，循环结束后作用域边界外同名使用不被误改；
   - `switch (init; cond)`（含普通 `switch`）init 变量、`case` 标签跨段引用：在 init 声明处与 `case` 内使用处改名均指向同一 switch Block 变量；`switch` 结束后不可见（边界行验证不误改外层同名）；
   - `if (init; cond)` 与 `if constexpr (init; cond)` init 变量（含 `else` 分支内可见性）、`if (int condVar = f(); condVar)` 条件声明变量：声明处/分支使用处一致改名，`if`/`else` 结束后外层同名不被改动；
   - `while (int w = f(); w)` / `while (w)` 条件声明变量：在循环体内可见，循环外不可见边界不误改；
   - `try { ... } catch (const E &ex) { ... }` / `catch (...)` / 多个 `catch` 的异常参数 `ex`：异常参数属于各自 catch 的 local Block，重命名一个 `catch` 的 `ex` 不改另一个 `catch` 同名 `ex` 或外层同名变量，在参数声明处和 catch 体内使用处发起一致；
   - 所有上述变量与外层同名变量并存（外层先声明、语句内遮蔽、语句结束外层恢复）时，逐一从声明处/使用处/首中尾列位置重命名，整文件精确比对“应改全改、不该改一字不动”。

3. **参数形态与签名布局矩阵**：
   - 多行签名、`{` 在不同行（参数行在 `{` 前、签名同行含 `{`、单行含 `{`/`}`）、值/指针/const 引用/rvalue 引用/函数指针 `(*cb)(int)` 参数、默认实参参数；
   - 相邻同名参数隔离（重载 `multi` 两个重载各自的 `value`/`other`）、lambda 参数（`[](int lp, ...)` 声明处与体内使用处）；命名空间/类外定义 operator 与普通成员函数的参数。
4. **作用域、同名与 `{`/`}` 边界矩阵**：
   - global、namespace `NS` 及其内部函数、class 成员（含 `this->`、裸名）、函数参数、嵌套块 `{}`、for 循环变量、if/while/switch 块、同名遮蔽（各层同名 `value`/`dev`）逐一向不同方向重命名，断言整文件精确匹配（其它同名全不动）；
   - `{`/`}` 与多段同名 token 同一物理行：`{ int dev = 2; dev = 3; } dev = 4;` 行内 `}` 前后的内外层同名变量分别重命名互不串；同一行多个标识符分属不同作用域；
   - 作用域边界行（首行/末行、闭合 `}` 相邻内外 token、相邻两个函数的签名与体边界）；派生类遮蔽基类同名字段（若测试发现派生遮蔽本身解析差异，单独确认记录）。
5. **public / protected / private 与成员访问位置矩阵**：
   - 显式 `public:`/`protected:`/`private:` 字段与方法、类默认 private 字段、struct 默认 public 字段；基类/派生类方法内裸名、`this->member`、派生 `d->member`、外部 `p->member`/`r.member` 访问；同名字段与全局变量同名隔离；
   - 在 `obj.member`/`p->member` 中光标分别在接收者 `obj`/`p` 上与成员 `member` 上，解析出的目标必须是不同符号（成员位置不能误改对象变量）。
6. **光标列边界矩阵**：
   - 同一标识符 start..end 每个字符列 + 词后空白边界列，在 `findOccurrences`、`prepareRename`、`renameSymbol` 三个入口结果一致；
   - 不可改位置（关键字 `int`/`class`/`if`/`operator`、数字/字符串字面量内部、空格分隔的独立二元 `+`、`=`,`;`,`{`,`}` 等）显式失败且文本/Undo 不变；非法新名字（空串、数字开头、含运算符/空格、标准关键字）返回 `InvalidInput`。
7. **重载与类族、operator、析构矩阵**：
   - 3 个重载：全选、单选、任意子集（`selectedOverloads`），分别从调用处与声明处发起；`selectedOverloads` 空集返回 `NoSelection` 不改文本；重载名冲突校验；
   - 类名/构造函数声明、类外 `Widget::Widget` 限定符与构造名、局部对象、`new` 类型多处位置发起 → 全族（类名+所有 ctor+所有 dtor+类型使用）一致改；析构声明（含 `~` 后参数名各列）、析构类外定义发起 → `NotRenameable` 且原文不动；
   - operator `+`/`<`/`[]` 的参数声明处与体内使用处改名且跨 operator 隔离；光标在 `operator` 词、运算符符号、二元运算符符号上显式拒绝；
   - 转换运算符 `operator Widget()`：重命名类 `Widget` 时转换运算符里的类型名 `Widget` 属于类型引用，应一并更新（测试验证，若有缺失单独定位根因）。
8. **真实复杂连续重命名场景**：带命名空间、全局常量、继承、public/protected/private、同名成员/参数/局部、模板或重载函数、operator、lambda 的完整文件，按用户真实操作顺序连续执行 5–6 步重命名（每步模拟编辑器 reparse），每步断言整文件精确等于期望，最终再验证 Undo/Redo 与未触碰符号保持。
9. **关键字表与 `findScopeAt` 配套测试更新**：
   - `lookupCppKeyword` 函数名与调用点不动；补 `isCppKeyword` 断言：`isCppKeyword("class")/"if"/"for"/"int"/"public"/"struct"` 为 true（即使未调 `initializeParserGlobals()` 也成立），`isCppKeyword("foo")`、`isCppKeyword("__attribute__")` 为 false（标准关键字断言放在 `test-cppparser` 或 `test-tokenmodel` 所在的合适套件）。
   - `test_cppparserinvalidation.cpp` 的 `findScopeAtLine` 改 `findScopeAt(SourcePosition)`，所有 line/ch 迁移后的既有 parser 断言全绿，并加同一行 `{ ... }` 前后不同作用域位置的 `findScope` 断言。

## 6. 门禁与性能

- Parser 相关修改收尾必须提供标准库 Parse profile 对比（编译器/标准库版本、完整 Parse 总耗时、各阶段耗时、Statement 数量）并与同机基线比较，同时报告测试结果。
- Qt5 Release 与 Debug 均执行 `all-test-targets RedPandaIDE` 与 `ctest --output-on-failure`（目标 7/7 全绿）；`ENABLE_SDCC` 代码改动的条件编译块需在支持 SDCC 的配置或至少语法核对确保无误（或检查本机 SDCC 构建配置可行性）。
- 更新文档：`cppparser-design.md`（源码位置与范围查询、局部作用域、IDE 查询与重命名约定）、`cpptype-evaluation-design.md`（`this` 与继承成员裸名解析规则）、关键字表所在 token 文档、本提案实施完成后加完成时间戳移入 `history/`，`NEWS.md` 记录用户可见修复。
