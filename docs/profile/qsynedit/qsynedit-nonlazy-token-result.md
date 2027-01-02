# 非 lazy 8B `LineToken` 单路径化实测结果（2027-01-01）

测试平台：Windows MinGW64 GCC 8.1 Release（`-O3`），Qt 5.15 静态；输入 `libs/qsynedit/test/resources/miniaudio.h`（4,203,409 字节，95,845 行，973,312 个非空 token，`LineToken` 均 8 字节）。

## 1. 官方基准 A/B（5 轮交替中位数）

对比 BASE = lazy 8B（`6377888a`）与 CAND = 非 lazy 初版单路径统一（未加收集快路径）及 CAND2 = 加 `currentCacheTokenMeta` 快路径与条件 `reserve` 后的最终版：

| 指标（绝对值单位） | lazy 8B BASE | 非 lazy 初版 CAND | 非 lazy 优化后 CAND2（同轮基线） | 最终版绝对增量 |
|---|---|---|---|---|
| `reparseAll` miniaudio（ms） | 82.6 / 85.8 | 115.8（+33.2 ms） | 85.83（基线）→ **101.08 ms** | **+15.24 ms** |
| 单行 `putLine` 普通文本（ms） | 0.40 | 0.43 | 0.400 → **0.416 ms** | +0.015 ms |
| 单行 `putLine` `if {` 20k（ms） | 3.80 | 4.28 | 3.75 → **4.02 ms** | +0.27 ms |
| 单行 `putLine` 头部 `{` 95k 级联（ms） | 13.53 | 14.62 | 13.20 → **14.37 ms** | +1.16 ms（基线本身已 13.2 ms） |
| 800 行普通代码粘贴总耗时（ms） | 2.14 | 2.52 | 2.10 → **2.38 ms** | +0.28 ms |
| 800 行 `if/else` 粘贴总耗时（ms） | 1.96 | 2.22 | 1.92 → **2.08 ms** | +0.17 ms |
| 800 行 `#if` 粘贴总耗时（ms） | 2.30 | 2.46 | 2.26 → **2.37 ms** | +0.11 ms |
| auto-indent 加权 `pair_us`（µs） | miniaudio 1.80–1.85 | 1.79–1.82 | miniaudio 1.80/1.85 → **1.75/1.82** | 快约 0.03–0.05 µs；cpp 1.05→1.01 µs |

注：`PUT_BENCH` 探针 `med_us` 已核实是“单次 `putLine` 平均 µs”（总时长除以 24 次调用），`PASTE_SCALE` 是整次 `setSelText` 总耗时。所有编辑/粘贴绝对差在 0.015–0.28 ms（极端全文件头部 `{` 级联 +1.16 ms），远低于一帧预算；`reparseAll` 101 ms 处于用户给定的 ~100 ms 打开 4–5 MB 文件预算内。

## 2. `Document` 总内存实测与分解

### 2.1 进程私有内存总量（纯 `PDocument`，不含视图）

用独立新进程测 Windows `PagefileUsage` 增量（5 次中位数，空 `QApplication` 基线约 16.2 MiB 已扣除）：

- lazy 8B：`setContents` 后 ~92.3 MiB；`reparseAll` 后（token 未物化）**~100.7 MiB**；再全量 `getLineTokenSnapshot` 预热后 **~118.8 MiB**（全量物化净增 **~18.1 MiB**，其中 `QVector` 容量 10.9 MiB，其余 ~7.2 MiB 为每行 `make_shared<LineTokenList>` 控制块、`QArrayData` 头与 malloc 小块开销）。
- 非 lazy 8B 值 `QVector`：`reparseAll` 后 token 已全量常驻，`PagefileUsage` 增量随构建堆提交页保留在 **~113.8–121.1 MiB** 之间（`QVector` 容量合计约 11.2–11.4 MiB、有效 token 数据 7.43 MiB）。相对冷 token lazy 多 ~13–20 MiB（约 +13%–20%），比“lazy 全量预热后”还少每行包装对象/控制块开销。

### 2.2 各组成分项实测（95,845 行规模，独立分项测 `PrivateBytes` delta 与 `sizeof`）

结构体 `sizeof`：`DocumentLine` 56 B、`QString` 8 B、`QList<int>`/`QVector<int>` 8 B、`shared_ptr` 16 B、`SyntaxState` 80 B、`CppSyntaxer::CppSyntaxState` **128 B**、`BlockDelimiterEvent` 12 B、`LineToken` **8 B**。

| 分项 | 实测私有内存增量（MiB） | 占 ~114 MiB 总量大致比重 | 后续可压缩方向（本次未做） |
|---|---|---|---|
| 每行 `QList<int> mGlyphStartCharList` 字形起始表 | **~50.3**（同样数据用逐行 `QVector<int>` 实测 ~28.1，扁平单块 `QVector` 实测 ~16.0） | **最大头，~44%** | ① 改 `QVector<int>`（约省 ~22 MiB）；② 扁平连续数组+行偏移（约省 ~34 MiB）；③ ASCII 单行字形恒等映射不存逐字下标（可再省一大半） |
| 每行 `make_shared<CppSyntaxState>` 行尾语法状态 | **~18.3**（仅对象+控制块+`lastToken` 小串；真实 `blockEvents` 非空小向量再贡献若干 MiB） | ~16%–20% | `sizeof(CppSyntaxState)` 128 B 偏大，基类 `SyntaxState` 为 C++ 背着恒空 `indents`/`lastUnindent` 约 32 B；`lastToken` 每行独立小 `QString` 堆块；`make_shared` 控制块每行一份。可考虑 C++ 精简 state 字段 / 池化分配 |
| 每行 `QString mLineText` 文本（独立 UTF-16 堆块） | **~10.5**（其中字符 UTF-16 本体约 7.7–8 MiB） | ~9% | 连续文本缓冲 + 行偏移（触及按行 QString 模型，属大重构，远期） |
| `mLineSeqIndice`（`QMap<size_t, PDocumentLine>`） | **~10.0** | ~9% | 9.5 万个红黑树节点，每节点含 `shared_ptr` 16 B 与指针/颜色字段及 malloc 块头（约 104 B/节点）；若改扁平有序数组二分或开放寻址哈希可省一半以上 |
| `make_shared<DocumentLine>` 行对象（空内容仅对象+控制块）+ `mLines` `QVector<shared_ptr>` | **~7.5**（`mLines` 另约 ~1.5 MiB） | ~8% | 值对象数组可省控制块，但行地址稳定性/增删平移约束大 |
| 非 lazy `mTokens` token 数组增量（相对不物化） | **约 +13–20**（8B 有效数据 7.43 MiB） | ~12% | 本次已通过 8B 压缩把原来 16B 版 ~37 MB 常驻压下来；收紧 `reserve` 系数（`size/4` → 略小）可再少约 1–2 MiB 空槽容量 |

结论：token 缓存本身只占 `Document` 总内存约一成多一点，**后续给 `Document` 整体瘦身性价比最高的是字形表 `QList<int>`（8B 槽位 + 逐行堆分配，约 50 MiB）与行尾 `CppSyntaxState` 分配/`lastToken` 小串（约 20 MiB）**。
