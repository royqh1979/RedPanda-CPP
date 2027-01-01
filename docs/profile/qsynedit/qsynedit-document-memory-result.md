# Document 序号位图与字形 QVector 压缩结果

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
