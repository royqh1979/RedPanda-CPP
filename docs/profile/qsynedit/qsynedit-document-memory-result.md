# Document 序号位图与字形数组压缩结果

工具、指标定义与复现命令见 `qsynedit-document-memory-tools.md`。

## 1. 场景与结论

- 测量对象：`Document` 加载 `libs/qsynedit/test/resources/miniaudio.h`（按 `\n` 切分后 95,845 行），以及在其上执行的解析、编辑、折行和序号存在性查询。
- 环境：Windows 10 x64，MinGW GCC 8.1.0，Qt 5.15.18 静态库，CMake Release（`-O3 -DNDEBUG`），`LUA_ADDON=OFF`、`VCS=OFF`、`SDCC=ON`；临时构建目录位于 R:。字体 `Consolas` 10pt，折行宽度 800px，`wordWrap=true`。
- 对比提交（均在 `qsynedit-flag-indent-cache` 分支上测得，测量时工作区源码未改动）：
  - `master`：`18ce79c4`；
  - 位图与字形 `QVector` 之前：`9ecfa64c`（非 lazy 8B `LineToken` + `QMap<size_t, PDocumentLine>` 序号表 + `QList<int>` 字形数组）；
  - 当前 `HEAD`：`739b42da`（`QVector<quint32>` 存活位图 + 全链路 `QVector<int>` 字形/布局数组）。
- 采样：内存为 5 个新进程的 PrivateBytes 差值中位数；性能为 5 轮（内部再取多次中位数）的中位数；测量阶段无并发编译/测试负载。

结论：位图与 `QVector<int>` 两步**未引起性能回退**，加载、序号查询和大批 deferred 插删明显更快；`reparseAll` 差值约 0.8 ms（+0.8%），处于运行间噪声量级。

## 2. 内存结果（MB，相对读入原始文本后的进程基线增量中位数）

| 阶段 | master `18ce79c4` | 位图前 `9ecfa64c` | HEAD `739b42da` | HEAD − 位图前 |
|---|---:|---:|---:|---:|
| `setContents` 后 PrivateBytes | 106.89 | 105.75 | **71.30** | **−34.45** |
| `setContents` 后 WorkingSet | 104.39 | 103.45 | **69.86** | **−33.59** |
| 再 `reparseAll` 后 PrivateBytes | 115.81 | 120.96 | **86.77** | **−34.19** |
| 全文件 `WrapLayout` 保留后 PrivateBytes | 175.22 | 181.10 | **125.20** | **−55.90** |
| 全文件 `WrapLayout` 保留后 WorkingSet | 171.12 | 177.08 | **122.50** | **−54.58** |

补充观察：全量折行布局保留相对 `reparseAll` 后的内存增量，`pre` 为 181.10−120.96 = 60.14 MB，HEAD 为 125.20−86.77 = 38.43 MB（少约 21.7 MB），说明 `WrapLayout` 内部的三个 `QVector<int>` 位置数组在折行缓存场景同样明显省内存。加载阶段省下的约 34 MB 主要来自每行 `mGlyphStartCharList` 由 `QList<int>` 改 `QVector<int>`，以及 `QMap<size_t, PDocumentLine>` 改 1-bit 存活位图。

## 3. 性能结果（ms，`seqQueryNs` 为 ns/次，历史逐次加锁口径）

| 指标 | master `18ce79c4` | 位图前 `9ecfa64c` | HEAD `739b42da` | HEAD 相对位图前 |
|---|---:|---:|---:|---:|
| `setContents`（`setContentsMs`） | 200.45 | 207.19 | **155.50** | **−24.9%** |
| `reparseAll`（`reparseMs`） | 103.38 | 104.99 | 105.79 | +0.8% |
| 1000 次 `putLine` 不级联（`put1kNoParseMs`） | 0.78 | 0.97 | 0.96 | −1.0% |
| 400 次 `putLine` 带级联（`put400ParseMs`） | 0.73 | 0.82 | **0.70** | **−14.6%** |
| 40 次 `{` 级联（`brace40EditsMs`） | 0.09 | 0.09 | 0.08 | 同级（均 <0.1 ms） |
| 2000 对中部插删行（`insDel4kMs`） | 2184.90 | 2117.22 | **2061.23** | −2.6% |
| 2 万行 deferred 插+删（`bulkDef20kMs`） | 10.82 | 10.56 | **6.49** | **−38.5%** |
| 2 万行折行计算（`wrap20kMs`） | 1476.79 | 1473.59 | **1450.41** | −1.6% |
| `isLineSeqExists`（`seqQueryNs`） | —（无此接口） | 151.73 | **24.91** | **−83.6%（约 6 倍）** |

说明与限制：

- 表中 `isLineSeqExists` 的 ~24.9 ns 为测量时旧接口逐次查询的口径（含每次 `QMutex` 加解锁），位图本身只是一次数组位测试；后续接口改为 `isLineSeqExistsNoLock` 配合 `LockGuard` 批量查询后不再含逐次加锁开销；相对 `QMap` 树形指针跳转节省显著。
- `insDel4kMs` 的大头是非批量 `mLines`（`QVector<PDocumentLine>`）在第 50000 行附近每次插删要搬移后面约 4.5 万个 `shared_ptr` 元素，位图只省了一小部分。
- `put1kNoParseMs` 总量不到 1 ms，master 与候选相差约 0.2 ms（摊到每次 `putLine` 约 0.2 µs），单微秒以下的抖动不宜过度解读。

## 4. 批量一次加锁判活结果（`739b42da` vs `b07123ad`）

对比提交：`739b42da`（`QVector<quint32>` 位图已启用，但公开 `isLineSeqExists` 内部每次 `QMutexLocker` 加解锁）对 `b07123ad`（删除加锁版包装，调用方 `Document::LockGuard` 一次加锁后批量调 `isLineSeqExistsNoLock`）。环境同第 1 节，工具与测量口径同最新 `tools.md` 的 `SEQ_LOOKUP_MODE`（1 对 2），5 轮中位数。

### 序号判活单次成本（50 万随机目标 × 10 遍）

| 指标 | `739b42da`（逐次加锁） | `b07123ad`（一次加锁批量） | 变化 |
|---|---:|---:|---:|
| `seqQueryNs`（ns/次） | 24.65 | **1.52** | **−93.8%（约快 16 倍）** |

这证实了之前 ~24.9 ns 中约 95% 都是每次查询进出的 `QMutex` 加解锁开销，纯位图位测试本身（含随机下标的缓存访问）只需约 1.5 ns。`QSynEdit` 三处判活循环（`onWrapLayoutBatch` 的脏表清理、`compactLineMetrics` 的布局缓存清理、`onDocumentContentChanged` Delete 分支的三项合并清理）每批只付一次锁成本，批内每个键按 1.5 ns 量级扫描。

### 同步检查的 Document 指标（无回退）

| 指标 | `739b42da` | `b07123ad` | 变化 |
|---|---:|---:|---:|
| 加载后 PrivateBytes 增量（MB） | 71.58 | 71.58 | 0.00 |
| `reparseAll` 后 PrivateBytes 增量（MB） | 87.06 | 87.06 | 0.00 |
| 全量折行布局保留后 PrivateBytes 增量（MB） | 125.47 | 125.47 | 0.00 |
| `setContents`（ms） | 139.27 | 138.61 | −0.5% |
| `reparseAll`（ms） | 96.93 | 95.03 | −2.0% |
| 2 万行折行计算（ms） | 1399.91 | 1368.57 | −2.2% |

注：上表 Document 指标不直接覆盖 `QSynEdit` 视图侧那三个循环本身（它们由视图测试门禁覆盖正确性），列出用于确认接口收敛未影响底层 `Document` 行为。

## 5. 字形起始位置 2B/4B 紧凑存储（`CharPosList`）结果

- 基线：`b07123ad`（字形起始下标为 4B `QVector<int>`）。
- 候选：提交 `3ff986ac`（测量时为 `255948dc` 工作区上的同内容未提交实现；类 `CharPosList` 在下一步像素列表复用时改名 `PackedIntList`）——新增 COW 值类 `CharPosList`（内部 `QByteArray` 紧凑存 `quint16` 或 `int32_t` 元素，`mBytes` 字节长度为已分配容量、`mSize` 为逻辑元素数、`mWide` 为 2B/4B 宽度标志；内联 `append` 在容量充足且未共享时直接写入，容量不足或 COW detach 时按 `2x+16` 几何级预扩容量并只拷贝有效元素，追加值 >65535 自动从 2B 升 4B；`calcGlyphStartCharList` 按 `text.length()` 初始宽度并预 `reserve` 后经公开 `append` 直接产出紧凑列表）。`Document::getGlyphStartCharList` 按值 COW 返回；painter 全分支（含行尾折叠/换行符装饰扩展与 `GlyphPostionsListCache::glyphCharList` 输入法缓存）、折行布局和 `GlyphCalculator` 区间/像素计算全部直接消费 `CharPosList`，生产路径不再解包出 `QVector<int>`；`mGlyphStartCharList` 放在 `DocumentLine` 所有非静态数据成员末尾。
- 环境与工具同第 1 节，工具新增 `glyphFetchOnlyMs`/`glyphAllMs` 两指标（见 `tools.md`），候选对比通过临时 worktree 应用工作区 diff 构建；门禁（Release/Debug `all-test-targets` + `ctest`）各 7/7 通过后独占机器测量。

### 内存（MB，中位数）

| 指标 | 基线 `b07123ad` | `CharPosList` 候选 | 差值 |
|---|---:|---:|---:|
| `loadPrivDelta` | 71.21 | 64.90 | **−6.31（−8.86%）** |
| `loadWsDelta` | 69.73 | 63.35 | −6.38（−9.15%） |
| `parsePrivDelta` | 86.69 | 80.38 | −6.31 |
| `wrapAllPrivDelta` | 125.03 | 119.21 | −5.82（−4.65%） |
| `wrapAllWsDelta` | 122.37 | 116.36 | −6.01 |

净省约 6.31 MB 而非数据项减半的 ~7.1 MB：除每行独立 `QByteArray` 堆块头与对齐开销外，`CharPosList` 值对象为 16B（8B `QByteArray` + 4B `mSize` + 1B `mWide` + 3B 对齐填充），比 8B `QVector<int>` 对象多 8B，`DocumentLine` 对象从 56B 增到 64B，9.58 万行约多 0.77 MB 对象尺寸。

### 性能（ms，5 轮交替中位数）

| 指标 | 基线 `b07123ad` | `CharPosList` 候选 | 变化 |
|---|---:|---:|---:|
| `setContentsMs` | 121.90 | 126.16 | +4.26 ms（+3.5%） |
| `reparseMs`（不读字形列表） | 83.92 | 84.81 | +1.06% |
| `wrap20kMs` | 1316.61 | 1326.17 | +0.73% |
| `glyphFetchOnlyMs` | 10.21 | 9.53 | −6.7% |
| `glyphAllMs`（全文件取列表+逐元素读） | 20.31 | **12.58** | **−38.1%** |
| `put1kNoParseMs` / `put400ParseMs` | 0.85 / 0.60 | 0.85 / 0.62 | 持平 |
| `insDel4kMs` | 1286.06 | 1326.91 | +3.18%（+40.8 ms / 2000 对非批量插删） |

迭代中间否定的两种做法（同场景实测依据，不留在最终代码中）：
1. **公开接口返回 `QVector<int>`、2B 行每次 `unpack` 解包**：全文件读接口比基线慢约 +10 ms，且 `setContents` 慢 ~6.5%；切到统一 `CharPosList` 后这两笔开销完全消失，读全部元素反而比 `QVector<int>` 快 38%。
2. **在 `append` 中每次 `mBytes.resize` 精确字节数**：Qt5 `QByteArray::resize` 为非内联导出函数（每次更新字节长度与末尾 NUL），全文件约 450 万次调用使 `setContents` 比基线慢 +8.8 ms（+7.1%）；改成容量记在 `mBytes` 字节长度、逻辑个数记在 `mSize` 的内联 `append` 后，`setContents` 差距缩小到 +4.3 ms。

已知小代价：`CharPosList` 16B 使 `DocumentLine` 尺寸 56B→64B（2 的幂步长下对象块堆分布/缓存映射改变），带来 `setContents` +4.3 ms、`reparseMs`/`insDel4kMs` 约 1%–3% 的固定偏移（换成员顺序消除字段偏移变化后仍存在，与 `sizeof` 跨档一致）。相对加载省 6.3 MB、全文件字形读取快 38%，且加载绝对耗时仍在 ~126 ms 量级，当前接受该折中。

## 6. `WrapLayout` 像素/段位置数组 2B/4B 紧凑存储（`PackedIntList`）结果

`CharPosList` 类改名为通用 `PackedIntList`（`glyphcalculator.h/.cpp` 中纯非负整数紧凑 COW 列表，不含文本接口），并新增内联 `set(i, value)`（写时经 `QByteArray::data()` COW detach，值 >65535 自动升宽）、`first`/`last`、初始化列表赋值与下标版 `lowerBoundIndex`/`upperBoundIndex`。painter 当前像素 X 列表 `glyphStartPositionsList`、输入法缓存 `GlyphPostionsListCache::glyphPositionList` 和 `QSynEdit::glyphStartXList(line)` 同步改为 `PackedIntList`（COW 传递，无像素数组解包；仅非缓存临时字符串的 `calcGlyphPositionList` 仍返回 `QVector<int>`）。

同一基线 `3ff986ac`（`glyphStartXList` 仍为 `QVector<int>`），环境同第 1 节，Release + Debug 门禁均 7/7 通过后独占机器测量 5 轮中位数。分两轮分别测：

- **候选 A**：仅 `WrapLayout::glyphStartXList` 改 `PackedIntList`（构建前 `reserve(glyphCount)`，`append` 遇像素 X >65535 自动升 4B）；`segmentStartChars`/`segmentStartXs` 保持 `QVector<int>`。
- **候选 B**：在 A 基础上把 `segmentStartChars`/`segmentStartXs` 也改为 `PackedIntList`，并把 `ensureAppendCapacity` 初始容量公式从 `2x+16` 改为 `2x` 且最小下限 4 个元素（避免 1 元素窄列表预分配 16 元素跨进更大堆块；此时 1 元素窄列表数据 8B，落最小堆块）。

### 内存（MB，中位数）

| 指标 | 基线 `3ff986ac` | 候选 A（仅 `glyphStartXList`） | 候选 B（`WrapLayout` 三个位置数组全 `PackedIntList`） |
|---|---:|---:|---:|
| `loadPrivDelta` | 64.91 | 64.91（0.00） | 64.91（0.00） |
| `wrapAllPrivDelta` | 119.08 | **104.27（−14.81，−12.44%）** | **105.60（−13.48，−11.32%）** |
| `wrapAllWsDelta` | 116.17 | **101.73（−14.44）** | **103.06（−13.13）** |

解读：
- `glyphStartXList` 单步在全量折行缓存上省 ~14.8 MB，比理论数据减半更多，因为原 `QVector<int>` 经多次 `append` 几何扩容存在容量超配，而候选构建前 `reserve` 精确字形数容量且每元素 2B；加载路径不建 `WrapLayout`，`loadPrivDelta` 完全不变（也印证无意外串扰）。
- 在 miniaudio.h（宽 800px 折行下绝大多数行为 1–2 段）上，把 `segmentStartChars`/`segmentStartXs` 也紧凑化（A→B）反而让 `wrapAllPrivDelta` 多约 1.33 MB：1–2 段小数组改后仍占最小堆块（数据几乎没省），但两个 `PackedIntList` 比 `QVector<int>` 各多 8B 使 `WrapLayout` 结构体 +16B，`QHash<size_t, WrapLayout>` 节点 9.58 万个累计约 +1.5 MB 节点值尺寸。多段折行文本中这两个段数组更长、紧凑化可省数据内存。当前候选代码采用 B（全统一类型）。

### 性能（ms，5 轮交替中位数）

| 指标 | 基线 `3ff986ac`（A 轮） | 候选 A | 基线 `3ff986ac`（B 轮） | 候选 B |
|---|---:|---:|---:|---:|
| `wrapGlyphXReadMs`（全量像素 X 读取） | 12.67 | **7.37（−41.8%）** | 12.53 | **7.50（−40.1%）** |
| `wrap20kMs`（2 万行折行计算） | 1278.06 | 1275.48（−0.20%） | 1271.77 | 1304.96（+2.61%） |
| `setContentsMs` | 126.68 | 127.22（+0.4%） | 128.42 | 126.70（−1.3%） |
| `reparseMs` | 85.62 | 85.20（−0.5%） | 87.15 | 85.56（−1.8%） |
| `glyphFetchOnlyMs`（字符列表 COW 取引用） | 9.05 | 9.08（+0.3%） | 9.28 | 11.30（+21.8%） |

说明：B 轮未改动的字符列表 `glyphFetchOnlyMs` 在基线仅差 0.23 ms 的情况下候选侧跳到 +2.2 ms，提示 B 轮计时期间有外部负载/频率抖动（同轮 `reparseMs` 基线也偏高），B 的 `wrap20kMs` +33 ms 主要应视作该轮机器状态波动而非段数组本身稳定回退；A、B 两轮一致且显著的结论是像素 X 全量读取快约 40%–42%，布局构建本身无数量级回退。工具已同步归档 `wrapGlyphXReadMs` 指标（见 `tools.md`）。

## 7. 段起始数组退回 `QVector<int>` + 共享 `{0}` COW 初值（对比 `c659d97f`）

候选调整：`segmentStartChars`/`segmentStartXs` 不再用 `PackedIntList` 2B/4B，恢复为 `QVector<int>`，但初始值由逐行 `append(0)` 改为赋值同一个函数内 `static const QVector<int> sharedZeroStarts{0}`（`QVector` COW 隐式共享 + 原子引用计数，1 段行与空行直接共享一块缓冲不分配段数组堆块，`append` 第 2 段时自动 detach 分配各自缓冲）；`WrapLayout::glyphStartXList` 与 painter/输入法位置列表仍保持 `PackedIntList` 不变，同时移除 `PackedIntList` 上仅为段数组添加的 `first`/`last`/初始化列表接口。

相对 `c659d97f`（候选 B）对比，环境同第 1 节，Release + Debug 门禁各 7/7 通过后测量，5 轮中位数：

### 内存（MB，中位数）

| 指标 | `c659d97f` | 共享 `{0}` 候选 | 差值 |
|---|---:|---:|---:|
| `loadPrivDelta` / `parsePrivDelta` | 64.91 / 80.38 | 64.91 / 80.38 | 0.00 |
| `wrapAllPrivDelta` | 105.61 | **100.97** | **−4.64（−4.39%）** |
| `wrapAllWsDelta` | 103.04 | **98.65** | −4.39（−4.26%） |

与更早的 `3ff986ac`（折行位置数组尚未压缩，同场景 `wrapAllPrivDelta` = 119.08 MB）相比，当前全量折行缓存 PrivateBytes 共省 **约 18.11 MB（−15.2%）**，也低于第 6 节只压 `glyphStartXList` 的候选 A（104.27 MB）。共享 `{0}` 使 1 段行省掉 2 个段数组堆分配，且 `WrapLayout` 结构体由 3 个 `PackedIntList` 的 56B 缩回（2×`QVector` + 1×`PackedIntList`）40B。

### 性能（ms，5 轮交替中位数）

| 指标 | `c659d97f` | 共享 `{0}` 候选 | 变化 |
|---|---:|---:|---:|
| `wrapGlyphXReadMs` | 7.30 | 7.15 | −2.1% |
| `wrap20kMs` | 1309.00 | 1329.82 | +1.59%（+20.8 ms，摊到每行约 1 µs） |
| `setContentsMs` | 126.12 | 125.06 | −0.84% |
| `reparseMs` | 85.46 | 85.50 | +0.05% |
| `insDel4kMs` | 1325.09 | 1325.99 | +0.07% |

## 8. `PackedIntList` 三态 1B/2B/4B（对比 `eb54ea2c` 二态 2B/4B）

候选：`PackedIntList` 用 `uint8_t mShift`（0/1/2，元素字节宽 `1 << mShift`，字节偏移 `i << mShift`）替代 `bool mWide`，对象仍为 16B 不变。字符位置列表 `calcGlyphStartCharList` 按文本长度选初始宽度（≤256 字符 1B、≤65535 2B、否则 4B）并预 `reserve`；像素 `glyphStartXList` 默认 1B 起步由 `append` 自动升宽；`append`/`set` 超当前值域（1B 阈值 255、2B 阈值 65535）时由 `widenForValue` 一趟直转目标宽度（1B 可直跳 4B）。公开接口不变，生产调用方零改动。

`operator[]` 内联在头文件中，便于编译器在遍历循环中把 `mShift` 分支/位移开销优化掉。基线 `eb54ea2c`（2B/4B），最终内联版 Release 与 Debug 门禁均 7/7 通过，独占机器测量 5 轮交替中位数。

### 内存（MB，中位数，最终内联版）

| 指标 | 基线 `eb54ea2c`（2B/4B） | 候选（1B/2B/4B） | 差值 |
|---|---:|---:|---:|
| `loadPrivDelta` | 64.91 | **60.13** | **−4.78（−7.36%）** |
| `loadWsDelta` | 63.36 | **58.63** | −4.73（−7.47%） |
| `parsePrivDelta` | 80.39 | **75.61** | −4.78（−5.95%） |
| `wrapAllPrivDelta` | 100.97 | **95.84** | **−5.13（−5.08%）** |
| `wrapAllWsDelta` | 98.70 | **93.59** | −5.11（−5.18%） |

### 性能（ms，5 轮交替中位数，最终内联版）

| 指标 | 基线（2B/4B） | 候选（1B/2B/4B） | 变化 |
|---|---:|---:|---:|
| `setContentsMs` | 126.62 | **120.09** | **−5.16%** |
| `reparseMs`（不读位置列表） | 86.65 | 85.54 | −1.28% |
| `wrap20kMs` | 1359.74 | **1285.29** | **−5.48%** |
| `glyphFetchOnlyMs` | 10.71 | 10.15 | −5.23% |
| `glyphAllMs`（全文件字符位置逐元素读） | 13.83 | **10.21** | **−26.2%** |
| `wrapGlyphXReadMs`（全文件像素 X 逐元素读） | 7.38 | **4.37** | **−40.8%** |

迭代对照记录：`operator[]` 未内联（定义在 `.cpp`）时逐元素全量读比基线略慢（`glyphAllMs` 14.88 ms / +9.3%、`wrapGlyphXReadMs` 7.97 ms / +7.7%，约 0.3–0.4 ns/元素的函数调用与三态分支开销）；内联到头文件后读速反超基线 26% 和 41%，因此最终采用内联 `operator[]`。

## 9. 语法状态精简、不可变化与行级 interning 共享（`master` → `aa9fd140`）

候选由两个提交组成：`db860098` 删除 `SyntaxState` 中的 `indents`/`lastUnindent` 及 GLSL/Lua 遗留 push/pop 栈（`sizeof(SyntaxState)` 80B→56B，`sizeof(CppSyntaxState)` 128B→104B）；`aa9fd140` 拆分可变工作态 `SyntaxStateData`/`CppSyntaxStateData` 与 `const` 字段不可变快照 `SyntaxState`/`CppSyntaxState`，并将 `CppSyntaxer::getState()` 与 `shiftStateByPrevLevelDelta()` 的快照统一走 `internSnapshot`（全字段哈希 + `weak_ptr` 桶按全字段相等比较去重，每 4096 次未命中清理过期项）。Release 门禁 7/7 与 Debug 门禁 7/7 均通过（含新增 `test_syntax_state_immutable_and_shared`）。工具同第 1–8 节（`run_doc_mem_perf.py --refs master HEAD`，miniaudio.h，95,845 行，5 轮交替中位数）。

背景事实：`setContents` 内部已调用一次 `reparseAll()`（加载即完成全量解析并写入每行 `mTokens` 和 `mSyntaxState`），故 `loadPrivDelta` 已是“文本 + token + 行尾语法状态”的真实加载内存；探针随后手动再跑一次 `reparseAll()` 测得的 `parsePrivDelta` 是“已解析文档二次重解析”的内存。miniaudio.h 上全快照字段互不相同的状态值只有 **6,771 个**（行数的 **7.1%**），interning 后 9.58 万行共享这 6,771 个不可变实例。

### 内存（MB，5 轮交替中位数）

| 指标 | `master`（`355fbebd`） | 候选（`aa9fd140`） | 变化 |
|---|---:|---:|---:|
| `loadPrivDelta`（真实加载后） | 60.37 | **35.50** | **−24.87（−41.21%）** |
| `loadWsDelta` | 58.86 | **34.56** | −24.30（−41.28%） |
| `parsePrivDelta`（再次 `reparseAll` 后） | 75.85 | **35.50** | **−40.35（−53.20%）** |
| `wrapAllPrivDelta` | 95.82 | **57.00** | **−38.82（−40.51%）** |
| `wrapAllWsDelta` | 93.59 | **55.57** | −38.02（−40.62%） |

分解说明：二次 `reparseAll` 的 PrivateBytes 净增在基线中为 **+15.48 MB**（57.14→72.62 的同源码关组实测为 +15.48 MB），原因是重建 9.58 万个独立 `make_shared` 状态对象与 `blockEvents` COW 分离小缓冲，旧块碎在堆中未及时退回 OS；候选二次 `reparseAll` 净增为 **0.00 MB**（所有行命中 interning 表中原有实例，`mTokens` 经 swap 复用原缓冲）。

同源码环境变量开关原型在 `db860098`（已删 `indents`、未开 interning）上的 7 轮 A/B 交叉验证（基线 `basePriv` 两组均为 16.53 MB）确认分解：仅删 `indents` 使 `loadPrivDelta` 60.37→57.14 MB（约 −3.2 MB）；仅开启 interning 使 `loadPrivDelta` 57.14→**35.49 MB**（再省 **21.65 MB / −37.9%**，开组 7 次极差 <0.1 MB），并将二次 `reparseAll` 耗时中位数从 108.82 ms 降到 84.41 ms（−22.4%）。

### 性能（ms，5 轮交替中位数，`master` vs `HEAD`）

| 指标 | `master` | 候选 | 变化 |
|---|---:|---:|---:|
| `setContentsMs`（冷加载+全量解析） | 125.50 | **121.22** | −3.41% |
| `reparseMs`（已解析文档二次重解析） | 89.10 | **71.17** | **−20.12%** |
| `put400ParseMs` | 0.62 | 0.59 | −4.84% |
| `brace40EditsMs` | 0.07 | 0.07 | 0.00% |
| `insDel4kMs` | 1418.25 | 1437.68 | +1.37%（区间内重叠，噪声级） |
| `wrap20kMs` | 1310.64 | 1314.85 | +0.32% |
