# windows.h 失效与 FileBoundary 归属修正结果

## 根因与实现

FileBoundary 不仅表示进入文件，也表示子 include 结束后返回包含者。旧实现只在 openInclude 记录 boundaryAncestor，closeInclude 生成返回标记时未追加归属。Parser 按每个文件的 FileBoundary 序号读取 ancestor，返回标记因此可能越界并得到空字符串。

windows.h 场景中，guiddef.h 实际进入 7 次，ancestor 均为 windows.h；预处理器输出另有 2 个返回 guiddef.h 的标记。旧实现消费 9 个 FileBoundary 时只有 7 个 ancestor，最后两个被错误记为空祖先。

修复是在 closeInclude 生成返回标记的同一位置追加包含者的 boundaryAncestor。没有删除返回标记，也没有通过 FileInfo 重登记或 Statement 特判掩盖问题。

## 正确性

- 新增 `test_include_return_preserves_boundary_ancestor`：旧实现中子 include 后的声明 ancestor 为空，新实现与进入时一致。
- 新增 `test_standard_library_windows_invalidation_rebuild`：直接失效 windows.h 并重扫，Statement 数量和主文件变量保持稳定。
- Release 全量 CTest：7/7 通过。
- Debug 全量 CTest：7/7 通过。
- 标准库公开接口、Eval、Refactor 和 replay 测试均通过。

## windows.h 失效 A/B

环境：Windows，Qt 5.15.18 static Release，GCC 15.3 + libstdc++/MinGW 头文件，C++17。基线为 `3654ac1f`；候选包含 Statement 作用域树改造及 FileBoundary 归属修正。输入 TU 只显式包含 `<windows.h>` 并声明一个 `HWND` 变量。

两边预热后交替运行 5 轮，直接运行 Release，设置 `LC_ALL=C`，关闭详细 profile。单位均为 ms。

| 轮次 | 基线首扫 | 候选首扫 | 基线失效 | 候选失效 | 基线重扫 | 候选重扫 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 1684 | 913 | 716 | 280 | 987 | 851 |
| 2 | 922 | 802 | 591 | 229 | 944 | 808 |
| 3 | 950 | 786 | 612 | 246 | 947 | 899 |
| 4 | 911 | 787 | 588 | 258 | 945 | 794 |
| 5 | 916 | 785 | 632 | 248 | 945 | 805 |
| **中位数** | **922** | **802** | **612** | **248** | **945** | **808** |

失效中位数减少 **364 ms（59.5%）**，重扫中位数减少 **137 ms（14.5%）**。首扫第一轮都有额外波动，不作为本次失效优化的主要结论。

正确性差异比耗时更重要：

- 基线每轮首扫为 112476，重扫后均变为 **136453**，多 23977 个 Statement，5 次测试全部失败。
- 候选每轮首扫及重扫均为 **112475**，5 次全部通过，并能继续定位主文件变量。
- 两者首扫相差 1 个 Statement，是修正空 ancestor 导致的错误声明建模，不应通过保留重复节点来对齐旧数量。

## bits/stdc++.h Parse 验收

同样交替运行 9 轮，单位均为 ms。`Parse declarations`/`Build statements` 使用旧整数毫秒累计口径，只作历史记录，不用于精确归因；完整 Parse、Statement 和失效耗时不受此问题影响（见 `declaration-stage-analysis-2026-12-24.md`）：

| 版本 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整 Parse | Statement |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 基线 | 311 | 110 | 297 | 70 | 572 | 995 | 61356 |
| 候选 | 308 | 104 | 297 | 67 | 557 | 971 | 61321 |

完整 Parse 中位数减少 24 ms，但本次还包含前一项 Statement 作用域树改造，不能把全部差值归于这一行归属修正。Statement 减少 35 个是移除错位 ancestor 产生的重复节点；标准库公开接口完整性和全量测试均通过，不能为了匹配旧快照恢复这些节点。

## 复现

```sh
./test-cppparser.exe --suite=TestCppParserInvalidation \
  test_include_return_preserves_boundary_ancestor
./test-cppparser.exe --suite=TestCppParserStandardLibrary \
  test_standard_library_windows_invalidation_rebuild
./test-cppparser.exe --suite=TestCppParserStandardLibrary \
  test_standard_library_parse_baseline
```

windows.h 测试输出 `windowsInitialParseMs`、`invalidateWindowsMs`、`reparseAfterWindowsInvalidationMs` 和 Statement 数量。所有正式测量直接运行 Release，设置 `LC_ALL=C`，不在 gdb 下计时。

实施记录见 `../../design/parser/history/include-return-boundary-ancestor-2026-12-23.md`。
