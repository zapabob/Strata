/**
 * Hakua / Strata GitHub Pages Application Logic
 * - EN / JA / ZH i18n switcher (persisted in localStorage, auto-detects browser locale)
 * - Quick-start terminal command tabs & clipboard copy toast
 * - Optional dynamic version check from data/release.json
 */

const translations = {
  en: {
    nav_features: "Features",
    nav_models: "Models",
    nav_arch: "Architecture",
    nav_downloads: "Downloads",
    nav_github: "GitHub",

    hero_pill: "Hakua Release v0.14.2 · Upstream v0.2.42 + Native CUDA 13.5",
    hero_title: "Native local AI inference on consumer GPUs",
    hero_desc: "Desktop app, Terminal CLI, and unified C++/CUDA 13.5 engines for GLM-5.4, DeepSeek-V4.1, NemoChonk 95B, Muse-Glimmer, and Qwen4 — with Desktop Hub downloads, multi-GPU routing, DFlash2 drafting, and full-context API chat.",
    hero_download: "Download Windows Setup (v0.14.2)",
    hero_portable: "Portable ZIP & SHA-256",
    hero_github: "View on GitHub",

    panel_title: "Hakua v0.14.2 Snapshot",
    stat_release: "Current Hakua Build",
    stat_upstream: "Synced Upstream Base",
    stat_families: "Native Model Families",
    stat_universal: "Zero-llama.cpp Universal",

    tab_pwsh: "PowerShell",
    tab_sha: "Verify SHA-256",
    tab_cli: "Terminal CLI",
    copy_btn: "Copy",
    copied_toast: "Copied to clipboard!",

    feat_pill: "What's New in v0.14",
    feat_title: "Engineered for real consumer hardware",
    feat_desc: "Built on upstream Strata v0.2.42 with Hakua's native CUDA 13.5 engines, multi-GPU routing, speculative drafting, research guards, and desktop usability upgrades.",

    f1_title: "Upstream v0.2.42 Catalog & Runners",
    f1_desc: "Ships NemoChonk-Nano-95B-A7B (official ISTA-DASLab GSQ-RCO GGUFs + cleanroom IQ1_S), DeepSeek-V4.1-Flash-1214 with both runners retained, --gpu-mode peer, and --decode-graphs.",
    f2_title: "GLM-5.4 (glm-loop) Native CUDA 13.5",
    f2_desc: "Absorbed MLA (K-only cache), DSA lightning indexer (32h×128, top-k 2048), 2-pass loop region, and 256-expert top-8 MoE — verified token-for-token against NumPy and on 2-GPU 185 GB IQ1_M.",
    f3_title: "DFlash2, n-gram Engram & Julietta",
    f3_desc: "DF2P drafter container (--drafting dflash2), automatic *engram*.gguf / --ngram-table PLE layer detection, and optional Julietta draft support across desktop and CLI.",
    f4_title: "Hakua Desktop Hub & GPU Routing",
    f4_desc: "Integrated desktop Hub downloads, unified CUDA targets, aligned GPU identity and parallel serving, plus one-click engine installation via Settings → Update engine.",
    f5_title: "Camera Vision & Full API Context",
    f5_desc: "WebRTC camera capture waits for the first video frame and resets cleanly on Flip camera. Direct OpenAI and Claude connections use full model context windows beyond 40 messages.",
    f6_title: "Research Guards & Windows Stability",
    f6_desc: "Default-ON Hakua mHC residual soft-clamp and Light-Cone v2.3 DSA guard, epistemic read/write guards for local memory, fresh Windows sampling seeds, and upstream exit diagnostics.",

    models_pill: "Model Families",
    models_title: "Unified catalog across local & API models",
    models_desc: "Run flagship native CUDA 13.5 families side by side with the zero-dependency Universal GGUF runner and direct OpenAI / Claude API connections.",
    th_family: "Model Family",
    th_arch: "Architecture / Quants",
    th_notes: "Key Capabilities",
    m_glm54: "Native CUDA 13.5, multi-GPU VRAM split, DFlash2 DF2P, n-gram Engram, glm4 pre-tokenizer.",
    m_dsv41: "Both runners retained, --gpu-mode peer asymmetric multi-GPU, --decode-graphs.",
    m_nemo: "Full v0.2.42 catalog integration and native GPU routing.",
    m_muse: "Roofline multi-GPU auto-rebalancing, quality-guarded Top-2, optional Julietta draft.",
    m_qwen: "PLE, thinking/effort controls, DFlash2 packs, native QSA indexer.",
    m_others: "Shared chat model picker, per-model serving settings, cleaner Windows slot logs.",
    m_univ: "Runtime AVX-512 / AVX2 / scalar dispatch with logit-oracle parity tooling.",

    arch_pill: "System Architecture",
    arch_title: "Desktop shell, Control runtime, and native engines",
    arch_desc: "Process isolation keeps UI responsiveness, Hub downloads, local memory guards, and GPU inference cleanly decoupled.",
    arch_l1_title: "Host GUI & Desktop Shell",
    arch_l1_desc: "Tauri + React + Vite desktop app with unified local/API model picker, WebRTC camera capture, Ogg Opus read-aloud, and full OpenAI/Claude context windows.",
    arch_l2_title: "Strata Control, Hub & Hakua Memory",
    arch_l2_desc: "Desktop Hub downloads, split-folder install planning, OpenAI/Anthropic-compatible localhost API, SafeConstellations calibration, and epistemic-guarded local memory.",
    arch_l3_title: "Native C++/CUDA 13.5 & Universal Engines",
    arch_l3_desc: "Unified CUDA 13.5 multi-family runners (GLM-5.4, DSV4.1, NemoChonk, Muse-Glimmer, Qwen4) plus zero-llama.cpp Universal GGUF runner with DFlash2, Engram, and Research Guards.",

    dl_pill: "Distribution & Verification",
    dl_title: "Download Hakua / Strata v0.14.2",
    dl_desc: "Compare every download against SHA256SUMS before running. GPU engines are installed separately inside the app via Settings → Update engine.",
    d1_badge: "Recommended · Windows x64",
    d1_title: "Windows Per-User Installer",
    d1_desc: "Run Strata-0.14.2-windows-x64-setup.exe to install or overwrite-upgrade, then open Strata and install your GPU engine from Settings.",
    d1_btn: "Download setup.exe",
    d2_badge: "Portable · Windows x64",
    d2_title: "Windows Portable Archive",
    d2_desc: "Extract Strata-0.14.2-windows-x64-portable.zip into a fresh local folder and launch Strata\\strata-desktop.exe.",
    d2_btn: "Download portable.zip",
    d3_badge: "Checksums & Linux",
    d3_title: "SHA256SUMS & Release Archive",
    d3_desc: "Verify release digests, browse v0.14.0 GLM-5.4 engine archives, or build Ubuntu 24.04 packages locally via tools/release/build_ubuntu.py.",
    d3_btn: "Open GitHub Releases →",
    dl_notice: "Manual builds are unsigned; back up settings and chats before updating, verify SHA256SUMS, and install GPU drivers & model weights separately.",
    footer_text: "Hakua / Strata Fork · ASI_ACCEL. Source, release notes, and verification logs are published on GitHub."
  },

  ja: {
    nav_features: "特徴",
    nav_models: "対応モデル",
    nav_arch: "構成",
    nav_downloads: "ダウンロード",
    nav_github: "GitHub",

    hero_pill: "Hakua リリース v0.14.2 · Upstream v0.2.42 + Native CUDA 13.5",
    hero_title: "コンシューマGPUで動かすネイティブAI推論",
    hero_desc: "GLM-5.4・DeepSeek-V4.1・NemoChonk 95B・Muse-Glimmer・Qwen4 を統合 C++/CUDA 13.5 エンジンで実行。デスクトップ Hub ダウンロード、非対称マルチGPUルーティング、DFlash2 ドラフト、フルコンテキスト API チャットをひとつに。",
    hero_download: "Windows インストーラー (v0.14.2)",
    hero_portable: "ポータブルZIP & SHA-256",
    hero_github: "GitHub を見る",

    panel_title: "Hakua v0.14.2 スナップショット",
    stat_release: "現在の Hakua ビルド",
    stat_upstream: "同期済み上流ベース",
    stat_families: "ネイティブ対応ファミリ",
    stat_universal: "llama.cpp非依存ランナー",

    tab_pwsh: "PowerShell",
    tab_sha: "SHA-256検証",
    tab_cli: "Terminal CLI",
    copy_btn: "コピー",
    copied_toast: "クリップボードにコピーしました",

    feat_pill: "v0.14 系の主な進化",
    feat_title: "実機コンシューマ環境のための設計",
    feat_desc: "上流 Strata v0.2.42 を基盤に、Hakua 独自のネイティブ CUDA 13.5 エンジン、マルチGPU制御、投機的デコーディング、研究ガード、デスクトップ体験改善を統合しています。",

    f1_title: "Upstream v0.2.42 カタログ & ランナー",
    f1_desc: "NemoChonk-Nano-95B-A7B（公式 ISTA-DASLab GSQ-RCO + cleanroom IQ1_S）や DeepSeek-V4.1-Flash-1214（両ランナー維持・--gpu-mode peer・--decode-graphs）を収録。",
    f2_title: "GLM-5.4 (glm-loop) ネイティブ CUDA 13.5",
    f2_desc: "Absorbed MLA（K-only キャッシュ）、DSA lightning indexer（32h×128・top-k 2048）、2周ループ層、256エキスパート top-8 MoE を実装。NumPy 完全一致および 2GPU 185GB IQ1_M で検証済み。",
    f3_title: "DFlash2・n-gram Engram・Julietta",
    f3_desc: "DF2P ドラフタコンテナ（--drafting dflash2）、*engram*.gguf / --ngram-table の PLE 層自動検出、オプションの Julietta ドラフトに対応。",
    f4_title: "Hakua Desktop Hub & GPU ルーティング",
    f4_desc: "デスクトップ Hub ダウンロード統合、統合 CUDA ターゲット、GPU 識別・並列サービングの整合、アプリ内「Settings → Update engine」での導入に対応。",
    f5_title: "カメラ撮影 Vision & フル API コンテキスト",
    f5_desc: "WebRTC カメラ撮影は初回フレーム待機とカメラ切替時のクリーンリセットに対応。OpenAI / Claude 直接接続では40件超のフルコンテキスト枠を活用可能。",
    f6_title: "Research Guards & Windows 安定化",
    f6_desc: "デフォルト ON の Hakua mHC 残差クランプ＆Light-Cone v2.3 DSA ガード、ローカル記憶の Epistemic Guard、Windows サンプリングシード刷新・上流終了診断を搭載。",

    models_pill: "対応モデルファミリ",
    models_title: "ローカル推論と API をひとつのカタログで",
    models_desc: "ネイティブ CUDA 13.5 ファミリ群、依存ゼロの Universal GGUF ランナー、OpenAI / Claude 直接接続を共通ピッカーで切り替えられます。",
    th_family: "モデルファミリ",
    th_arch: "アーキテクチャ / 量子化",
    th_notes: "主な特徴",
    m_glm54: "ネイティブ CUDA 13.5、マルチGPU VRAM分割、DFlash2 DF2P、n-gram Engram、glm4 プリトークナイザー。",
    m_dsv41: "両ランナー維持、--gpu-mode peer 非対称マルチGPU、--decode-graphs 対応。",
    m_nemo: "v0.2.42 カタログ統合およびネイティブ GPU ルーティング対応。",
    m_muse: "Roofline マルチGPU自動リバランス、品質ガード付き Top-2、オプション Julietta ドラフト。",
    m_qwen: "PLE、Thinking / Effort 制御、DFlash2 パック、ネイティブ QSA インデクサ対応。",
    m_others: "共通チャットモデルピッカー、モデル別サービング設定、Windows スロットログ改善。",
    m_univ: "AVX-512 / AVX2 / スカラー実行時ディスパッチと Logit-Oracle 検証ツールを搭載。",

    arch_pill: "システム構成",
    arch_title: "デスクトップ・Control・ネイティブエンジンの3層分離",
    arch_desc: "プロセス分離により、UI 応答性・Hub ダウンロード・記憶ガード・GPU 推論をクリーンに独立運用します。",
    arch_l1_title: "Host GUI & デスクトップシェル",
    arch_l1_desc: "Tauri + React + Vite アプリ。ローカル/API共通ピッカー、WebRTCカメラ撮影、Ogg Opus読み上げ、OpenAI/Claudeフルコンテキスト対応。",
    arch_l2_title: "Strata Control・Hub & はくあ記憶",
    arch_l2_desc: "Desktop Hub ダウンロード、分割フォルダ配置計画、OpenAI/Anthropic 互換ローカル API、SafeConstellations 校正、Epistemic Guard 付きローカル記憶。",
    arch_l3_title: "ネイティブ C++/CUDA 13.5 & Universal エンジン",
    arch_l3_desc: "統合 CUDA 13.5 ランナー群（GLM-5.4 / DSV4.1 / NemoChonk / Muse-Glimmer / Qwen4）と llama.cpp 非依存の Universal GGUF ランナー。",

    dl_pill: "配布 & 検証",
    dl_title: "Hakua / Strata v0.14.2 ダウンロード",
    dl_desc: "実行前に必ず SHA256SUMS とハッシュを照合してください。GPU エンジン本体は起動後に Settings → Update engine から導入します。",
    d1_badge: "推奨 · Windows x64",
    d1_title: "Windows インストーラー",
    d1_desc: "Strata-0.14.2-windows-x64-setup.exe を実行して導入・上書き更新し、起動後に設定画面から GPU エンジンを導入します。",
    d1_btn: "setup.exe をダウンロード",
    d2_badge: "ポータブル · Windows x64",
    d2_title: "Windows ポータブル ZIP",
    d2_desc: "Strata-0.14.2-windows-x64-portable.zip を新しいフォルダへ展開し、Strata\\strata-desktop.exe を起動します。",
    d2_btn: "portable.zip をダウンロード",
    d3_badge: "ハッシュ検証 & Linux",
    d3_title: "SHA256SUMS & リリース一覧",
    d3_desc: "ハッシュ検証や v0.14.0 GLM-5.4 エンジンアーカイブの確認はこちら。Ubuntu 24.04 は tools/release/build_ubuntu.py でビルド可能です。",
    d3_btn: "GitHub Releases を開く →",
    dl_notice: "手動ビルドのためコード署名は未付与です。更新前に設定とチャット履歴をバックアップし、SHA256SUMS を確認のうえ、GPU ドライバとモデル重みを別途導入してください。",
    footer_text: "Hakua / Strata フォーク · ASI_ACCEL。ソースコード・リリースノート・検証ログは GitHub で公開しています。"
  },

  zh: {
    nav_features: "核心特性",
    nav_models: "支持模型",
    nav_arch: "系统架构",
    nav_downloads: "下载",
    nav_github: "GitHub",

    hero_pill: "Hakua 发布 v0.14.2 · 同步上游 v0.2.42 + 原生 CUDA 13.5",
    hero_title: "消费级 GPU 上的原生本地 AI 推理",
    hero_desc: "集桌面端、Terminal CLI 与统一 C++/CUDA 13.5 引擎于一体，支持 GLM-5.4、DeepSeek-V4.1、NemoChonk 95B、Muse-Glimmer 与 Qwen4，并带来 Desktop Hub 下载、多卡路由、DFlash2 投机解码与完整 API 上下文。",
    hero_download: "下载 Windows 安装程序 (v0.14.2)",
    hero_portable: "便携版 ZIP 与 SHA-256",
    hero_github: "查看 GitHub",

    panel_title: "Hakua v0.14.2 概览",
    stat_release: "当前 Hakua 版本",
    stat_upstream: "同步上游基准",
    stat_families: "原生模型家族",
    stat_universal: "零 llama.cpp 通用引擎",

    tab_pwsh: "PowerShell",
    tab_sha: "校验 SHA-256",
    tab_cli: "Terminal CLI",
    copy_btn: "复制",
    copied_toast: "已复制到剪贴板！",

    feat_pill: "v0.14 新特性",
    feat_title: "面向真实消费级硬件打造",
    feat_desc: "基于上游 Strata v0.2.42，融合 Hakua 原生 CUDA 13.5 引擎、非对称多卡路由、投机解码、研究级保护机制与桌面端体验优化。",

    f1_title: "上游 v0.2.42 目录与运行器",
    f1_desc: "集成 NemoChonk-Nano-95B-A7B（官方 ISTA-DASLab GSQ-RCO + cleanroom IQ1_S）与 DeepSeek-V4.1-Flash-1214（保留双运行器、--gpu-mode peer 与 --decode-graphs）。",
    f2_title: "GLM-5.4 (glm-loop) 原生 CUDA 13.5",
    f2_desc: "支持 Absorbed MLA（仅 K 缓存）、DSA 索引器（32h×128，top-k 2048）、双轮循环区与 256 专家 top-8 MoE，已完成 NumPy 逐 token 对齐及双卡 185 GB IQ1_M 验证。",
    f3_title: "DFlash2、n-gram Engram 与 Julietta",
    f3_desc: "支持 DF2P 草稿容器（--drafting dflash2）、自动检测 *engram*.gguf / --ngram-table PLE 层，以及可选 Julietta 草稿加速。",
    f4_title: "Hakua Desktop Hub 与 GPU 路由",
    f4_desc: "集成桌面端 Hub 下载、统一 CUDA 目标、GPU 标识与并行服务对齐，并可在应用内通过 Settings → Update engine 安装引擎。",
    f5_title: "摄像头视觉与完整 API 上下文",
    f5_desc: "WebRTC 拍照等待首帧就绪并支持切换摄像头平滑重置；直连 OpenAI / Claude 时使用完整模型上下文窗口（突破 40 条限制）。",
    f6_title: "研究保护与 Windows 稳定性",
    f6_desc: "默认开启 Hakua mHC 残差限幅与 Light-Cone v2.3 DSA 保护、本地记忆认知守卫、Windows 采样种子刷新及上游退出诊断。",

    models_pill: "模型家族",
    models_title: "本地原生与云端 API 统一目录",
    models_desc: "在统一模型选择器中无缝切换原生 CUDA 13.5 引擎、零依赖 Universal GGUF 运行器以及 OpenAI / Claude 直连。",
    th_family: "模型家族",
    th_arch: "架构 / 量化",
    th_notes: "核心能力",
    m_glm54: "原生 CUDA 13.5、按显存多卡切分、DFlash2 DF2P、n-gram Engram、glm4 预分词器。",
    m_dsv41: "保留双运行器，支持 --gpu-mode peer 非对称多卡与 --decode-graphs。",
    m_nemo: "完整 v0.2.42 目录集成与原生 GPU 路由。",
    m_muse: "Roofline 多卡自动平衡、质量保护 Top-2 路由与可选 Julietta 草稿。",
    m_qwen: "支持 PLE、思考/Effort 控制、DFlash2 包与原生 QSA 索引器。",
    m_others: "共享聊天模型选择器、分模型服务配置与更清晰的 Windows 槽位日志。",
    m_univ: "运行时 AVX-512 / AVX2 / 标量分发，内置 Logit-Oracle 一致性校验。",

    arch_pill: "系统架构",
    arch_title: "桌面外壳、Control 运行时与原生引擎三层解耦",
    arch_desc: "进程隔离确保界面流畅、Hub 下载、本地记忆保护与 GPU 推理互不干扰。",
    arch_l1_title: "Host GUI 与桌面外壳",
    arch_l1_desc: "Tauri + React + Vite 桌面应用，提供统一模型选择器、WebRTC 拍照视觉、Ogg Opus 朗读与完整 OpenAI/Claude 上下文。",
    arch_l2_title: "Strata Control、Hub 与 Hakua 记忆",
    arch_l2_desc: "桌面 Hub 下载、分片目录规划、兼容 OpenAI/Anthropic 的本地 API、SafeConstellations 校准与带认知守卫的本地记忆。",
    arch_l3_title: "原生 C++/CUDA 13.5 与通用引擎",
    arch_l3_desc: "统一 CUDA 13.5 多家族运行器（GLM-5.4 / DSV4.1 / NemoChonk / Muse-Glimmer / Qwen4）与零 llama.cpp 通用 GGUF 运行器。",

    dl_pill: "分发与校验",
    dl_title: "下载 Hakua / Strata v0.14.2",
    dl_desc: "运行前请务必对照 SHA256SUMS 校验文件。GPU 引擎需在启动应用后通过 Settings → Update engine 单独安装。",
    d1_badge: "推荐 · Windows x64",
    d1_title: "Windows 安装程序",
    d1_desc: "运行 Strata-0.14.2-windows-x64-setup.exe 安装或覆盖升级，随后在设置中安装对应 GPU 引擎。",
    d1_btn: "下载 setup.exe",
    d2_badge: "便携版 · Windows x64",
    d2_title: "Windows 便携压缩包",
    d2_desc: "将 Strata-0.14.2-windows-x64-portable.zip 解压至新目录并运行 Strata\\strata-desktop.exe。",
    d2_btn: "下载 portable.zip",
    d3_badge: "校验与 Linux",
    d3_title: "SHA256SUMS 与历史版本",
    d3_desc: "核对校验和或查看 v0.14.0 GLM-5.4 引擎包；Ubuntu 24.04 可使用 tools/release/build_ubuntu.py 本地构建。",
    d3_btn: "打开 GitHub Releases →",
    dl_notice: "手动构建版本未附带代码签名；升级前请备份设置与聊天记录、校验 SHA256SUMS，并单独安装 GPU 驱动与模型权重。",
    footer_text: "Hakua / Strata 分支 · ASI_ACCEL。源码、发布说明与验证日志均公开于 GitHub。"
  }
};

const terminalCommands = {
  pwsh: "Start-Process https://github.com/zapabob/Strata/releases/tag/v0.14.2",
  sha: "Get-FileHash Strata-0.14.2-windows-x64-setup.exe -Algorithm SHA256",
  cli: "strata launch --plan --family deepseek41 --model IQ2_XXS-1214"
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
