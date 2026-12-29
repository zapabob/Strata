# 手動配布版のデスクトップ操作と更新経路の分離

2026-12-30 JST、Codex。Windows の配布用ビルドを主対象とし、Linux のウィンドウ専用起動も同じ更新方針に合わせた。

## 背景と要求

- DB-01。公式版のタイトルバー、トレイ、補助ウィンドウ、通知、タイトル、自動起動の操作を保つ。シェルへの要求にこの起動用の認証情報を要求する。
- DB-02。Hakua の `native-only` と `public-full-package` では署名済みアプリ更新と過去インストーラーの再実行を無効にする。通常ビルドでは署名済み更新の経路を保つ。
- DB-03。起動中のシェルが提供した接続情報だけを使い、接続を確立できない場合にもウィンドウ操作を残す。既存設定・個人音声・モデル・実エンジンは変更対象外。

## 前提と判断

- PC の共通規則、開始ゲート、Skill Selection、DeepResearch、Security、Application Development、Internet Connectivity、WebApp Development、Frontend Design、Rust、TypeScript の各 SOP とプロジェクトの AGENTS を適用。`deepresearch-defense-standard`、`milspec-codex-standard`、`hakua-strata-upstream` を参照。対象は既存 Rust インターフェースの統合と回帰防止。外部依存・プロトコル・UIデザインの新規導入はない。
- 親の統合ログにある正本と自己レビュー用スキルの欠落を再確認。PC 全体とプロジェクトの厳しい方を適用し、手動で自己レビュー。親側の上流確認とローカルの開発元コードを照合した。PC 内の規則や自動化は変更していない。
- 旧手動版が止めていた更新ブリッジは、公式 0.2.45 でウィンドウ操作にも使用する。ブリッジを一律停止すると枠を隠したウィンドウで閉じる操作等が使えない。逆に無条件で再開すると手動配布の更新制限を失うため、起動モードと要求経路の両方で境界を設けた。
- 参照したローカル資料は `tools/packaging/UPDATES.md`、`tools/packaging/README.md`、`app/host/server/{app-ui,app-updater,distribution,shell-prefs}.mjs`、`app/host/src/components/WindowTitleBar.tsx`、`_docs/2026-12-29_Upstream245UI_Codex.md`。親の統合コミットは作業中に `a251d1ca4` となった。担当ファイルは親がまとめてステージする。

## 変更

| 要求 | ファイル | 実装内容 |
| --- | --- | --- |
| DB-01 | `app/desktop/src-tauri/src/updater.rs` | 各配布版でループバック限定のブリッジを開く。ヘッダー内の Bearer 値を照合し、不一致を401で拒否。Host の各操作には既存の入力検証と UI スレッド処理を適用。 |
| DB-02 | `app/desktop/src-tauri/src/main.rs`、`updater.rs`、`desktoplog.rs` | 両手動版で Host の unsigned-manual を強制。両起動経路で更新プラグインを登録せず、認証後も `/app-update/` への要求を403で拒否。復元コマンド・署名済み更新の一時フォルダー整理と失敗記録引き渡しを抑止。起動エラー時の手動版案内を変更。 |
| DB-03 | `main.rs`、`updater.rs` | 親環境からのブリッジ、トークン、枠設定、更新失敗ファイルの継承を防止。ブリッジ作成成功時のみ Windows と macOS で独自枠を使う。Host の実プロセス試験が使う旧呼び出しを4引数に更新。 |

## 検証と自己レビュー

- `git --no-optional-locks diff --check -- app/desktop/src-tauri/src/main.rs app/desktop/src-tauri/src/updater.rs app/desktop/src-tauri/src/desktoplog.rs` は指摘なし。
- Python 3.12 の分離モード `python -B -I -` で3ファイルを静的に照合。認証から配布判定への順序、更新5経路、シェル6経路、2つの起動経路でのプラグイン条件、プロファイル、枠の切替、復元分岐、ホスト試験の引数に対応するソースが揃った。競合マーカー・NUL はなし。これは実行時試験ではない。
- 各ファイルで `Flush(true)` 後、`Get-FileHash` による二度の読取が一致。PC の異常再起動歴があるため、親へもビルド前の確認を依頼した。
- `rustfmt --edition 2021 --config skip_children=true --emit stdout src/main.rs` は既存 MSVC ツールチェーンに rustfmt 本体がなく実行できなかった。フォーマット済みとは扱わない。追加導入は行っていない。
- 署名付き更新の既存経路を無効化しすぎるリスク、古い環境値の継承、ブリッジ起動失敗時の操作不能、更新とシェルの認証の混同を手動で確認。発火契機は公式の機能追加に伴う統合時の回帰と、整形検査の依存不足。契約ごとの Rust 回帰試験を狭い範囲で追加した。ポリシーの変更は不要と判断。

| ファイル | 変更後 SHA-256 |
| --- | --- |
| main.rs | `2746e92666146514352137fc6c4ef348ad265b12fe2d4a4b10dc04c54a45f45c` |
| updater.rs | `3c02854507a86a1ebca3ebfa873af98476a85d9e20110e6053f9383c6a5c6acb` |
| desktoplog.rs | `82e4abcbcfb5c15a2d0bd3e5ade0fe8f51e0eabe92a2b2ee4befef47b6d25159` |

## 残留リスクと引継ぎ

親側の負荷管理により、この担当範囲では Rust ビルド、cargo test、clippy、Windows 実ウィンドウ操作は未実行。macOS と Linux の実動作も未検証。次の試験は親側で実施し、結果を分けて記録する。

1. `app/desktop/src-tauri` で `cargo test --offline --locked --features native-only --jobs 1`。同じ回帰を `public-full-package` と既定ビルドでも照合。
2. 検証済み Node のパスを `STRATA_TEST_NODE` に指定し、同じコマンドに `-- --ignored --exact tests::host_profile_real_process` を加える。
3. Host の手動配布状態、GUI のタイトルバー操作、ブリッジ未接続時の標準枠を確認。認証情報はログ等に記録しない。復旧が必要な場合は当該変更の取り込みを見合わせ、既存配布物を保つ。
