/**
 * Hakua / Strata v0.17.0 GitHub Pages Application Logic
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

    hero_pill: "Hakua Release v0.17.0 · Upstream v0.2.44 + Total-O(1) KV & Soft-MCU",
    hero_title: "Native local AI inference on consumer GPUs",
    hero_desc: "Three-way upstream sync (v0.2.44 / engine 0.1.96), DSV4.1 Engram end-to-end wiring with O(1) prefill-hidden read overlap, strict Total-O(1) hierarchical KV, GPU-resident Soft-MCU, and sanctioned RTX 3080 sm_86 MXFP4/NVFP4 support.",
    hero_download: "Download CUDA 13.5 All-in-One (v0.17.0)",
    hero_portable: "Setup / Portable & SHA-256",
    hero_github: "View on GitHub",

    panel_title: "Hakua v0.17.0 Snapshot",
    stat_release: "Current Hakua Release",
    stat_upstream: "Synced Upstream (0.1.96)",
    stat_kv: "Hierarchical KV + Soft-MCU",
    stat_aio: "All-in-One Win x64 Bundle",

    tab_pwsh: "PowerShell",
    tab_sha: "Verify SHA-256",
    tab_cli: "CLI Flags",
    copy_btn: "Copy",
    copied_toast: "Copied to clipboard!",

    feat_pill: "What's New in v0.17.0",
    feat_title: "Upstream v0.2.44 sync, Total-O(1) KV, Soft-MCU & sm_86 FP4",
    feat_desc: "Cleanroom CUDA 13.5 / C++20 engineering suite verified across unified flash_next and q4_lite engines on RTX 3080 (sm_86) and RTX 5060 Ti (sm_120).",

    f1_title: "Three-Way Upstream v0.2.44 Sync",
    f1_desc: "Synced with upstream Strata v0.2.44 and engine 0.1.96 while preserving all Hakua multi-GPU, memory, and CUDA 13.5 extensions across desktop and terminal.",
    f2_title: "Strict Total-O(1) Hierarchical KV",
    f2_desc: "Strict Total-O(1) hierarchical KV-cache with live GPU --fast-weight-kv-selftest verified on both flash_next and q4_lite (diff_reuse=4, decision=serve_o1, max_cuda_w_diff=7.451e-09).",
    f3_title: "GPU-Resident Soft-MCU & sm_86 Unlock",
    f3_desc: "Cleanroom CUDA 13.5 / C++20 suite introducing GPU-resident Soft-MCU, MXFP4/NVFP4 sm_86 compatibility, and sanctioned RTX 3080 sm_86 unlock.",
    f4_title: "DSV4.1 Engram E2E & O(1) Overlap",
    f4_desc: "End-to-end DSV4.1 Engram wiring for GLM-5.4, Muse-Glimmer, and Qwen4 paired with O(1) prefill-hidden Engram read overlap to hide table-lookup latency.",
    f5_title: "Revised Oracle Reference Suite",
    f5_desc: "Updated tools/oracle/ GGUF / C11 / C++20 / CUDA 13.5 suite adding sm86_fp4_compat_needed, engram_bridge_eligible, o1_prefill_engram_plan, and is_engram_q8_standalone.",
    f6_title: "Verified All-in-One CUDA 13.5 ZIP",
    f6_desc: "999.9 MiB bundle with flash_next + q4_lite (sm_86 + sm_120) and CUDA 13.5 runtime DLLs; self-verifies portable ZIP on first start and passes 13-step --self-test & /S overwrite.",

    models_pill: "Unified Model Catalog",
    models_title: "Local native CUDA 13.5 & API models side by side",
    models_desc: "Run flagship native CUDA 13.5 families on RTX 30/40/50 series alongside the zero-dependency Universal GGUF runner and direct OpenAI / Claude API connections.",
    th_family: "Model Family",
    th_arch: "Architecture / Quants",
    th_notes: "Key Capabilities",
    m_glm54: "DSV4.1 Engram E2E + O(1) prefill-hidden overlap, DFlash2 DF2P, Total-O(1) KV, glm4 pre-tokenizer.",
    m_dsv41: "Both runners retained, --gpu-mode peer asymmetric multi-GPU, --decode-graphs, Total-O(1) KV.",
    m_nemo: "Upstream v0.2.44 catalog sync, native GPU routing, Oracle suite verified.",
    m_muse: "DSV4.1 Engram E2E + O(1) overlap, Roofline multi-GPU auto-rebalancing, quality-guarded Top-2.",
    m_qwen: "DSV4.1 Engram E2E (q4_lite), Total-O(1) KV, PLE, thinking/effort controls, DFlash2 packs.",
    m_others: "Shared chat model picker, Grammar MoE routing, per-model serving settings, Total-O(1) KV.",
    m_univ: "Runtime AVX-512 / AVX2 / scalar dispatch paired with the revised Cleanroom Oracle Suite.",

    arch_pill: "System Architecture",
    arch_title: "Desktop shell, Control runtime, and native engines",
    arch_desc: "Process isolation keeps UI responsiveness, Hub downloads, local memory guards, and GPU inference cleanly decoupled.",
    arch_l1_title: "Host GUI & Desktop Shell",
    arch_l1_desc: "Tauri + React + Vite desktop app (v0.17.0) with unified local/API model picker, Engram Bridge & Grammar MoE controls, WebRTC camera capture, Ogg Opus read-aloud, and full OpenAI/Claude context windows.",
    arch_l2_title: "Strata Control, Hub & Hakua Memory",
    arch_l2_desc: "Desktop Hub downloads, Ed25519 feed fallback, Engram Bridge & Grammar MoE orchestration, OpenAI/Anthropic-compatible localhost API, and epistemic-guarded local memory.",
    arch_l3_title: "Unified CUDA 13.5 & Cleanroom Engineering Suite",
    arch_l3_desc: "Unified flash_next & q4_lite CUDA 13.5 runners (sm_86 + sm_120) with strict Total-O(1) hierarchical KV, GPU-resident Soft-MCU, MXFP4/NVFP4 sm_86 compat, O(1) prefill-hidden Engram overlap, and Oracle verification.",

    dl_pill: "Distribution & Verification",
    dl_title: "Download Hakua / Strata v0.17.0",
    dl_desc: "Compare every download against SHA256SUMS before running. The All-in-One ZIP bundles both CUDA 13.5 engines and copies them to %LOCALAPPDATA%\\Strata\\AIO\\ on first launch; standalone builds install engines via Settings → Update engine.",
    d1_badge: "Recommended · CUDA 13.5 Bundled",
    d1_title: "Windows All-in-One ZIP (999.9 MiB)",
    d1_desc: "Bundles both unified CUDA 13.5 engines (flash_next + q4_lite, sm_86 + sm_120) and CUDA 13.5 runtime DLLs. Extract to a short local path and run Start-Strata.cmd.",
    d1_btn: "Download All-in-One ZIP",
    d2_badge: "Installer · 124.2 MiB",
    d2_title: "Windows Per-User Setup",
    d2_desc: "Run Strata-0.17.0-windows-x64-setup.exe (silent /S overwrite & 13-step --self-test passed), then open Strata and install your GPU engine via Settings → Update engine.",
    d2_btn: "Download setup.exe",
    d3_badge: "Portable · 214.1 MiB",
    d3_title: "Windows Portable ZIP",
    d3_desc: "Extract Strata-0.17.0-windows-x64-portable.zip into a new folder and run Strata\\strata-desktop.exe. Ubuntu 24.04 builds locally via tools/release/build_ubuntu.py.",
    d3_btn: "Download portable.zip",
    dl_notice: "Manual builds are unsigned; back up settings and chats before updating, verify SHA256SUMS (d7a521d0…) on GitHub Releases, and install NVIDIA drivers & model weights separately.",
    footer_text: "Hakua / Strata Fork · ASI_ACCEL. Source, release notes, and verification logs are published on GitHub."
  },

  ja: {
    nav_features: "特徴",
    nav_models: "対応モデル",
    nav_arch: "構成",
    nav_downloads: "ダウンロード",
    nav_github: "GitHub",

    hero_pill: "Hakua リリース v0.17.0 · Upstream v0.2.44 + Total-O(1) KV & Soft-MCU",
    hero_title: "コンシューマGPUで動かすネイティブAI推論",
    hero_desc: "上流 v0.2.44（エンジン 0.1.96）への3-way同期、GLM-5.4 / Muse-Glimmer / Qwen4 向け DSV4.1 Engram E2E 配線＋O(1) prefill-hidden 読込オーバーラップ、厳密 Total-O(1) 階層KV、GPU常駐 Soft-MCU、RTX 3080 sm_86 の MXFP4/NVFP4 互換解禁を一挙搭載。",
    hero_download: "CUDA 13.5 All-in-One ZIP (v0.17.0)",
    hero_portable: "Setup / Portable & SHA-256",
    hero_github: "GitHub を見る",

    panel_title: "Hakua v0.17.0 スナップショット",
    stat_release: "現在の Hakua リリース",
    stat_upstream: "同期済み上流 (0.1.96)",
    stat_kv: "階層KV + GPU常駐Soft-MCU",
    stat_aio: "All-in-One Win x64 同梱版",

    tab_pwsh: "PowerShell",
    tab_sha: "SHA-256検証",
    tab_cli: "CLIフラグ",
    copy_btn: "コピー",
    copied_toast: "クリップボードにコピーしました",

    feat_pill: "v0.17.0 の新機能",
    feat_title: "上流 v0.2.44 同期・Total-O(1) KV・Soft-MCU・sm_86 FP4解禁",
    feat_desc: "RTX 3080 (sm_86) と RTX 5060 Ti (sm_120) で検証済みのクリーンルーム CUDA 13.5 / C++20 エンジニアリングスイートを統合 flash_next & q4_lite エンジンへ収録。",

    f1_title: "上流 v0.2.44 3-way 同期",
    f1_desc: "上流 Strata v0.2.44 / engine 0.1.96 へ同期しつつ、Hakua 独自のマルチGPU制御・記憶保護・CUDA 13.5 拡張をデスクトップ／ターミナル全体で維持。",
    f2_title: "厳密 Total-O(1) 階層 KV キャッシュ",
    f2_desc: "厳密な Total-O(1) 階層 KV を実装。flash_next / q4_lite 両方で実機 GPU --fast-weight-kv-selftest を通過（diff_reuse=4, decision=serve_o1, max_cuda_w_diff=7.451e-09）。",
    f3_title: "GPU常駐 Soft-MCU & RTX 3080 sm_86 解禁",
    f3_desc: "クリーンルーム CUDA 13.5 / C++20 スイートとして GPU 常駐 Soft-MCU、MXFP4 / NVFP4 の sm_86 互換、承認済み RTX 3080 sm_86 アンロックを搭載。",
    f4_title: "DSV4.1 Engram E2E & O(1) 読込オーバーラップ",
    f4_desc: "GLM-5.4 / Muse-Glimmer / Qwen4 への DSV4.1 Engram エンドツーエンド配線に加え、O(1) prefill-hidden 読込オーバーラップで参照遅延を隠蔽。",
    f5_title: "改訂 Oracle リファレンススイート",
    f5_desc: "tools/oracle/（GGUF / C11 / C++20 / CUDA 13.5）を拡張し、sm86_fp4_compat_needed / engram_bridge_eligible / o1_prefill_engram_plan / is_engram_q8_standalone を追加。",
    f6_title: "検証済み All-in-One CUDA 13.5 ZIP",
    f6_desc: "flash_next + q4_lite（sm_86 + sm_120）と CUDA 13.5 ランタイム DLL を 999.9 MiB に同梱。初回起動時に自動検証し、13ステップ --self-test と /S 上書き導入を通過。",

    models_pill: "統合モデルカタログ",
    models_title: "ネイティブ CUDA 13.5 と API をひとつの画面で",
    models_desc: "RTX 30/40/50 番台向けのネイティブ CUDA 13.5 ファミリ群、依存ゼロの Universal GGUF ランナー、OpenAI / Claude 直接接続を共通ピッカーで切り替えられます。",
    th_family: "モデルファミリ",
    th_arch: "アーキテクチャ / 量子化",
    th_notes: "主な特徴",
    m_glm54: "DSV4.1 Engram E2E + O(1) prefill-hidden オーバーラップ、DFlash2 DF2P、Total-O(1) KV、glm4 プリトークナイザー。",
    m_dsv41: "両ランナー維持、--gpu-mode peer 非対称マルチGPU、--decode-graphs、Total-O(1) KV 対応。",
    m_nemo: "上流 v0.2.44 カタログ同期、ネイティブ GPU ルーティング、Oracle スイート検証済み。",
    m_muse: "DSV4.1 Engram E2E + O(1) オーバーラップ、Roofline マルチGPU自動リバランス、品質ガード付き Top-2。",
    m_qwen: "DSV4.1 Engram E2E（q4_lite）、Total-O(1) KV、PLE、Thinking / Effort 制御、DFlash2 パック。",
    m_others: "共通チャットモデルピッカー、Grammar MoE ルーティング、モデル別サービング設定、Total-O(1) KV。",
    m_univ: "AVX-512 / AVX2 / スカラー実行時ディスパッチと改訂 Cleanroom Oracle スイートを連携。",

    arch_pill: "システム構成",
    arch_title: "デスクトップ・Control・ネイティブエンジンの3層分離",
    arch_desc: "プロセス分離により、UI 応答性・Hub ダウンロード・記憶ガード・GPU 推論をクリーンに独立運用します。",
    arch_l1_title: "Host GUI & デスクトップシェル",
    arch_l1_desc: "Tauri + React + Vite アプリ（v0.17.0）。ローカル/API共通ピッカー、Engram Bridge・Grammar MoE設定、WebRTCカメラ撮影、Ogg Opus読み上げ、OpenAI/Claudeフルコンテキスト対応。",
    arch_l2_title: "Strata Control・Hub & はくあ記憶",
    arch_l2_desc: "Desktop Hub ダウンロード、Ed25519 フィードフォールバック、Engram Bridge / Grammar MoE 制御、ローカル API、Epistemic Guard 付きローカル記憶。",
    arch_l3_title: "統合 CUDA 13.5 & Cleanroom エンジニアリングスイート",
    arch_l3_desc: "flash_next & q4_lite 統合 CUDA 13.5 ランナー（sm_86 + sm_120）に厳密 Total-O(1) 階層KV、GPU常駐 Soft-MCU、MXFP4/NVFP4 sm_86互換、O(1) Engramオーバーラップを統合。",

    dl_pill: "配布 & 検証",
    dl_title: "Hakua / Strata v0.17.0 ダウンロード",
    dl_desc: "実行前に必ず SHA256SUMS と照合してください。All-in-One ZIP は初回起動時に %LOCALAPPDATA%\\Strata\\AIO\\ へ両 CUDA 13.5 エンジンを自動配置します（単体版は Settings → Update engine で導入）。",
    d1_badge: "推奨 · CUDA 13.5 同梱",
    d1_title: "Windows All-in-One ZIP (999.9 MiB)",
    d1_desc: "統合 CUDA 13.5 エンジン（flash_next + q4_lite, sm_86 + sm_120）と CUDA 13.5 ランタイム DLL を同梱。短いローカルパスへ展開して Start-Strata.cmd を実行してください。",
    d1_btn: "All-in-One ZIP をダウンロード",
    d2_badge: "インストーラー · 124.2 MiB",
    d2_title: "Windows インストーラー",
    d2_desc: "Strata-0.17.0-windows-x64-setup.exe（/S 上書き導入＆13ステップ --self-test 通過）を実行し、起動後に Settings → Update engine から GPU エンジンを導入します。",
    d2_btn: "setup.exe をダウンロード",
    d3_badge: "ポータブル · 214.1 MiB",
    d3_title: "Windows ポータブル ZIP",
    d3_desc: "Strata-0.17.0-windows-x64-portable.zip を新しいフォルダへ展開して Strata\\strata-desktop.exe を起動。Ubuntu 24.04 は tools/release/build_ubuntu.py でビルド可能。",
    d3_btn: "portable.zip をダウンロード",
    dl_notice: "手動ビルドのためコード署名は未付与です。更新前に設定とチャット履歴をバックアップし、GitHub Releases の SHA256SUMS（d7a521d0…）を確認のうえ、NVIDIA ドライバとモデル重みを別途導入してください。",
    footer_text: "Hakua / Strata フォーク · ASI_ACCEL。ソースコード・リリースノート・検証ログは GitHub で公開しています。"
  },

  zh: {
    nav_features: "核心特性",
    nav_models: "支持模型",
    nav_arch: "系统架构",
    nav_downloads: "下载",
    nav_github: "GitHub",

    hero_pill: "Hakua 发布 v0.17.0 · 上游 v0.2.44 + Total-O(1) KV 与 Soft-MCU",
    hero_title: "消费级 GPU 上的原生本地 AI 推理",
    hero_desc: "完成上游 v0.2.44（引擎 0.1.96）三方同步，带来面向 GLM-5.4 / Muse-Glimmer / Qwen4 的 DSV4.1 Engram 端到端集成与 O(1) prefill 隐藏读取重叠、严格 Total-O(1) 分层 KV、GPU 常驻 Soft-MCU 与 RTX 3080 sm_86 MXFP4/NVFP4 解锁。",
    hero_download: "下载 CUDA 13.5 All-in-One (v0.17.0)",
    hero_portable: "安装程序 / 便携版与 SHA-256",
    hero_github: "查看 GitHub",

    panel_title: "Hakua v0.17.0 概览",
    stat_release: "当前 Hakua 版本",
    stat_upstream: "同步上游 (0.1.96)",
    stat_kv: "分层 KV + GPU 常驻 Soft-MCU",
    stat_aio: "All-in-One Win x64 整合包",

    tab_pwsh: "PowerShell",
    tab_sha: "校验 SHA-256",
    tab_cli: "CLI 参数",
    copy_btn: "复制",
    copied_toast: "已复制到剪贴板！",

    feat_pill: "v0.17.0 新特性",
    feat_title: "上游 v0.2.44 同步、Total-O(1) KV、Soft-MCU 与 sm_86 FP4",
    feat_desc: "在 RTX 3080 (sm_86) 与 RTX 5060 Ti (sm_120) 上完成统一 flash_next 与 q4_lite CUDA 13.5 引擎的 Cleanroom 工程套件实机验证。",

    f1_title: "上游 v0.2.44 三方同步",
    f1_desc: "同步上游 Strata v0.2.44 与引擎 0.1.96，同时完整保留 Hakua 多卡路由、本地记忆保护与 CUDA 13.5 扩展。",
    f2_title: "严格 Total-O(1) 分层 KV 缓存",
    f2_desc: "严格 Total-O(1) 分层 KV 已在 flash_next 与 q4_lite 实机通过 --fast-weight-kv-selftest（diff_reuse=4，decision=serve_o1，max_cuda_w_diff=7.451e-09）。",
    f3_title: "GPU 常驻 Soft-MCU 与 sm_86 解锁",
    f3_desc: "Cleanroom CUDA 13.5 / C++20 套件引入 GPU 常驻 Soft-MCU、MXFP4/NVFP4 sm_86 兼容以及经批准的 RTX 3080 sm_86 解锁。",
    f4_title: "DSV4.1 Engram 端到端与 O(1) 重叠",
    f4_desc: "为 GLM-5.4、Muse-Glimmer 与 Qwen4 打通 DSV4.1 Engram 端到端链路，并通过 O(1) prefill 隐藏读取重叠掩盖查表延迟。",
    f5_title: "修订版 Oracle 参考验证套件",
    f5_desc: "更新 tools/oracle/（GGUF / C11 / C++20 / CUDA 13.5），新增 sm86_fp4_compat_needed、engram_bridge_eligible、o1_prefill_engram_plan 与 is_engram_q8_standalone。",
    f6_title: "验证通过的 All-in-One CUDA 13.5 ZIP",
    f6_desc: "999.9 MiB 整合包内置 flash_next + q4_lite（sm_86 + sm_120）与 CUDA 13.5 运行时 DLL；首次启动自动校验便携包，并通过 13 步 --self-test 与 /S 覆盖安装。",

    models_pill: "统一模型目录",
    models_title: "本地原生 CUDA 13.5 与云端 API 并行管理",
    models_desc: "在 RTX 30/40/50 系列上无缝切换原生 CUDA 13.5 家族、零依赖 Universal GGUF 运行器以及 OpenAI / Claude 直连。",
    th_family: "模型家族",
    th_arch: "架构 / 量化",
    th_notes: "核心能力",
    m_glm54: "DSV4.1 Engram 端到端 + O(1) prefill 隐藏重叠、DFlash2 DF2P、Total-O(1) KV、glm4 预分词器。",
    m_dsv41: "保留双运行器，支持 --gpu-mode peer 非对称多卡、--decode-graphs 与 Total-O(1) KV。",
    m_nemo: "上游 v0.2.44 目录同步、原生 GPU 路由与 Oracle 套件验证。",
    m_muse: "DSV4.1 Engram 端到端 + O(1) 重叠、Roofline 多卡自动平衡与质量保护 Top-2。",
    m_qwen: "DSV4.1 Engram 端到端（q4_lite）、Total-O(1) KV、PLE、思考/Effort 控制与 DFlash2 包。",
    m_others: "共享聊天模型选择器、Grammar MoE 路由、分模型服务配置与 Total-O(1) KV。",
    m_univ: "运行时 AVX-512 / AVX2 / 标量分发，配合修订版 Cleanroom Oracle 套件验证。",

    arch_pill: "系统架构",
    arch_title: "桌面外壳、Control 运行时与原生引擎三层解耦",
    arch_desc: "进程隔离确保界面流畅、Hub 下载、本地记忆保护与 GPU 推理互不干扰。",
    arch_l1_title: "Host GUI 与桌面外壳",
    arch_l1_desc: "Tauri + React + Vite 桌面应用（v0.17.0），集成统一模型选择器、Engram Bridge 与 Grammar MoE 控制、WebRTC 拍照视觉、Ogg Opus 朗读与完整 OpenAI/Claude 上下文。",
    arch_l2_title: "Strata Control、Hub 与 Hakua 记忆",
    arch_l2_desc: "桌面 Hub 下载、Ed25519 源回退、Engram Bridge 与 Grammar MoE 编排、兼容 OpenAI/Anthropic 的本地 API 与带认知守卫的本地记忆。",
    arch_l3_title: "统一 CUDA 13.5 与 Cleanroom 工程套件",
    arch_l3_desc: "flash_next 与 q4_lite 统一 CUDA 13.5 运行器（sm_86 + sm_120），集成严格 Total-O(1) 分层 KV、GPU 常驻 Soft-MCU、MXFP4/NVFP4 sm_86 兼容与 O(1) Engram 重叠。",

    dl_pill: "分发与校验",
    dl_title: "下载 Hakua / Strata v0.17.0",
    dl_desc: "运行前请务必对照 SHA256SUMS 校验文件。All-in-One ZIP 首次启动会自动将两套 CUDA 13.5 引擎部署至 %LOCALAPPDATA%\\Strata\\AIO\\；独立版请在 Settings → Update engine 中安装引擎。",
    d1_badge: "推荐 · 内置 CUDA 13.5",
    d1_title: "Windows All-in-One ZIP (999.9 MiB)",
    d1_desc: "内置统一 CUDA 13.5 引擎（flash_next + q4_lite，sm_86 + sm_120）及 CUDA 13.5 运行时 DLL。解压至较短本地路径并运行 Start-Strata.cmd。",
    d1_btn: "下载 All-in-One ZIP",
    d2_badge: "安装程序 · 124.2 MiB",
    d2_title: "Windows 安装程序",
    d2_desc: "运行 Strata-0.17.0-windows-x64-setup.exe（已通过 /S 覆盖安装与 13 步 --self-test），启动后在 Settings → Update engine 安装 GPU 引擎。",
    d2_btn: "下载 setup.exe",
    d3_badge: "便携版 · 214.1 MiB",
    d3_title: "Windows 便携压缩包",
    d3_desc: "将 Strata-0.17.0-windows-x64-portable.zip 解压至新目录并运行 Strata\\strata-desktop.exe。Ubuntu 24.04 可使用 tools/release/build_ubuntu.py 构建。",
    d3_btn: "下载 portable.zip",
    dl_notice: "手动构建版本未附带代码签名；升级前请备份设置与聊天记录、核对 GitHub Releases 中的 SHA256SUMS（d7a521d0…），并单独安装 NVIDIA 驱动与模型权重。",
    footer_text: "Hakua / Strata 分支 · ASI_ACCEL。源码、发布说明与验证日志均公开于 GitHub。"
  }
};

const terminalCommands = {
  pwsh: "Start-Process https://github.com/zapabob/Strata/releases/tag/v0.17.0",
  sha: "Get-FileHash Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip -Algorithm SHA256",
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
