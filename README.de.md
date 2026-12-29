# Hakua / Strata

[English](README.md) · [日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português (Brasil)](README.pt-BR.md) · [简体中文](README.zh-CN.md)

Führe ein KI-Modell auf deinem PC aus, stelle Fragen in **Chat** und beobachte Speichernutzung und Generierungsgeschwindigkeit in **Monitor**. Andere Anwendungen können über die lokale OpenAI- oder Anthropic-kompatible API zugreifen.

[Downloads](https://github.com/zapabob/Strata/releases) · [Versionshinweise zu v0.17.0](_docs/RELEASE_NOTES_v0.17.0.md) · [Fehlerbehebung](docs/TROUBLESHOOTING.md)

## Neu in v0.17.0

- **4-Token-Hyperbel-Interpolation + HorizonKV `SBOX-8` Sparse O(1) KV + `SalienceNeedleVault`**: Geschlossene phasenausgerichtete 4-Token-Hyperbel-Interpolation (`Z_4` / `M_4`, **4,41×10⁻¹⁰** Fehler statt **2,17×10⁻²** beim Zentroid), 4-Way-O(1)-`SalienceNeedleVault` für exakte Fakten im Mittelkontext sowie Cleanroom-MIT-HorizonKV-`QBox × KBox` (`SBOX-8`) Sparse-Recall mit Host-RAM-INT8-Cold-Ring (`ri=16`, **0 B** VRAM-Wachstum auf RTX 3080 & RTX 5060 Ti).

- **Vollständiger 3-Way-Upstream-Sync (`Niko1221/Strata` v0.2.44 / Engine 0.1.96)**: Natives 4-Vendor-**Hy4.1-Flash GGUF** (CUDA / HIP / Metal / SYCL, DFly2.1 + Vision, 30×512 SWA-Ring-KV, 4K–1M Kontext, `--parallel`), **NemoChonk GSQ-RCO** CUDA Stage 1 & 2 Optimierungen und TUI/CLI-Download-Fixes bei vollem Erhalt aller Hakua-Funktionen.
- **DSV4.1 Engram (N-gram) GUI & CLI (GLM-5.4, Meta Glimmer & Qwen4)**: End-to-End-Anbindung von `DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file` und BF16-Engram-Tabellen in C++-Runner, Desktop-GUI (`NativeSettings`) und CLI (`--engram-dtype`, `--dsv41-shard3` / `--ngram-table`, `--engram-corr`).
- **O(1)-Suche + Prefill-Latenzverdeckung**: 4-Way-Set-Associative-O(1)-Cache + persistenter Worker + Non-Blocking-CUDA-H2D-Stream verdecken **100,0 %** der Engram-Leselatenz hinter Layer-0-Prefill-GEMMs (**0 µs** Wartezeit, **512/512** Warm-Hits, bitexakt auf RTX 3080 & RTX 5060 Ti).
- **Cleanroom-MIT CUDA 13.5 / C++20 & Oracle GGUF (`tools/`)**: RTX 3080 (`sm_86`) Software-**MXFP4/NVFP4** (**201,5 / 279,1 GB/s** Decode, **69,9 TFLOPS** Prefill), 1-SM **GPU Soft-MCU** (**6,92×–8,09×**), **Total-O(1) Hierarchical KV**, RTX 3080 FP16-Accum (**105,8 TFLOPS**) und überarbeitetes **Oracle GGUF**.

## Windows-x64-Paket auswählen

Die Desktop-Version v0.17.0 ist nicht signiert. Sichere Chats und Einstellungen vor dem Update. Prüfe zuerst die [Hardwareanforderungen](docs/AI_REFERENCE.md) und [Modellgrößen](docs/MODELS.md). GPU-Treiber und Modellgewichte werden separat heruntergeladen.

| Paket | Start |
| --- | --- |
| `Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip` | Alles in einen kurzen lokalen Pfad entpacken, Strata schließen und `Start-Strata.cmd` starten. |
| `Strata-0.19.0-windows-x64-setup.exe` | Das Installationsprogramm für dein Windows-Konto ausführen und Strata öffnen. |
| `Strata-0.19.0-windows-x64-portable.zip` | In einen neuen Ordner entpacken und `Strata\strata-desktop.exe` öffnen. |

Lade vor dem Öffnen eines Pakets `SHA256SUMS` aus derselben Veröffentlichung herunter. Führe in PowerShell den passenden Befehl im Downloadordner aus und vergleiche den gesamten **Hash**-Wert mit dem Eintrag für diesen Dateinamen.

```powershell
Get-FileHash .\Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip -Algorithm SHA256
Get-FileHash .\Strata-0.19.0-windows-x64-setup.exe -Algorithm SHA256
Get-FileHash .\Strata-0.19.0-windows-x64-portable.zip -Algorithm SHA256
```

## Ubuntu 24.04 x86_64

Ubuntu-Pakete sind nicht Teil der Veröffentlichung v0.17.0; baue sie auf Ubuntu 24.04 mit `tools/release/build_ubuntu.py`. Ein Ubuntu-All-in-One-Archiv enthält die Browser-Oberfläche, Node, Control und beide CUDA-13.5-Engines. Installiere einen passenden NVIDIA-Treiber und lade das Archiv und `SHA256SUMS` aus derselben Veröffentlichung herunter. Führe diese Befehle im Downloadordner aus.

```sh
archive=Strata-All-in-One-v0.17.0-ubuntu-x86_64-cuda135.tar.gz
grep -F "  $archive" SHA256SUMS | sha256sum --check --strict - &&
mkdir strata-0.17.0 &&
tar -xzf "$archive" -C strata-0.17.0 &&
./strata-0.17.0/start-strata.sh
```

Öffne `http://127.0.0.1:8791` auf diesem PC. Lass das Terminal geöffnet, solange du Strata verwendest. Drücke dort Ctrl+C, um den Server zu stoppen. Lade das Modell separat herunter.

## Ein Gespräch starten

1. Nutze beim eigenständigen Installationsprogramm oder beim portablen ZIP **Settings → Update engine**, um die Engine für deine GPU zu laden. Wähle in allen Varianten ein passendes Modell in **Models** aus. In **Settings** kannst du Modelleinstellungen ändern oder [die Arbeit auf mehrere GPUs verteilen](docs/MULTI_GPU.md).
2. Sende in **Chat** eine kurze Eingabe. Für Bildfragen wähle ein Vision-Modell und öffne **+ → Take a photo**. Warte auf die Vorschau, bevor du **Capture** drückst. Wenn die Kamera nicht funktioniert, versuche **Flip camera**. Das Foto wird als JPEG angehängt.
3. Prüfe in **Monitor** die Speichernutzung und den Verlauf der Anfragen. Um eine andere Anwendung zu verbinden, öffne **Serving** und kopiere den Endpunkt. Behalte `127.0.0.1` bei, wenn nur dieser PC zugreifen soll.

## GUI-Regressionstests ausführen

Verwende Node 24.22.3 sowie Edge oder Chromium. Führe in `app/host` in PowerShell die folgenden Befehle aus.

```powershell
npm ci
npm run typecheck
npm run build
node tests/browser/camera-capture.mjs
node tests/browser/hakua-nav-regression.mjs
npm run serve
```

Lass den Host laufen. Führe in einem zweiten Terminal in `app/host` `node scripts/pw-real-e2e.mjs` aus. Setze `STRATA_URL`, wenn der Host eine andere Adresse als `http://127.0.0.1:8791` verwendet.

Playwright prüft Chat, Models, Settings, Monitor und Serving sowie den Hakua-Chat und die Kameraaufnahme mit einem simulierten Videostream. Echte GPU-Inferenz muss separat geprüft werden. Siehe die [experimentellen GLM-5.4-CUDA-Tests](engine/tests/glm54/README.md). Die bloße Prüfung eines DFlash2-Pakets belegt kein spekulatives Dekodieren.

[Terminal](docs/TERMINAL_LAUNCH.md) · [Installation aus dem Quellcode](docs/SOURCE_INSTALL.md) · [Upstream-Strata](https://github.com/Niko1221/Strata) · [MIT-Lizenz](LICENSE)

Für Modelle gelten eigene Lizenzen.
