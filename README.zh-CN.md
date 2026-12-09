# Hakua / Strata 0.11.12

> 本翻译为摘要。完整变更请参阅[英文 README](README.md)。

面向 Windows 的 Strata 分支：本地聊天、文件分析与代理任务。

本版本将已保存的基准测试测量结果提升为桌面应用的一等能力：host 提供结果注册表
（`/api/benchmarks`、单文件读取、两文件间的配对统计），新的 Benchmarks 屏幕列出测量结果、
渲染配对统计（配对 t 检验、Cohen's dz、95% 置信区间），并支持将显示内容导出为 JSON 或 CSV。
同一版本加固了 host 的响应头（令牌页面不嵌套任何内容、也不被任何内容嵌套：XFO DENY、CSP
`frame-ancestors 'none'`、nosniff、no-referrer、COOP same-origin），RULER 风格配对评估的
数据已落入 [PR #8925](https://github.com/Niko1221/Strata/pull/8925)（合并探针：4.25 秒 ->
2.15 秒，p = 0.0078，dz = 0.80，约 1.98 倍）。`strata launch --hp-lightcone` 标志路径已
端到端验证。`releaseQualified` 保持为 false；无 Windows Authenticode 签名 — 与本分支每个
发布相同的诚实基准。

## 安装与更新

下方的安装器文件仍为 0.11.11 版 — 本发布为源码与标签；下一次安装器构建将纳入新 host。
结束进行中的请求，从托盘退出 Strata，并核对 SHA-256 校验值。

{links} - [安装指南](docs/HAKUA_INSTALL.md)
