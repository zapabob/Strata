# Hakua / Strata

[English](README.md) · [日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português do Brasil](README.pt-BR.md)

在本机运行语言模型，通过 **Chat**、终端或本地 API 使用。支持视觉的模型还可以接收图片。**Monitor** 分别显示内存占用、输入处理速度和生成速度。比较性能时，请保持模型、输入、上下文上限、推测解码模式和温度一致。

[版本列表](https://github.com/zapabob/Strata/releases) · [v0.20.0 发布说明](https://github.com/zapabob/Strata/releases/tag/v0.20.0) · [硬件与模型](docs/AI_REFERENCE.md) · [故障排查](docs/TROUBLESHOOTING.md)

## 在 Windows x64 上开始使用

请先确认版本列表中已有 **v0.20.0**，再从下表中选择一个文件。Windows 文件没有数字签名。NVIDIA 驱动和模型权重需另行准备。

| 文件 | 用途与操作 |
| --- | --- |
| [`Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip) | **应用和 CUDA 13.5 引擎**。关闭 Strata，完整解压到路径较短的本地目录，运行 `Start-Strata.cmd`。首次启动时会为当前用户创建副本。 |
| [`Strata-0.20.0-windows-x64-setup.exe`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-0.20.0-windows-x64-setup.exe) | **更新桌面应用**。备份对话和设置，关闭 Strata，然后选择原来的安装目录。引擎需另行安装。 |
| [`Strata-0.20.0-windows-x64-portable.zip`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-0.20.0-windows-x64-portable.zip) | **便携版应用**。将整个压缩包解压到新目录，运行 `strata-desktop.exe`。引擎需另行安装。 |
| [`Strata-glimmer-v0.20.0-windows-x64-cuda135.exe`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-glimmer-v0.20.0-windows-x64-cuda135.exe) | **仅 Muse-Glimmer 引擎**。适用于已有 CUDA 环境的用户。首次安装建议选择 All-in-One 压缩包。 |

打开文件前，请将完整的 SHA-256 值与同一版本的 [`SHA256SUMS`](https://github.com/zapabob/Strata/releases/download/v0.20.0/SHA256SUMS) 中同名文件的记录逐位核对。下面的 PowerShell 示例用于检查 All-in-One 压缩包。

```powershell
Get-FileHash .\Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip -Algorithm SHA256
```

## 开始对话

1. 在 **Models** 中选择兼容的模型，或导入本地 GGUF 文件。检查每块 GPU 的可用显存和系统可用内存。
2. 在 **Chat** 中发送一个简短问题。要附加图片，请在 **Settings** 中选择视觉模型及配套的视觉投影器，再添加图片。
3. 要连接其他应用，请从 **Serving** 复制服务地址和模型 ID。仅在本机使用时，保留 `127.0.0.1`。

## 0.20.0 的混合量化 GGUF 支持

通过 CMake 构建的 Universal 解码器可读取 **37 种张量存储格式**。即使文件名含有 `Q4_K_M`，其中也可能有 `Q6_K` 张量。读取器分别检查每个张量的类型、形状及其在所属分片内的字节范围。

独立的 FP64 解码器抽查文件中已经存储的权重。这项检查无法衡量与量化前原始权重的偏差。完整推理还需要引擎支持模型的架构和变换。对于需要旋转激活向量的 Gyro 或 Prism 模型，请使用支持相应变换的专用引擎。

合并 [Strata 0.2.45](https://github.com/Niko1221/Strata/releases/tag/v0.2.45) 的更新后，可以将基准测试结果导出为 PNG。在统一引擎中，使用 `--tp 0` 按层拆分 Muse-Glimmer。我们将 Hakua 的 C11、C++20 和 CUDA 13.5 实现[与 Strata 和 FP64 参考实现进行比对](engine/tests/muse_glimmer/strata_oracle/README.md)，其中 FP64 覆盖 37 种格式，Strata 官方 CPU 实现覆盖 26 种。

[格式与限制](engine/src/universal_gguf/ORACLE_LAYERS.md) · [复现 FP64 检查](engine/tests/muse_glimmer/FP64_AUDIT.md)

## 终端

将 `strata` 加入 PATH 后，第一条命令可预览关闭 Engram 的 Muse-Glimmer 启动方案，不会启动推理。第二条命令显示服务器状态。

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype off
strata launch --status
```

### Muse-Glimmer 与 Q4D4

日常使用时，在模型设置中将 **DSV4.1 Engram source** 保持为 **Off**。读取本地表时选择 **Local Q8_0**。只有选择 **Hugging Face Q8_0 (range reads)** 才会通过 HTTPS 从固定版本中读取所需的行。服务方可以看到请求的行位置，这些位置取决于你的输入。

请使用单会话和与 Muse 匹配的 mHC 适配器。如果适配器没有内嵌含词元合并优先级的 Q4D4 映射表，请另行指定。将示例中的文件名替换为实际路径，即可预览在线读取方案。

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype hf-q8 --engram-corr "muse-adapter.gguf" --q4d4-map "muse.q4d4"
```

先查看启动方案，确认是否需要下载模型或引擎。准备启动时再去掉 `--plan`。要关闭 Engram，请移除两个文件参数并使用 `--engram-dtype off` 启动。

### 实验选项

- **Muse 常驻 KV（BasinKV）** 默认关闭。`--resident-kv all` 给所有候选页评分，`--resident-kv rotate256` 在每一步为每个注意力头轮流检查最多 256 页。两种模式都采用稀疏注意力，回答可能变化。系统内存中的 INT8 历史记录随上下文增长。请选择单会话和自动或 FP16 KV，关闭推测解码、文本前瞻和 QSA 索引。使用 `--resident-kv off` 恢复常规模式进行对照。
- **光锥选择**在兼容的 QSA 层默认开启，**双随机矩阵残差混合**在兼容的四流层默认开启。要同时关闭这两项，请在启动命令中加入 `--hp-lightcone off --hp-residual off`。

### QSA indexer

[`MGQSA001`](docs/MUSE_MOE4.md#qsa-indexer) 和 `SFQSA002` 是两种不同的可选索引格式。原生引擎 `strata-glimmer` 接受 `--qsa-index FILE`。使用 `SFQSA002` 时请选择单会话，关闭推测解码和文本前瞻。可用同一输入和 `--qsa-index off` 进行对照。

## 构建与验证

在仓库根目录运行 `python tools/check`。在 `app/host` 中依次运行 `npm ci`、`npm run typecheck`、`npm test` 和 `npm run build`。浏览器界面和 GPU 实际推理需分别验证。

[Terminal](docs/TERMINAL_LAUNCH.md) · [从源码安装](docs/SOURCE_INSTALL.md) · [多 GPU 配置](docs/MULTI_GPU.md) · [上游 Strata](https://github.com/Niko1221/Strata) · [MIT 许可证](LICENSE)

模型权重和随附的依赖库各自适用其许可证。
