# CppParsingOptions 统一解析配置实施记录

> 完成日期：2026-12-23。现状规则已合并到 `cppparser-design.md`、`cpppreprocessor-design.md`、`cpptype-evaluation-design.md` 和编译器扩展审计文档；本文保留实施范围与验收约束。

## 目标与边界

用一份不可变的解析配置快照传递编译器家族、当前语言和语言标准，替代 CppParser、Preprocessor、DeclarationParser、StatementBuilder 与 Resolver 之间分散的字段和版本判断。

本方案只统一配置及迁移既有行为，不顺带实现 C/C++ typedef 的不同 Statement 规则。后续语言相关语法必须消费该配置，不再另建语言检测接口。

## 三个独立维度

- `ParserLanguage`：C、C++、SDCC 或 None，表示本次源码解析模式；同一个头文件可以按不同语言解析。
- `CppCompilerType`：GCC 或 Clang，用于各自扩展说明符、trait 和内建能力分派。
- 语言标准：`cVersion` 与 `cppVersion` 分别记录 C 和 C++ 模式，保留实际 hard-define 整数值，以便未来标准值仍能参与比较。

编译器家族不能推导当前语言。`supportsCppStandard(CppVersion::Cpp20)` 表示当前为 C++ 且标准值至少为 C++20，不表示 Parser 完整实现 C++20。

## 数据结构与查询

现有 `CppEvaluationOptions` 改名并扩展为 `CppParsingOptions`：

```cpp
struct CppParsingOptions {
    CppCompilerType compilerType = CppCompilerType::GCC;
    int cppVersion = CppVersion::Cpp17;
    ParserLanguage language = ParserLanguage::CPlusPlus;
    int cVersion = CVersion::Unknown;

    bool isC() const;
    bool isCPlusPlus() const;
    bool supportsCStandard(int minimum) const;
    bool supportsCppStandard(int minimum) const;
};
```

SDCC 按既有 C 方言处理。未知 C 标准单独表示，不猜作 C17。标准查询同时检查语言和版本，C 模式下即使 `cppVersion` 较大也不能开启 C++ 约束逻辑。

`ParserLanguage` 移到与配置相同的轻量类型头中；`parserutils.h` 继续通过既有包含关系使调用方可见，避免 `cpptypes.h` 反向包含 `parserutils.h`。

## 唯一存储与快照

Preprocessor 的 Configuration 保存唯一 `CppParsingOptions`：

- Editor 通过 `CppParser::setLanguage()` 设置语言；CppParser 转发给 Preprocessor，不再另存 `mLanguage`。
- hard define `__cplusplus` 更新 `cppVersion`，`__STDC_VERSION__` 更新 `cVersion`，`__clang__` 更新 `compilerType`。
- hard define 不覆盖 Editor 的语言选择；相互矛盾的配置不能静默改变头文件的解析语言。
- reset 清除 Registry、hard defines 和编译器探测结果，恢复 GCC、未知 C 标准和默认 C++17，但保留当前语言。
- Preprocessor 提供只读配置引用；CppParser 对外返回按值快照，锁内读取。Parser 内部在已持锁路径使用无锁私有入口。

DeclarationParser、SyntaxParser、StatementBuilder、Resolver、临时模板实参解析器及函数体子解析器都接收同一快照，不直接读取 hard defines。

## 查询迁移与接口清理

- `mOptions.cppVersion >= CppVersion::Cpp20` 迁移为 `mOptions.supportsCppStandard(CppVersion::Cpp20)`。
- trait 的 C++11 检查和 Preprocessor 的 C++23 指令检查使用同一查询语义。
- Editor 和测试通过 `CppParser::parsingOptions()` 读取编译器家族与标准，不再分别调用 `compilerType()`、`cppVersion()`。
- 删除已无调用方的 CppParser 独立版本/家族接口、Preprocessor `supportCPP23()` 和旧 `CppEvaluationOptions` 名称，不长期保留并行别名。
- `language()` 与 `setLanguage()` 保留为现有 Editor 配置接口，但其实现不再拥有第二份语言状态。

本轮不增加编译器版本号、feature-test 宏数据库或逐特性布尔开关；只有出现实际消费者才扩展。

## 验收

1. 默认配置保持 C++、GCC、C++17、未知 C 标准。
2. C/C++ 标准查询检查语言与数值边界；C 模式不通过任何 C++ 标准查询。
3. SDCC 保持 C 方言语义，None 不冒充 C++。
4. `__cplusplus`、`__STDC_VERSION__` 的整数后缀正确剥离，未来版本值原样保留。
5. `__clang__` 只改变编译器家族，不改变语言或标准。
6. reset 保留语言并恢复其余默认探测配置。
7. C++11 trait、C++20 约束和 C++23 预处理指令的既有测试全部保持。
8. Release、Debug 全量回归通过，并提供 GCC 15.3 `bits/stdc++.h` 完整 Parse profile、Statement 数量及旧基线对照。
