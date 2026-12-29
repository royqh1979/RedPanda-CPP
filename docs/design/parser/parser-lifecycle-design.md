# Parser 状态、并发与生命周期设计

## 1. 状态分类

### Configuration

Configuration 是调用方提供的输入和项目上下文，不是解析产物，包括：

- project files；
- 编译器和项目 include paths；
- hard defines；
- 编译器类型、C/C++ 语言版本；
- 扫描选项及 include 最大嵌套深度；
- 文件读取、失效通知和停止请求回调。

不引入单独的 Configuration 类；这些状态由 CppParser/CppPreprocessor 的现有配置成员承担。

### Session

Session 是一次 parse/preprocess 调用私有的数据，包括 include 栈、当前文件、输入输出缓冲区、分支栈、processed 集合、有序跨边界前缀、文件内容缓存、当前 defines 和扫描进度。

CppParser 和 CppPreprocessor 不持有 Session 成员。内部执行链在栈上创建 Session，通过 `preprocess(session, fileName)` 等私有接口传递；preprocess 开始时值初始化，因此可以重复使用该栈对象而不需要显式清理。result、defines 和 boundary 输出在调用结束后仍可读取，生命周期到调用方作用域结束。Session 和 Registry 不提供公开访问入口；Preprocessor 组件测试通过 friend 使用内部接口，不为此增加生产公开 getter。

锁、停止标志、冻结计数、pending parse command 和 serial id 属于对象控制状态，不属于 Session。测试诊断缓冲和匿名类型 ID 生成器也不属于 Session。

### Registry

Preprocessor Registry 只保存跨 preprocess 轮次保留的派生结果：

- `fileInfos`；
- `replayRecords`；
- `pendingInvalidations`。

StatementModel 是 Parser 层的 Statement 所有权中心，与 Preprocessor Registry 并列，不并入 Preprocessor。FileInfo 保存 include/branch 信息和 Statement 弱引用，StatementModel 拥有实际 Statement。

## 2. 清理接口与配置重建

命名约定：

- `clearXxx()`：丢弃明确范围的分析数据；
- `resetForReuse()`：完整清理分析结果、项目上下文和编译器输入，以便重新配置；
- `reconfigureXxx()`：在完整 reset 后应用新配置；
- `invalidateXxx()`：使指定已有结果失效，名称说明是否级联；
- `initializeXxx()`：初始化全局或对象能力，不用于日常清理。

核心契约：

| 接口 | 契约 |
| --- | --- |
| `CppTokenizer::resetTokenizationState()` | 清输入、tokens、游标、配对和文件边界，保留停止回调 |
| `CppPreprocessor::clearAnalysisResults()` | 只清 Registry，保留 Configuration，不影响调用方 Session |
| `CppPreprocessor::resetForReuse()` | 清 Registry、project files、include paths 和 hard defines，重置 GCC/C++17；保留扫描选项、最大嵌套深度和回调 |
| `CppParser::clearAnalysisResults()` | 清 StatementModel 和 Preprocessor Registry，再恢复 hard-define statements |
| `CppParser::resetForReuse()` | 停止并等待当前解析，再清分析结果、project files 和 Preprocessor 配置 |

`clearAnalysisResults()` 的后置条件不是所有容器都为空：CppParser 会恢复 hard-define statements。栈上 Session 不由这些清理接口处理。

统一配置流程为：

```text
reconfigureCppParser
  → resetForReuse
  → 设置语言和启用状态
  → 添加新编译器 include paths 和 hard defines
  → parseHardDefines
  → 连接所需信号
```

`addIncludePath` 等 Configuration 配置接口只在该 reset 后配置流程或对象首次解析前调用；已有缓存结果的活动 Parser 不得在 `parseFileBlocking` 前脱离 reset 增量调用（`parseFileBlocking` 的未变化快路径只按文件版本/mtime 去重，不为临时配置变更兜底）。

`Project::reconfigureParser()` 随后应用 project files，并把项目 include 目录并入 Parser 的统一有序 include paths，保持项目目录先于编译器目录。通用配置入口不了解 Project；项目文件配置不放入 Registry。

`reparseActiveProject()` 固定执行 Project 配置重建并重解析当前 Editor，不遍历所有项目 TU。`resetParserProjectFiles()` 和独立的 include 清理接口不属于该流程。

### 按需重解析与多 TU 缓存

`parseFile` 执行体 `doParseFile(file, context)` 是强制和按需重解析的统一入口，不再保留 force/non-force 两套语义。只有请求的 file/context 与当前生效组合相同、当前 root/context 及其 include 闭包的 FileInfo 完整，并且闭包内编辑器版本或磁盘 mtime/size 均未变化时才能跳过。public 静态非阻塞入口 `parseFileNonBlocking(parser, file, context, updateView)` 只把最新请求写入单 pending 槽 `mLastParseFileCommand`（新覆盖旧，容量 1），不直接执行解析；public 成员 `parseFileBlocking(token, file, context, updateView)` 是带凭证的同步阻塞入口（static `parseFileBlocking` 同名带 token 转发并返回 `bool`），验证凭证后在 `mMutex` 锁内循环认领 `mParsing`，再调用共用执行体 `doParseFile` 并遵守同一未变化去重规则。切换 TU 时即使目标 FileInfo 仍存在，也不能据此直接跳过。

内存内容通过成对配置的文件读取和版本回调提供；读取回调同时返回内容与本次版本，版本回调用于不读取全文的变化检查。可变化的内存内容必须提供真实递增版本，纯磁盘文件使用 mtime/size。Replay 失效和 parse 跳过复用同一文件变化判断，但 `hasChangedFiles()` 不承担 FileInfo 完整性语义。

实际重扫只清理本次 file/context 的旧边界外闭包和当前闭包的旧 Statement，不为防重复而清空其它 TU。先 preprocess context；file 与 context 不同且未被 context 包含时，再单独 preprocess file。本轮新建的 FileInfo/ReplayRecord 必须保留，occurrence 判重只防完全重复，不替代旧结果清理。

不同 TU 的根文件、namespace occurrences 和与当前 TU 无关的用户文件可以继续缓存。带文件上下文的查询按实际文件及 include 闭包判断可见性；项目 Refactor 逐 TU 重解析和查询，不依赖 Parser 同时持有完整项目符号表。

## 3. Parser 所有权

| 持有者 | 引用方式 | 生命周期约定 |
| --- | --- | --- |
| EditorManager 的共享 Parser 表 | `weak_ptr` | 缓存索引不延长 Parser 生命周期 |
| Editor | `shared_ptr` | 非项目共享 Parser 的主要长期所有者 |
| Project | `shared_ptr` | 项目 Parser 的独立长期所有者 |
| ClassBrowserModel | `weak_ptr` | 操作入口 lock 一次，并在执行链内使用该 shared_ptr |
| CodeCompletionPopup / HeaderCompletionPopup | `shared_ptr`，hide 时清空 | 属于 Editor，随 Editor 释放 |
| Compiler | 一次性任务对象持有 `shared_ptr` | 构造器注入，任务对象销毁时释放 |
| CppFileParserThread | `shared_ptr` | 保证后台执行期间 Parser 存活 |
| NewClassDialog / Refactor 等局部操作 | 短生命周期 `shared_ptr` | 只在操作期间持有 |

生命周期不变量是：空闲的非项目共享 Parser 只能由 Editor 长期持有；视图不得持有 strong ref；后台任务只能在执行期间持有 strong ref。Project 和后台任务的合法强引用不违反该原则。

ClassBrowserModel 的 `parser()` 返回锁定后的 shared_ptr 值。绘制或递归子节点不得反复 lock；freeze/unfreeze 必须作用于同一实例。

Compiler 的 Parser 是准备 autolink 参数的必需输入。Compiler 任务通过既有 `finished → deleteLater` 释放，不需要额外 setter 或在 `run()` 末尾手动 reset。

## 4. 并发边界

读取 StatementModel、ParsedFileInfo 或其它共享分析结果的 public 查询接口，在入口加锁并检查 `mParsing`；解析中按类型返回空结果。private `do*` 实现不加锁，内部调用只走 `do*`，避免重复加锁。

只使用调用方传入 Statement、且不读取 Parser 共享状态的接口不机械加锁，例如 `prettyPrintStatement()` 和 `getFunctionParameterNames()`。`prettyPrintCall()` 需要使用 invocation.bindings 在 StatementModel 中解析参数，属于普通共享查询，必须加锁并在解析中返回空。

实际解析期间不能全程持锁，否则 `resetForReuse()` 无法及时设置停止状态，public 查询也不能快速返回。解析停止和清理必须在发布结果前完成。

非阻塞 worker 认领循环与成员 `parseFileBlocking`（带 token 阻塞认领）在 `mMutex` 锁内完成 `mParsing` 置位和 `updateSerialId()` 后，出锁调用私有 `doParseFile`（自身不加锁、不负责认领状态）；`doParseFile` 收尾 RAII 在 `mMutex` 锁内复位 `mParsing=false` 并发出 `parseFinished`，后台线程的 `mParsing` 复位不依赖 GUI 事件循环。

阻塞凭证与结果保护：`freezeBlocking()` 在 `mMutex` 锁内生成非零 `quint64` 凭证存入 `mBlockingToken` 并清空旧 `mLastParseFileCommand`；已有凭证、旧 `mLockCount` 冻结占用或应用退出时立即返回 `0`（不等待、不阻塞）。`unFreezeBlocking(token)` 仅当 token 与当前有效凭证一致时清零释放。`parseFileBlocking(token, ...)` 仅接受匹配且非零的凭证，在 `mLockCount == 0` 时认领执行，返回后凭证继续有效，直到调用方消费完结果调用 `unFreezeBlocking(token)` 释放；凭证有效期内任何非阻塞请求和执行都被挡住。blocking parse（`freezeBlocking` / 带 token `parseFileBlocking` / `unFreezeBlocking`）只允许在 GUI 线程使用，以避免多线程并发发起与事件重入竞争；调用方须在消费完结果后再释放 token，且 token 持有期间不泵主线程事件循环、获取失败不重试（仅测试内部互斥验证时通过工作线程构造并发场景）。旧 `freeze()`/`unFreeze()`（`mLockCount`）保留只读冻结语义：期间非阻塞请求入口直接忽略不排队，`parseFileBlocking` 即使带有效凭证也拒绝执行。

非阻塞后台调度由单 worker 串行消费：worker 用 `mNonBlockingThread` 指针（`mMutex` 锁内判空，退出时在锁内置空）标识是否存在，每个 parser 同时最多一个后台 worker。worker 循环在 `mMutex` 锁内判断：pending 为空或应用退出时锁内清空指针退出；`mParsing`、`mBlockingWaiters > 0`、`mLockCount > 0` 或 `mBlockingToken != 0` 时锁外 `msleep(10)` 让出不抢任务；否则在锁内取走 pending 并置 `mParsing=true` 后解锁执行 `doParseFile`（不论返回 true 还是 `early-skip` 的 false 都继续循环消费新 pending）。不打断正在运行的解析，不调用 `processEvents()`。`parseFileBlocking` 认领成功时执行 `mLastParseFileCommand.reset()` 作废旧 pending；应用退出时拒绝；阻塞等待期间通过 `mBlockingWaiters`（RAII 递减）登记等待者，worker 领取前检查 `mBlockingWaiters` 避免阻塞调用被持续非阻塞请求饿住。所有解析执行体 `doParseFile` 的调用（blocking 与 worker）都必须先在 `mMutex` 下认领 `mParsing=true`，从机制上保证任意时刻不会有两个解析并发执行。

以下事项不能用一次入口加锁代替分析：

- `statementList()` 等活动引用的合法使用时限；
- include path、project files 等配置在解析中的读写策略；
- `mLockCount`/`mBlockingToken` 与 reset 的交错（`CppParser` 已无 `mEnabled`/`enabled()`/`setEnabled()`，parser 本身不设 enable 开关；是否发起解析由调用方/`Editor` 的 `autoReparseEnabled`、`mCodeCompletionEnabled`、parser 非空与 `sApplicationExiting` 门控）；
- pending command 在工作线程命令边界的锁；
- `mParsing` 的每次读取是否有必要、是否持锁以及对应的同步不变量。

`statementList()` 的入口锁只能保护返回动作，不能保护调用方随后对引用的使用。类似 const 引用接口必须明确调用方线程约定、快照要求或使用时限。

## 5. 停止、隐藏与批量操作

CppParser 有两个独立原子标志：

- 进程级应用退出标志：由 `prepareForApplicationExit()` 设置，同时控制解析停止和退出析构的资源策略；
- 实例级停止标志：只要求当前 Parser 尽快结束正在执行的解析。

预处理、分词、声明解析和多文件扫描通过同一停止谓词读取这两个标志。任一为真即停止后续工作。

仅实例级停止时，本次结果不完整，Parser 在 `mParsing=false` 和 `parseFinished` 之前清空分析结果并保留配置。应用退出标志为真时不清理半成品，最终按退出析构策略处理。

Editor 隐藏时调用实例级停止接口，不等待后台线程结束；显示后调用 `reparse()`，由 Parser 判断是否能跳过。若隐藏后很快重新显示，沿用 pending command 处理显示请求。

普通文件的 `openFile()` / `openFiles()` 由 `EditorManager` 实现，`MainWindow` 只做薄壳转发（工程文件分流留在 `MainWindow::openFiles()`），不再使用 `mOpeningFiles` 全局标志。`openFile()` 激活已打开或新建 Editor 时只调用 `activeEditor()` 切换视图/焦点，不额外显式 `reparse()`：Editor 从不可见变可见时由 `showEvent` → `EditorManager::onEditorShown()` 触发一次 `Editor::refreshAnalysis()`（`reparse()`、`checkSyntaxInBack()`、`reparseTodo()`）。Goto、ClassBrowser、搜索、书签、断点和调试堆栈等同文件导航只切换视图、焦点和 caret，不显式发起 reparse。非激活（`activate=false`）或所在面板容器不可见时打开的新 Editor 不在打开瞬间解析，等首次显示时解析一次。fileType/contextFile 的实际变化仍由各 setter 的既有解析逻辑处理，外部文件变更继续使用独立 loadFile 流程。

`QSynEdit` 在 `statusChanged` 上提供正交标志 `MultiLineModified`（与 `Modified` 非互斥，可在同一发射中同时出现）：一批中多行 `SetLine` 文本替换或 `Move` 时置位。`Editor::onStatusChanged` 的自动 reparse 条件统一受外层 `mAutoReparseEnabled && !FileLoaded && !ReadOnlyChanged` 门控，内层满足「`MultiLineModified`（多行批量命令）/ 原有行数变化条件 / 原有 `mModifiedYetNotReparse && CaretY`（前序批次遗留未重解析修改后换行）」之一即触发一次 `reparse`（及条件 `checkSyntaxInBack`、`reparseTodo`）。单行敲字符、单行粘贴一个词保持原有低频规则，不逐字符解析。`mModifiedYetNotReparse` 表示「内容已修改但尚未发出 reparse」，只在 `reparse()` 真正发出非阻塞解析时清零；`reparse()` 同时同步 `mLineCount` 基线。`QSynEdit::loadContent` 是面向 widget 的载入式重置原语，不触发解析（甚至可能不发 `statusChanged`）；需要 AST 的调用方/测试必须在 `loadContent` 后显式调用 `reparse()`。

`Editor::autoReparseEnabled`（默认 true）为 false 时 `reparse()`、`checkSyntaxInBack()`、`reparseTodo()` 全部静默（自动路径与手动路径都不漏项）。**开关使用严格白名单**，只有以下 4 类位置允许关闭它，其它单文件命令（`reformat`/`save`/`SearchDialog` Replace All/`executeTool`/`insertCodeSnippet` 等）一律用 `onStatusChanged` 的自动触发 + 显式调用（通过 `mReparseRequestCount` 去重避免格式化与 `save` 双发），不包开关：
1. `EditorManager::beginUpdate`/`endUpdate` 批量窗口（最外层保存并恢复每个 Editor 的原值，批量中新建 Editor 同样纳入，结束不主动发解析）；`onEditorShown`/`reparseEditor` 不再单独用 `mUpdateCount` 判断解析抑制。
2. 跨 Editor 写文本事务：`CppRefactor::applyRename`（多文件循环含 rollback 的 `undo()`）与 MainWindow Find in Files 批量替换分支；内部用 RAII/finally 恢复原值，**收尾 reparse 在 MainWindow**（恢复开关后按 parser 去重对 Find in Files 受影响文件解析一次，重命名沿用 MainWindow 现有的收尾调用点）。
3. `Editor::trimTrailingSpaces()`（`Editor` 同名包装调基类实现）：只去行尾空白不改 token/位置，包开关静默并保存恢复开关与 `mModifiedYetNotReparse` 原值。
4. 配色预览 `editDemo`：widget 永久关闭其 `autoReparseEnabled`，由 widget 自己在构造时显式同步解析一次。

工程打开（`MainWindow::openProject(QString filename, bool autoOpenLayout = true)`）也不再用全局标志（`mOpeningProject`/`openingProject()` 已删除）：`mProject = Project::load(...)` 后先 `mProject->reconfigureParser()` 只配 parser（include/宏/`projectFiles`，不立即 `reparseActiveProject()`），再加载工程书签/断点/TODO 模型（保证 `newEditor` 的 `resetBookmarks`/`resetBreakpoints` 读到模型），随后在一个 `beginUpdate/endUpdate` 短批量窗口内关掉初始空白新建 tab 并对已打开 tab 做 `associateEditorToUnit`（parser 归属切换在批量内完成、途中 `reparse` 被开关静默）与 `resetBookmarks`。`autoOpenLayout=true` 时通过 `Project::collectAutoOpenLayouts()`（替代已删除的 `doAutoOpen()` 与孤立的 `openUnit` 布局重载）收集 `isOpen && order>=0` 布局项，转成 `EditorOpenRequest` 交给 `EditorManager::openFiles(const QList<EditorOpenRequest>&)` 统一批量打开：非激活 `openFile` + 开关内应用布局（caret/scroll/wordWrap），已打开文件不重置其 `contextFile`/`fileType`；循环内在开关仍关闭时激活 `focused`（无则最后打开的项），`finally` 恢复开关后只对最终目标 `Editor` 做一次 `refreshAnalysis()`。`loadLastOpens` 主体（含 `pageCount()==0` 时的工程布局兜底）也已改为把 JSON 项映射为 `EditorOpenRequest`（额外含 `encoding`、`page`、`readOnly` 三字段，未打开项经 `openFile` 尾参透传，已打开项不重复建 tab），一次性调用 `EditorManager::openFiles(requests, true)`；`openFile` 新增的 `encoding`/`page` 默认参数不影响既有调用。只有 refactor（全工程重命名扫描）才逐 TU 解析整个工程，打开工程不做全工程预解析。

Parser 分配职责归 owner（托管 tab 归 `EditorManager`，预览 widget 自管），`Editor` 只负责按条件调 `reparse()`，不再自拉 parser（`mGetCppParserFunc`、`get/setCppParserFunc`、无参 `setCppParser()`、`Editor::refreshProjectMembership()` 均已删除，保留带参 `setCppParser(PCppParser)` 注入）：`newEditor`/`swapEditor` 直接 `setCppParser(createParserForEditor(...))`；`setFileType` 先 `emit fileTypeChanged` 再按 `parse` 决定是否 `reparse`，`EditorManager::onEditorFileTypeChanged` 只对已在 tabs 中的托管 editor（`findPageControlForEditor(e)` 非空，避免 `newEditor` 在 `addTab` 前白建独立 parser）换 parser 而不 reparse；`Project::associateEditorToUnit` 调 `EditorManager::updateParserForEditor(e)`（parser 实际变化才换并 `reparse`）；`openFile` 已打开分支（唯一 `parse=true` 的 `setContextFile` 调用方）更新 context/fileType 后由 manager 换 parser，语言变化时才 `refreshAnalysis()` 一次。

非工程 parser 的设置/编译器集变更刷新统一由 `EditorManager::refreshNonProjectParsers()` 负责（`MainWindow::reparseNonProjectEditors` 与 manager 旧的两个 `resetSharedParsers` 已删除）：先在重分配前收集 3 个共享池存活 parser 与所有非工程 editor（含隐藏与非共享）当前 parser，去重并排除工程 parser（避免非工程 editor 的 `contextFile` 指向工程时误清工程缓存），各 `reconfigureCppParser` 一次（含 `resetForReuse`）；再对所有非工程 editor 调 `e->setCppParser(createParserForEditor(e))`（使 `shareParser`、`codeCompletion.enabled` 开关立即生效；新建 parser 在创建时已 `reconfigureCppParser`，因此重分配后每个非工程 editor 的 parser 恰好被 reset 一次）；最后只对 `isVisible()` 的非工程 editor 按 parser 指针去重各 `reparse()` 一次。隐藏的非工程 editor 不在此处解析——其 parser 已 reset（`mActiveFileName` 清空，`early-skip` 不成立），等显示时由 `showEvent` → `onEditorShown` → `refreshAnalysis` 自动解析一次（激活已可见 editor 不触发 `showEvent`，故可见集合必须在这里显式解析）。调用点为 `MainWindow::changeOptions`（工程分支 `reparseActiveProject()` 保留）与切换默认编译器集的延迟回调。

批量打开和关闭复用 EditorManager 的嵌套 `beginUpdate()` / `endUpdate()`：

- 批量打开期间，中间 Editor 的 show 和自动 reparse 被抑制，并在开关仍关闭时激活目标（`focused` 或最后打开项）；结束时恢复开关，`restoreSplitVisibleTabs=false`（普通 `openFiles`/`openProject`）只对最终目标 Editor 执行一次 `refreshAnalysis()`；`loadLastOpens` 传 `restoreSplitVisibleTabs=true`，恢复开关后对左右面板当前 tab 各 `reparse()` 一次（去重，含 focus），再对 `focus`（`focused` 项或当前 `getEditor()`）单独执行一次 `checkSyntaxInBack()`/`reparseTodo()`；MainWindow 在批量后只做类浏览器与状态栏纯 UI 收尾；
- 批量关闭内层只停止并失效被关闭文件，最外层结束后只解析仍存在的 active Editor；
- Close All 成功后没有 active Editor，不再解析；
- 应用退出、Close All 和项目关闭期间不启动新解析。

## 6. 保存与普通关闭

### 单个 Editor

`Editor::setCppParser(nullptr)` 在解除关联前调用旧 Parser 的 `invalidateFile()`。共享 Parser 仍可服务其它 Editor；非共享 Parser 随后自然析构。

### Close All

1. 按左右面板顺序逐一完成保存确认；
2. 任一取消或保存失败，立即停止，不关闭剩余 Editor；
3. 保存全部完成后逐一关闭 Editor；
4. 不调用 `reconfigureCppParser()`，不额外遍历共享 Parser 表执行 reset。

最后一个有效所有者释放后，Parser 自然析构。后台任务仍持有 Parser 时，析构延迟到任务结束，这是安全要求。

Close All 不等于 closeProject。项目 Parser 由 Project 持有（ClassBrowserModel 等也可能持有引用），`closeProject()` 在 `mProject.reset()` 前先停掉其后台解析队列（非退出路径用 `resetForReuse()`，退出路径仅 `stopParsing()`），避免关闭工程后 worker 继续消费旧工程任务。颜色方案预览 `editDemo` 的独立 Parser 由 `EditorColorSchemeWidget` 自管：永久关闭 `editDemo` 的 `autoReparseEnabled`，初始化填完内容后在构造函数内用 blocking token 同步解析一次，析构前不再有任何后台解析读写其流回调。

保存确认函数由单个关闭、Close All 和应用退出复用：Yes 保存失败返回 false；No 放弃修改并清除 modified；Cancel 返回 false 并保留 Editor。

## 7. 应用退出

CppParser 使用两个 `std::unique_ptr` 持有 StatementModel 和 CppPreprocessor。仅跳过 reset 不能避免成员容器自动析构，因此退出优化必须改变资源所有权。

普通析构执行 reset 并正常释放资源。

应用退出析构：

1. 不调用 reset；
2. 释放两个 unique_ptr 的所有权但不 delete 资源；
3. 由操作系统在进程结束时回收大型分析数据。

MainWindow 的退出顺序：

1. 完成所有 Editor 的保存确认；取消或失败时 ignore，不进入退出状态；
2. 调用一次 `CppParser::prepareForApplicationExit()`；
3. 保存 last-opens、项目布局、书签、调试信息和应用配置；此后不再提供取消入口；
4. 关闭项目和 Editor，不执行额外 Parser 清理；
5. 停止编译、运行和调试活动；
6. 沿用现有解析等待和完成信号机制；
7. 正常接受关闭并析构 Qt 与应用对象。

进程级退出状态覆盖与 Editor 解除关联、但仍被后台任务或局部操作持有的 Parser。生产流程不提供恢复操作；测试恢复接口由条件编译隔离。

不使用 `_Exit`，不把资源放弃用于 Close All、closeProject、切换编译器或普通 Editor 析构。

## 8. 验证契约

- Tokenizer 连续使用不残留前次输入、配对或文件边界。
- 栈上 Session 重复 preprocess 自动刷新，Registry 与 Configuration 保持。
- clear/reset 后的 Registry、配置和 hard-define Statement 符合各自契约。
- public Statement 查询在解析中按类型返回空结果，内部 `do*` 不重复加锁。
- 成员 `parseFileBlocking` 在已有解析占用时不把同步请求丢进 pending 提前返回，返回时目标文件解析已执行完成；存在阻塞等待者时新非阻塞 `parseFile` 不抢占 `mParsing`。
- 实例级停止在 parseFinished 前清除不完整结果；应用退出不清理半成品。
- 普通析构使外部 statement/fileInfo weak_ptr 失效；退出析构时有意的资源保留可由 weak_ptr 验证。
- ClassBrowser 的 weak_ptr 不阻止 Parser 析构，过期后安全清空或返回。
- Close All 在取消或保存失败时不关闭剩余 Editor，不执行显式 reset。
- 后台引用未释放时 Parser 不提前析构。
- 所有保存完成后才保存配置并进入不可取消阶段。
