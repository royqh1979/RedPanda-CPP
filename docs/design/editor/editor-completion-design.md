# Editor 补全语境与分派设计

## 1. 职责分层

Editor 的自动补全分为三层：

1. `lexicalPositionAt()`：读取 Syntaxer token 和状态，判断 Code、字符串、字符字面量、注释或预处理区域，并提供 token 边界与闭合信息。
2. `completionContextAt()`：返回 `CompletionContextKind` 和必要 prefix，只分析语境，不修改文档、不显示弹窗。
3. `updateCompletionAt()`：把输入语境映射到现有 `CodeCompletionType` 或 HeaderCompletionPopup，统一处理键盘、IME和成员运算符触发。

输入语境与候选类型分离。`CodeCompletionType` 和候选生成器不承担声明名识别。

## 2. 语境分类顺序

C++ 自动补全按以下优先级分类：

1. include 行为 `HeaderName`，引号和尖括号路径不被普通字符串规则拦截；
2. 文档注释中的 `@` 标签为 `DocumentationTag`，普通注释为 `InComment`；
3. 未闭合字符串/字符字面量内部为 `InStringLiteral` / `InCharacterLiteral`；
4. 预处理指令、宏名、类型名、关键字续写、namespace、goto 标签；
5. 已闭合且与当前标识符紧邻的字符串、字符或数字后缀为 `LiteralOperatorName`；有空白间隔时不误判；
6. `.`, `->`, `::` 后为 `MemberName`，using-namespace 的 `::` 后为 `NamespaceName`；
7. 声明语法中的变量/参数名为 `DeclaratorName`，全局、Namespace 或 Class 中可能的函数定义名为 `FunctionDefinitionName`；
8. 其余位置为 `Expression`。

`DeclaratorName`、普通注释和字面量内部不自动弹普通补全。手动 `actionCode_Completion` 保持显式 Normal 请求；字符串/注释内的显示防护仍由 showCompletion 保留。

`using` 后的初始输入为 `UsingName`，由独立 `UsingDeclaration` 候选类型同时提供 `namespace` 关键字和当前可见命名空间，因此 `using n` 可同时出现关键字和 `n1` 等名称。`using std::` 是普通 using-declaration，显示 std 的全部子成员；`using namespace std::` 是 using-directive，仍只显示子命名空间。

## 3. 声明名分析

声明名不再通过上一个单词的 Statement 类型猜测。分析器：

- 从当前行的语句、参数或顶层逗号候选边界构造临时 token 文本；
- 使用现有 `CppDeclarationParser::parseDeclSpecifierSeq()` 和 `parseDeclarator()`；
- 要求 declarator 名称及位置对应当前标识符，避免把后续表达式误判为声明；
- 支持内置类型、class、typedef、using Alias、限定名、模板名、未知类型和缺少模板实参的未完成声明；
- 支持函数参数、for 初始化、多个 declarator 以及 const/pointer/reference 形式。

该分析是语法级的，不向 StatementModel 注册未知类型，也不要求代码已经可以编译。

当前边界：候选前缀来自当前行及其中的语句/参数边界。复杂跨行声明前缀尚未扩展为完整逻辑语句收集，无法确认时回退 `Expression`；不得把这一限制隐藏为 Statement 查找失败。

## 4. 字面量与注释

词法判断同时使用 token 类型和 Syntaxer 区域状态：

- 文档标签可能显示为 Keyword token，但区域状态仍是 doc comment；
- 字符串闭合引号、内容和后缀可能拆成多个 token；
- 字面量后缀要求前一字面量已离开字符串/字符区域，且后缀紧邻；
- include 路径优先于普通字符串内部规则。

`showCompletion()` 保留显示前的防御性检查；LiteralOperators 可以越过 String/Character token 防护，其它补全类型仍被拦截。

## 5. 各入口约定

- 键盘标识符提交后调用共享分派；无 Parser 的语言继续使用 KeywordsOnly。
- IME 文本提交后调用同一分派，不再复制 Class/Enum/Typedef 判断。
- `.`, `->`, `::` 的字符插入保持原逻辑，补全类型由共享分派决定。
- include 继续使用 `isIncludeLine()`、HeaderCompletionPopup、include paths 和文件系统，不经过声明分析。
- 已打开弹窗后的输入只过滤现有候选，不重新分类。
- `getPreviousWordAtPositionForSuggestion()` 仍供函数参数提示使用；旧的函数定义名单独扫描器已移除。

## 6. 测试

`TestEditorGeneral` 覆盖：

- include、预处理、宏、类型名、关键字、namespace、标签、成员和表达式语境；
- 字符串/字符内部、普通注释、文档标签及字面量后缀边界；
- Alias、`std::string`、`std::list<int>`、`std::list<std::string>` 和非法 `std::list value`；
- 参数、for、多 declarator、const 指针；
- 键盘与 IME 均不在变量/参数名位置弹普通补全；
- 字面量运算符后缀的端到端弹窗；
- using namespace 和普通成员访问的原有行为。
