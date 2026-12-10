# Hakua / Strata 0.11.14

> 本翻译为摘要。完整变更请参阅[英文 README](README.md)。

面向 Windows 的 Strata 分支：本地聊天、文件分析与代理任务。

本版本在引擎中交付 light-cone 的 bias[b] 整合 — 精确选择现在以与稠密 `qsa_index_kernel`
完全相同的公式 (`sum_h ReLU(dot_h) + bias[b]`) 为块评分，单元测试证明其保留带偏置的稠密
top-K 且零假阴性 — 并以完整的测量战役作为支撑：本机至 1M 的 fresh prefill 深度阶梯
(131K 2,790 / 262K 979 / 524K 1,436 / 1M 1,097 tok/s，非单调、264K 起为平台期)，定位真实
瓶颈的 27 相位 GPU 剖析 (PLE 行读取占 59.2%，而非 0.04% 的 QSA 索引器)，I/O 模式与流水线的
A/B 矩阵 (全部慢于默认值，均未采用)，以及实测 89-100× 的 prefix 重用及其在日志中发现的
空闲 RAM 门槛。gr_mix 发散防护早已内置。PhotonMHC 形式验证已在 Windows 上复现。
`releaseQualified` 保持为 false；无 Windows Authenticode 签名 — 与本分支每个发布相同的
诚实基准。

## 安装与更新

结束进行中的请求，从托盘退出 Strata，并核对 SHA-256 校验值。

[Release files](https://github.com/zapabob/Strata/releases/tag/v0.11.14) - [English](README.md) - [日本語](README.ja.md) - [安装指南](docs/HAKUA_INSTALL.md)
