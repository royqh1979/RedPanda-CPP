# Parser 虚函数/覆盖属性修正与 Find/Rename 引用查找复用方案

> 状态：已完成（2026-12-30），归档留存实施依据。
> **步骤 A 于 2026-12-30 完成实施**：语义 `Virtual`/`Override`/`PureVirtual`/`Final` 标志、friend 不合并与合并 OR 规则、`isAbstractTrivialityClass` 与 triviality 消费点、`__is_final`/`is_final`/`is_final_v`/`__has_builtin(__is_final)` 支持的核实现状已并入 `../cppparser-design.md`、`../cpptype-evaluation-design.md`、`../statement-design.md` 和 `../testing/syntax-coverage.md`，Parse profile 记录见 `../../../profile/parser/bits-stdcpp-parse-baseline.md` 第 19 节。
> **步骤 B 于 2026-12-30 完成实施**：`CppRefactor` Find/Rename 目标集合矩阵（类族、非虚 overload 全集、虚链 `includeVirtualChain` 与 Rename 虚链展开、非虚隐藏不联动）、`BlockingTokenGuard` blocking token 屏障与快照一致性（含 guard 构造先 `parseFileBlocking` 屏障等待后台 worker 的规则）、`selectedOverloads` 当前快照重映射、`symbolAtCursor`/`SymbolCursorInfo`、internal linkage 按共享 occurrence 跨 TU 匹配及 MainWindow 入口收敛的核实现状已并入 `../../search/search-replace-design.md` 与 `../cppparser-design.md`。当前规则以上述核心设计文档为准，下文仅作历史实施依据。

## 1. 背景与用户已确认决策

Find References（`findOccurrences`）与 Rename Symbol（`prepareRename`/`applyRename`）的查找本质上在做同一件事，底层扫描匹配虽已共用 `doFindOccurrences`，但目标解析、目标集合和入口规则存在多处不一致。逐类分析后用户确认：

1. **类 / 构造函数 / 析构函数**：
   - Find 一律列出所在类的整个类族（类 + 所有 ctor + 所有 dtor），在析构自身（含 `~` 后标识符）发起 Find 也列全族；
   - Rename 从类名或构造函数发起列全族；**从析构函数自身发起仍拒绝 `NotRenameable`**（维持既有明确约定）。
   - 类族沿用 `collectClassTargets` 口径：同类同父 scope 的类模板主模板与所有显式/偏特化（标识符文本同为 `Foo`）以及所有 ctor、dtor 属同一族；成员变量等不混入。
2. **虚函数覆盖链**：
   - Find 发现目标是虚函数覆盖链成员时，由 **UI 弹窗让用户选择**「仅当前虚函数」或「虚函数覆盖链」（取消则不查）。核心 `CppRefactor` 不弹 UI。
   - Rename 联动整条虚函数覆盖链（重载勾选框中用户选中的虚 overload 各自展开其虚链）。
3. **非虚同名函数 / 覆盖**：
   - 非虚函数的跨类隐藏（name hiding）**不联动**：Rename 改 `Base::f`（非虚）不连带改 `Derived::f`（非虚同名隐藏），Find 也不跨类扩展。
   - Find 对非虚函数**不区分重载**：目标集为同 scope 同名 overload 集合（`overloadsOf`），覆盖非调用点（如 `&f`、函数指针赋值、显式模板实参）起点 overload 消歧不可靠的问题；不弹重载选择框。
4. **internal linkage 跨 TU 身份**：头文件内 `static` 变量/函数、匿名 namespace 成员被多个 `.cpp` include 时，跨 TU 等价按声明/定义 occurrence 位置判定，不再按发起编辑器的 `contextFile`/`translationUnit` 字符串隔离（修复只改 `.h` 声明却漏改其它 `.cpp` 引用的问题）；不同 `.cpp` 各自的同名 static 因 occurrence 位置不同仍严格隔离。
5. **起点 overload 解析**：按决策 4 的 Find 不区分重载处理（非虚函数不再依赖非调用点 overload 消歧）。
6. **搜索结果历史重跑**（关键字版 `findOccurrences(keyword, scopeFullName, ...)`）：本次不动。
7. 项目外/系统头引用：Find 照实列出（只读），Rename 仍整体拒绝 `OutsideAllowedScope`（保护性差异保留）。
8. 设计、编码与审核均由主 Agent 直接完成，不使用 sub-agent；在 `master` 上实施，不另建分支。

## 2. Parser `virtual`/`override` 现状根因与证据（步骤 A 动机）

代码核实发现的既有缺陷：

1. `StatementProperty::Virtual` 只取词法 `DeclSpecifierProperty::Virtual`（`cppstatementbuilder.cpp:963`），导致 `void f() override`、`void f() = 0`（纯虚未写 `virtual`）、隐式 override、隐式虚析构的 `Virtual` 全部为 false。
2. `StatementProperty::Override` 只取 `FunctionProperty::Override`（`override` 关键字，`cppdeclarationparser.cpp:1081` 记录、`cppstatementbuilder.cpp:1036` 写入），隐式 override 的 `Override` 为 false。
3. `final` 关键字被两处直接消费丢弃：函数后缀在 `cppdeclarationparser.cpp:1082`（`FunctionProperty` 无 `Final` 位），类头在 `cppsyntaxparser.cpp:224`（`DeclarationInfo` 无 `final` 记录）。
4. `mergeDeclaration`（`cppstatementbuilder.cpp:562`）只 OR 合并 `PureVirtual` 和 `HasDefaultInitializer`，不合并 `Virtual`/`Override`。
5. `CppTypeResolver` 消费残缺标志且各自拼凑：
   - `fillTrivialityClassParts` 两处写 `Virtual || Override` 补洞，仍漏隐式 override；
   - `hasTrivialDestructorProperty` 只查 `Virtual`（`cpptyperesolver.cpp:5174`），把 `~D() override = default` 和隐式虚析构误判为非虚析构；
   - `isAbstractTrivialityClass`（`cpptyperesolver.cpp:5092`）只按 `command` 字符串名字增删 `QSet<QString>`：基类纯虚 `f(int)=0`、派生只有非虚 overload `f(double)` 时，后者把 `"f"` 从纯虚集合删掉，将抽象类误判为非抽象，进而影响 `is_abstract`/`is_convertible`/`is_assignable`/`is_constructible`（调用点 `5834`、`6028`、`6234`）。
6. 类内 friend 函数以 `Function` 进入类的 `children`（用 `DeclSpecifierProperty::Friend` 区分，见 `cpptyperesolver.cpp:4318`）；`static`、函数模板、构造函数均不能参与虚覆盖，但现有标志未排除。
7. 签名判据各写各的：`appendMembers` 去重只用 `command + normalizedArgs`（漏 cv/ref 限定），`CppRefactor::sameFunctionSignature` 查 const/ref 但漏 `Volatile`。

## 3. 步骤 A 设计：Parser 虚函数语义属性修正（先行实施）

### 3.1 标志语义与边界

- `StatementProperty::Virtual`：**语义虚函数**。满足任一即真：显式 `virtual`、写了 `override` 关键字、纯虚 `= 0`、或覆盖了基类虚函数（含隐式 override 与隐式虚析构）。
- `StatementProperty::Override`：**覆盖基类虚函数**（含隐式 override），或显式写了 `override` 关键字（对错误代码兜底，保持现有 `test_cpptyperesolver.cpp:1143` 兼容）。纯虚首次声明为 `Virtual=true, Override=false`。
- 仅对 `Function`、`OverloadedOperator`、`Destructor` 设置；**排除** `Static`（`StatementProperty::Static` / `DeclSpecifierProperty::Static`）、friend（`DeclSpecifierProperty::Friend`）、构造函数，以及函数模板（`functionTemplateParameterCount > 0`）。
- `StatementProperty::Final`：`final` 修饰的成员函数或类声明。
  - `cpptypes.h` 的 `FunctionProperty` 增加 `Final = 0x4`，`cppdeclarationparser.cpp` 函数后缀消费 `final` 时置位；`createStatement` 对函数 statement 映射为 `StatementProperty::Final`（取 `StatementProperty` 下一个空位 `0x80000`）。
  - `DeclSpecifierProperty` 增加 `Final = 0x2000`，`cppsyntaxparser.cpp:224` 类头解析改为记录到 `result.specifiers.properties`；`createStatement` 对 `Class` statement 由 `declSpecifierProperties` 映射 `StatementProperty::Final`（`declSpecifierProperties` 本身也会随既有赋值保留该词法位）。
  - `final` 成员函数本身仍为 `Virtual`（与 `override` 关键字容错一致），若同时覆盖基类虚函数则 `Override` 也为真；`final` 类 statement 的 `StatementProperty::Final` 供后续继承/覆盖遍历截断与查询使用。
- 词法属性 `declSpecifierProperties`（含 `DeclSpecifierProperty::Virtual`）保持原样，不受影响。

### 3.2 计算时机与复用接口

- 在 `CppStatementBuilder::createStatement` 末尾（`normalizedArgs`、const/volatile/ref、`functionTemplateParameterCount` 均已就绪）调用私有辅助 `applyVirtualProperties`：
  - `context.parentScope` 在类内声明与类外成员定义（`void D::f() {}` 已在 `build` 中改写 `declarationContext.parentScope` 为 Class）两种情况下都指向所属 Class；非类父作用域直接返回。
  - 显式 `virtual`/`override`/`pureVirtual` 快速路径先置位；有 `baseClasses` 且候选参与虚判定时再走基类匹配。
  - C++ 要求基类先于派生类完整定义，故构建派生类成员时基类的 `Virtual` 标志已经计算完成，单次构建即递归正确。
- 基类查找：复用 `CppTypeResolver::baseClass(scope, baseSpecifier, inheritance)`（内部已做 access/virtual 前缀剥离、别名穿透与 `InlineAlias` 解包，与 `membersOf` 等现有 parser 逻辑一致）。给 `CppTypeResolver` 增加 `friend class CppStatementBuilder;`（与现有 `friend class CppParser;` 并列），不扩大公开接口。
- 共享虚槽签名判据：在 `parserutils.h/.cpp` 增加 `bool isSameVirtualSignature(const PStatement &left, const PStatement &right)`（不放进 `Parser` 公开类）：
  - 一方为析构时，双方必须都是析构（基类与派生类析构命令名不同也构成同一虚槽）；
  - 非析构要求双方均为 `Function`/`OverloadedOperator` 成员、`command` 相同、`normalizedArgs` 相同，且 `StatementProperty::Const`、`Volatile`、`LvalueReference`、`RvalueReference` 四项一致（不含返回类型，天然支持协变返回类型）。
  - 该判据供步骤 A 的 builder 和 `isAbstractTrivialityClass` 共用，步骤 B 的 `CppRefactor` 也复用，替代各写各的签名比较。
- 基类匹配只查基类 `children` 的 `equal_range(command)`（析构按类内 dtor 子项或 `kind == Destructor` 过滤）桶，沿基类链递归带 `visited` 集合防环/防菱形重复；非析构按 `command` 直接索引桶，不全树扫描。
- `doFindDeclarationToMerge` 跳过 `DeclSpecifierProperty::Friend` 属性不一致的候选：测试已复现 `void a();` 与 `friend void a();` 被合并成同一节点且 `declSpecifierProperties |=` 把 `Friend` 标志污染到成员函数上。friend 声明不是类成员函数的重声明，不应合并。
- `mergeDeclaration` 同步 OR 合并 `StatementProperty::Virtual`、`StatementProperty::Override` 与 `StatementProperty::Final`（与 `PureVirtual` 并列；`final` 在类内声明而类外定义不带 `final`/`override`，OR 合并确保合并后的 Statement 不丢标志）。**不合并 `definitionKind`**：`doFindDeclarationToMerge` 只按 `fullName + normalizedArgs + requiresClause` 合并（不含返回类型），libstdc++ 常见「同名同参、不同 trailing return/SFINAE 且一个 `= delete`」的函数模板重载（如 `make_unique`）会被合到同一节点，从候选覆盖 `definitionKind` 会把 `Deleted` 泄漏到可调用重载上（全量测试已复现 `test_function_template_explicit_arguments` 失败）。`definitionKind` 保持由 `createStatement` 在首次创建 Statement 时写入。

### 3.3 `CppTypeResolver` 消费点收敛

- `fillTrivialityClassParts` 两处 `Virtual || Override` 简化为只查 `StatementProperty::Virtual`（含成员和 `hierarchyHasVirtualFunction` lambda 内两处）。
- `hasTrivialDestructorProperty` 继续只查 `Virtual`（标志修正后自动覆盖 `~D() override` 与隐式虚析构）。
- `isAbstractTrivialityClass` 改为按虚槽覆盖判断纯虚槽是否仍未实现：
  - 递归收集类自身声明的 `PureVirtual` 成员（记录 `PStatement`），并合并基类递归来但未实现的纯虚槽；
  - 对继承下来的每个未实现纯虚槽，仅当本类 `children` 中存在 `Virtual && !PureVirtual` 的非静态、非 friend、非模板成员且 `isSameVirtualSignature(candidate, basePureSlot)` 为真时视为已被本类实现，从集合移除；
  - 返回值仍为 `!remaining.isEmpty()`，签名与 `trivialityIncomplete` 约定不变。

### 3.4 deleted 与 `is_final` 一并支持（用户追加确认）

- **deleted 不加新标志、不加伪 trait**：
  - 实测 GCC 15.3 与 Clang 23.1.5 均无 `__is_deleted`/`__is_defaulted` 内建（`__has_builtin` 为 0），libstdc++/libc++ `<type_traits>` 也无 `is_deleted`/`is_defaulted` 标准 trait。
  - `FunctionStatement::definitionKind`（`DeclaratorDefinitionKind::Deleted`/`Defaulted`）保持唯一数据源，继续供构造/赋值/triviality trait 和重载候选使用；步骤 A 补 `= delete` 函数的 `Virtual`/`Override` 组合（如 `void f() override = delete` 仍是虚函数且覆盖基类虚函数）、声明自身 `Defaulted`/`Deleted` 记录断言及既有 deleted 相关 trait 回归断言（`mergeDeclaration` 不改写 `definitionKind`，原因见 3.2）。
- **`is_final` 支持**：
  - `StatementProperty::Final` 承载在类与虚函数上的 `final`（见 3.1），支持 `final` 类定义（类头 `final` 后跟 `:` 或 `{`）与 `mergeDeclaration` 合并保留 `Final`。C++ 语法中 `class Foo final;`（`final` 后直接 `;`）是「类型为 `class Foo`、变量名为 `final`」的声明，parser 在 `cppsyntaxparser.cpp` 用 `!finalSpecifier` 消歧分支走 `parseSimpleDeclaration` 是正确行为，保持不变（已有 GCC 15.3 实测确认）。
  - `__is_final(T)` 内建（GCC 与 Clang 均支持）：在 `evaluateConstantValue` 的 GCC-only 段之外新增专用分支，两边编译器都走同一实现；**不**把 `"__is_final("` 塞进 `constantBuiltinsForCompiler`（避免落入后面通用循环的成员/析构匹配逻辑）。判定规则：外层 derivation 为指针/成员指针/引用/数组/函数或 `void` 时返回 `"false"`；否则经 `trivialityClassDeclaration` 取类声明（必要时回退 `argument.declaration`），返回 `StatementProperty::Final` 对应的 `"true"`/`"false"`（支持顶层 cv 如 `const FinalClass`、模板实参绑定）。
  - `std::is_final<T>::value`：`constantTraitsForCompiler` 的 GCC 与 Clang 集合均加入 `"is_final"`，在 `resolveConstantExpression` 常量 trait 分支（`is_array`/`is_void` 附近）加 `traitName == "is_final"` 分支，复用同一个 `isFinalType(argument, ...)` 辅助返回 `"true"`/`"false"`（不支持的 trait 标准仍由 `supportsConstantTrait` 的 C++11 门槛限制）。`is_final_v<T>`（`__is_final(_Tp)` 变量模板）由 `__is_final` 常量求值自然支持。
  - `__has_builtin(__is_final)`：`conditionevaluator.cpp` 的 `isBuiltinSupportedInHasBuiltin` 在 `gccSupported` 与 `clangSupported` 中均加入 `"__is_final"`（与 GCC 15.3、Clang 23.1.5 实测一致）。

### 3.5 步骤 A 测试（全部在 `test-cppparser`）

按职责落到现有文件/类（不新增测试可执行目标，不加 Parser 公开接口）：

- `TestCppStatementBuilder`（或 `TestCppTypeResolver`，按现有属性断言就近放置）：
  - 显式 `virtual`、仅写 `override`（`Virtual=true, Override=true`）、纯虚未写 `virtual`（`Virtual=true, PureVirtual=true, Override=false`）；
  - 隐式 override（含多级继承与菱形继承，不写 `virtual`/`override` 关键字）：`Virtual=true, Override=true`；隐式虚析构 `Virtual=true`；`~D() override` `Virtual=true`；
  - 协变返回类型（`Base*` vs `Derived*`）识别为 override；
  - const/volatile/`&`/`&&` 限定不一致不判为 override（如基类 `virtual void f() const`、派生 `void f()` 不覆盖，且 `f` 在派生隐藏时不带 `Virtual`）；不同参数 overload 不误标；
  - 排除项：`static` 同名函数、类内 friend 函数、构造函数、成员函数模板不标 `Virtual`/`Override`；类模板 `template<class T> struct D : B { void f() ... }` 普通成员函数正常参与 override（类模板参数不是函数模板）；
  - 类内 `virtual void f();` + 类外 `void D::f() {}` 合并后 Statement 保留 `Virtual`；跨声明 OR 合并标志；
  - `final`：成员函数 `void f() final` / `void f() override final` 的 `StatementProperty::Final` 与 `Virtual` 置位；`class Foo final {}` / `struct Bar final` 的 `StatementProperty::Final` 置位且普通类/前置声明不误置；`final` 虚函数 + 基类虚覆盖时 `Override=true`；`final` 声明与类外定义合并后 `Final` 保留；解析 `final` 后后续 token（`:` 基类表、`{` 类体、`(` 函数体等）消费位置不偏移。
- `TestCppTypeResolver`：
  - `~D() override = default` 与隐式虚析构类的 `is_trivially_destructible` 为 false，`~D() = default` 于无虚析构基类时仍为 true；`hasVirtualFunctions` 对纯隐式 override 类为 true（经成员标志而非只靠基类遍历）。
  - `is_final` 与 `__is_final`：普通类 `false`、非 final 类模板及其实例 `false`、`final` 类与 `const` 修饰 `true`、`final` 类引用/指针/数组/`void`/`int`/`enum` 均 `false`；`__is_final` 与 `std::is_final<T>::value` 及 `is_final_v<T>` 在 GCC 和 Clang 两套 `CppTypeResolver` 下均正确；`final` 类作为 `template<class T> struct Trait : integral_constant<bool, __is_final(T)> {}` 的基类常量表达式可正确求值。
  - `definitionKind` 与 deleted 组合：`void f() override = delete` 的 `definitionKind == Deleted`、`Virtual=true`、`Override=true`；声明自身的 `Defaulted`/`Deleted` 正确记录。
  - `TestCppPreprocessor`（同 `test-cppparser` 二进制）的 `__has_builtin` 测试数组/断言中补 `"__is_final"`（GCC 与 Clang 分支）为 1。
  - 抽象性：`B { virtual void f(int)=0; }`，`D1 : B { void f(double); }` 仍为抽象（`f(double)` 不实现 `f(int)`）；`D2 : B { void f(int); }` 非抽象；多级中间类未实现/孙类实现、多继承分支一未实现一实现、纯虚带类外定义体仍抽象、const 限定不同不视为实现，均逐一断言。
  - 所有新断言在修复前失败或关键标志不成立的根因验证（先写测试确认红，再改实现转绿，或逐用例说明根因断言对应关系）。

### 3.6 步骤 A 验收与性能基线

- 构建环境（`R:` 已重启清空后重建）：
  - Qt5 Release：PATH 前置 `/d/qt/mingw64/bin:/d/qt/qt5-static-64/bin`，目录 `R:/build-redpanda-qt5-release`，`-G "MinGW Makefiles"`、`-DCMAKE_PREFIX_PATH=/d/qt/qt5-static-64`、`-DFORCE_QT5=ON`、`-DREDPANDA_PARSER_STDLIB_TEST=ON`、`-DREDPANDA_PARSER_STDLIB_MINGW_ROOT=D:/mingw`。
  - Qt5 Debug：PATH 前置 `/d/qt/mingw64/bin:/d/qt/qt5-debug-64/bin`，目录 `R:/build-redpanda-qt5-debug`，`-G "MinGW Makefiles"`、`-DCMAKE_PREFIX_PATH=/d/qt/qt5-debug-64`、`-DFORCE_QT5=ON`。
  - 并行度 `-j 4`；临时脚本与日志统一放 `R:\temp\agent-work\`。
- 标准库 Parse profile：GCC 15.3 + libstdc++（`REDPANDA_PARSER_STDLIB_MINGW_ROOT=D:/mingw`），Qt5 Release 直接运行 `test-cppparser`（不开 gdb）：
  - 正式基线连续运行 `TestCppParserStandardLibrary::test_standard_library_parse_baseline`（至少 3 次完整 Parse，记录中位数与区间），命令前缀 `LC_ALL=C QT_FORCE_STDERR_LOGGING=1`，工作目录 `R:/build-redpanda-qt5-release/RedPandaIDE`。
  - 报告编译器/标准库（GCC 15.3 libstdc++、C++17 参数以测试内 `configureStandardLibraryParser` 为准）、完整 Parse 总耗时、Preprocess/Tokenize/Parse declarations/Build statements/Declaration 合计各阶段耗时、Statement 数量及修改前后对比变化。
  - 额外跑 `TestCppParserStandardLibrary` 全量验收确认标准库类型特征与解析未回退（`LC_ALL=C`）。
- 回归门禁：先 Qt5 Release 后 Qt5 Debug，分别 `cmake --build <dir> --target all-test-targets -j 4` 和 `ctest --test-dir <dir> --output-on-failure`；若启用 stdlib 宏导致 CTest 耗时过长或失败与改动无关，先区分记录再核实。Qt6 narrowing 用 `D:/qt/qt6.12.1-ucrt64` + `-Werror=narrowing` 编译受影响目标。

## 4. 步骤 B 设计：CppRefactor 与 MainWindow 复用（步骤 A 验收后实施）

### 4.1 目标集合矩阵（落实第 1 节决策）

| 光标符号 | `findOccurrences` 目标集 | `prepareRename` 目标集 |
| --- | --- | --- |
| 类（含类模板及特化） | `collectClassTargets`（类+全部 ctor+dtor） | `collectClassTargets`（不变） |
| 构造函数 | 所在类 `collectClassTargets` | 所在类 `collectClassTargets`（不变） |
| 析构函数 | 所在类 `collectClassTargets` | 仍返回 `NotRenameable`（不变） |
| 非虚函数/重载 | `overloadsOf(parser, statement)`（同 scope 同名 overload，不跨类） | 用户选定 overload 子集（默认全部），非虚每个仅 `{overload}` |
| 虚函数覆盖链成员 | 参数 `includeVirtualChain == false` 时 `{statement}`（仅当前虚函数）；为 `true` 时整条真虚链 | 选中 overload 属虚链则展开整条虚链；UI 勾选框不变 |
| 变量/参数/枚举类型/枚举值/别名/namespace | `{statement}`（不变） | `{statement}`（不变） |

- `findOccurrences` 光标版签名改为 `findOccurrences(editor, pos, results, bool includeVirtualChain = false)`（带默认值，现有调用与测试源码兼容）。
- 虚链判定与收集直接依赖步骤 A 的 `StatementProperty::Virtual` 和 `isSameVirtualSignature`（包含 `Volatile`），不再在 `CppRefactor` 里按残缺标志重推：
  - 重写 `collectOverrides`：若 `statement` 非 `Virtual` 或非成员函数/模板函数等直接返回 `{statement}`；虚函数沿继承链上溯基类同虚槽 `Virtual` 函数、下探派生类同虚槽 `Virtual` 函数（排除 static/friend/模板），返回该虚槽链。Find 的「虚函数覆盖链」直接调用同一收集函数。
  - 非虚函数 `collectOverrides` 返回 `{statement}`，Rename 自动满足「非虚不跨类联动」。`collectRenameTargets` 对 `selectedOverloads` 先按声明/定义 occurrence 位置映射回当前 parser 快照 statement（从当前 `overloadsOf(parser, statement)` 中按 `sameFunctionSignature` + occurrence 位置匹配），避免模态对话框期间后台重解析导致 `targets` 持有旧树指针。
- `scope` 判定抽成共用函数 `occurrenceScopeForStatement(editor, statement)`（`Local` 或不在项目中/无 `mProject` -> `CurrentFile`，否则 `WholeProject`），Find 与 `prepareRename` 共用。

### 4.2 锁与快照一致性

核实约束：`freeze()` 使 `mLockCount > 0`，导致 `freezeBlocking()` 返回 0 且 `parseFileBlocking` 直接拒绝；后台 worker 仅在 `!mParsing && mBlockingWaiters == 0 && mLockCount == 0 && mBlockingToken == 0` 时启动。因此：

- `CppRefactor` 内部定义局部 RAII `BlockingTokenGuard`：构造调一次 `parser->freezeBlocking()`（仅 GUI 线程调用），析构在释放 token 前执行 `restoreCurrentParse`（项目扫描路径：先 `parseFileBlocking(token, editor->filename(), editor->contextFile(), false)` 恢复当前编辑器主文件，再 `unFreezeBlocking(token)`）。
- 一次光标 `findOccurrences` / `prepareRename` 全程在同一 `token` 下完成：
  1. 若 `editor->modified()`，先 `parseFileBlocking(token, editor->filename(), editor->contextFile(), false)`（经 `mOnGetFileStream` 读取未保存缓冲）；
  2. 解析 `statement`、计算 `targets` 与 `scope`；
  3. `doFindOccurrences` / `findOccurrencesInProject` 接收已持有的 `token` 参数，不再自行 `freeze()`/`unFreeze()` 或嵌套 `freezeBlocking()`，也不在持锁前访问 `statement` 字段。
- 共用私有光标解析 `resolveCursorStatement`（`identifierCursorPos` + `CppExpressionExtractor::extract` + `completeCallExpression` + `findStatementAtTokenScope`），供 `symbolAtCursor`、`overloadsOf`、`findOccurrences`、`prepareRename` 统一调用。
- 新增 `SymbolCursorInfo` 值结构与 `symbolAtCursor(editor, pos)`：`cursorInvalid`（非标识符/关键字位置）、`found`、`undefinedLocal`（未定义单标识符且处于函数/方法/lambda 作用域）、`isLocalScope`、`isVirtual`（`statement` 是否带 `StatementProperty::Virtual`）、`name`、`overloads`。`InlineAlias` 等内部伪投影若被解析命中，过滤不暴露给用户目标。

### 4.3 `MainWindow` 入口收敛

- `on_actionRename_Symbol_triggered` 删除 MainWindow 自己的 `CppExpressionExtractor`/`freezeBlocking`/`parseFileBlocking`/`findStatementOf` 预解析段：
  - 调 `refactor.symbolAtCursor`；`cursorInvalid` 或未识别符号静默返回不弹窗（保持用户在关键字/空白处快捷键体验）；
  - `undefinedLocal` 取新名后走 `renameUndefinedLocalVariable`；
  - 正常符号用 `info.name` 弹新名输入，需要时按 `info.overloads` 弹重载勾选框，随后调 `prepareRename` 与既有 Local/预览分支。
- `on_actionFind_references_triggered`：先调 `refactor.symbolAtCursor`，仅当 `info.found && info.isVirtual` 时弹出三选项对话框（仅当前虚函数 / 虚函数覆盖链 / 取消），把选择作为 `includeVirtualChain` 传给 `findOccurrences`；非虚符号直接调用。
- `findOccurrences(keyword, scopeFullName, ...)` 保持不变；范围外文件处理不变。

### 4.4 internal linkage 跨 TU 身份（步骤 B）

`matchesSymbolIdentity` 中当 `identity.internalLinkage` 为 true 时提前走专门分支：`candidate->kind == identity.kind`（类族目标时按对应 target kind）且 `candidate` 与 `identity` 的声明/定义 `occurrences` 存在 `sameOccurrence`（同文件同起始行列）即判等价；不再要求 `candidate.fullName == identity.fullName`（避开匿名 namespace 内部生成名差异）和 `identity.translationUnit == translationUnit`。非 internal linkage 分支保持原有规则不变。

### 4.5 步骤 B 测试与文档

- `test-refactor`（`test_cpprefactor.cpp`）：
  - 类/ctor/dtor 各处发起 Find 都返回完整类族且不混成员变量；Rename 在 dtor 发起仍 `NotRenameable`；
  - 非虚重载 Find 在声明处、`f(1)` 调用处、`&f` 函数指针赋值处结果一致（含所有 overload、排除 namespace/类内同名 `f`）；更新旧「只查 4 处」断言为新口径并加强隔离反向断言；
  - 虚函数 Find `includeVirtualChain` 两分支：覆盖显式 `virtual`、仅 `override`、隐式 override、多级继承、纯虚接口、跨 TU；「仅当前」不含链上其它函数，「覆盖链」含整条虚槽链且不含不同参数 overload 与非虚同名函数；虚链收集复用同一函数；
  - 非虚隐藏 Rename 双向不联动（`b.f()`/`d.f()` 各改各的）；原 `collectOverrides` 相关非虚用例调整为非虚不联动断言、真虚用例验证联动；
  - 头文件 `static`/匿名 namespace 跨两个 `.cpp` 的 Find 找齐与 Rename 全改，不同 `.cpp` 同名 static 隔离；
  - 所有成功/失败路径后 parser 可再次 `freeze()` 与 `freezeBlocking()`，无残留锁/token。
- 文档：步骤 A 完成后更新 `docs/design/parser/cppparser-design.md`（第 71 行特殊成员元数据）、`cpptype-evaluation-design.md` triviality/abstract 规则与 `statement-design.md`（如有属性清单）为核实后的现状；步骤 B 完成后整体重读并更新 `docs/design/search/search-replace-design.md`「CppRefactor 引用与重命名模型」及 `cppparser-design.md:316` 相关段落。每步完成后将本方案相应规则并入核心文档，全部完成后以完成日期归档本方案到 `history/`。`NEWS.md` 在步骤 B 完成用户可见行为变更时记英文条目（步骤 A 若修复用户可见类型特征/重载导航问题也同步记）。
