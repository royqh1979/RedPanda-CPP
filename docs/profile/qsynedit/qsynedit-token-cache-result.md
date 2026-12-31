# QSynEdit Token 缓存优化结果（第一阶段：行级 token 缓存与消费切换）

本文记录 Document 行级 token 缓存第一阶段实施后的实测结果。场景与脚本用法见 `qsynedit-token-cache-tools.md`，实施前基线见 `qsynedit-token-cache-baseline.md`，当前设计约定见 `../../design/qsynedit/qsynedit-design.md` 4.5 节。

## 0. 结论摘要（普通代码核心场景优先）

- **普通代码 `getTokenAttr` 点查询显著提速**：交替 A/B 同轮对比下，不带 `PSyntaxState&` 的 `plain` 查询平均耗时从 `11.547 µs` 降到 `0.409 µs`（**28.23x**，耗时 -96.5%）；带状态查询从 `11.581 µs` 降到 `0.856 µs`（**13.54x**，耗时 -92.6%）。原因是缓存命中后只需行内二分定位与属性槽位查询，不再每次克隆 syntaxer 并从行首逐 token 扫描。
- **普通代码绘制基本持平并略快**：交替 A/B 下 80 行窗口连续重绘帧耗时中位数下降 `0.6%–5.0%`（约 `1.01x–1.05x`）。普通短行绘制帧耗时大头在字形绘制、背景/选区等而非词法切分本身，符合方案阶段对普通绘制收益量级的预期；核心收益在点查询免克隆、消除重复词法扫描与多视图共享同一切分结果。
- **普通代码编辑保护矩阵无退化**：修正初版插入/删除时全尾 `clearTokenCacheFrom` 的 O(尾行) 扫描后，小批量插入/删除耗时与基线处于同一量级（多数分组候选更快，基线 ≥0.05 ms 的分组比值中位数为 `0.865`）。
- **缓存常驻内存受控且不存字符串**：`LineToken` 固定 16 字节，发布前 `squeeze()` 使 `capacity == size`；常驻 token 数组字节数精确等于 `16 × mCachedTokenTotal`，软上限 200 万个常驻 token 对应 **32 MB token 数组 payload 上限**。

## 1. 核心场景结果：普通代码

### 1.1 环境与采样方法

- Windows；64 位 MinGW GCC 8.1.0；Qt 5.15.18 static；CMake Ninja Release；`QSYNEDIT_BUILD_PROFILE_TESTS=ON` 构建用于 profile 槽测量。
- 直接运行 Release `test-qsynedit.exe`（不挂 gdb），工作目录为对应构建目录的 `libs/qsynedit`，Windows 桌面环境（未设 offscreen，与基线测量一致；正式 `ctest` 门禁由 CMake 自带 `offscreen` 环境另测，见第 5 节）。
- 普通代码绘制/查询对比采用**交替 A/B 各 3 轮**（`base, cand, base, cand, base, cand`），对每轮 `medianMs`/`avgUs` 再取中位数（`analyze_token_cache_profile.py`）。采用交替测量的原因：先后分测基线与候选时机器频率/负载随时间漂移曾造成 ±5–15% 表观偏差，交替对比可消除该漂移（基线文档中的 `10.84 µs` 查询与本文交替基线 `11.55 µs` 即属于不同测量时段的正常波动）。

### 1.2 普通代码点查询（`test_code_query_profile`，样本 `miniaudio.h` 随机约 1600–2000 个位置）

| 查询接口 | 基线 avgUs (µs) | 候选 avgUs (µs) | speedup | 耗时变化 |
|---|---:|---:|---:|---:|
| plain | 11.5469 | 0.4091 | 28.23x | -96.5% |
| state（带 `PSyntaxState&`） | 11.5807 | 0.8556 | 13.54x | -92.6% |

带 state 查询相对略慢是因为仅在 `needState` 时才调用 `makeStateFromTokenMeta` 重建一个轻量状态对象；`plain` 查询不做该分配。

### 1.3 普通代码 80 行窗口连续重绘（`test_code_paint_profile`，`warm_code`）

| 场景（起始行） | prepared | 基线帧耗时中位数 (ms) | 候选帧耗时中位数 (ms) | 耗时变化 |
|---|---:|---:|---:|---:|
| 10000 | 0 | 8.813 | 8.758 | -0.6% |
| 10000 | 1 | 9.508 | 9.149 | -3.8% |
| 30000 | 0 | 10.071 | 9.705 | -3.6% |
| 30000 | 1 | 12.831 | 12.184 | -5.0% |
| 50000 | 0 | 7.860 | 7.816 | -0.6% |
| 50000 | 1 | 8.494 | 8.217 | -3.3% |
| 80000 | 0 | 8.421 | 8.326 | -1.1% |
| 80000 | 1 | 9.129 | 8.912 | -2.4% |

注：`prepared=1` 时按既有契约从缓存 token 构建整行 `scanHighlights` 并每行只调用一次 preparer（见 4.5 节设计），普通代码全窗口构建与逐 token 语法扫描的差异较小。

### 1.4 编辑保护矩阵（`test_edit_matrix`，REPEAT=3）

`Totals: 60 passed, 0 failed`。以下为代表分组（`position=middle`）同步耗时中位数：

| 操作 | 行数 | foldBoundary | 基线 (ms) | 候选 (ms) | 比值 |
|---|---:|---|---:|---:|---:|
| modify | 1 | plain | 0.008 | 0.005 | 0.62 |
| insert | 1 | plain | 0.101 | 0.116 | 1.15 |
| insert | 100 | plain | 0.338 | 0.291 | 0.86 |
| delete | 1 | plain | 1.266 | 0.978 | 0.77 |
| delete | 100 | plain | 1.425 | 1.126 | 0.79 |
| replace | 100 | fold | 1.984 | 1.459 | 0.74 |
| move | 10 | plain | 14.844 | 10.106 | 0.68 |

对基线 ≥0.05 ms 的 53 个分组统计，候选/基线比值中位数为 `0.865`，最大比值为 `1.15`（对应绝对差约 `0.015 ms`，属亚毫秒噪声）。实施过程中曾发现初版在插入/删除点调用 `clearTokenCacheFrom` 遍历全部尾行（约 9.6 万行）导致无缓存时也凭空增加约 1 ms/次（`insert 1 plain` 一度升到 `1.13 ms`）；改为只 `resetLineTokenCache` 清理紧邻边界行并交由 `reparseLines`/`doSetSyntaxState` 精确传播后消除（提交 `2a86e3ad`），并同步将缓存 vector 发布前 `squeeze()` 消除容量空闲。

## 2. 一次性探索测量：超长单行（场景已不保留在仓库测试/profile）

按需求“长行不持久到测试/profile，避免拖慢整体门禁”，超长单行绘制与查询槽位已从提交的 `TestDocumentProfile` 移除；本节数据仅为移除前最后一次候选构建（已含 preparer 每行一次契约修正）的一次性实测留档，基线值来自 `qsynedit-token-cache-baseline.md` 第 2 节。

### 2.1 超长 CSV 行连续重绘（非 preparer，`prepared=0`）

| 场景 | scrollPct | 基线 (ms) | 候选 (ms) | speedup |
|---|---:|---:|---:|---:|
| csv_1048576 (1,048,576 码元) | 50% | 53.570 | 1.088 | 49.2x |
| csv_1048576 (1,048,576 码元) | 100%（行尾） | 106.972 | 1.102 | 97.1x |
| csv_2097152 (2,097,152 码元) | 50% | 105.411 | 1.077 | 97.9x |
| csv_2097152 (2,097,152 码元) | 100%（行尾） | 211.084 | 1.125 | 187.6x |

TextSyntaxer 下同样从 65.6–266.9 ms 降到约 1.07–1.13 ms（58.9x–236.6x）；`scrollPct=0`（行首）与基线持平在约 1.1–1.2 ms。候选重绘帧耗时不再随行尾/横向滚动位置增长（窗口化 O(可见 token 数)），而基线随行首扫描距离线性增长。单个 2M 字符 `'x'` 巨 token（`blob_2097152`）行尾从 15.3–16.3 ms 降到约 9.86–9.98 ms（约 1.4x–1.6x），剩余耗时主要在单巨 token 内部字形处理。

### 2.2 超长行 preparer 绘制（`prepared=1`，行尾 100%）

为保持 preparer 每行每帧一次的批处理契约，该路径从缓存构建整行 token 列表再调一次 preparer：基线 `168.06 / 220.50 / 313.63 / 443.59 ms` 分别降为 `118.31 / 157.70 / 238.59 / 331.83 ms`（约 `1.31x–1.42x`）。该路径剩余开销主要是整行 `PaintHighlightToken` 字符串 `mid` 构建与 preparer 自身，因此提升远小于非 preparer 窗口化路径。

### 2.3 超长行 95% 处点查询

行尾附近 `getTokenAttr` 从基线的 `101.2–223.2 ms/次`（约 0.1–0.22 秒）降到 `0.19–0.20 µs`（plain）与 `0.35–0.36 µs`（state），即从百毫秒级降到亚微秒级；普通代码点查询约 28x 的倍数与长行几十万倍级倍数的差异，正说明缓存把点查询从 O(行内扫描距离) 变成了与行长基本无关的 O(log 行 token 数)。

## 3. 内存开销

- **结构开销**：`LineToken` 为 16 字节（`int32 pos, len` + 6 个 `uint8`），`static_assert(sizeof(LineToken) == 16)`。`LineToken` 不存 `QString` 文本、不存 `QStringView`、不存颜色属性指针，只存位置、长度、属性槽位号、类型、预计算彩虹索引、轻量状态/详情字节和保留 flags 字节。文本在消费时由快照携带的 COW `QString` 临时持有并按需 `mid`，不进常驻缓存。
- **无容量浪费与软上限**：首次构建发布前执行 `list->tokens.squeeze()`，常驻列表 `capacity == size`，常驻 token 数组有效字节数精确等于 `16 × mCachedTokenTotal`。`mCachedTokenTotal` 只在 `mMutex` 下幂等增减，软上限为 `2,000,000` 个常驻 token，因此**常驻 token 数组 payload 硬上界为 32 MB（30.5 MiB）**，外加每个已缓存行的 `QVector`/控制块固定堆开销（每行约几十字节）。超软上限的行当次返回有效临时列表但不写入常驻缓存。
- **未缓存行成本**：`DocumentLine` 上常驻仅增加一个 `shared_ptr` 成员与 `TokenCacheMark` 字节（含对齐填充约 16 字节），未访问行不分配任何 token 内存。
- **实测全量暖缓存（`miniaudio.h` 全文件 95,845 行全部强制缓存的极端情形）**：总 token 数 `973,312`（平均 `10.15` 个/行），`sizeBytes = capacityBytes = 15,572,992` 字节（约 `14.85 MiB`），对应 UTF-16 文本码元字节合计 `8,023,442` 字节（约 `7.65 MiB`）。加上每行 QVector/shared_ptr 堆块与控制块开销（估算约 `5–6 MiB`），全文件 100% 行都缓存时的常驻开销约 `20–21 MiB`（约为纯文本 UTF-16 字节的 2.6 倍）。正常使用只惰性缓存绘制/查询触及的行（典型一屏几十至一百余行仅几十至百余 KB），软上限进一步封顶。
- **词法不可缓存行**：不满足区间/槽位/状态边界的不透明行只打 `Uncacheable` 标记（不占 token 数组），消费端回退原有 syntaxer 扫描路径；编辑或重解析该行后标记清除。

## 4. 接口兼容与线程安全

- 公开 `QSynEdit::getTokenAttr` 5 个重载签名不变，调用方零改动；`QSynEditPainter` 绘制入口与 preparer 回调契约不变。
- 新增 `Document` 线程安全只读接口 `getLineTokenSnapshot` 与 `getTokenInfoAt`；token 快照由 `shared_ptr<const LineTokenList>` + COW `QString` 构成，可在锁外安全读取。`getTokenAttr` 与缓存切分都不触碰视图 `mSyntaxer`（`getTokenAttr` 属性取自文档 syntaxer 槽位表，回退扫描用文档 `createSyntaxerInstance()`），保持编译线程 `WORDXY` 多线程调用约束。
- 已有断言覆盖：8 类 syntaxer 元数据/槽位契约、Document 缓存与独立 syntaxer 参考切分逐项一致、上下文变化（注释/raw string/续行/批次内中间态）失效、结构编辑与多语言切换、特殊字符回退、多线程并发快照读取与混合编辑压测、`getTokenAttr` 缓存与参考逐字符一致且命中后克隆与 `next()` 计数为 0、窗口 token 映射与全行扫描参考子集及几何覆盖一致、横向滚动彩虹色坐标与 `ShowRainbowColor` 开关、word-wrap 下 preparer 每行一次、IME preedit 回退（原测试）。

## 5. 全量回归结果

按 AGENTS 门禁顺序先 Release 后 Debug，两者均配置 `QSYNEDIT_BUILD_PROFILE_TESTS=OFF`（默认关闭 profile 槽，常规测试全量执行）：

- **Release**：`cmake --build /r/qtc-release --target all-test-targets --parallel 8` 构建成功（485 个构建步骤）；`ctest --test-dir /r/qtc-release --output-on-failure` 结果 **7/7 通过，0 失败**（`test-editor`、`test-widgets`、`test-problemset`、`test-file-search`、`test-refactor`、`test-cppparser`、`test-qsynedit` 全过，ctest 总耗时 13.29 s）。
- **Debug**：`cmake --build /r/qtc-debug --target all-test-targets --parallel 8` 构建成功；`ctest --test-dir /r/qtc-debug --output-on-failure` 结果 **7/7 通过，0 失败**（ctest 总耗时 19.78 s）。
- 补充说明：`test-qsynedit` 在 `ctest` 下带 CMake 配置的 `QT_QPA_PLATFORM=offscreen` 与 `QT_QPA_FONTDIR` 环境变量全部通过；手工不带这些变量直跑时 `test_fold_placeholder_painting` 会在未修改基线 `HEAD` 上出现同样的系统背景色差异（`#f0f0f0` vs `#fafafa`），属环境差异，非本次改动引入。

## 6. 未纳入本阶段的事项

- 消费端接口 `QStringView` 化（第二阶段另行评审）。
- 行内字符数超阈值的行内 gap 存储机制（推迟到独立后续阶段）。
- 前行状态变化时的本行旧 token 复用（含只改彩虹项复用）与后缀 diff 复用：已做原型评估与交替 A/B 对比，因 `reparseLines` 本身仍需重扫 `mSyntaxState`、跨行复用增量收益小且增加每次命中判据开销，决定不采用，相关实验代码未合入。
- 可选 Step 5（把更多消费点切到缓存）默认未做，留待用户评审 profile 后决定。
