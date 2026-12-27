# GCC triviality 内建与标准 trait 求值补全方案与实施记录（2026-12-27 完成）

> 状态：2026-12-27 已完成小步 A（短路求值器 + 元数据标志 + `std::is_trivially_*` 映射）与小步 B（GCC 对拍与放行决策）并提交。本文作为历史实施记录归档；当前设计现状见 `../cpptype-evaluation-design.md` 与 `../cppparser-design.md`。

## 0. 最终实施结论与验收摘要（2026-12-27）

- 小步 A 已在提交 `a727b94b` 落地：新增 `StatementProperty::PureVirtual` 与 `HasDefaultInitializer`，替换旧通用循环，修正 `std::is_trivially_*` 直接参数映射并把 9 个标准 trait 名加入 GCC `constantTraitsForCompiler`。Release 与 Debug 全量 `ctest` 均 7/7 通过，Statement 数不变（61231）。
- 小步 B 的 533 项 GCC 15.3（`-std=c++17`）对拍覆盖标量/cv/引用/数组/约 70 个复杂自定义结构（deleted/defaulted/用户自定义特殊成员、NSDMI、const/引用/数组/引用数组成员、多态/纯虚/继承/虚基类）以及真实 STL 类型（`string`/`wstring`/`string_view`/`vector`/`pair`/`tuple`/`optional`/`shared_ptr`/`unique_ptr` 等）：
  - 初轮对拍 39 项不一致，经根因修正（引用绑定值类别与 cv 规则、`strictPointerConversions`、数组 0 参构造不查元素析构、移动构造/赋值抑制隐式拷贝/移动成员规则与回退到拷贝重载、`children` 中模板参数伪 `Variable` 节点过滤、`parameterConversionForTriviality` 统一形参绑定检查、`operator[]` 等非转换算子不再被误判为用户转换调用、自引用形参 `qualifiedName` 为空时的回退重建）后收敛到 **530/533 完全一致、0 空串**。
  - 剩余 3 项全部为 `std::optional<int>`（GCC=1 而短路给 false），根因是其继承的 `_Enable_copy_move<is_copy_constructible_v<_Tp>, __and_v<...>, ...>` 策略基类以 5 个变量模板/别名模板构成的非类型布尔实参选偏特化，当前 `resolveType` 对这类基类模板实参无法归约实例化（`fillTrivialityClassParts` 失败）。
  - 按第 5 节既定门禁：**GCC `__has_builtin` 对这 3 个内建保持报 0**，`constantBuiltinsForCompiler` GCC 列表也不加入它们，避免 libstdc++ 切内建分支后把 `optional` 等类算错。
  - 同时给内部 helper 补上 `EvaluationContext::trivialityIncomplete` 完整性标记：`resolveConstantExpression` 中 `std::is_trivially_*` 仅在 `complete`（未置 `trivialityIncomplete`）时返回短路值，否则回退原通用模板/`::value` 路径。
  - 附带实测发现：GCC 15.3 **没有** `__is_trivially_destructible` 关键字（对应 GCC 内建是 `__has_trivial_destructor`，libstdc++ `is_trivially_destructible` 用 `__has_trivial_destructor` 与 `__is_destructible_safe` 组合实现），故 GCC `__has_builtin` 本就不该放行该名。
- 固化测试：`test_cpptyperesolver` 两个 triviality 槽位（含全部易错基准用例与标准 trait 映射用例）及真实 `<bits/stdc++.h>` 下的 `test_standard_library_triviality_traits`（16 个 GCC 实测基准断言）。

## 1. 背景与目标

在 `feat/gcc-type-builtins` 分支分步支持 GCC 类型/值内建（`__add_*`/`__remove_*`、`__is_pointer` 等 7 个值 trait、`__decay`、`__array_rank`、3 个成员指针 trait、`__type_pack_element`）后，预处理差异清单中剩余的 trait 类差异主要是 triviality 三个内建：

- `__is_trivially_constructible(T, Args...)`（arity -1）
- `__is_trivially_assignable(T, U)`（arity 2）
- `__is_trivially_copyable(T)`（arity 1）

这三个名字目前已在 Clang 的 `constantBuiltinsForCompiler` 和 `__has_builtin` 表（`conditionevaluator.cpp` `clangSupported`）中，但 GCC 表刻意未收录；`evaluateConstantValue` 末尾的“旧通用 triviality 循环”对不少类返回 `{}`（Unknown），且实现本身有系统性语义错误（见第 4 节）。

目标：

1. 补全三个内建的精确求值器，对能解析出类型的实参一律返回确定的 `true`/`false`，不返回空串 `{}`。
2. 修正 `std::is_trivially_*` 标准 trait 的现有求值映射与参数个数错误，并补齐 GCC 的 `constantTraitsForCompiler` 集合。
3. 只有在后端与 GCC 15.3 对拍通过、保证三个内建对合法实参都给出与 GCC 一致的确定布尔值后，才把这三个内建加入 GCC `__has_builtin` 与 `constantBuiltinsForCompiler`。

非目标（本次不展开）：

- 其余保留未支持的 GCC 差异项：`__builtin_is_constant_evaluated`（依赖常量求值上下文，保守走 `false` 分支是有意行为）、`__reference_constructs_from_temporary`/`__reference_converts_from_temporary`（C++23 引用临时量生命周期）、`__builtin_clear_padding`、`__builtin_operator_new`/`delete`（`__has_builtin` 返回 `201802L`）、`__builtin_clz*` 等函数内建，以及 `__FILE__`/`__LINE__` 行标记策略差异（原差异约 269 个 hunk，属独立策略问题）。

## 2. GCC 15.3 源码语义依据

源码位置（`gcc-15.3.0`）：

- `gcc/cp/semantics.cc` `trait_expr_value`：
  - `CPTK_IS_TRIVIALLY_ASSIGNABLE` → `is_trivially_xible(MODIFY_EXPR, type1, type2)`
  - `CPTK_IS_TRIVIALLY_CONSTRUCTIBLE` → `is_trivially_xible(INIT_EXPR, type1, type2)`
  - `CPTK_IS_TRIVIALLY_COPYABLE` → `trivially_copyable_p(type1)`
- `gcc/cp/tree.cc`：
  - `trivially_copyable_p(t)`：先 `strip_array_types`（剥掉全部数组维度，不剥引用！）；类类型要求无 complex 拷贝/移动构造、无 complex 拷贝/移动赋值、`TYPE_HAS_TRIVIAL_DESTRUCTOR`；否则要求 `scalarish_type_p`。
  - `scalarish_type_p`：`SCALAR_TYPE_P || VECTOR_TYPE_P`；`SCALAR_TYPE_P`（`cp-tree.h`）只含成员指针、枚举、算术、对象指针、成员函数指针、`nullptr_t`——**不含引用、void、函数类型**。
  - `trivial_fn_p(fn)`：模板实例不视为平凡函数；非 `DECL_DEFAULTED_FN` 不平凡；并回到所属类对应特殊成员函数的平凡性缓存。
- `gcc/cp/method.cc` `is_trivially_xible` / `is_xible_helper` / `constructible_expr` / `assignable_expr`：
  - `to` 为 `void`（含 cv void）或抽象类（`ABSTRACT_CLASS_TYPE_P`）直接失败；无界数组构造失败。
  - `constructible_expr`：0 参用值初始化 `build_value_init`；类类型多参/单参走构造函数调用；同时若析构非平凡则把析构调用并入表达式。
  - `is_trivially_xible` 最后用 `cp_walk_tree_without_duplicates` + `check_nontriv` 检查整棵表达式树：**任何非 `trivial_fn_p` 的函数调用（含非平凡析构、用户自定义转换算子、非平凡构造/赋值）都会使结果变 false**。
  - C++20 前 `trivial && 参数个数 > 1` 直接失败（“only 0- and 1-argument ctors can be trivial before C++20 aggregate paren init”）。

## 3. GCC 15.3 实测基准（本机 `g++ -std=c++17` 验证）

以下值均在本机 `mingw64-15.3/bin/g++.exe` 实测通过，用作测试预期基准（不要凭直觉改动）：

| 表达式 | GCC 结果 | 原因/规则要点 |
| --- | --- | --- |
| `__is_trivially_copyable(int&)` / `__is_trivially_copyable(void)` / `__is_trivially_copyable(void())` | 0 / 0 / 0 | 引用、void、函数均非 `scalarish_type_p` |
| `__is_trivially_copyable(int[3])` / `__is_trivially_copyable(NonTrivDtor[2])` | 1 / 0 | 剥全部数组维度后看元素/基本类型 |
| `__is_trivially_copyable(DeletedCopy)` / `__is_trivially_copyable(DeletedDtor)` | 1 / 1 | `= delete` 是 defaulted-deleted，不算 complex（非平凡） |
| `__is_trivially_copyable(ConstM)`（成员含 `const int`） | 1 | 隐式赋值删除不影响类型属性的 `!TYPE_HAS_COMPLEX_COPY_ASSIGN` |
| `__is_trivially_copyable(Poly)`（仅含 `virtual void f()`） | 0 | 多态类的隐式拷贝构造按 complex 处理 |
| `__is_trivially_copyable(RefM)`（成员含 `int&`） | 1 | 引用成员的拷贝平凡 |
| `__is_trivially_constructible(NonTrivDtor)` / `__is_trivially_constructible(DeletedDtor)` | 0 / 0 | 构造表达式附带析构调用且析构须可调用且平凡 |
| `__is_trivially_constructible(int)` / `__is_trivially_constructible(const int)` | 1 / 1 | 标量值初始化无函数调用即平凡 |
| `__is_trivially_constructible(int, double)` / `__is_trivially_constructible(int, int, int)` | 1 / 0 | 1 参标量直接初始化无调用平凡；C++17 >1 参为 0 |
| `__is_trivially_constructible(int&)` / `__is_trivially_constructible(int&, int&)` / `__is_trivially_constructible(const int&, int)` | 0 / 1 / 1 | 引用 0 参不可构造；引用绑定无函数调用即平凡 |
| `__is_trivially_constructible(int[])` / `__is_trivially_constructible(int[2])` / `__is_trivially_constructible(int[2], int)` | 0 / 1 / 0 | 无界数组不可构造；C++17 数组 1 参非标量元素拷贝不合法 |
| `__is_trivially_constructible(RefM)`（成员含 `int&`） | 0 | 引用成员使隐式默认构造不平凡/删除 |
| `__is_trivially_constructible(PureVirtual)` | 0 | 抽象类直接失败 |
| `__is_trivially_assignable(int, int)` / `__is_trivially_assignable(int&, int)` | 0 / 1 | `declval<int>()` 是右值，标量右值不可赋值；`int&` 左值可内置赋值 |
| `__is_trivially_assignable(int, double)` / `__is_trivially_assignable(int&, double)` | 0 / 1 | 同上；左值标量接收可转换标量无函数调用即平凡 |
| `__is_trivially_assignable(E, E)`（空类值类型） | 1 | 类右值可调无 ref-qualifier 的成员 `operator=` |
| `__is_trivially_assignable(const E&, E)` / `__is_trivially_assignable(const int&, int)` | 0 / 0 | const 左值不可赋值 |
| `__is_trivially_assignable(Triv, const Triv&)`（平凡类按值作左值目标） | 1 | 类 `declval<Triv>()` 可调隐式平凡拷贝赋值 |
| `__is_trivially_assignable(DelCopyA&, const DelCopyA&)`（`operator=` 为 `= delete`） | 0 | 真实赋值表达式选中 deleted `operator=` → 表达式不可调用 → 0 |

## 4. 现有实现与本地模型核对结论

### 4.1 旧通用循环的问题（`cpptyperesolver.cpp` `evaluateConstantValue` 末尾）

- 对每个参数执行 `derivations.removeFirst()` 剥引用、`argument.qualifiers = TypeQualifier::None` 清 cv，破坏了引用绑定与 const 左值语义。
- 多参数要求 `argument.toString() == firstValue`，不同直接返回 `{}`——而 `__is_trivially_constructible(int, double)`、`__is_trivially_assignable(int&, double)` 在 GCC 是 `true`。
- 析构只遍历显式 `children` 中的 `Destructor`：类未显式声明析构时循环后 `return {}`（因此连 Clang 的 `__is_trivially_destructible` 对普通聚合类也返回 Unknown）；`__is_trivially_constructible` 与 `__is_trivially_assignable` 还落进通用循环的非类 `return {}` 分支。
- 标准 trait 映射表 `trivialTraits`（约 5048 行）里 `"is_trivially_assignable"` 写成了 `"__is_trivially_assignable(%1)"`（少第 2 个参数，`.arg(arguments.join(","))` 又会丢弃逗号后的第 2 类型实参），`std::is_trivially_assignable<T,U>` 的求值路径当前是坏的。
- `constantTraitsForCompiler` 的 `is_trivially_*` 系列只在 Clang `QSet` 里，GCC `QSet` 没有；`is_trivially_copy_assignable` 映射用 `__is_trivially_assignable(%1&,const %1&)` 在补全后端后需统一改为内部函数直调，避免字符串格式串再解析。

### 4.2 `Statement`/`TypeInfo` 可直接复用的信息（已用临时诊断实测确认）

- 构造节点：`kind == StatementKind::Constructor`；析构：`kind == StatementKind::Destructor`；拷贝/移动赋值：`kind == StatementKind::OverloadedOperator` 且 `command == "operator="`（`type` 是返回类型如 `"S &"`，`parameters` 有 `[const S &]`/`[S &&]`）。
- `definitionKind`：`DeclaratorDefinitionKind::Defaulted`（1）/ `Deleted`（2）/ `None`（0）。用户自定义函数体（如 `S(S&&) {}`）为 `None`。
- 虚函数/虚析构：`properties` 的 `StatementProperty::Virtual`（0x20）与 `declSpecifierProperties` 的 `DeclSpecifierProperty::Virtual`（0x40）均会置位。
- 成员变量：`kind == StatementKind::Variable`，静态成员 `StatementProperty::Static`（0x1）或 `DeclSpecifierProperty::Static` 置位；数组维度在成员 `typeInfo.derivations` 的 `Array` 项（`derivation.text` 如 `"[3]"`，无界数组为空 `"[]"` 或不含数字下标）。
- 基类：`Statement::baseClasses` 字符串列表，含 `"public "`/`"virtual "` 等前缀；`cpptyperesolver.cpp` 已有匿名命名空间 `stripBaseAccessModifiers(QString, StatementAccessibility*)`（注意它是否剥 `virtual ` 需实测/扩展——诊断中 `stripBaseAccessModifiers` 的 prefixes 数组含 `public `/`protected `/`private `/`virtual `，会把 `virtual ` 一并剥掉，因此须在调用前基于原始 `baseSpecifier` 记录该基类是否 `virtual`）。
- `matchFunctionCandidate`（约 1744 行）会跳过 `definitionKind == Deleted` 的候选，并处理参数匹配与模板绑定。
- 隐式特殊成员不会合成进 `children`（`evaluateConstructible` 在 `constructors.isEmpty()` 时按有隐式默认构造处理，但它并不检查成员是否可默认构造）。

### 4.3 模型缺口（需在方案中补齐）

1. **隐式特殊成员规则需自行推导**：类未显式声明某特殊成员时，按 C++ 规则判断隐式声明/删除与平凡性（引用成员使隐式默认构造删除/不平凡；const/引用成员使隐式拷贝/移动赋值隐式删除但对 `trivially_copyable` 仍属平凡；有用户声明构造函数时不隐式声明默认构造；移动构造/移动赋值只在无用户声明拷贝/移动/析构等条件下隐式声明；带模板参数列表的构造函数模板不算拷贝/移动构造，平凡性检查须排除 ctor 模板——`Statement::templateParameters` 非空或 `functionTemplateParameterCount` 对应模板参数）。
2. **纯虚 `= 0` 未记录到 `Statement`**：`parseInitDeclaratorList`（`cppdeclarationparser.cpp:455` 附近）对非 `default`/`delete` 的 `= expr` 走 `skipExpression({",", ";"})`，`definitionKind` 保持 `None`，纯虚 `virtual void f() = 0;` 在 `Statement` 上与普通声明 `virtual void f();` 无法区分（诊断实测 `props`/`hasDef` 相同）。判抽象类 `ABSTRACT_CLASS_TYPE_P` 需要补一个小字段：
   - `DeclaratorInfo` 增加 `bool pureVirtual = false;`，在 `= 0` 分支识别字面量 `0` 置位；
   - `Statement`（或 `StatementProperty` 新位如 `PureVirtual = 0x10000`）保存该标志；推荐放 `StatementProperty` 位（`StatementProperties` 已有 `0x8000` 上限，新位用 `0x10000`），`cppstatementbuilder.cpp` 建函数 Statement 时写入，并检查声明合并逻辑（`merge`/`candidateStatement` 合并处，参考 `baseClasses` 合并方式）不丢标志。

## 5. 分步实施计划

### 小步 A：专用求值器 + 标准 trait 映射修正（不改 `__has_builtin`）

1. 元数据小补：按 4.3 第 2 点记录 `PureVirtual` 到 `Statement`，补纯虚/普通虚声明区分的最小单元测试。
2. 在 `cpptyperesolver.cpp` 内部实现三个专用入口（`CppTypeResolver` 私有方法或文件内静态 helper，不新增对外公开 API）：
   - 特殊成员平凡性递归 helper（带 `QSet<const AbstractStatement*>` 或类似 visited 集防循环继承/成员递归，继承类成员查找限定在本类+直接基类递归）：
     - `hasTrivialDestructor(clsDecl, visited)`：本类无用户自定义析构（`definitionKind != Defaulted && != Deleted` 的 `Destructor` 视为用户自定义，含仅声明 `~C();` 非 default/delete）、无虚析构；所有直接基类与非静态数组成员元素/普通成员类型的析构也平凡。`= delete` 析构在类型属性层面算平凡（实测 `DeletedDtor` 的 `is_trivially_copyable` = 1），但在表达式调用层面不可调用（另由可调用性检查拒绝）。
     - `hasTrivialCopyOrMoveCtor(clsDecl, isMove, visited)`：区分拷贝构造（首参为 `const C&`/`C&`/`const volatile C&`/`volatile C&`，或隐式）与移动构造（`C&&`/`const C&&`），排除 ctor 模板；类多态（含虚函数成员或虚基类）时非平凡；无显式非平凡候选时递归检查基类与成员的对应拷贝/移动构造平凡（引用成员对拷贝构造平凡）。`= delete` 的拷贝/移动 ctor 在 `trivially_copyable` 属性判定中不视为 complex，但在 `__is_trivially_constructible` 的构造匹配中不可选中。
     - `hasTrivialCopyOrMoveAssign(clsDecl, isMove, visited)`：类似递归检查基类与成员（含数组元素）赋值平凡性；同样区分“属性平凡”与“表达式可调用且选中算子非 deleted”。
   - `isTriviallyCopyableType(TypeInfo)`：检查引用（最外层为引用 derivation → false）、`void`/cv void/函数类型 → false；剥所有数组维度后：算术/指针（含函数指针、成员指针）/枚举/`nullptr_t`/`__int128` 等标量 → true；类类型 → 无虚析构/析构平凡 + 拷贝/移动构造属性平凡 + 拷贝/移动赋值属性平凡（对无法找到声明的未知类类型返回确定的保守 false，而非 `{}`）。
   - `isTriviallyConstructibleType(TypeInfo target, const QVector<TypeInfo> &args)`：
     - 抽象类、`void`（含 cv void）、无界数组、0 参引用类型直接 false；析构须存在（非 deleted）且平凡（可调用）。
     - 0 参：标量 → true；有界数组 → 元素类型 0 参递归为 true；类类型 → 存在非删除的平凡默认构造（无用户声明 ctor 时隐式默认 ctor 须成员/基类默认构造均平凡且无引用成员等导致删除/不平凡的条件；显式 `= default` 构造须成员/基类默认构造平凡；用户自定义 ctor → false）。
     - 1 参：引用 target → 引用绑定可行（源可绑定到 target，且不经用户定义转换算子）→ true；标量 target → 源为标量且可转换（`compatibleArgument`）且无类转换算子调用 → true；类 target → 按构造函数候选匹配（可复用参数匹配工具，跳过模板 ctor 与非 default/copy/move 的构造，选中构造须平凡且非 deleted）→ true。
     - >1 参：C++20 前 false；C++20 聚合括号初始化可留待后续或仅对纯标量聚合补测，首版可返回 false 并在文档注明限制（若对拍不含 C++20 多参聚合用例不影响一致性验收）。
   - `isTriviallyAssignableType(TypeInfo to, TypeInfo from)`：
     - `to` 为数组、函数、`void`、最外层非引用的标量 → false（标量右值不可赋值）；`to` 去掉左值引用后顶层为 `const` → false。
     - `to` 底层为标量（左值引用标量 `U&`）：`from` 可隐式转换到 `U`（标量/指针兼容，用 `compatibleArgument` 或等价标量转换判定）且 `from` 不经过非平凡类转换算子 → true。
     - `to` 底层为类类型：按 `operator=` 候选匹配（排除非赋值算子；按 copy/move assignment 匹配参数），选中算子须非 deleted、非模板且平凡（拷贝/移动赋值参数规则：copy assign 对应 `const C&`/`C&`，move assign 对应 `C&&`），且基类/成员赋值平凡；类右值 target（无引用 derivation）允许匹配非 ref-qualified `operator=`。若匹配依赖非平凡转换函数则 false。
3. 接入 `evaluateConstantValue`：在通用循环之前用这 3 个专用入口替换 `__is_trivially_copyable(`、`__is_trivially_constructible(`、`__is_trivially_assignable(` 的旧分支（它们仍列在 `constantBuiltins` 里供 Clang/GCC 识别，但早分支命中后直接返回确定值，不落入旧循环）。旧通用循环只保留 `__is_trivially_destructible(`（若用户同意一并修，则改用 `hasTrivialDestructor` 并加可调用性/虚析构规则后同样直接返回确定值，`__is_trivially_destructible` 语义为类型属性：未声明析构的聚合类应为 `true`——GCC 对聚合类 `__is_trivially_destructible` 为 1，需补 GCC 实测确认）。
4. 标准 trait `is_trivially_*`：在 `evaluateTraitValue`（`trivialTraits` 映射所在函数）改为按 `traitName` 直接调用上述内部求值函数并传解析后的 `trait.type.templateArguments` 类型实参（避免 `%1` 格式串拼接再 tokenize），并修正 `is_trivially_assignable` 两参传递；在 `constantTraitsForCompiler` 的 GCC 集合补上这 9 个标准 trait 名（与 Clang 集合对齐）。
5. 测试：在 `test_cpptyperesolver.cpp` 增加基于第 3 节 GCC 实测表的单元测试（测试先行，先确认旧代码失败），并补 `parseDeclSpecifierSeq`/statement builder 的纯虚标志测试；跑 Release `test-cppparser` 全量确认对现有 Clang trait 路径无回退。

### 小步 B：GCC 对拍门禁与 `__has_builtin` 放行决策

1. 用本机 `mingw64-15.3/bin/g++.exe -std=c++17` 生成对拍程序，批量打印以下类型矩阵在三个内建（及可选 `__is_trivially_destructible`）下的 GCC 真值，并与本方 `evaluateConstantValue` 结果逐项比对：
   - 标量（含 cv、扩展整型、`__int128`）、指针/成员指针、枚举/`enum class`/`nullptr_t`、引用（`T&`/`const T&`/`T&&`）、函数类型、有界/无界/多维数组。
   - 空类、聚合、含默认/非平凡/`= default`/`= delete` 特殊成员的类、含引用或 `const` 数据成员的类、含数组成员的类、多态/虚析构/纯虚抽象类、单/多继承与虚继承类、有用户自定义 `operator=` 或转换算子的类。
   - 真实 libstdc++ 类型：`std::string`、`std::vector<int>`、`std::pair<int,int>`、`std::pair<int, std::string>`、`std::tuple<int, double>`、`std::optional<int>` 等。
2. 放行标准：拟放行的内建在对拍矩阵上**全部与 GCC 一致**且本方结果无空串 `{}` 后，才把对应名字加入 `conditionevaluator.cpp` 的 `gccSupported` 和 `cpptyperesolver.cpp` `constantBuiltinsForCompiler` 的 GCC 列表，并同步更新 `NEWS.md` 与 `docs/design/parser/cpptype-evaluation-design.md`、`docs/design/parser/cpppreprocessor-design.md`（实施完成后把本 proposal 加日期移入 `docs/design/parser/history/`）。
3. 若复杂模板类（带 `requires` 约束的特殊成员等）对拍不一致，则对应内建的 `__has_builtin` 保持 0（标准 trait 求值仍受益，避免 libstdc++ 切进内建分支拿到错误/空值）。

## 6. 验收要求

- 每个小步按仓库提交门禁执行：Release 与 Debug 分别构建 `all-test-targets` 与 `RedPandaIDE`，并各跑 `ctest --output-on-failure` 全过（7/7）。
- 记录 `<bits/stdc++.h>` Parse 基线（Statement 数与 completeParse 中位数）；若小步 B 放行 `__has_builtin`，观察 libstdc++ triviality fallback 模板 Statement 数减少情况，并做 16 对背靠背 A/B 确认性能无回退。
- 所有调试/对拍用临时文件放 `R:/Temp/agent-work/`，完成后清理；有效边界场景固化为正式 Qt Test 断言。

## 7. 后续对 `_Enable_copy_move` 求值链的深入摸底（2026-12-27，未改生产代码）

为评估是否补齐 `_Enable_copy_move` 基类常量实参求值而做了逐层探针（探针后已全部回退并复测 `test-cppparser` 全量通过），实测确认：

- `is_copy_constructible_v<int>`、`is_move_constructible_v<int>` 这类非 pack 变量模板求值本身已可用（返回 `'true'`）。
- 变量模板包展开卡在 `evaluateConstantValue` 变量求值段（约 6096 行）的预解析循环：对每个 `Type` 实参直接 `resolveType` 并在 `qualifiedName` 为空时提前 `return QString()`，导致初值 `__and_<_Bn...>::value` 中的 `_Bn` pack 还没进入 `resolveSegments` 的 pack 展开就中止；且参数包展开在 `TemplateArgument` 中只体现为 `qualifiedName == "_Bn"`（`...` 只存在 `DeclaratorInfo::parameterPack`，`fromType` 未保留），需与 `resolveSegments` 一致按 `findParameterPack` 判断；改 `templateArguments` 后还必须同步 `qualifiedNameText`（`resolveTypeInstance` 优先按 `qualifiedNameText` 重建模板段）。
- `__and_` 的 `value` 成员（继承自 `integral_constant`/`__bool_constant`）是 `static constexpr`，其 `Const` 在 `declSpecifierProperties.Constexpr` 而 `typeInfo.qualifiers` 不含 `Const`，`staticConstMember` 只查 `typeInfo.qualifiers` 会漏判。
- **决定性断点（为什么没提交上述局部修补）**：补上 pack 预展开与 `Constexpr` 判断后，`__and_<_Bn...>` 会走到基类 `decltype(__detail::__and_fn<_Bn...>(0))`（libstdc++ `type_traits` 中 `struct __and_ : decltype(__detail::__and_fn<_Bn...>(0))`）。实测 `substituteTypePattern` 对该 `decltype(...)` 基类字符串原样保留 `_Bn...`（不替换 `decltype` 表达式内部的参数包），随后 `resolveType` 在未归约实参下匹配 `__and_fn` 重载选到了 `integral_constant<bool,true>`，导致 `__and_v<std::true_type, std::false_type>` 从原先安全的空值（Unknown）变成**错误返回 `'true'`**。因此没有把只修一半的改动提交。
- 结论：要让 GCC `__has_builtin` 放行这 3 个 triviality 内建，前置依赖是通用 **`decltype` 表达式内的参数包展开与重载求值**（`substituteTypePattern`/`decltype` 基类代入 `_Bn...` → 具体实参列表 + `__and_fn` 重载正确选择），属于更大的通用模板元编程求值能力扩展。在此完成前维持 `__has_builtin` 为 0、`trivialityIncomplete` 不完整回退的保守策略。
