# Statement 引用身份与按需解析改造计划

状态：已实施并完成验收（2026-12-10）。

## 1. 背景与已复现问题

GCC 15.3 的 `basic_string.h` 中，`_If_sv` 的 Alias Statement 已存在，声明行和 `append()` 使用行也都能定位到正确的 `basic_string` 类作用域；但 `findStatementOf()` 在这两处均返回空，导致 Parser Hint 和 Ctrl+click 失效。

当前路径是：

```text
findStatementOf()
  -> doEvalExpression()
    -> CppExpressionEvaluator::createResult()
    -> 展开 Alias 目标
    -> 目标依赖尚未推导的 _Tp，类型求值失败
    -> evaluate() 丢弃整个结果
```

问题不是别名声明缺失，而是“找到当前符号的 Statement”被错误地依赖为“它的目标类型能够完整求值”。

现有文档还存在一处需要修正的旧约定：`statement-design.md` 把 using 的跳转、Hint、function tips 和类型求值统一描述为指向实际目标。该描述无法表达 Rename `std::string` 必须修改 Alias 而不能修改 `basic_string` 的要求。

## 2. 核心原则

### 2.1 当前符号始终保留直接 Statement

对一个以当前标识符结尾的名称或表达式前缀，查询结果必须保留当前标识符直接引用的 Statement：

- 普通变量、类型、namespace、宏和标签返回各自 Statement；
- typedef/using/namespace alias 返回 Alias Statement，不因查询 Hint、goto 或 Rename 而主动替换为目标；
- 成员名返回实际声明该成员的 Statement；
- 函数调用需要选择重载时，选中的函数 Statement 写入 `EvalResult::invocation.statement`；
- 不用返回类型声明、别名目标或表达式最终类别冒充当前符号。

因此：

- Rename `std::string` 的目标是 Alias `std::string`；
- 查询 `string::append` 时，为找到 `append` 可以展开前缀 `string`，但最终目标是 `basic_string` 中的 `append`；
- 查询 `_If_sv` 时直接返回 `_If_sv`，不要求 `_If_sv<_Tp, basic_string&>` 可完整展开。

### 2.2 只为后续查询解析必要前缀

是否需要类型解析由名称引用链决定，而不是由 Editor 功能名称决定：

- 当前标识符就是查询终点时，不为了展示或导航主动展开它；
- 当前标识符需要作为后续 `::`、`.`、`->`、`[]` 或调用的输入时，解析其类型或实际目标；
- 函数调用仅在需要确定实际候选或返回类型时进行重载决议；
- 解析失败不得抹掉此前已经确定的直接 Statement。

Parser Hint、goto、Refactor 和语法高亮共享这条规则，不分别发明名称查找逻辑。

### 2.3 类型有效性与引用身份分离

`EvalResult` 必须允许表示“已找到直接 Statement，但类型未知”的部分结果：

- `statement` 保留直接引用身份；
- `type`、`instance` 表示按需解析后的类型信息；
- `invocation.statement` 表示实际选中的可调用候选；
- `isValid()` 仍表示完整表达式求值是否有效，部分 Statement 结果不能冒充完整类型成功；
- 只消费了部分 token、没有确定引用身份或名称查找失败时仍返回空结果。

调用方需要类型时继续检查 `isValid()` 或具体类型字段；导航和声明展示可以消费部分结果中的 Statement。

## 3. 方案取舍

### 3.1 不按用途拆分直接声明接口

不新增 `findDeclarationOf()` 或 `findReferencedStatement()`。同一标识符在成员链和调用中仍需要前缀解析及重载选择，按 goto/Hint/Refactor 拆接口会重复表达式处理，也不能覆盖完整场景。

保留 `findStatementOf()`，修正其结果语义，不增加一套平行接口。

### 3.2 不增加名称文本兜底

不在求值失败后按单 token 重新查全局名称。该做法会绕过既有作用域、限定名、可见性和重载规则，也会把本次缺陷变成另一条需要维护的查找路径。

### 3.3 不把表达式最终结果当作逐符号结果

语法高亮需要每个符号各自的 Statement。不能只返回完整表达式的最终 Statement，也不能在 Trace 中把 Alias 记成目标类型、把函数调用记成返回值类型。

## 4. 目标结构

### 4.1 EvalResult 与别名路径

审计并保持三个概念的独立性：

- 直接引用的 Statement；
- 用于后续成员访问或调用的实际目标/类型；
- 实际调用选中的重载。

`createResult()` 在进入具体类别处理前已经取得直接 Statement，后续 Alias 展开只能更新类型和实例信息，不能丢失该身份。函数 Alias 还需要保留可调用目标以供后续决议，但不能因此把当前引用改写成目标函数。

`evaluate()` 在完整消费表达式后保留确定的部分 Statement 结果；完整类型失败仍由 `isValid()` 表达。不得把部分结果用于要求完整类型的运算。

### 4.2 findStatementOf()

`findStatementOf()` 继续提供当前表达式终点的 Statement，并保持 `visibleStatement()` 的当前 root/include 闭包约束。

当调用决议成功时，现有 `invocation.statement` 仍用于需要实际调用目标的路径；直接 Alias 身份与调用目标不得因共用字段而互相覆盖。现有调用点按字段职责使用结果，不在 Parser 内新增文本回退。

生产调用审计如下：

- CppParser 的其它生产功能不直接调用公开 `findStatementOf()`；只有 `getListOfFunctions()` 在函数候选查询前调用一次私有 `doFindStatementOf()`。
- Editor 有 6 处：语义高亮、Parser Hint、Debug Hint、Function Tip 的类初始化识别、gotoDeclaration、gotoDefinition。
- MainWindow 有 2 处：Class Browser 当前符号，以及本地 Rename 的旧符号定位。
- CppRefactor 有 8 处：Find Occurrences 初始目标、逐 token 匹配（含不同 context 的两种调用）、重载集合定位、Rename 初始目标、两个新名称冲突检查、局部变量逐 token 替换。
- CodeCompletionPopup 有 1 处：lambda capture 的名称查询。

这些调用共享表达式和作用域规则，但不能据此让当前符号被替换为别名目标或表达式最终类型。

修改后必须按下表逐点验收，而不是仅验证接口本身：

| 调用点 | 使用目的 | 与目标语义的匹配要求 |
| --- | --- | --- |
| `getListOfFunctions()` | 由初始名称找到函数，再按 parent/name 收集候选 | 需要初始函数的身份和词法父级；实际调用候选继续走 invocation/重载匹配 |
| Editor 语义高亮 | 为表达式中的每个标识符取得分类和颜色 | 必须消费逐 token Trace 的直接 Statement；不能使用整条表达式的最终类型 |
| `getParserHint()` | 普通符号显示声明，调用显示实际签名 | 普通符号使用直接 Statement；完整调用使用独立求值结果，失败回退不得改变 Alias 身份 |
| `showDebugHint()` | 判断当前符号是否为可调试变量 | 需要直接变量 Statement；调试值另行求值，不依赖别名目标替换 |
| Function Tip 类初始化识别 | 判断前一个名称是否为类，再识别构造函数 | 先取得直接 Statement；需要类时再经 `findTypeDef()` 展开，不能提前展开所有 Alias |
| `gotoDeclaration()` | 选择当前引用的声明位置 | 使用直接 Statement 后选择 declaration occurrence；调用候选与别名目标不得无条件覆盖引用身份 |
| `gotoDefinition()` | 选择当前引用的定义位置 | 使用直接 Statement 后选择 definition occurrence；无定义时保持拒绝 |
| MainWindow Class Browser 当前符号 | 定位当前文件对应的模型节点 | 使用直接 Statement 及当前文件 occurrence，不以目标类型代替 |
| MainWindow 本地 Rename | 找到旧局部变量并确定编辑范围 | 使用直接局部 Statement，保持作用域和名称冲突检查 |
| Refactor Find Occurrences 初始目标 | 确定要查找的符号及范围 | 直接 Alias 必须保持为 Alias；函数调用按实际候选定位 |
| Refactor 逐 token 匹配 | 判断每个标识符是否引用目标 | 每个 token 使用自身直接 Statement；只有前缀为后续成员服务时才展开 |
| Refactor `overloadsOf()` | 收集当前位置对应的重载集合 | 调用处使用实际选中候选及其关联候选；普通 Alias 不展开成目标集合 |
| Refactor Rename 初始目标 | 确定 Rename 的目标集合和允许范围 | 与 Find Occurrences 使用同一引用身份；不能因 Hint/显示需要而改变目标 |
| Refactor 新名称冲突检查 | 查询作用域内是否已有同名实体 | 直接 Statement 查询必须遵守当前作用域和可见性 |
| Refactor 局部变量逐 token 替换 | 判断 token 是否仍未解析 | 保持直接查询语义；不得因目标类型求值失败把已声明变量误当成未定义 |
| lambda capture 补全 | 找到 capture 对应的变量并加入候选 | 使用直接变量 Statement，不需要完整表达式最终类型 |

另外，`cpprefactor.cpp` 的逐 token 匹配当前还存在一次全局 `findStatement()` 回退。该路径必须单独审查其必要性和作用域隔离；本方案不得新增同类回退，若测试证明会跨作用域误匹配，应删除并保留回归测试。

### 4.3 ExpressionEvalTrace

每条 Trace 条目由 tokenIndex 和该 token 直接引用的 Statement 组成：

- Alias token 记录 Alias Statement；
- 成员 token 记录实际成员 Statement；
- 函数 token 在调用决议后记录实际选中的函数 Statement；
- 未知符号不伪造 Statement；
- 已知前缀在后续解析失败时仍保留已确定条目；
- 不用 `type.declaration` 替代已经确定的直接 Statement。

Trace 创建时即绑定 tokenIndex。若调用决议发生在后续 postfix 阶段，需要更新同一 tokenIndex，而不是按名称搜索或重复追加错误候选。实现可使用 EvalResult 的临时 token 索引元数据；该元数据不得写入 StatementModel。

## 5. 分阶段修改计划

### 阶段 0：分支与现状保护

1. 从 master 建立独立分支。
2. 保留本计划，确认范围仅为 Statement 身份、按需解析及其调用方。
3. 先运行现有 Release 回归，记录需要保持的 Alias、重载、Refactor 和语法高亮行为。

### 阶段 1：最小回归与调用链保护

1. 在 Parser 最小测试中复现未绑定模板 Alias 的 Statement 丢失。
2. 为 `std::string`、`string::append`、函数 Alias 和普通成员链补充直接身份断言。
3. 为多符号表达式和重载调用补充逐 token Trace 断言。
4. 为 Parser Hint、goto、Class Browser、Refactor 和语法高亮增加对应行为测试。
5. 先确认测试能区分旧行为，再修改生产代码；不得通过删除合法场景适应实现。

### 阶段 2：保留直接 Statement

1. 修正 Alias 和调用路径，使直接身份不依赖目标展开成功。
2. 允许完整消费表达式后返回带 Statement 的部分结果，同时保持 `isValid()` 的完整求值语义。
3. 保持 `visibleStatement()`、访问域、include 闭包和现有公开接口不变。
4. 运行 Parser 最小测试及 Editor/Refactor 专项，限制修改范围。

### 阶段 3：逐符号 Trace 修正

1. 让 Trace 使用直接 Statement，而非最终类型声明。
2. 如果新增重载 Trace 测试证明现有实现会保留错误候选，再增加临时 token 索引关联，并在调用决议后更新对应条目；若现有实现已正确，不增加该元数据。
3. 验证失败表达式中的已知前缀、嵌套调用、同一函数多次出现及成员链。
4. 不改变 Syntaxer 的普通词法高亮规则，语义高亮只消费正确的 Statement。

### 阶段 4：逐调用点语义审核

1. 按第 4.2 节逐点阅读修改后的实际调用，确认直接身份、前缀类型和调用候选没有混用。
2. 每个调用点必须有对应测试证据；仅编译通过或接口最小测试通过不算完成。
3. 如果某调用点需要完整类型，不得因为部分结果含有 Statement 就当作求值成功；反之，导航不得因类型未知而丢弃 Statement。
4. 发现语义不匹配时只调整对应调用点或明确的结果字段职责，不在 `findStatementOf()` 内增加隐式名称兜底。

### 阶段 5：集成验收与文档归档

1. 在 GCC 15.3 的真实 `basic_string.h` 验证 `_If_sv` 声明处和使用处的 Parser Hint、gotoDeclaration 和 gotoDefinition。
2. 验证 Rename `std::string` 与 Rename `basic_string::append` 的目标和实际修改范围。
3. 执行 Release、Debug 全量回归。
4. 执行标准库 Parse profile，报告完整耗时、各阶段、Statement 数和既有基线对比；需要时补充调用显示 profile。
5. 将核实的当前规则合并到 `cppparser-design.md`、`cpptype-evaluation-design.md`、`statement-design.md` 和 `editor/editor-parser-hint-design.md`。
6. 完成后为计划添加日期并移入 `docs/design/parser/history/`，不继续把已实施内容留在 proposals。

## 6. 完整测试矩阵

### 6.1 Parser 最小场景

- 普通变量、类、namespace、typedef、using、namespace alias；
- Alias 目标存在、缺失、依赖未绑定模板形参三种情况；
- `Alias` 单独查询、`Alias::member`、对象成员链和指针成员链；
- 函数 Alias 的引用、无调用访问和实际调用；
- 普通函数、重载函数、成员函数和模板函数；
- 未知名称、未知成员和不完整表达式；
- 当前 root、被包含头文件及私有成员的声明导航；
- StatementModel 数量与内容在查询前后不变。

### 6.2 ExpressionEvalTrace

至少覆盖：

```cpp
std::string
string::append
object.value
object.overloaded(1)
object.overloaded("x")
make_unique<std::string>("x")
known.unknown
```

逐项断言 tokenIndex、直接 Statement、实际选中重载及已知前缀保留。另测同一函数在嵌套调用中重复出现，确保更新的是正确 token，而不是按名称误匹配。

### 6.3 Parser Hint 与导航

- 普通 Alias Hint 显示 Alias 声明；
- 目标无法求值时仍有 Hint；
- gotoDeclaration 选择 Alias 的声明 occurrence；
- gotoDefinition 选择 Alias 自身的定义 occurrence，不跳到目标类型；
- 成员查询仍进入实际声明类；
- 调用 Hint 继续显示实际重载的最终绑定签名；
- 无定义或非法位置保持原有拒绝行为。

### 6.4 Refactor

Rename 是独立的高风险验收门槛。现有 `test-refactor` 已覆盖当前文件/项目、未保存内容、多 TU、重载子集、override、模板特化、using declaration、namespace alias、名称冲突、prepare/apply 失效和 Undo/Redo；这些测试必须全部保持通过，不能只跑新增用例。

新增 Alias 与成员链场景必须同时检查目标集合和修改后的完整文件内容：

- Rename `std::string`：Alias 声明、两个以上 TU 中的类型引用和成员前缀按语义修改；`basic_string` 的声明、定义及无关引用保持原样。
- Rename `string::append`：目标是实际 `append` 成员；其声明、定义和调用按选择范围修改，Alias 声明不得被改名。
- 对同一目标分别执行 Find Occurrences 和 Rename，引用集合必须一致，且排除注释、字符串、未激活预处理分支、不同作用域和不同链接实体。
- 重载场景分别覆盖全部候选、单个候选和空选择；空选择或名称冲突不得修改任何文件。
- 项目至少包含两个 TU 和一个共享头，覆盖声明、定义、调用、Alias 声明和 Alias 引用；同名无关实体及项目外文件不得改变。
- prepare 后内容变化必须拒绝 apply；open Editor 的未保存内容、Undo/Redo 和重扫后重新识别目标均须验证。
- 每次操作除检查返回码外，还必须比较所有涉及文件及明确无关文件的完整内容，防止多改、漏改和部分写入。

真实标准库只用于导航和集成复现；Rename 的最小语义测试使用仓库内自定义 Alias/类，避免把测试建立在外部标准库行号或私有实现细节上。

### 6.5 语法高亮

- Alias 与目标类可以按各自 Statement 类别正确处理；
- 多符号表达式中 namespace、Alias、变量、成员和函数分别取得自己的 Statement；
- 重载函数使用实际选中候选，而非首个同名候选；
- 表达式后续失败时，已知符号仍保留直接 Statement；
- 普通词法 token 和非代码区域不受语义结果污染。

## 7. 范围限制

本次不做：

- 完整 C++ 表达式 AST；
- 完整 SFINAE、Concepts 或 dependent-name 求值；
- 为修复导航而扩大模板求值能力；
- 新的按名称全局兜底接口；
- Parser/Editor/Refactor 的大规模改名；
- StatementModel 结构、ReplayRecord 或失效算法重构；
- 与引用身份无关的类型显示重写。

任何新增需求必须证明它属于“当前符号直接身份”或“为后续查询解析必要前缀”，否则另立任务。
