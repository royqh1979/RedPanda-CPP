# GCC / Clang 编译器扩展审计

## 1. 范围与方法

本轮使用 MinGW GCC 15.3 和 Clang 23.1.5 + libc++，预处理 `<bits/stdc++.h>` 与 `<windows.h>`，再从 CppTokenizer 的实际 token 流提取 `__` 前缀 Identifier。

`TestCppParserStandardLibrary::test_standard_library_extension_token_audit` 在现有 `REDPANDA_PARSER_STDLIB_TEST` 开关下提供可重复工具。设置 `REDPANDA_PARSER_EXTENSION_AUDIT` 为输出文件路径后，测试写入 `name/count/sample` TSV；未设置时跳过，不参与普通回归。

```sh
REDPANDA_PARSER_EXTENSION_AUDIT=audit.tsv \
  ./test-cppparser --suite=TestCppParserStandardLibrary \
  test_standard_library_extension_token_audit
```

直接运行时仍需 `LC_ALL=C`；编译器根目录使用构建时的 `REDPANDA_PARSER_STDLIB_MINGW_ROOT`。GCC 与 Clang 必须分别配置构建目录、分别运行和保存结果，不能共用 token 清单或 profile 数据。

本轮分别得到 6637（GCC）和 5942（Clang）个不同 `__` 标识符。其中绝大多数是库内部名称、intrinsic 或 builtin，不是声明属性。token 筛选只负责发现候选，是否支持必须通过最小声明/求值测试确认。

## 2. 当前已验证的形式与边界

Preprocessor 根据 hard define `__clang__` 判定 Clang，否则保持 GCC。CppParser 以同一份 `CppEvaluationOptions` 构造 CppSyntaxParser/CppDeclarationParser，并通过既有 Builder 路径传给 Resolver；模板实参的临时解析器和函数体子解析器也继承该配置。声明说明符、类型限定符和指针修饰符分别使用静态标准、GCC、Clang `QSet<QString>`：先查标准集合，再按当前编译器查对应集合，不使用统一跳过或重复字符串链。

集合归属经过两套真实编译器的最小编译验证。下表未特别标注的 GNU 形式为两者共有；`__vectorcall` 仅 Clang 接受，`__forceinline`、`__ptr64`、`__unaligned` 属于 Clang 的 MS extensions 能力。当前配置只区分 GCC/Clang，不另建 MS extensions 开关或 MSVC 语义模型。

| 形式 | 当前证据与边界 |
| --- | --- |
| `__attribute__` / `__attribute` | Tokenizer 消费配对属性，不建立属性语义模型 |
| `__extension__` | Tokenizer 消费该标记 |
| `__restrict` / `__restrict__` | 指针和成员指针声明器可正确消费，函数身份及参数保留；不建立 restrict 语义模型 |
| `__asm__` | `int function() __asm__("label");` 保持函数身份和返回类型，不生成额外 `__asm__` Statement；不代表所有 asm 语句均已支持 |
| `__declspec` | `__declspec(noinline) int function();` 的代表性声明通过；不代表所有 declspec 属性均已支持 |
| `__inline` / `__inline__` | GCC/Clang 共享；映射到现有 Inline 声明属性，不再混入返回类型 |
| `__forceinline` | Clang 扩展集合；映射到 Inline 属性，GCC 配置不得误判为 Inline |
| `__volatile__` | 映射到 Volatile 限定词，声明说明符和指针/成员指针 declarator 均可消费 |
| `__typeof` / `__typeof__` | 复用 `decltype(...)` 求值路径；TypeInfo 的规范名用于语义计算，`qualifiedNameText` 保留声明原文；标准 `decltype` 对照同步验证 |
| `__cdecl` / `__stdcall` / `__thiscall` / `__fastcall` | GCC/Clang 共享；代表性函数声明中正确消费，不混入返回类型；不建立调用约定语义模型 |
| `__vectorcall` | Clang 扩展集合；GCC 配置不得按已支持的调用约定消费 |
| `__ptr64` / `__unaligned` | Clang 扩展集合；在已覆盖的声明说明符和指针/成员指针位置正确消费，不建立额外语义模型 |
| `alignof` / `__alignof` / `__alignof__` | 表达式结果类型为 `std::size_t`；与 sizeof 一样，目前只求结果类型，不计算真实对齐数值 |
| `__int128` | 支持 signed/unsigned 及已测试的说明符顺序；作为 128 位整数参与整型提升和通常算术转换 |
| `__float128` | 作为浮点类型参与通常算术转换，类型等级高于 long double |
| `__complex__` / `_Complex` | 算术类型统一为 `double _Complex` 等规范名；复数与实数混合运算先对对应实数类型执行通常算术转换，不计算复数值或对象布局 |

上述声明、表达式和混合类型场景由 `test_gnu_declaration_extensions`、`test_gnu_alignof_expressions` 和 `test_gnu_builtin_type_expressions` 覆盖。每个声明场景分别在 GCC 和 Clang hard-define 配置下执行；Clang 专属场景还断言 GCC 不得得到清理后的目标类型或 Inline/Volatile 属性。测试同时保留标准语法对照，不接受扩展名混入类型、目标 Statement 丢失或无效求值。

## 3. 结论与后续边界

- 本轮发现的代表性声明和求值缺口已按现有语义模型修复，但这不等于支持 GCC/Clang 的全部编译器扩展。
- 仅根据 `__` 前缀不能判断是否需要支持；应区分声明说明符、类型限定符、调用约定、类型名、表达式 builtin、宏和普通标识符。
- 后续扩展应先明确语义，再加入最小声明/求值测试；不要统一跳过所有 `__` 标识符，也不要只从类型字符串中删除前缀。
- 未出现在当前 token 流中的扩展，以及同一扩展在其它声明位置或复杂表达式中的组合，仍需分别验证。
