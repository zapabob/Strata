# C ドライブの不要候補と重複ファイル

調査日 2026年11月26日（日本時間）

開始時の空き容量は **4.67 GiB**（5,011,165,184 B）でした。一時領域・キャッシュなど 67 か所について、アクセスできた 383,108 ファイルのサイズを取得しました。この件数には一時領域に混在する保護対象の作業データや診断データのメタデータも含みます。ファイルの中身を照合したのは下記のインストール資材です。

個人用ライブラリ、クラウド同期領域、開発作業・バックアップの中身、起動・回復領域は照合から除外しました。インストール済みアプリの実行ファイルや Windows の更新資材は重複削除の対象外です。ジャンクション、シンボリックリンクなどの再解析ポイントやオフラインファイルはたどっていません。

## 不要候補の容量

キャッシュや診断データを含む、調査時点の論理サイズです。削除できると確定した容量や、実際に増える空き容量とは異なります。フォルダーの中身は実行中の処理や更新によって変動します。

| 場所 | 容量 | ファイル数 | 用途 | 計測 |
| --- | ---: | ---: | --- | --- |
| `C:\Users\downl\AppData\Local\Temp` | 17.03 GiB | 10,273 | 一時領域 | 除外・読み取り制限あり |
| `C:\Users\downl\AppData\LocalLow\VRChat\VRChat\Cache-WindowsPlayer` | 6.18 GiB | 222 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Local\uv\cache` | 6.15 GiB | 312,203 | パッケージ・ビルドキャッシュ | 除外・読み取り制限あり |
| `C:\Users\downl\AppData\Local\ms-playwright` | 2.58 GiB | 1,925 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Local\Unity\cache` | 2.48 GiB | 30,685 | パッケージ・ビルドキャッシュ | 計測済み |
| `C:\Users\downl\AppData\Local\CrashDumps` | 2.26 GiB | 10 | 診断データ | 計測済み |
| `C:\Users\downl\AppData\Local\NVIDIA\DXCache` | 1.41 GiB | 486 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Local\pnpm-cache` | 1.36 GiB | 5,453 | パッケージ・ビルドキャッシュ | 計測済み |
| `C:\Users\downl\AppData\Local\go-build` | 1.18 GiB | 11,381 | パッケージ・ビルドキャッシュ | 計測済み |
| `C:\Users\downl\AppData\Roaming\Cursor\CachedData` | 668.29 MiB | 806 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\.nuget\packages` | 625.93 MiB | 1,611 | パッケージ・ビルドキャッシュ | 計測済み |
| `C:\Users\downl\AppData\Local\NuGet\v3-cache` | 469.47 MiB | 329 | パッケージ・ビルドキャッシュ | 計測済み |
| `C:\Users\downl\AppData\Local\Microsoft\Edge\User Data\Default\Code Cache` | 370.27 MiB | 3,140 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Local\D3DSCache` | 265.01 MiB | 62 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Roaming\Antigravity\CachedData` | 150.91 MiB | 169 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Local\Microsoft\Edge\User Data\Default\Cache\Cache_Data` | 140.61 MiB | 821 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\.npm-cache` | 120.88 MiB | 1,524 | パッケージ・ビルドキャッシュ | 計測済み |
| `C:\Users\downl\AppData\Local\Microsoft\Windows\Explorer` | 83.99 MiB | 33 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\.cargo\registry\cache` | 79.36 MiB | 540 | パッケージ・ビルドキャッシュ | 計測済み |
| `C:\Users\downl\AppData\Local\npm-cache` | 60.90 MiB | 81 | パッケージ・ビルドキャッシュ | 計測済み |
| `C:\Users\downl\AppData\Roaming\Antigravity\Cache\Cache_Data` | 54.60 MiB | 75 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Roaming\Slack\Cache\Cache_Data` | 46.80 MiB | 147 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Roaming\Antigravity IDE\CachedData` | 40.52 MiB | 55 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Roaming\UnityHub\Cache\Cache_Data` | 40.04 MiB | 53 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Windows\SoftwareDistribution\Download` | 34.47 MiB | 7 | Windows 更新用 | 計測済み |
| `C:\Users\downl\AppData\Local\pip\cache` | 25.71 MiB | 103 | パッケージ・ビルドキャッシュ | 計測済み |
| `C:\Users\downl\AppData\Roaming\npm-cache` | 23.58 MiB | 5 | パッケージ・ビルドキャッシュ | 計測済み |
| `C:\AMD` | 23.15 MiB | 366 | ドライバーの展開資材 | 計測済み |
| `C:\Users\downl\AppData\Roaming\Cursor\Cache\Cache_Data` | 14.88 MiB | 12 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\ProgramData\NVIDIA Corporation\CrashDumps` | 11.97 MiB | 4 | 診断データ | 計測済み |
| `C:\Users\downl\AppData\Roaming\Antigravity IDE\Cache\Cache_Data` | 6.92 MiB | 10 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\tmp` | 6.36 MiB | 41 | 一時領域 | 除外・読み取り制限あり |
| `C:\Users\downl\AppData\Local\Google\Chrome\User Data\Default\Cache\Cache_Data` | 5.78 MiB | 8 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Roaming\Cursor\GPUCache` | 5.57 MiB | 5 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Roaming\Antigravity IDE\GPUCache` | 5.57 MiB | 5 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Local\Microsoft\Edge\User Data\Default\GPUCache` | 4.57 MiB | 5 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\ProgramData\Microsoft\Windows\WER\ReportArchive` | 3.90 MiB | 105 | 診断データ | 除外・読み取り制限あり |
| `C:\ProgramData\ChocolateyHttpCache` | 3.34 MiB | 90 | パッケージ・ビルドキャッシュ | 計測済み |
| `C:\Users\downl\AppData\Roaming\Antigravity\GPUCache` | 1.57 MiB | 5 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Roaming\Slack\GPUCache` | 1.57 MiB | 5 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Roaming\UnityHub\GPUCache` | 1.57 MiB | 5 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Local\Microsoft\Windows\INetCache` | 894.95 KiB | 29 | アプリのキャッシュ・実行用資材 | 除外・読み取り制限あり |
| `C:\Users\downl\AppData\Local\NVIDIA\GLCache` | 805.67 KiB | 8 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Local\Google\Chrome\User Data\Default\GPUCache` | 544.36 KiB | 5 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Roaming\Antigravity\Code Cache` | 288.85 KiB | 83 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Roaming\Slack\Code Cache` | 262.84 KiB | 65 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Temp` | 167.40 KiB | 11 | 一時領域 | 計測済み |
| `C:\Users\downl\AppData\Roaming\UnityHub\Code Cache` | 19.35 KiB | 22 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Local\SquirrelTemp` | 13.97 KiB | 1 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Roaming\Cursor\Code Cache` | 8.99 KiB | 6 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Local\Google\Chrome\User Data\Default\Code Cache` | 805 B | 6 | アプリのキャッシュ・実行用資材 | 計測済み |
| `C:\Users\downl\AppData\Roaming\Antigravity IDE\Code Cache` | 144 B | 4 | アプリのキャッシュ・実行用資材 | 計測済み |

次はユーザーの一時領域の内訳で、上の表の合計に含まれています。

| 場所 | 容量 | 確認した用途 |
| --- | ---: | --- |
| `C:\Users\downl\AppData\Local\Temp\opencode` | 6.74 GiB | 作業スクリプト・バックアップを含むため保護 |
| `C:\Users\downl\AppData\Local\Temp\yciioipn` | 5.62 GiB | Visual Studio のインストール資材。構成ごとの配置を保持 |
| `C:\Users\downl\AppData\Local\Temp\DiagOutputDir` | 915.51 MiB | 診断用トレース。容量のみ計測 |
| `C:\Users\downl\AppData\Local\Temp\su_data` | 889.86 MiB | ソフトウェア更新用。Slack の残すコピーを含む |
| `C:\Users\downl\AppData\Local\Temp\nst100.tmp` | 747.63 MiB | NSIS が展開した Antigravity のインストール資材 |
| `C:\Users\downl\AppData\Local\Temp\wavmodapi-42fcd10103f1` | 158.99 MiB | 単独の Slack インストーラー。重複した 1 件をごみ箱へ移動 |

`C:\Windows\Temp`、配信の最適化キャッシュ、Windows エラー報告の一部はアクセス権により未計測です。`C:\tmp` 内のリポジトリ、一部のキャッシュ内のリポジトリやリンクも除外したため、部分計測の行があります。

## 内容が一致したファイル

一時領域と AMD の展開領域で、32 KiB 以上のインストーラー、ライブラリ、識別できる配布アーカイブを 1,072 ファイル調べました。同じサイズの 228 ファイルを部分比較し、候補 42 ファイルの全体を SHA-256 で照合しました。18 組 42 ファイルが一致しました。

Slack 以外の 17 組（余分なコピー分の論理サイズ 7.78 MiB）は Visual Studio SDK、AMD、NSIS の各パッケージ内にあります。構成ごとのパスで使われる可能性があるため保持しました。サイズ不足、用途が確認できないファイル、キャッシュ内部の管理ファイルには全体ハッシュ比較を実施していません。

| 組 | 1ファイルの容量 | 判断 | パス | SHA-256 |
| ---: | ---: | --- | --- | --- |
| 1 | 158.99 MiB | 1 件をごみ箱に移動 | `C:\Users\downl\AppData\Local\Temp\wavmodapi-42fcd10103f1\SlackSetup.exe`（ごみ箱に移動済み）<br>`C:\Users\downl\AppData\Local\Temp\su_data\{EDE52705-A2DF-4C0C-B65C-60CB5DE556BE}\SlackSetup.exe`（残したコピー） | `4ae20b0473c413603a0f2a949211d84d5290d66ed73ba7d52f70cc747b1657d4` |
| 2 | 1.38 MiB | パッケージ内の配置を保持 | `C:\Users\downl\AppData\Local\Temp\yciioipn\Win11SDK_WindowsPerformanceToolkit.C143BD4BEF4B87FAEBEB\winsdksetup.exe`<br>`C:\Users\downl\AppData\Local\Temp\yciioipn\Win11SDK_10.0.26100.33CB91E8D8190C6A58CA\winsdksetup.exe` | `b0bdbad38ae74c40ccae8cdbcf229807627fba2bc3100be28301c4ba884f755e` |
| 3 | 513.90 KiB | パッケージ内の配置を保持 | `C:\AMD\Chipset_Software\Packages\IODriver\PSP\PSP Driver\WTx64\amdtee_api64.dll`<br>`C:\AMD\Chipset_Software\Packages\IODriver\PSP\PSP Driver\W11x64\amdtee_api64.dll` | `7d2d6605370054ae8e57e2282cb532b94d548182c4b378e48aa0827baac60d75` |
| 4 | 503.40 KiB | パッケージ内の配置を保持 | `C:\AMD\Chipset_Software\Packages\IODriver\PPMPF\PPM Provisioning File Driver\WTx64\AmdPpkgSvc.exe`<br>`C:\AMD\Chipset_Software\Packages\IODriver\PPMPF\PPM Provisioning File Driver\W11x64\AmdPpkgSvc.exe` | `b56cd999ce4b066b5caf50490ff7de0ac122c2a0123493d4d8bf6fc9c759ec84` |
| 5 | 468.90 KiB | パッケージ内の配置を保持 | `C:\AMD\Chipset_Software\Packages\IODriver\PMF\PMF_RYZEN_AI300SERIES2\PMF_Ryzen_AI300SERIES2 Driver\W11x64\amdpmfservice.exe`<br>`C:\AMD\Chipset_Software\Packages\IODriver\PMF\PMF_RyzenAIMAX300SERIES\PMF_RyzenAIMAX300SERIES Driver\W11x64\amdpmfservice.exe`<br>`C:\AMD\Chipset_Software\Packages\IODriver\PMF\PMF_RyzenAI300SERIES\PMF_RyzenAI300Series Driver\W11x64\amdpmfservice.exe`<br>`C:\AMD\Chipset_Software\Packages\IODriver\PMF\PMF_8000SERIES\PMF_8000Series Driver\W11x64\amdpmfservice.exe` | `4cc1d54ff7aea5b393da7d9c489f43f5d67555515aeebb1dcc027ff986e8ee14` |
| 6 | 440.00 KiB | パッケージ内の配置を保持 | `C:\Users\downl\AppData\Local\Temp\yciioipn\Win11SDK_WindowsPerformanceToolkit.C143BD4BEF4B87FAEBEB\Installers\Windows SDK EULA-x86_en-us.msi`<br>`C:\Users\downl\AppData\Local\Temp\yciioipn\Win11SDK_10.0.26100.33CB91E8D8190C6A58CA\Installers\Windows SDK EULA-x86_en-us.msi` | `1adeb647e19d3e3bc72ffaa99726c574858eda0d0868f727975d2f813d234f05` |
| 7 | 436.00 KiB | パッケージ内の配置を保持 | `C:\Users\downl\AppData\Local\Temp\yciioipn\Win11SDK_WindowsPerformanceToolkit.C143BD4BEF4B87FAEBEB\Installers\Kits Configuration Installer-x86_en-us.msi`<br>`C:\Users\downl\AppData\Local\Temp\yciioipn\Win11SDK_10.0.26100.33CB91E8D8190C6A58CA\Installers\Kits Configuration Installer-x86_en-us.msi` | `34be6a0ed846778345d23cace23841ed22b38bffa8395f556d541e8d78ad2b11` |
| 8 | 388.40 KiB | パッケージ内の配置を保持 | `C:\AMD\Chipset_Software\Packages\IODriver\PSP\PSP Driver\WTx64\amdtee_api32.dll`<br>`C:\AMD\Chipset_Software\Packages\IODriver\PSP\PSP Driver\W11x64\amdtee_api32.dll` | `c7c11c9bbb8e5f5f29621b384d16e697eb387d8bdf011d66f8c79a0a0b68ead0` |
| 9 | 324.90 KiB | パッケージ内の配置を保持 | `C:\AMD\Chipset_Software\Packages\IODriver\PMF\PMF_RYZEN_AI300SERIES2\PMF_Ryzen_AI300SERIES2 Driver\W11x64\AmdPMFServices.dll`<br>`C:\AMD\Chipset_Software\Packages\IODriver\PMF\PMF_RyzenAIMAX300SERIES\PMF_RyzenAIMAX300SERIES Driver\W11x64\AmdPMFServices.dll`<br>`C:\AMD\Chipset_Software\Packages\IODriver\PMF\PMF_RyzenAI300SERIES\PMF_RyzenAI300Series Driver\W11x64\AmdPMFServices.dll`<br>`C:\AMD\Chipset_Software\Packages\IODriver\PMF\PMF_8000SERIES\PMF_8000Series Driver\W11x64\AmdPMFServices.dll` | `057fe9f183ea50a6f20b6dc96e10beb53708f6daf1c4b175d942e084294d532e` |
| 10 | 303.42 KiB | パッケージ内の配置を保持 | `C:\AMD\Chipset_Software\Packages\IODriver\APPCOMPATDB\APP Compatibility Database Driver\WTx64\AmdAppCompatSvc.exe`<br>`C:\AMD\Chipset_Software\Packages\IODriver\APPCOMPATDB\APP Compatibility Database Driver\W11x64\AmdAppCompatSvc.exe` | `2a5e3898f98a20fb9ef0908faf8785108a4e5769ec70cfa0c096e024f74596c7` |
| 11 | 219.09 KiB | パッケージ内の配置を保持 | `C:\AMD\Chipset_Software\Packages\Apps\RyzenPPKG\RyzenPPKG Driver\WTx64\AMDPPMSettings.exe`<br>`C:\AMD\Chipset_Software\Packages\Apps\RyzenPPKG\RyzenPPKG Driver\W11x64\AMDPPMSettings.exe` | `43a7f7415e185e28f068b3d92ad3f18917496072e9b421dd694747014fdab6e6` |
| 12 | 213.87 KiB | パッケージ内の配置を保持 | `C:\AMD\Chipset_Software\Packages\IODriver\SFH\SFH Driver\WTx64\amdsfhumdf\amdsfhumdf.dll`<br>`C:\AMD\Chipset_Software\Packages\IODriver\SFH\SFH Driver\W11x64\amdsfhumdf\amdsfhumdf.dll` | `81e3283fa6b946df718d3667d854a413844187a179f23ab0bd8f44b7f8493672` |
| 13 | 200.90 KiB | パッケージ内の配置を保持 | `C:\AMD\Chipset_Software\Packages\IODriver\PMF\PMF_RYZEN_AI300SERIES2\PMF_Ryzen_AI300SERIES2 Driver\W11x64\amdpmfserviceuser.exe`<br>`C:\AMD\Chipset_Software\Packages\IODriver\PMF\PMF_RyzenAIMAX300SERIES\PMF_RyzenAIMAX300SERIES Driver\W11x64\amdpmfserviceuser.exe`<br>`C:\AMD\Chipset_Software\Packages\IODriver\PMF\PMF_RyzenAI300SERIES\PMF_RyzenAI300Series Driver\W11x64\amdpmfserviceuser.exe`<br>`C:\AMD\Chipset_Software\Packages\IODriver\PMF\PMF_8000SERIES\PMF_8000Series Driver\W11x64\amdpmfserviceuser.exe` | `c6ffcf2f03a61be797507e8922c031f5ca77da07877621164a70465167d49a82` |
| 14 | 184.11 KiB | パッケージ内の配置を保持 | `C:\AMD\Chipset_Software\Packages\IODriver\CACHEOPT\3D_V-Cache_Performance_Optimizer_Driver\WTx64\amd3dvcachesvc.exe`<br>`C:\AMD\Chipset_Software\Packages\IODriver\CACHEOPT\3D_V-Cache_Performance_Optimizer_Driver\W11x64\amd3dvcachesvc.exe` | `c2d782cc3c51a1b3a0e9c4db71b496c2e6ecc5cde894ea634077f2e6bc873ccf` |
| 15 | 161.61 KiB | パッケージ内の配置を保持 | `C:\AMD\Chipset_Software\Packages\IODriver\CACHEOPT\3D_V-Cache_Performance_Optimizer_Driver\WTx64\amd3dvcacheuser.exe`<br>`C:\AMD\Chipset_Software\Packages\IODriver\CACHEOPT\3D_V-Cache_Performance_Optimizer_Driver\W11x64\amd3dvcacheuser.exe` | `96d0f03273b65bac376bf59994da545b008916e1b479caac5717073b13a98df9` |
| 16 | 100.00 KiB | パッケージ内の配置を保持 | `C:\Users\downl\AppData\Local\Temp\nsz8E92.tmp\StdUtils.dll`<br>`C:\Users\downl\AppData\Local\Temp\nst100.tmp\StdUtils.dll` | `b72e9013a6204e9f01076dc38dabbf30870d44dfc66962adbf73619d4331601e` |
| 17 | 58.00 KiB | パッケージ内の配置を保持 | `C:\Users\downl\AppData\Local\Temp\yciioipn\Win11SDK_WindowsPerformanceToolkit.C143BD4BEF4B87FAEBEB\Installers\598442d9f84639d200d4f3af477da95c.cab`<br>`C:\Users\downl\AppData\Local\Temp\yciioipn\Win11SDK_10.0.26100.33CB91E8D8190C6A58CA\Installers\598442d9f84639d200d4f3af477da95c.cab` | `54730c3758781d2ccf5762ed4a7f3d15254a67675aa93b4a50631c164eccfbc4` |
| 18 | 40.92 KiB | パッケージ内の配置を保持 | `C:\Users\downl\AppData\Local\Temp\yciioipn\Win11SDK_WindowsPerformanceToolkit.C143BD4BEF4B87FAEBEB\WinSdkInstaller.exe`<br>`C:\Users\downl\AppData\Local\Temp\yciioipn\Win11SDK_10.0.26100.33CB91E8D8190C6A58CA\WinSdkInstaller.exe` | `25c1e69ee65dd53311dd24f08f1dd6006e1078d749ad7022d0efd0d5b6c1e757` |

## 実行方法と判定基準

`Python312\python.exe -I -B -u -` で読み取り専用の容量計測・照合を行いました。PC の調査として既存の標準ライブラリを使い、プロジェクトの Python 環境や依存関係は使用していません。`Get-Item -Stream '*'`、`Get-FileHash -Algorithm SHA256`、レジストリと実行中のプロセス・サービス・タスク照会で Slack の候補を再検証しました。

Slack 4.53.287 の同一インストーラーは別の NTFS ファイル ID を持ち、各ファイルにデータストリームが一つだけありました。Slack 4.53.280 は別の場所から実行中です。調べた稼働プロセス、サービス、タスク、Run/RunOnce、保留中のファイル名変更に削除候補の参照は見つかりませんでした。更新用の `su_data` に 4.53.287 を残し、もう一方を Windows のごみ箱に移しました。

適用した手順は MILSPEC Codex Standard、共通・実装開始・スキル選定・セキュリティ・Python の SOP、完了時の自己レビューです。

## 削除と復元の確認

**SlackSetup.exe（4.53.287）の重複 1 件、158.99 MiB（166,718,016 B）をごみ箱へ移しました。** 元の場所からファイルがなくなり、`su_data` にあるコピーとごみ箱内のファイルは、どちらも表の SHA-256 と一致しました。

ごみ箱の元の場所とサイズの記録を照合しました。事前に確認したごみ箱内の記録 7 件も、移動後に存在することを確認しました。復元するときは、ごみ箱の `SlackSetup.exe` のうち、元の場所が `C:\Users\downl\AppData\Local\Temp\wavmodapi-42fcd10103f1` の項目を選びます。

処理直前の C ドライブ空き容量は 5.03 GiB（5,395,603,456 B）、処理直後は 5.03 GiB（5,395,574,784 B）でした。ごみ箱にある 158.99 MiB は引き続き C ドライブを使います。

用途を確認できていない一時ファイル、キャッシュ、診断データは一覧でサイズを確認できます。再調査するときは、必要なキャッシュの版や使用中の更新処理を先に確認してください。

完了時の自己レビューでは、調査の範囲、同一内容の確認、元の場所からの削除、残したコピー、ごみ箱からの復元情報を照合しました。既存手順の更新を要する反復不具合は見つかりませんでした。

Self-review-event: type=ticket_completed scope=windows/c-drive-duplicate-cleanup category=correctness evidence=_docs/2026-11-26_c-drive-duplicate-cleanup_Codex.md


## 2026-11-26 キャッシュ削除の続報

### 実行結果

- VRChat のキャッシュから 222 ファイル（6,637,677,932 B、6.18 GiB）を削除しました。開始前に VRChat が終了していること、対象が指定キャッシュの中だけにあること、リンクを含まないこと、各ファイルを別プロセスが使用していないことを確認しました。
- クラッシュダンプ 10 ファイル（2,431,012,873 B、2.26 GiB）を削除しました。対象は `%LOCALAPPDATA%\CrashDumps` 内の通常の `.dmp` ファイルだけです。ファイル名に記録されたプロセス ID と実行中のプロセスを照合し、全件で排他的なファイルアクセスを確認しました。ダンプはクラッシュ調査用の記録です。今回は容量を確保するため、再利用できないファイルとして削除しました。
- 上記2項目を処理する直前の空き容量は 5,141,581,824 B（4.79 GiB）、直後は 13,941,379,072 B（12.98 GiB）でした。後続確認時の空き容量は 13,951,156,224 B（12.99 GiB）です。

### uv キャッシュの状態

- uv が報告したキャッシュの場所 `C:\Users\downl\AppData\Local\uv\cache` を指定し、`uv cache clean` を通常モードで実行しました。`--force` は使用していません。
- uv がほかの処理によるキャッシュ使用を検出して待機した後、`.lock` を取得できず300秒で終了しました。終了コードは2です。キャッシュは削除されていません。
- 再計測では 323,199 ファイル、6,716,902,414 B（6.26 GiB）でした。前回計測した 6,603,924,217 B より 112,978,197 B 増えています。実行中の uv 処理があるため、待機中にキャッシュへ追加されたものと判断できます。
- `uv tool` の処理と親の `uvx` が動作中です。起動中の別処理を終了させたり、ロックを無視してキャッシュを消去したりせず、uv キャッシュはそのまま残しました。これらの処理が終了した後、uv のキャッシュ掃除を再度実行する必要があります。

### 実行した操作

- VRChat キャッシュのファイル削除後、対象ファイルが残っていないことと C ドライブの空き容量を確認しました。
- クラッシュダンプ削除後、対象の `.dmp` が残っていないことと C ドライブの空き容量を確認しました。
- uv キャッシュの削除待機が終了した後、キャッシュのファイル数・容量・アクセスエラー数を読み取り専用で確認しました。測定時はリンクをたどらず、エラーは0件でした。
- 個人ファイルと起動ファイルは対象に含めていません。
