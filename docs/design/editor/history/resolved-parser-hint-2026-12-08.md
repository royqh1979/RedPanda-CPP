# Parser Hint 最终绑定签名方案

> 完成日期：2026-12-08。已实现完整调用求值、结构化签名生成和旧提示回退；当前约定见 `docs/design/editor/editor-parser-hint-design.md`。

## 目标

Hover 一个实际调用中的函数名时，Parser Hint 显示选定重载的返回类型、绑定后的参数类型、源码参数名和函数属性。例如自定义 `list<string>` 的 `remove` 应显示 `void list::remove(const string &value)`，而不是声明期的 `const value_type&`。

## 当前限制

`Editor::getParserHint()` 只取得 Statement 并调用 `prettyPrintStatement()`；后者使用 Statement 原始 typeInfo/args。Hover 表达式由 CppExpressionExtractor 提取，只包含 `lst.remove`，不包含调用实参，因此无法保证选中实际重载，也无法取得 invocation.bindings。

## 方案

### 完整调用识别

- 保留现有 hover 表达式作为 receiver/member 前缀。
- 仅当 hover 名称后第一个非空白 token 是 `(`，且在有限行数内找到匹配 `)` 时，构造完整调用表达式。
- 括号扫描忽略注释和字面量中的括号；字符串在临时表达式中规范化为 `""`，不修改文档。
- 未闭合、不是调用或扫描失败时不改变现有提示路径。

### 一次求值与回退

- 对完整调用使用现有 `CppParser::evalExpression()` 和当前作用域求值一次。
- 有效且存在 `invocation.statement` 时，用其 Statement、bindings 和最终返回类型生成提示。
- 失败时继续现有 `findStatementOf()` + `prettyPrintStatement()`，不猜测、不回写 Statement。

### 结构化签名格式化

为 CppParser 增加接收 EvalResult 的 pretty-print 入口：

- 函数返回类型使用 EvalResult.type；
- 参数从 invocation.statement 的 ParameterInfo 取得，并用 invocation.bindings 在声明父作用域中解析；
- 参数名、默认参数、参数包、const/volatile/ref 后缀沿用结构化 Statement 信息；
- 函数名保留实际 Statement fullName，不用字符串替换伪造接收者名称；
- Constructor/Destructor 保留现有类别显示；其它 Statement 类型回退原 pretty-print。

Editor 只在提示文本后追加原有文件、行号和 Ctrl+click 信息，不自行拼接类型语义。

## 范围与测试

不修改函数提示列表、补全、导航、StatementModel 或 Resolver 候选规则，不增加跨表达式缓存。

测试覆盖：

- 自定义模板接收者的 value_type/T 参数完成绑定；
- 字符串字面量触发用户定义转换时选中正确重载；
- 无调用括号的现有提示回退；
- GCC 15.3 实际 `std::list<std::string>::remove("lala")` 显示 basic_string 和源码参数名，不再显示 value_type；
- Release、Debug 全量回归和标准库 Parse profile。
