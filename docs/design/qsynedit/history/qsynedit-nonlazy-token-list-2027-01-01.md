# 非 lazy 行 token 列表与消费单路径化实施记录（2027-01-01 完成）

## 背景与结论

在 `LineToken` 压缩到 8 字节（`6377888a`）之后，将 `mTokens` 从“绘制/点查 miss 时懒物化”改为非 lazy：`reparseLines`/`reparseAll` 扫描行时在同一趟词法循环里同步写 `mTokens`，并把 auto-indent 括号/else 查找、`getTokenInfoAt`/`getTokenAttr`、非 preedit painter 统一收敛到 `mTokens` / `DocumentLineTokenCursor` 单循环，删除各消费方的 syntaxer/纯文本回退分支。

用户拍板依据是按**绝对耗时与感知尺度**（60Hz 一帧 16.7 ms）评判而非只看相对 ratio：普通编辑和 800 行粘贴的几毫秒总耗时里零点几毫秒增量无感，打开 4–5 MB 文件 `reparseAll` 在 ~100 ms 左右可接受，换来消费端单路径与冷/暖规则一致。

## 中间实现试错（已回退）

- 非 lazy v2（`shared_ptr<LineTokenList>` 每行 `make_shared` + 临时 vector `std::move` 发布，导致 scratch 容量逐行搬空重分配）：`reparseAll` 相对 lazy 1.71×，`putLine` 慢 17%–21% —— 属包装/分配实现问题。
- 在 lazy 缓存下让 `CppFormatter` 直接走“只读不回写”游标：多行 `else` 粘贴回扫大量未缓存新行时游标逐行语法重扫呈 O(N²)，`ifelse` 800 行粘贴从 ~1.94 ms 涨到 ~3.29 ms；formatter 改回文本回退后，在非 lazy 下重新统一游标（此时已解析行已常驻 `mTokens`，无重扫问题）。

## 当前实现的收集优化

`Syntaxer::currentCacheTokenMeta` 供缓存收集专用，去掉了生产无人消费的 `bracketNestingSum` 计算；`CppSyntaxer` 用成员算 `pos/len` + 构造期预建 `TokenId` 表查 `attrSlot`/基础 `tokenType`，把每 token 十几次虚调用压到一次收集接口虚调用；收集器按 `capacity() < hint` 条件 `reserve`；非收敛行用 `mTokens.swap(collected)` 双缓冲复用 QVector 容量。这使 `reparseAll` 从初版非 lazy 统一的 ~115.8 ms 降到 ~101.1 ms（对 lazy 的绝对增量从 +33.2 ms 降到 +15.2 ms）。

具体绝对性能与 `Document` 总内存分解数据见 `docs/profile/qsynedit/qsynedit-nonlazy-token-result.md`。
