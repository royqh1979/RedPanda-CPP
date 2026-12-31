# QSynEdit 行尾 SyntaxState 精简（S1–S4）结果

本文记录 `qsynedit-state-slim` 分支 S1–S4 行尾状态精简的实测结果，以及同主题下两个被否方案的实测依据。所有尺寸均用 R: 上的临时 `sizeof` 探针测量，**未在源码或测试中新增任何 `sizeof` 静态断言/测试断言**（保留的唯一尺寸断言是阶段一固定宽度 `LineToken == 16`）。

## 1. 改动范围（commit `d7844626`）

- `IndentInfo`：去掉 `QString keyword`，改为 1 字节枚举 `IndentKeyword`（None + 7 个固定语句关键字 `if/for/try/catch/else/while/do`），`lineSeq` 保持 `size_t` 原精度；`operator==` 改为纯整数比较。
- `SyntaxState` / `CppSyntaxState`：公开字段名与类型不变，只重排声明顺序使指针类成员相邻、`bool` 紧邻尾部，消除对齐填充。
- `equals`：拆出 `SyntaxState::equalsFields`（比较字段集与原实现完全一致，仅按“标量在前、向量在后”短路排序），`CppSyntaxState` 等复用。
- `reparseLines`：新增零堆分配的 `Syntaxer::currentStateEquals`（内置全部 syntaxer 覆写为直接比 `mRange` 或栈上临时 state 字段），先判收敛，确认未收敛才调 `getState()` 分配快照。

## 2. 结构尺寸实测（64 位 MinGW GCC 8.1、Qt 5.15.18）

| 类型 | 修改前 | 修改后 | 变化 |
|---|---:|---:|---:|
| `IndentInfo` | 24 B | 16 B | -33% |
| `SyntaxState` | 88 B | 72 B | -18% |
| `CppSyntaxState` | 136 B | 112 B | -17.6%（每行省 24B） |

## 3. 同场景交替 A/B 性能

环境同 `qsynedit-token-cache-baseline.md`（Windows、MinGW GCC 8.1.0、Qt 5.15.18 static Release Ninja、R: 盘直接运行、桌面非 offscreen 用于 profile）。

### 3.1 普通代码点查询与绘制（`test_code_paint_profile`/`test_code_query_profile`）

- 点查询（2 轮交替）：`plain` 基线 `0.381` → 候选 `0.327 µs`（-14%）；带 state 基线 `0.741` → 候选 `0.457 µs`。注意纯查询路径本身不改 `getSyntaxState`，此项变化可能包含代码布局/i-cache 对齐收益，不作为核心承诺；绘制 8 组在 ±5% 内波动（无稳定退化）。

### 3.2 编辑保护矩阵（`test_edit_matrix`，`REPEAT=3`，基线与候选交替各 2 轮，全部 `60 passed, 0 failed`）

对基线 ≥0.2 ms 的 50 个分组（两轮各自中位数再取中位数比较）：**总体比值中位数 0.907**（约快 9%）；分组类别中位比值：`move` **0.837**、`replace` **0.849**、`modify` **0.926**、`insert` **0.916**（最差 1.011）。重解析行数多的大组提升最明显（如 `move_1_fold_middle` 64.2→49.4 ms、`move_1000_plain_middle` 1314.7→1033.8 ms），与 S4 跳过高频收敛行 `getState()` 分配和 S3 整数比较一致。

少数首轮偏高的亚毫秒组（如 `modify_100_plain_middle`）经单独数据行筛选、`REPEAT=5`、4 轮交替预热复测，候选反而均更快（比值分别 `0.908 / 0.89 / 0.921`），确认首轮偏高为冷页/调度噪声。

### 3.3 全量回归

先 Release 后 Debug（`QSYNEDIT_BUILD_PROFILE_TESTS=OFF`）：两者 `all-test-targets --parallel 8` 均构建成功，`ctest --output-on-failure` 各 **7/7 通过，0 失败**。

## 4. 同主题被否方案与原型实测留档

以下两个方向做过隔离原型测量后决定不采用（原型均写在 R: 临时 worktree，已删除，未入正式代码）：

1. **跨行“词法上下文不变即复用本行 `LineToken`”及后缀 diff（阶段二早期实验）**：`reparseLines` 更新 `mSyntaxState` 本就扫描文本，跨行复用只省下一帧可见行重切（普通一屏约 1 ms），还给每次缓存命中增加判据开销；后缀 diff 明确不做。另外非 preparer 绘制免 `mid` 实测收益在 ±1% 噪声级、`getTokenInfoAt` 拆锁组装反而更慢，均未采用。
2. **每行缓存 indent push/pop 操作日志并重放栈（临时 op-log 原型）**：实测 10,000 行 `miniaudio.h`，原 `setLine+nextToEol+getState`（产出完整 state）中位 12.51 ms；仅重放 indent 栈操作（只产出 3 个缩进相关字段）已需 7.22–7.31 ms，占全扫约 58%，剩余可用于其他字段的余量很小。补齐所有直接写 `lastUnindent` 的钩子（如 `procSemiColon` else 分支）虽属原型可修问题，但不改变“栈 COW 分离与 `ifParents` 列表分配占重放大头”的成本结构。
3. **把 `popStatementIndents` 局部 `ifParents` 改栈缓冲 `QVarLengthArray` 以省临时分配**：10,000 行全扫基线中位 8.640 ms、候选 9.028 ms（反而慢约 4.5%）；针对性 `modify_1_fold`/`insert_1_fold` 编辑用例基线 54.5–54.7 ms、候选 55.0–55.2 ms（无收益）。原因是原代码局部 `QList` 通过 COW 直接赋给 `mRange.ancestorsForIf`（赋值零拷贝），改用栈缓冲后反而要为结果 `QList` 额外分配并拷贝一次。

综合结论：行尾状态的性价比优化到 S1–S4 为止（表示紧凑、整数比较、收敛零分配）；进一步的单次按键长尾部（数 47k 行）同步重扫若想消除，只能走“编辑后同步小范围 + 后台/按需分段补算 `mSyntaxState`”的调度架构路线，不能靠放宽收敛比较（实测未收敛尾部 0% 由 `state` 枚举差异引起、71% 为 `indents` 真实变化，放宽必然漏更新行尾状态）。
