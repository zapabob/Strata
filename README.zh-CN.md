# Hakua / Strata 0.11.13

> 本翻译为摘要。完整变更请参阅[英文 README](README.md)。

面向 Windows 的 Strata 分支：本地聊天、文件分析与代理任务。

本版本修复并（在单元测试层面）证明了 light-cone 的记录在案的准确性缺陷：light-cone v2.3
的选择现在与稠密 `qsa_index_kernel` 完全同式评分 — `sum_h ReLU(dot_h) + bias[b]` — 因此
凭 bias 进入稠密 top-K 的块不会再被剪除。wired 引擎已重新构建并覆盖安装到组件上
（清单哈希同步更新 — 本次部署给出的教训），RULER 风格配对评估在非零答案条件下重跑，
Pagoda Bench 与 pelican-bicycle 检查也加入了本分支的记录测量。
`releaseQualified` 保持为 false；无 Windows Authenticode 签名 — 与本分支每个发布相同的
诚实基准。

## 安装与更新

结束进行中的请求，从托盘退出 Strata，并核对 SHA-256 校验值。

{links} - [安装指南](docs/HAKUA_INSTALL.md)
