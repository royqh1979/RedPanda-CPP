# Editor Parser Hint 设计

## 1. 普通声明显示

`Editor::getParserHint()` 保留原有 Statement 导航和 `prettyPrintStatement()` 路径。变量、类型、宏、声明页以及无法求值的调用继续使用该显示，文件、1 基行号和 Ctrl+click 信息由 Editor 追加。

## 2. 完整调用识别

Hover 表达式由 CppExpressionExtractor 提供 receiver/member 前缀。`hintCallExpression()` 只在 hover 名称后的首个非空白 token 为 `(` 时尝试补全调用：

- 使用 Syntaxer token 扫描匹配括号，忽略注释、字符串和字符字面量中的括号；
- 最多扫描 10 行，未闭合时返回原表达式；
- 临时表达式中的字符串和字符字面量分别规范化为 `""` 和 `'0'`，不修改文档；
- 普通声明或无调用括号的位置不增加求值。

## 3. 求值与回退

完整调用使用当前 Parser 作用域执行一次 `evalExpression()`。只有结果有效且包含 `invocation.statement` 时，才进入最终绑定签名显示。求值或格式化失败继续原 Statement 提示，不猜测类型、不修改 StatementModel。

## 4. 结构化签名

`CppParser::prettyPrintCall()` 使用：

- `EvalResult.type` 作为实际返回类型；
- `invocation.statement` 的 fullName、ParameterInfo、默认参数、参数包和函数属性；
- `invocation.bindings` 在声明父作用域中解析每个参数类型；
- 参数名保留源码原文。

函数名保留实际 Statement fullName，不用文本替换伪造接收者名称。任一参数无法解析时返回空并回退旧提示。该接口读取 StatementModel 并执行类型解析，因此入口加锁且在 mParsing 时返回空；只格式化调用方 Statement 的 `prettyPrintStatement()` 仍不属于这一类别。

## 5. 验证

测试覆盖自定义模板 value_type/T 绑定、字符串字面量用户定义转换的重载选择，以及 GCC 15.3 的 `std::list<std::string>::remove("lala")`。实际提示包含 void、basic_string 和源码参数名 `__value`，不再显示 value_type。
