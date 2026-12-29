# Hakua / Strata

[English](README.md) · [日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português (Brasil)](README.pt-BR.md) · [简体中文](README.zh-CN.md)

在本机运行 AI 模型，在 **Chat** 中提问，并在 **Monitor** 中查看内存占用和生成速度。其他应用可通过本机兼容 OpenAI 或 Anthropic 的 API 连接。

[下载](https://github.com/zapabob/Strata/releases) · [v0.17.0 发布说明](_docs/RELEASE_NOTES_v0.17.0.md) · [故障排查](docs/TROUBLESHOOTING.md)

## v0.17.0 更新亮点

- **4-Token 步进双曲插值 + HorizonKV `SBOX-8` 稀疏 O(1) KV + `SalienceNeedleVault`**：采用闭式相位对齐 4-Token 双曲插值（`Z_4` / `M_4`，插值误差从质心法的 **2.17×10⁻²** 降至 **4.41×10⁻¹⁰**，降低 **4.9×10⁷ 倍**），接入精确钉住中段数字与标识符的 4 路组相联 `SalienceNeedleVault`，并集成 Cleanroom MIT HorizonKV `QBox × KBox`（`SBOX-8`）双通道固定预算稀疏召回与主机内存 INT8 冷环（`ri=16` 交错刷新、`</think>` 墓碑回收，RTX 3080 与 RTX 5060 Ti 实测连续 3 次 GPU Rebase **显存增长 0 B**）。

- **完整三方合并上游 (`Niko1221/Strata` v0.2.44 / 引擎 0.1.96)**：集成全平台原生 **Hy4.1-Flash GGUF**（CUDA / HIP / Metal / SYCL、DFly2.1 + Vision、30×512 SWA 环形 KV、4K–1M 上下文、`--parallel`）、**NemoChonk GSQ-RCO** CUDA Stage 1 & 2 优化及 TUI/CLI 下载修复，同时完整保留 Hakua 全部自研特性并对齐上游 API。
- **DSV4.1 Engram (N-gram) 全链路 GUI & CLI 接线（GLM-5.4 / Meta Glimmer / Qwen4）**：将 `DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file` 与 BF16 Engram 表端到端接入 C++ 引擎、桌面 GUI（`NativeSettings`）及 CLI（`--engram-dtype`、`--dsv41-shard3` / `--ngram-table`、`--engram-corr`）。
- **O(1) 检索 + Prefill 阶段读取延迟隐藏**：4 路组相联严格 O(1) 有界缓存 + 常驻工作线程 + 非阻塞 CUDA H2D 流将 Engram 读取延迟 **100.0%** 隐藏于 Layer 0 Prefill GEMM 之后（暴露等待 **0 µs**，热缓存 **512/512** 命中，RTX 3080 与 RTX 5060 Ti 实测逐比特一致）。
- **Cleanroom MIT CUDA 13.5 / C++20 工具集与新版 Oracle GGUF (`tools/`)**：新增 RTX 3080 (`sm_86`) 软件 **MXFP4/NVFP4** 推理层（Decode **201.5 / 279.1 GB/s**，Prefill **69.9 TFLOPS**）、1-SM **GPU Soft-MCU**（**6.92×–8.09×** 加速）、**Total-O(1) 分层 KV**、RTX 3080 FP16-accum **105.8 TFLOPS** 及改版 **Oracle GGUF**。

## 选择 Windows x64 安装包

v0.17.0 桌面版未签名。更新前请备份聊天记录和设置。请先查阅[硬件要求](docs/AI_REFERENCE.md)和[模型大小](docs/MODELS.md)。GPU 驱动与模型权重需单独安装和下载。

| 安装包 | 启动方式 |
| --- | --- |
| `Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip` | 解压到较短的本地路径，关闭正在运行的 Strata，运行 `Start-Strata.cmd`。 |
| `Strata-0.19.0-windows-x64-setup.exe` | 为当前 Windows 账户运行安装程序，然后打开 Strata。 |
| `Strata-0.19.0-windows-x64-portable.zip` | 解压到新文件夹，打开 `Strata\strata-desktop.exe`。 |

打开安装包前，请从同一版本下载 `SHA256SUMS`。在下载文件夹中打开 PowerShell，运行对应的命令，并将完整的 **Hash** 值与同名文件条目核对。

```powershell
Get-FileHash .\Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip -Algorithm SHA256
Get-FileHash .\Strata-0.19.0-windows-x64-setup.exe -Algorithm SHA256
Get-FileHash .\Strata-0.19.0-windows-x64-portable.zip -Algorithm SHA256
```

## Ubuntu 24.04 x86_64

Ubuntu 安装包不包含在 v0.17.0 版本中；请在 Ubuntu 24.04 上使用 `tools/release/build_ubuntu.py` 构建。Ubuntu 的 All-in-One 压缩包包含浏览器界面、Node、Control 以及两个 CUDA 13.5 引擎。请安装兼容的 NVIDIA 驱动，并从同一版本下载压缩包和 `SHA256SUMS`。在下载文件夹中运行以下命令。

```sh
archive=Strata-All-in-One-v0.17.0-ubuntu-x86_64-cuda135.tar.gz
grep -F "  $archive" SHA256SUMS | sha256sum --check --strict - &&
mkdir strata-0.17.0 &&
tar -xzf "$archive" -C strata-0.17.0 &&
./strata-0.17.0/start-strata.sh
```

在本机浏览器中打开 `http://127.0.0.1:8791`。使用 Strata 期间请保持终端开启，按 Ctrl+C 可停止服务器。模型需另行下载。

## 开始对话

1. 使用独立安装程序或便携版 ZIP 时，在 **Settings → Update engine** 中获取适合当前 GPU 的引擎。各版本都可在 **Models** 中选择兼容的模型。在 **Settings** 中调整模型偏好，或[将工作分配到多块 GPU](docs/MULTI_GPU.md)。
2. 在 **Chat** 中发送简短消息。询问图片时，请选择视觉模型并点击 **+ → Take a photo**。等待出现预览后再点击 **Capture**。如果摄像头失败，可尝试 **Flip camera**。照片以 JPEG 格式附加。
3. 在 **Monitor** 中查看内存占用和请求历史。如需连接其他应用，打开 **Serving** 并复制接口地址。仅限本机访问时请保留 `127.0.0.1`。

## 运行 GUI 回归测试

请使用 Node 24.22.3 以及 Edge 或 Chromium。在 `app/host` 目录中打开 PowerShell 并运行以下命令。

```powershell
npm ci
npm run typecheck
npm run build
node tests/browser/camera-capture.mjs
node tests/browser/hakua-nav-regression.mjs
npm run serve
```

保持主机运行。在另一个终端中进入 `app/host`，运行 `node scripts/pw-real-e2e.mjs`。如果主机地址不是 `http://127.0.0.1:8791`，请设置 `STRATA_URL`。

Playwright 会检查 Chat、Models、Settings、Monitor 和 Serving 界面，以及 Hakua 聊天和使用模拟视频流的摄像头拍照。真实 GPU 推理需另行验证。请参阅 [GLM-5.4 实验性 CUDA 测试](engine/tests/glm54/README.md)。仅检查 DFlash2 包无法验证推测解码。

[命令行](docs/TERMINAL_LAUNCH.md) · [从源码安装](docs/SOURCE_INSTALL.md) · [上游 Strata](https://github.com/Niko1221/Strata) · [MIT 许可证](LICENSE)

模型许可证另行适用。
