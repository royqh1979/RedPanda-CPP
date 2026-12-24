# Parser 增量性能优化结果

状态：局部优化已完成。设计与各阶段验收约束见 `../../design/parser/proposals/parser-incremental-performance-plan.md`；统一 Token 流仍是后续独立方向。

## 1. 测量环境

- Windows，Qt 5.15.19 Static Release，GCC 15.3/libstdc++，C++17。
- 输入为 `TestCppParserStandardLibrary::test_standard_library_parse_baseline`。
- 直接运行 `test-cppparser`，设置 `LC_ALL=C`，正式基线不启用详细 profile。
- 日志保存在 R: 内存盘；不同负载和不同构建中的单次耗时只作结构参考，正式优化收益使用预热后的交替 A/B。

## 2. GCC 实现对照与计时口径复核

同机当前实现五次完整 Parse 为 949、970、961、973、1338 ms，Statement 均为 61321。GCC 15.3 的 `-fsyntax-only` 和完整静态链接没有复现“静态链接始终只需 0.641 秒”的固定差距，因此不把不同命令或计时口径的直接差值作为优化收益。

GCC 15.3 源码确认的主要结构差异：

- libcpp 在 UTF-8 字节缓冲区上扫描，标识符在词法阶段驻留为 `cpp_hashnode`，宏状态直接保存在节点/Token 标志中。
- include、宏展开和 Token 输出由统一的 `cpp_get_token` 流水线连接；C++ parser 再缓存紧凑的 `cp_token`。
- 两边声明解析均为递归下降并使用 tentative parsing，不存在“GCC 不回溯、本方完全试探”的本质差异。
- 本方的文件读取、UTF-8 解码和按行拆分合计约 39 ms / 333 个文件；ByteArray→QString 不是主要成本。
- 本方仍存在 expanded QStringList、join、再次分词、auto 初始化器重新分词和文本化宏状态等累计成本。

GCC 的 `TV_CPP` 在 `c_lex_with_flags()` 调用 `get_token()` 前开始计时，在 Token 类型、数字和部分字面量转换后结束；因此 GCC 的 preprocessing 分项已经包含 libcpp 的按需词法扫描，不能理解为“排除 Tokenize 后的纯宏展开”。但它不包含本方另一个完整的 CppTokenizer 阶段，二者边界仍需注明。

### 预处理输出对照

使用相同 GCC 15.3/C++17 标准库输入，GCC 执行 `-E -P`；本方 dump 使用相同主文件。临时 dump 代码未保留在交付实现中。

- GCC 原文：93600 行、3468128 字节；本方原文：349077 行、4781370 字节。本方保留 FileBoundary、宏定义和空行，原文行数不能直接代表语义工作量。
- 用同一个 CppTokenizer 读取两份输出，过滤 FileBoundary 和 Preprocessor 指令后：本方 640608 Token，GCC 638819 Token，净差 1789（约 0.28%）。
- Histogram diff 有 380 个 hunk，不是纯空白差异。269 个 hunk 来自本方保留 `__FILE__`/`__LINE__`，GCC 展开为实际文件名和行号。
- 另一组核心差异来自 `__has_builtin`。本方 `gccSupported` 仅列出 `__is_aggregate`、`__has_unique_object_representations`、`__builtin_launder`，GCC 15.3 实际接受更多内建。首个差异是本方将 `std::__is_constant_evaluated()` 选为 `false` 分支，GCC 使用 `__builtin_is_constant_evaluated()`；随后 array/pointer/reference/cv、add/remove reference/pointer/cv、decay、tuple pack element、memcmp 等也选择不同分支。
- 这些分支差异解释了大部分净 Token 差：本方保留更多模板 fallback 声明，GCC 使用编译器内建。还有字符串化空白等少量差异。Statement 数量相同不代表预处理 Token 流完全相同。

因此 GCC 与本方并非完全相同的语义任务；修正内建支持是独立正确性工作，不混入性能优化。净 Token 差只有约 0.28%，不足以解释 Preprocess 约两倍差距。Preprocess 的成本差异主要来自原始字节缓冲与标识符驻留、无中间 QStringList 的按需流水线、条件表达式不构造多轮 QVector，以及本方额外的 Replay/include 关系记录。原始对照、Token 序列、Token diff 和说明已持久保存在 `E:/workspaces/source/preprocess-semantic-diff-gcc15.3/`，避免 R: 重启清理。

## 3. 阶段一：Declaration 分项纳秒累计

`parseDeclarations` 和 `buildStatements` 已改为累计 `nsecsElapsed()`，输出前统一换算毫秒；总阶段计时不变。

首次 Release 验收：

| Preprocess | Tokenize | 成功声明解析 | Statement 构建 | Declaration 合计 | 完整 Parse | Statement |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 277 | 101 | 390.470 | 146.352 | 554 | 933 | 61321 |

单位除 Statement 外均为 ms。分项之和与 Declaration 合计合理对应，旧“时间缺口”不再出现。本阶段只修正测量，不宣称性能收益。

原始日志：`R:/parser-incremental-stage1-release.log`。

## 4. 阶段二：auto 初始化器 Token 范围复用

声明解析保存普通初始化器、结构化绑定和 range-for 的 end-exclusive TokenRange；Builder 持有同一 Tokenizer 的只读引用，Evaluator 的递归入口显式传递表达式终点。已删除 auto 求值专用 `initializerEvaluationText`、lambda 文本占位、split、重新 Tokenize 和 relocate。原始 initializerText 继续用于常量值和展示。

新增测试先在旧实现上通过，覆盖嵌套 `>>`、多 declarator 和 lambda auto 推导；既有 range-for、局部 using、lambda 位置、模板和运算符测试保持不变。StatementBuilder 38 项、ExpressionEvaluator 19 项、DeclarationParser 42 项、TypeResolver 52 项专项均通过。

一次详细 profile 中，C++ Token 创建由 677945 降为 675379，减少 2566 个重复 Token。六轮交替详细测量的 autoType：

- 基线：41.2508、40.7673、40.3660、44.1402、43.2912、44.2731 ms，中位数 **42.2710 ms**；
- 候选：40.1777、40.1507、40.6486、43.3377、41.2249、41.0680 ms，中位数 **40.8583 ms**。

目标阶段中位数减少约 **1.41 ms**。九轮无插桩 A/B 受到两轮系统干扰，完整 Parse 中位数为 **969 → 966 ms**，只支持“端到端基本持平”，不宣称稳定总收益。Statement 均为 61321。该改造同时删除重复求值路径，收益限制已保留。

原始日志：`R:/parser-auto-baseline-ab2.log`、`R:/parser-auto-candidate-ab2.log` 及 autoType 交替测量输出。

## 5. 阶段三：构造函数识别语境门控

`parseDeclSpecifierSeq()` 新增 `allowConstructor` 语境参数，只有 `parseSimpleDeclaration()` 传入 true；参数、alias RHS、类型名等默认 false。允许时仍要求尚未取得类型且非 typedef，保留 constexpr、explicit、inline 构造函数行为。

DeclarationParser 42 项和 StatementBuilder 38 项专项通过。相同详细 profile 结构下：

- 识别调用由 **128471 → 38666 次**；
- self-time 由约 **14.8 → 4.8 ms**；
- Statement 均为 61321。

当前二进制同时包含 auto 范围复用，因此上述调用次数和 self-time 用于验证本阶段直接效果，不把累计端到端差异全部归因于门控。

原始日志：`R:/parser-constructor-gating-detailed.log`。

## 6. 阶段四：首个宏复用已解析 Define

临时插桩测得 `isPainted` 约 0.54 ms、对象宏 replacement 约 2.8 ms，不值得为当前场景改结构；宏查找约 12.75 ms / 369515 次。惰性扫描已经取得首个宏的 Define，原 `processToken()` 又查找一次，因此最终只传递该非空 Define，其余 Token 和条件表达式路径不变。临时插桩已从交付实现移除。

`test_lazy_token_materialization` 增加首个宏查找次数断言，在旧实现上实测为 2 次并失败，修正后为 1 次。PpExpander 29 项、CppPreprocessor 70 项、CppPreprocessorInclude 79 项专项通过。真实标准库重复查找减少 **9482 次**；详细插桩的查找时间仅约 12.75 → 12.55 ms，不夸大收益。

九轮无插桩交替 A/B：

| 指标 | 基线中位数 | 候选中位数 |
| --- | ---: | ---: |
| Preprocess | 272 | 269 |
| 完整 Parse | 914 | 918 |

单位为 ms，Statement 均为 61321。两边各有一个数量级异常样本且发生在同一轮系统干扰中，未通过删样本制造收益；预处理分项略有改善，完整 Parse 基本持平。保留该修改的依据是消除已证明的重复查找和清晰的回归测试，而不是总耗时提升。

原始日志：`R:/parser-macro-before-detailed.log`、`R:/parser-macro-after-detailed.log`、`R:/parser-macro-baseline-ab.log`、`R:/parser-macro-candidate-ab.log`。

## 7. 最终回归

计时修正后的 Release 全量 CTest 为 **7/7**。最终交付实现 Release、Debug 全量 CTest 也均为 **7/7**。

Release 曾在一次全量运行中出现 `test_editor_color_scheme_demo_parser_is_self_contained` 单次失败；该用例单独运行和整个 TestWidgets 在相同 offscreen 环境下重跑均通过，最终全量重跑通过。Debug 初次 CTest 因 Qt DLL 搜索路径全部以 `0xc0000135` 退出，在独立 shell 显式设置 Debug Qt/MinGW PATH 后 7/7；这些均不是最终测试失败。
