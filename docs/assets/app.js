/**
 * Hakua / Strata v0.15.0 GitHub Pages Application Logic
 * - EN / JA / ZH i18n switcher (persisted in localStorage, auto-detects browser locale)
 * - Quick-start terminal command tabs & clipboard copy toast
 */

const translations = {
  en: {
    nav_features: "Features",
    nav_models: "Models",
    nav_arch: "Architecture",
    nav_downloads: "Downloads",
    nav_github: "GitHub",

    hero_pill: "Hakua Release v0.15.0 · CUDA 13.5 All-in-One + O(1) Fast-Weight KV",
    hero_title: "Native local AI inference on consumer GPUs",
    hero_desc: "Unified CUDA 13.5 engines (15 model families), Cleanroom O(1) Fast-Weight KV-Cache with fail-closed SPILL, Cleanroom Oracle Reference Suite, DSV4.1 Engram Bridge for Muse-Glimmer / GLM-5.4 / Qwen4, and Grammar MoE routing in both GUI and CLI.",
    hero_download: "Download CUDA 13.5 All-in-One (v0.15.0)",
    hero_portable: "Setup / Portable & SHA-256",
    hero_github: "View on GitHub",

    panel_title: "Hakua v0.15.0 Snapshot",
    stat_release: "Current Hakua Release",
    stat_families: "Unified CUDA 13.5 Engines",
    stat_kv: "Fast-Weight + Fail-Closed SPILL",
    stat_aio: "All-in-One Win x64 Bundle",

    tab_pwsh: "PowerShell",
    tab_sha: "Verify SHA-256",
    tab_cli: "CLI Flags",
    copy_btn: "Copy",
    copied_toast: "Copied to clipboard!",

    feat_pill: "What's New in v0.15.0",
    feat_title: "Cleanroom verification, O(1) KV, and All-in-One CUDA 13.5",
    feat_desc: "Built on upstream Strata v0.2.42 with unified flash_next & q4_lite CUDA 13.5 engines verified on RTX 3080 (sm_86) and RTX 5060 Ti (sm_120).",

    f1_title: "O(1) Fast-Weight KV-Cache & SPILL",
    f1_desc: "Cleanroom MIT C++/CUDA O(1) Fast-Weight KV-Cache with fail-closed SPILL wired across all 15 unified & standalone engines (--fast-weight-kv, --fast-weight-kv-selftest; max_cuda_w_diff=7.451e-09).",
    f2_title: "Cleanroom Oracle Reference Suite",
    f2_desc: "Python, C11, C++20, and CUDA 13.5 Tensor Core reference suite in tools/oracle/ covering GSO/RSQ, DFlash2, MTP, QSA, DSA, Loop, FlashAttention-4, CHiPS, Q4-Lite, GLM-5.4, Muse-Glimmer, and NemoChonk.",
    f3_title: "DSV4.1 BF16 / Q8_0 Engram Bridge",
    f3_desc: "Wired ds4_to_qwen4_engram conversion into GUI Advanced Settings and CLI (--engram-bridge bf16|q8, --engram-corr, --dsv41-shard3) for Muse-Glimmer 1.5 30B, GLM-5.4, and Qwen4.",
    f4_title: "Grammar MoE Routing",
    f4_desc: "Added terminal/serve/grammar_moe.py with --grammar-moe and --grammar-moe-experts (json, code, math, tool, or custom name=path.gbnf) selectable in both GUI and CLI.",
    f5_title: "Unified CUDA 13.5 All-in-One ZIP",
    f5_desc: "Bundles both v0.15.0 flash_next (14 families) and q4_lite (15 families) unified strata.exe builds plus CUDA 13.5 runtime DLLs (cudart64_13, cublas64_13, cublasLt64_13).",
    f6_title: "Localization, Feed Fallback & E2E",
    f6_desc: "Fixed 10-locale UI copy bugs, added Ed25519-verified HTTP 404 fallback to upstream strata-feed.json, fixed NSIS /S silent install exit code 2, and passed 5-route Playwright E2E with 0 errors.",

    models_pill: "15 Model Families",
    models_title: "Unified catalog across local & API models",
    models_desc: "Run flagship native CUDA 13.5 families side by side with the zero-dependency Universal GGUF runner and direct OpenAI / Claude API connections.",
    th_family: "Model Family",
    th_arch: "Architecture / Quants",
    th_notes: "Key Capabilities",
    m_glm54: "Native CUDA 13.5, DSV4.1 Engram Bridge, DFlash2 DF2P, O(1) Fast-Weight KV, glm4 pre-tokenizer.",
    m_dsv41: "Both runners retained, --gpu-mode peer asymmetric multi-GPU, --decode-graphs, O(1) Fast-Weight KV.",
    m_nemo: "Full v0.2.42 catalog integration, native GPU routing, Oracle suite verified.",
    m_muse: "DSV4.1 Engram Bridge, Roofline multi-GPU auto-rebalancing, quality-guarded Top-2, optional Julietta draft.",
    m_qwen: "DSV4.1 Engram Bridge (q4_lite), PLE, thinking/effort controls, DFlash2 packs, native QSA indexer.",
    m_others: "Shared chat model picker, Grammar MoE routing, per-model serving settings, O(1) Fast-Weight KV.",
    m_univ: "Runtime AVX-512 / AVX2 / scalar dispatch paired with the Cleanroom Oracle Reference Suite.",

    arch_pill: "System Architecture",
    arch_title: "Desktop shell, Control runtime, and native engines",
    arch_desc: "Process isolation keeps UI responsiveness, Hub downloads, local memory guards, and GPU inference cleanly decoupled.",
    arch_l1_title: "Host GUI & Desktop Shell",
    arch_l1_desc: "Tauri + React + Vite desktop app with unified local/API model picker, Engram Bridge & Grammar MoE controls, WebRTC camera capture, Ogg Opus read-aloud, and full OpenAI/Claude context windows.",
    arch_l2_title: "Strata Control, Hub & Hakua Memory",
    arch_l2_desc: "Desktop Hub downloads, Ed25519 feed fallback, Engram Bridge & Grammar MoE orchestration, OpenAI/Anthropic-compatible localhost API, and epistemic-guarded local memory.",
    arch_l3_title: "Unified CUDA 13.5 & Cleanroom Oracle Engines",
    arch_l3_desc: "Unified flash_next & q4_lite CUDA 13.5 runners (15 families, sm_86 + sm_120) with O(1) Fast-Weight KV-Cache, DFlash2, Engram, Research Guards, and Python/C11/C++20/CUDA Oracle verification.",

    dl_pill: "Distribution & Verification",
    dl_title: "Download Hakua / Strata v0.15.0",
    dl_desc: "Compare every download against SHA256SUMS before running. The All-in-One ZIP bundles both CUDA 13.5 engines; the standalone installer and portable ZIP install engines via Settings → Update engine.",
    d1_badge: "Recommended · CUDA 13.5 Bundled",
    d1_title: "Windows All-in-One ZIP (978.3 MiB)",
    d1_desc: "Bundles both unified CUDA 13.5 engines (flash_next + q4_lite) and CUDA 13.5 runtime DLLs. Extract to a short local path and run Start-Strata.cmd.",
    d1_btn: "Download All-in-One ZIP",
    d2_badge: "Installer · 124.2 MiB",
    d2_title: "Windows Per-User Setup",
    d2_desc: "Run Strata-0.15.0-windows-x64-setup.exe (silent /S fixed), then open Strata and install your GPU engine via Settings → Update engine.",
    d2_btn: "Download setup.exe",
    d3_badge: "Portable · 214.1 MiB",
    d3_title: "Windows Portable ZIP",
    d3_desc: "Extract Strata-0.15.0-windows-x64-portable.zip into a fresh local folder and launch Strata\\strata-desktop.exe. Ubuntu 24.04 builds via tools/release/build_ubuntu.py.",
    d3_btn: "Download portable.zip",
    dl_notice: "Manual builds are unsigned; back up settings and chats before updating, verify SHA256SUMS on GitHub Releases, and install GPU drivers & model weights separately.",
    footer_text: "Hakua / Strata Fork · ASI_ACCEL. Source, release notes, and verification logs are published on GitHub."
  },

  ja: {
    nav_features: "特徴",
    nav_models: "対応モデル",
    nav_arch: "構成",
    nav_downloads: "ダウンロード",
    nav_github: "GitHub",

    hero_pill: "Hakua リリース v0.15.0 · CUDA 13.5 All-in-One + O(1) Fast-Weight KV",
    hero_title: "コンシューマGPUで動かすネイティブAI推論",
    hero_desc: "全15ファミリ対応の統合 CUDA 13.5 エンジンに、Fail-Closed SPILL 付き Cleanroom O(1) Fast-Weight KV-Cache、Cleanroom Oracle 検証スイート、Muse-Glimmer / GLM-5.4 / Qwen4 向け DSV4.1 Engram Bridge、GUI/CLI 両対応の Grammar MoE ルーティングを搭載。",
    hero_download: "CUDA 13.5 All-in-One ZIP (v0.15.0)",
    hero_portable: "Setup / Portable & SHA-256",
    hero_github: "GitHub を見る",

    panel_title: "Hakua v0.15.0 スナップショット",
    stat_release: "現在の Hakua リリース",
    stat_families: "統合 CUDA 13.5 エンジン",
    stat_kv: "Fast-Weight + Fail-Closed SPILL",
    stat_aio: "All-in-One Win x64 同梱版",

    tab_pwsh: "PowerShell",
    tab_sha: "SHA-256検証",
    tab_cli: "CLIフラグ",
    copy_btn: "コピー",
    copied_toast: "クリップボードにコピーしました",

    feat_pill: "v0.15.0 の新機能",
    feat_title: "Cleanroom 検証・O(1) KV・CUDA 13.5 All-in-One",
    feat_desc: "上流 Strata v0.2.42 を基盤に、RTX 3080 (sm_86) と RTX 5060 Ti (sm_120) で実機検証済みの統合 flash_next / q4_lite CUDA 13.5 エンジンを収録。",

    f1_title: "O(1) Fast-Weight KV-Cache & SPILL",
    f1_desc: "全15種の統合＆単体エンジンへ MIT ライセンスの Cleanroom C++/CUDA O(1) Fast-Weight KV-Cache と Fail-Closed SPILL を実装（--fast-weight-kv / 実機 max_cuda_w_diff=7.451e-09）。",
    f2_title: "Cleanroom Oracle 検証スイート",
    f2_desc: "tools/oracle/ に Python / C11 / C++20 / CUDA 13.5 Tensor Core の参照実装を整備。GSO/RSQ・DFlash2・MTP・QSA・DSA・Loop・FA-4・GLM-5.4・Muse-Glimmer・NemoChonk 等を横断検証。",
    f3_title: "DSV4.1 BF16 / Q8_0 Engram Bridge",
    f3_desc: "ds4_to_qwen4_engram 変換回路を GUI 上級設定と CLI（--engram-bridge bf16|q8 / --engram-corr / --dsv41-shard3）へ統合。Muse-Glimmer 1.5 30B・GLM-5.4・Qwen4 に対応。",
    f4_title: "Grammar MoE ルーティング",
    f4_desc: "terminal/serve/grammar_moe.py を追加し、--grammar-moe / --grammar-moe-experts（json / code / math / tool / カスタム GBNF）を GUI・CLI 両方で選択可能に。",
    f5_title: "統合 CUDA 13.5 All-in-One ZIP",
    f5_desc: "v0.15.0 の flash_next（14ファミリ）と q4_lite（15ファミリ）統合 strata.exe および CUDA 13.5 ランタイム DLL 一式を 978.3 MiB に同梱。",
    f6_title: "多言語修正・Feed フォールバック・E2E",
    f6_desc: "10言語のUI文言バグ修正、Ed25519署名検証付きの上流 strata-feed.json 404フォールバック、NSIS /S サイレント導入修正、Playwright 5ルート E2E 0エラーを達成。",

    models_pill: "全15モデルファミリ",
    models_title: "ローカル推論と API をひとつのカタログで",
    models_desc: "ネイティブ CUDA 13.5 ファミリ群、依存ゼロの Universal GGUF ランナー、OpenAI / Claude 直接接続を共通ピッカーで切り替えられます。",
    th_family: "モデルファミリ",
    th_arch: "アーキテクチャ / 量子化",
    th_notes: "主な特徴",
    m_glm54: "ネイティブ CUDA 13.5、DSV4.1 Engram Bridge、DFlash2 DF2P、O(1) Fast-Weight KV、glm4 プリトークナイザー。",
    m_dsv41: "両ランナー維持、--gpu-mode peer 非対称マルチGPU、--decode-graphs、O(1) Fast-Weight KV 対応。",
    m_nemo: "v0.2.42 カタログ統合、ネイティブ GPU ルーティング、Oracle スイート検証済み。",
    m_muse: "DSV4.1 Engram Bridge、Roofline マルチGPU自動リバランス、品質ガード付き Top-2、Julietta ドラフト。",
    m_qwen: "DSV4.1 Engram Bridge（q4_lite）、PLE、Thinking / Effort 制御、DFlash2、ネイティブ QSA インデクサ。",
    m_others: "共通チャットモデルピッカー、Grammar MoE ルーティング、モデル別サービング設定、O(1) Fast-Weight KV。",
    m_univ: "AVX-512 / AVX2 / スカラー実行時ディスパッチと Cleanroom Oracle 参照スイートを連携。",

    arch_pill: "システム構成",
    arch_title: "デスクトップ・Control・ネイティブエンジンの3層分離",
    arch_desc: "プロセス分離により、UI 応答性・Hub ダウンロード・記憶ガード・GPU 推論をクリーンに独立運用します。",
    arch_l1_title: "Host GUI & デスクトップシェル",
    arch_l1_desc: "Tauri + React + Vite アプリ。ローカル/API共通ピッカー、Engram Bridge・Grammar MoE設定、WebRTCカメラ撮影、Ogg Opus読み上げ、OpenAI/Claudeフルコンテキスト対応。",
    arch_l2_title: "Strata Control・Hub & はくあ記憶",
    arch_l2_desc: "Desktop Hub ダウンロード、Ed25519 フィードフォールバック、Engram Bridge / Grammar MoE 制御、ローカル API、Epistemic Guard 付きローカル記憶。",
    arch_l3_title: "統合 CUDA 13.5 & Cleanroom Oracle エンジン",
    arch_l3_desc: "flash_next & q4_lite 統合 CUDA 13.5 ランナー（全15ファミリ・sm_86 + sm_120）に O(1) Fast-Weight KV、DFlash2、Engram、Research Guards、Oracle 検証を統合。",

    dl_pill: "配布 & 検証",
    dl_title: "Hakua / Strata v0.15.0 ダウンロード",
    dl_desc: "実行前に必ず SHA256SUMS と照合してください。All-in-One ZIP には CUDA 13.5 エンジン2種とランタイム DLL が同梱済みです（単体版は Settings → Update engine で導入）。",
    d1_badge: "推奨 · CUDA 13.5 同梱",
    d1_title: "Windows All-in-One ZIP (978.3 MiB)",
    d1_desc: "統合 CUDA 13.5 エンジン（flash_next + q4_lite）と CUDA 13.5 ランタイム DLL を同梱。短いローカルパスへ展開して Start-Strata.cmd を実行してください。",
    d1_btn: "All-in-One ZIP をダウンロード",
    d2_badge: "インストーラー · 124.2 MiB",
    d2_title: "Windows インストーラー",
    d2_desc: "Strata-0.15.0-windows-x64-setup.exe（/S サイレント導入修正済み）を実行し、起動後に Settings → Update engine から GPU エンジンを導入します。",
    d2_btn: "setup.exe をダウンロード",
    d3_badge: "ポータブル · 214.1 MiB",
    d3_title: "Windows ポータブル ZIP",
    d3_desc: "Strata-0.15.0-windows-x64-portable.zip を新しいフォルダへ展開して Strata\\strata-desktop.exe を起動。Ubuntu 24.04 は tools/release/build_ubuntu.py でビルド可能。",
    d3_btn: "portable.zip をダウンロード",
    dl_notice: "手動ビルドのためコード署名は未付与です。更新前に設定とチャット履歴をバックアップし、GitHub Releases の SHA256SUMS を確認のうえ、GPU ドライバとモデル重みを別途導入してください。",
    footer_text: "Hakua / Strata フォーク · ASI_ACCEL。ソースコード・リリースノート・検証ログは GitHub で公開しています。"
  },

  zh: {
    nav_features: "核心特性",
    nav_models: "支持模型",
    nav_arch: "系统架构",
    nav_downloads: "下载",
    nav_github: "GitHub",

    hero_pill: "Hakua 发布 v0.15.0 · CUDA 13.5 All-in-One + O(1) Fast-Weight KV",
    hero_title: "消费级 GPU 上的原生本地 AI 推理",
    hero_desc: "内置覆盖 15 个模型家族的统一 CUDA 13.5 引擎、带 Fail-Closed SPILL 的 Cleanroom O(1) Fast-Weight KV-Cache、Cleanroom Oracle 参考验证套件、面向 Muse-Glimmer / GLM-5.4 / Qwen4 的 DSV4.1 Engram Bridge，以及 GUI/CLI 双端 Grammar MoE 路由。",
    hero_download: "下载 CUDA 13.5 All-in-One (v0.15.0)",
    hero_portable: "安装程序 / 便携版与 SHA-256",
    hero_github: "查看 GitHub",

    panel_title: "Hakua v0.15.0 概览",
    stat_release: "当前 Hakua 版本",
    stat_families: "统一 CUDA 13.5 引擎",
    stat_kv: "Fast-Weight + Fail-Closed SPILL",
    stat_aio: "All-in-One Win x64 整合包",

    tab_pwsh: "PowerShell",
    tab_sha: "校验 SHA-256",
    tab_cli: "CLI 参数",
    copy_btn: "复制",
    copied_toast: "已复制到剪贴板！",

    feat_pill: "v0.15.0 新特性",
    feat_title: "Cleanroom 验证、O(1) KV 与 CUDA 13.5 整合版",
    feat_desc: "基于上游 Strata v0.2.42，并在 RTX 3080 (sm_86) 与 RTX 5060 Ti (sm_120) 上完成统一 flash_next 与 q4_lite CUDA 13.5 引擎实机验证。",

    f1_title: "O(1) Fast-Weight KV-Cache 与 SPILL",
    f1_desc: "面向全部 15 个统一及独立引擎实现 MIT 协议 Cleanroom C++/CUDA O(1) Fast-Weight KV-Cache 与 Fail-Closed SPILL（--fast-weight-kv；实机 max_cuda_w_diff=7.451e-09）。",
    f2_title: "Cleanroom Oracle 参考验证套件",
    f2_desc: "在 tools/oracle/ 提供 Python / C11 / C++20 / CUDA 13.5 Tensor Core 参考实现，覆盖 GSO/RSQ、DFlash2、MTP、QSA、DSA、Loop、FA-4、GLM-5.4、Muse-Glimmer 与 NemoChonk。",
    f3_title: "DSV4.1 BF16 / Q8_0 Engram Bridge",
    f3_desc: "将 ds4_to_qwen4_engram 转换接入 GUI 高级设置与 CLI（--engram-bridge bf16|q8、--engram-corr、--dsv41-shard3），支持 Muse-Glimmer 1.5 30B、GLM-5.4 与 Qwen4。",
    f4_title: "Grammar MoE 路由",
    f4_desc: "新增 terminal/serve/grammar_moe.py，支持在 GUI 与 CLI 中启用 --grammar-moe 与 --grammar-moe-experts（json、code、math、tool 或自定义 GBNF）。",
    f5_title: "统一 CUDA 13.5 All-in-One ZIP",
    f5_desc: "978.3 MiB 整合包同时内置 v0.15.0 flash_next（14 家族）与 q4_lite（15 家族）统一 strata.exe 及 CUDA 13.5 运行时 DLL。",
    f6_title: "多语言修复、Feed 回退与 E2E",
    f6_desc: "修复 10 种语言 UI 文案问题、新增保留 Ed25519 验签的上游 strata-feed.json 404 回退、修复 NSIS /S 静默安装退出码 2，并通过 5 路由 Playwright E2E 零报错测试。",

    models_pill: "15 个模型家族",
    models_title: "本地原生与云端 API 统一目录",
    models_desc: "在统一模型选择器中无缝切换原生 CUDA 13.5 引擎、零依赖 Universal GGUF 运行器以及 OpenAI / Claude 直连。",
    th_family: "模型家族",
    th_arch: "架构 / 量化",
    th_notes: "核心能力",
    m_glm54: "原生 CUDA 13.5、DSV4.1 Engram Bridge、DFlash2 DF2P、O(1) Fast-Weight KV、glm4 预分词器。",
    m_dsv41: "保留双运行器，支持 --gpu-mode peer 非对称多卡、--decode-graphs 与 O(1) Fast-Weight KV。",
    m_nemo: "完整 v0.2.42 目录集成、原生 GPU 路由与 Oracle 套件验证。",
    m_muse: "DSV4.1 Engram Bridge、Roofline 多卡自动平衡、质量保护 Top-2 与可选 Julietta 草稿。",
    m_qwen: "DSV4.1 Engram Bridge（q4_lite）、PLE、思考/Effort 控制、DFlash2 包与原生 QSA 索引器。",
    m_others: "共享聊天模型选择器、Grammar MoE 路由、分模型服务配置与 O(1) Fast-Weight KV。",
    m_univ: "运行时 AVX-512 / AVX2 / 标量分发，配合 Cleanroom Oracle 参考套件验证。",

    arch_pill: "系统架构",
    arch_title: "桌面外壳、Control 运行时与原生引擎三层解耦",
    arch_desc: "进程隔离确保界面流畅、Hub 下载、本地记忆保护与 GPU 推理互不干扰。",
    arch_l1_title: "Host GUI 与桌面外壳",
    arch_l1_desc: "Tauri + React + Vite 桌面应用，集成统一模型选择器、Engram Bridge 与 Grammar MoE 控制、WebRTC 拍照视觉、Ogg Opus 朗读与完整 OpenAI/Claude 上下文。",
    arch_l2_title: "Strata Control、Hub 与 Hakua 记忆",
    arch_l2_desc: "桌面 Hub 下载、Ed25519 源回退、Engram Bridge 与 Grammar MoE 编排、兼容 OpenAI/Anthropic 的本地 API 与带认知守卫的本地记忆。",
    arch_l3_title: "统一 CUDA 13.5 与 Cleanroom Oracle 引擎",
    arch_l3_desc: "flash_next 与 q4_lite 统一 CUDA 13.5 运行器（15 家族，sm_86 + sm_120），集成 O(1) Fast-Weight KV、DFlash2、Engram、研究保护与 Oracle 验证。",

    dl_pill: "分发与校验",
    dl_title: "下载 Hakua / Strata v0.15.0",
    dl_desc: "运行前请务必对照 SHA256SUMS 校验文件。All-in-One ZIP 已内置两套 CUDA 13.5 引擎；独立安装版与便携版请在 Settings → Update engine 中安装引擎。",
    d1_badge: "推荐 · 内置 CUDA 13.5",
    d1_title: "Windows All-in-One ZIP (978.3 MiB)",
    d1_desc: "内置统一 CUDA 13.5 引擎（flash_next + q4_lite）及 CUDA 13.5 运行时 DLL。解压至较短本地路径并运行 Start-Strata.cmd。",
    d1_btn: "下载 All-in-One ZIP",
    d2_badge: "安装程序 · 124.2 MiB",
    d2_title: "Windows 安装程序",
    d2_desc: "运行 Strata-0.15.0-windows-x64-setup.exe（已修复 /S 静默安装），启动后在 Settings → Update engine 安装 GPU 引擎。",
    d2_btn: "下载 setup.exe",
    d3_badge: "便携版 · 214.1 MiB",
    d3_title: "Windows 便携压缩包",
    d3_desc: "将 Strata-0.15.0-windows-x64-portable.zip 解压至新目录并运行 Strata\\strata-desktop.exe。Ubuntu 24.04 可使用 tools/release/build_ubuntu.py 构建。",
    d3_btn: "下载 portable.zip",
    dl_notice: "手动构建版本未附带代码签名；升级前请备份设置与聊天记录、核对 GitHub Releases 中的 SHA256SUMS，并单独安装 GPU 驱动与模型权重。",
    footer_text: "Hakua / Strata 分支 · ASI_ACCEL。源码、发布说明与验证日志均公开于 GitHub。"
  }
};

const terminalCommands = {
  pwsh: "Start-Process https://github.com/zapabob/Strata/releases/tag/v0.15.0",
  sha: "Get-FileHash Strata-All-in-One-v0.15.0-windows-x64-cuda135.zip -Algorithm SHA256",
  cli: "strata --fast-weight-kv --engram-bridge bf16 --grammar-moe"
};

function applyLanguage(lang) {
  const dict = translations[lang] || translations.en;
  document.documentElement.lang = lang;
  document.querySelectorAll("[data-i18n]").forEach((el) => {
    const key = el.getAttribute("data-i18n");
    if (dict[key]) {
      el.textContent = dict[key];
    }
  });
  const selector = document.getElementById("lang-selector");
  if (selector && selector.value !== lang) {
    selector.value = lang;
  }
  try {
    localStorage.setItem("strata_docs_lang", lang);
  } catch (_) {}
}

function detectInitialLang() {
  try {
    const saved = localStorage.getItem("strata_docs_lang");
    if (saved && translations[saved]) return saved;
  } catch (_) {}
  const nav = (navigator.language || "en").toLowerCase();
  if (nav.startsWith("ja")) return "ja";
  if (nav.startsWith("zh")) return "zh";
  return "en";
}

function showToast() {
  const toast = document.getElementById("copy-toast");
  if (!toast) return;
  toast.classList.add("show");
  clearTimeout(window.__toastTimer);
  window.__toastTimer = setTimeout(() => toast.classList.remove("show"), 2200);
}

document.addEventListener("DOMContentLoaded", () => {
  applyLanguage(detectInitialLang());

  const langSelector = document.getElementById("lang-selector");
  if (langSelector) {
    langSelector.addEventListener("change", (e) => applyLanguage(e.target.value));
  }

  const cmdEl = document.getElementById("terminal-cmd");
  document.querySelectorAll(".term-tab").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.querySelectorAll(".term-tab").forEach((b) => b.classList.remove("active"));
      btn.classList.add("active");
      const key = btn.getAttribute("data-tab");
      if (cmdEl && terminalCommands[key]) {
        cmdEl.textContent = terminalCommands[key];
      }
    });
  });

  const copyBtn = document.getElementById("copy-cmd-btn");
  if (copyBtn && cmdEl) {
    copyBtn.addEventListener("click", async () => {
      try {
        await navigator.clipboard.writeText(cmdEl.textContent.trim());
        showToast();
      } catch (_) {
        const range = document.createRange();
        range.selectNodeContents(cmdEl);
        const sel = window.getSelection();
        sel.removeAllRanges();
        sel.addRange(range);
        document.execCommand("copy");
        sel.removeAllRanges();
        showToast();
      }
    });
  }
});
