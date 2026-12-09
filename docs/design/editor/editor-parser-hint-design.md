# Editor Parser Hint 设计

## 1. 普通声明显示

`Editor::getParserHint()` 保留原有 Statement 导航和 `prettyPrintStatement()` 路径。变量、类型、宏、声明页以及无法求值的调用继续使用该显示，文件、1 基行号和 Ctrl+click 信息由 Editor 追加。普通 Alias 的 Hint 与导航保留 Alias Statement，不依赖其目标能否展开；`prettyPrintStatement()` 使用 `using 名称 = 目标` 形式，不能遗漏别名名称。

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

函数名按真实 Statement 的父作用域链生成，不用文本替换伪造接收者名称。函数名及所属类名省略模板实参，inline namespace 根据其 `Inline` 声明属性省略；参数类型中的实际模板实参必须保留，避免重载签名丢失区分信息。未绑定的函数模板形参保留声明原文，例如空参数候选中的 `const _Tp &`；其它参数无法解析时返回空并回退旧提示。该接口读取 StatementModel 并执行类型解析，因此入口加锁且在 mParsing 时返回空；只格式化调用方 Statement 的 `prettyPrintStatement()` 仍不属于这一类别。

别名显示只改变名称，不改变实际类型：

- public `using` 别名保留，不展开；
- private typedef/using 别名展开；
- public typedef 直接映射模板形参，或最终解析为无 derivation 的 primitive type 时展开；
- 其它 public typedef 保留，例如 `std::string` 不展开为 `basic_string`；
- 直接模板形参别名展开后仍可使用实际绑定中记录的别名，因此 `value_type = T` 在 `T = std::string` 时显示 `std::string`。

`TypeInfo::aliasDeclaration` 是解析期间保留的弱引用显示元数据，与表示实际声明的 `declaration` 分离。它不改变 `TypeInfo::toString()` 的默认输出、模板绑定、候选匹配或 StatementModel。

当类型声明与函数同属一个类时，参数和返回类型省略该类前缀；仅当返回类型就是当前类自身时，还省略其显示用的模板实参，例如 `std::basic_string::append()` 的返回类型显示为 `basic_string &`，而不是展开后的 `basic_string<char, ...> &`。`std::list::begin()` 的返回类型显示为 `iterator`/`const_iterator`，而不是 `std::list::iterator`；同类参数及其它类型的模板实参不变，例如 `list::assign(const list<string> &)` 保留 `string`。

空参数候选中的私有条件别名可能因模板形参尚未推导而无法正常求值。此时显示层可通过 Resolver 的私有辅助接口复用现有绑定，读取标准 `enable_if_t`/`__enable_if_t` 的结果参数，展示“约束满足时的返回类型”；例如 `_If_sv<_Tp, basic_string&>` 显示为 `basic_string &`。该回退只生成提示，不改变实际表达式求值、候选筛选或 StatementModel，非条件别名仍按原路径失败回退。

Function tooltip 与 hover 共用 `functionCallDisplay()` 的结构化结果。`RankedFunctionCandidate` 为每个候选保存独立的 Statement 和绑定帧；成员函数还必须把 receiver 的 `ClassInstance::bindings` 作为 `outerBindings` 传入候选匹配，否则无法解释类模板中的 `_Tp`、`value_type` 和返回类型。空实参列表以最小实参数 0 参与部分匹配，不能因此排除零参数函数。无法格式化的候选保留原声明显示。

同一批 function tooltip 候选通过 `functionCallDisplays()` 一次加锁，并共享一个 Resolver 和 EvaluationContext；单个候选由内部 `doFunctionCallDisplay()` 处理。声明查找、绑定帧和特化结果因此可以复用共同的中间类型链。每个候选的 Statement、绑定和最终返回类型仍独立计算；不得因返回类型名称相同或 const 重载关系而直接复用最终签名。

例如：

```cpp
void std::list::remove(const std::string &__value)
long long unsigned int std::list::size() const
void list::assign(const list<string> &other)
```

`hintCallExpression()` 对空文档、非法光标位置直接返回原表达式，不得调用要求 `validInDoc()` 的 token 接口。

## 5. 验证

测试覆盖 value_type/T、primitive size_type、private typedef、保留 using 和普通 public typedef，以及参数模板实参。GCC 15.3 验收 `std::list<std::string>::remove("lala")` 和 `size()`：实际提示保留 `std::string`、隐藏 `__cxx11`，不再显示 value_type/size_type 或 basic_string。Function tip 另外覆盖 remove 的全部候选、空实参列表、map::at 的 `_Tp` 返回值、begin 的同类 iterator/const_iterator，以及 append 的 `string_view` 实参和空参数 `_If_sv` 候选。另覆盖空文档中硬编码宏的提示，确保 Debug 不断言。
