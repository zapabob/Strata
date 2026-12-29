# Hakua 0.20.0 候補への公式 v0.2.45 取り込み

## 目的と境界

2026-12-29 JST。U45-1 は公式の機能・修正・保護強化を本来の履歴を保って3-way統合すること。U45-2 は同等な経路を公式APIに寄せて独自の利点とテストを保つこと。U45-3 は GUI、CLI、Control、統合CUDAエンジン、研究実装と保存設定について回帰を確認すること。U45-4 は構築済みのものと変更後のものを区別して検証すること。ユーザーが取り止めたMuse 2層ループは再開しない。既存の未コミット研究ファイルには書き込まない。

## 実装開始条件

- HOME と Codex の AGENTS、プロジェクトの AGENTS、.github/SECURITY.md、CONTRIBUTING、README、docs の設計・配布・API・起動資料と直近実装ログを参照。共通SOP、開始ゲート、Skill Selection、DeepResearch、Security、Application Development、WebApp・Frontend、LLMOps、Internet、C/C++、Python、TypeScript、Rustを選定。deepresearch-defense-standard と milspec-codex-standard を適用。セキュリティについては既知修正の取り込みと保護の回帰を確認し、新規脆弱性探索は行わない。security-diff-scanの全体監査を完了したとは扱わない。
- 指定場所の CLAUDE-FABLE-5.md と自己レビュースキルがない。以前の復旧記録と同様、PCのAGENTSが規定する厳しい規則に従い検証、手動自己レビュー、証跡を維持。ダウンロードフォルダからの代用なし。ビット単位の読取不一致と再起動の再発歴あり。OS設定変更、再起動、別作業への干渉を行わない。
- 独自版 e04a10c5190bb299fb32469c019fef1a5d434f95 を親1に固定。共通祖先 464a7bde8c67caf98a65a971fa8bc9856720941c。公式タグ v0.2.45 の参照先と upstream/main はともに 233fe3b3d56092434d36943ce7128b102cda3534。公式エンジン 0.1.97 は出典。製品版番号を公式側の値で上書きしない。
- [公式リリース](https://github.com/Niko1221/Strata/releases/tag/v0.2.45) と [公式セキュリティ情報](https://github.com/Niko1221/Strata/security/advisories) を直接確認。22:54 JST 時点でリポジトリ公開情報の API は空配列。既知の無欠陥を保証するものではない。対象には f302399e3 の禁止フォルダー、9a69d073c・3c4a326dd の取得経路、ホスト専用キー等も含む。

## 取り込みと証跡

- git fetch --no-tags --no-recurse-submodules upstream refs/heads/main:refs/remotes/upstream/main。git merge-base、git ls-remote upstream refs/tags/v0.2.45*。独立作業先 C:/Dev/u20 で git -c merge.conflictStyle=diff3 -c rerere.enabled=false merge -s ort --no-ff --no-commit -Xignore-cr-at-eol 233fe3b3d56092434d36943ce7128b102cda3534。453コミット、公式差分2,995ファイル、競合374ファイル。C:/Dev/vfc19/upstream52 の official.tsv、custom.tsv、merge.log、index-unmerged.txt、trip.json に初期状態を記録。git cat-file --batch で全競合のステージを照合し、CRLFの差を分離。
- UI、Host、Terminal は担当別に統合。親は統合エンジン、デスクトップ、依存、設定台帳、配布資料と検証を担当。app/host では公式の html-to-image 開発時依存への移動と既存のVite・Node制約を両立。npmの解決済み依存物の版、取得先、integrityは双方のロックファイルと検証。GUIとエンジンの従前の構築作業は別の凍結ツリーを使用し、今回のマージ後の検証とは分ける。

## 未完了事項

競合解決、API追従、設定台帳、テスト、製品パッケージ、実機の確認は下記の追記で区別する。

## 23:33 JST の進捗

SK-01、SK-02。PC の hakua-strata-upstream スキルを作成・検証し適用。intake.py の調査では双方変更577件、公式廃止に該当する独自変更14件。研究用 Q4 Lite は 153ab922e の削除対象153件に限定し、親1とのバイト一致を検証して保持。q4lite-retained.json に blob を記録。既存CPU共通部は公式更新を使用。統合版の推論経路は generate.cpp と公式 API を用いる。

- 独自コードの境界を engine/src/universal_gguf に置いた。C11 ABI と C++20 の行列形状・バイト長検証、CUDA 13.5.79 の実演算を単独ビルド可能にした。engine/tests/muse_glimmer/strata_oracle は Git の固定 SHA のオブジェクトと SHA-256 を照合して別プログラムで公式の FP32 行を生成。比較対象のビルドには公式デコーダーをリンクしない。格納済み量子化値が対象であり、元の非量子化重みやモデル全体とは区別する。データ表には共有部分がある。
- C:/Dev/vfc19/upstream52 の ref55a.log、hn56a.log と各 build ディレクトリ参照。公式スナップショット SHA-256 73246265E60AD87B61B1AC55EDC762CC3C24CF79D77152D73D5776628E8170A3。matrix_layout と matrix_scalar 合格。top48 の取得済み標本を再使用。RTX 3080 と 5060 Ti で各 37 形式、2285 窓、4373048 要素の CPU・GPU 復号誤差最大と RMSE はともに 0。CPU 内積最大 6.103515625e-05、GPU GEMV 最大 1.220703125e-04、誤差限界超過 0。公式側の quant、glimmer、hy4 が対応する 26 形式 2141 窓 4078136 要素は一致。二系統比較 1467 窓。対象外 11 形式 144 窓。公式復号行からの内積は FP64 累積であり公式GPUカーネルは未測定。pair57a/summary.json、types.csv、gpu*.log、reference*.csv、neg58a.log に証跡。両 GPU の参照識別子・欠落・異常値等の検査は各9件合格。
- engine/src/program/generate.cpp で公式の混在GPU設定と独自方針を統合。engine/src/core/nv_defaults.cpp、公開ヘッダ、同テストで SM 数、共有可能機能、順番、合計容量、明示 OFF を検証。cl.exe /std:c++20 /O1 /utf-8 /EHsc で nv_defaults_test 成功、mx58a.log。KV の確保失敗時の公式再試行に独自の native_config を渡し、適応型投機窓と公式の候補上限を両方適用。GPU のモデル全体での確認は別途。

## 2026-12-30 00:24 JST 統合スナップショット

- U-03。GUI、Host、CLI、推論、設定台帳、文書を3方向で照合した。公式変更2995パスのうち両方で変更577件。未解決374件を解消。設定台帳は実ソースから再抽出した。研究用コードは配布の対応表と区別した。tools/hakua/check_merge_preservation.py は ncx_main.cu に既存の大容量枠を適用して59入力を照合、差分候補は確認対象として保持。過去の独自 tokenizer の宣言を親と同一に復元、tools/check_no_ggml.py --sources は85ファイル、問題0件、旧Metalの文言1件を注記。tools/settings_register.py --check、tools/release_manifest.py --check、設定と配布表の pytest は最初に配布元と SYCL 版の古い想定で3件失敗、公式配布と独自配布を分けて50件と8サブテスト通過。証跡 pres63b.json、ng63a.log、dt63b.log。
- U-04。異種GPUの分割、公式TP、スロットとBasinKVの併用制約、QSA、既定の光円錐と残差、画像と研究用の別引数を確認。ロールバックとSW窓の容量を合わせた。engine/include/strata/muse/dispatch.hpp と generate.cpp に明示的な経路判定を追加。研究用のGPU指定を画像のGPU台数に解釈させない。cl.exe /std:c++20 で engine/tests/kv/profile_test.cpp の単体検証が合格。数値IDとPCI、複数ID、Julietta、DFlash、重複・誤位置の識別子、明示的な画像選択、共有のEngram引数を対象とした。protocol・continuation は pr59a、MSVC /Zs と NVCC の構文単位の確認は syn60a（ファイル名誤りで中断）と syn61b を参照。
- OR-02。独自C11・C++20・CUDAの格納値復号とGEMVを独立FP64で検証。RTX 3080と5060 Tiの各々で2285窓、37型、4373048要素、復号差0。26型2141窓4078136要素は固定Strata CPU参照とも一致、11型144窓は同参照の対象外。比較器の異常系を両GPUで確認。再現手順は engine/tests/muse_glimmer/strata_oracle/README.md。参照と比較側のコミット定義は revision.cmake に集約した。旧測定はこの集約前で定数は同一。実モデル全体の生成一致を意味しない。証跡 pair57a/summary.json、neg58a.log。
- APP-02。公式の依存ロックを保持し、既存の検証済みローカル素材を再利用。Harnessは入力と出力の固定値を検証し公式パッチへ追従した。h61b のローカル応答と一度の許可試験が通過。カードはロック済み85パッケージを照合、cargo build --offline --locked --release --jobs 1 で作成し両スタイルを描画。ca63a は5件通過。手動配布では既存194バイナリ・アーカイブの固定値を保ち、描画exeを別途SHA-256で限定。ライセンス2件を追加し、外部提供の改行が変わらないようにした。上流の導線を保ちながらREADMEを8言語で更新。
- 00:09 の再起動で旧版のコンパイル、統合後Host全体テストおよび staging が中断。結果を合格としない。作業ツリーの復旧記録は翌日のログを参照。低負荷の新規ビルドを使用し、出荷前には試験・同梱物照合が必要。公式CPU以外の全モデル、GPUを搭載した他OS、旧研究ベンチの再現性、速度の向上は未確認。変更前の研究作業ツリー、私物の音声、ユーザー設定は配布対象外。
