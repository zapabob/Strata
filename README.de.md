# Hakua / Strata

[English](README.md) · [日本語](README.ja.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português do Brasil](README.pt-BR.md) · [简体中文](README.zh-CN.md)

Nutze ein Sprachmodell auf deinem PC über **Chat**, das Terminal oder die lokale API. Mit einem passenden Modell kannst du Bilder anhängen. **Monitor** zeigt Speicherbedarf und Geschwindigkeit bei Eingabeverarbeitung und Textausgabe getrennt an. Vergleiche Messungen mit demselben Modell, Prompt, Kontextlimit, Entwurfsmodus und derselben Temperatur.

[Veröffentlichungen](https://github.com/zapabob/Strata/releases) · [Hinweise zu v0.20.0](https://github.com/zapabob/Strata/releases/tag/v0.20.0) · [Hardware und Modelle](docs/AI_REFERENCE.md) · [Fehlerbehebung](docs/TROUBLESHOOTING.md)

## Einstieg unter Windows x64

Prüfe zuerst, ob **v0.20.0** auf der Veröffentlichungsseite steht. Wähle dann ein Paket aus. Die Windows-Dateien sind unsigniert. NVIDIA-Treiber und Modellgewichte brauchst du zusätzlich.

| Paket | Einsatz und Einrichtung |
| --- | --- |
| [`Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip) | **App mit CUDA-13.5-Engines.** Schließe Strata, entpacke alle Dateien in einen kurzen lokalen Pfad und starte `Start-Strata.cmd`. Beim ersten Start wird eine Kopie für dein Benutzerkonto eingerichtet. |
| [`Strata-0.20.0-windows-x64-setup.exe`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-0.20.0-windows-x64-setup.exe) | **Desktop-App aktualisieren.** Sichere Chats und Einstellungen, schließe Strata und wähle deinen bisherigen Installationsordner. Installiere die Engine separat. |
| [`Strata-0.20.0-windows-x64-portable.zip`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-0.20.0-windows-x64-portable.zip) | **Portable App.** Entpacke das ganze Archiv in einen neuen Ordner und öffne `strata-desktop.exe`. Installiere die Engine separat. |
| [`Strata-glimmer-v0.20.0-windows-x64-cuda135.exe`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-glimmer-v0.20.0-windows-x64-cuda135.exe) | **Nur die Muse-Glimmer-Engine.** Für eine vorhandene CUDA-Umgebung. Zur Erstinstallation eignet sich das All-in-One-Paket. |

Vergleiche vor dem Öffnen den vollständigen SHA-256-Wert mit dem Eintrag für denselben Dateinamen in [`SHA256SUMS`](https://github.com/zapabob/Strata/releases/download/v0.20.0/SHA256SUMS) aus dieser Veröffentlichung. Dieses PowerShell-Beispiel prüft das All-in-One-Archiv.

```powershell
Get-FileHash .\Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip -Algorithm SHA256
```

## Das erste Gespräch

1. Wähle in **Models** ein passendes Modell oder importiere eine lokale GGUF-Datei. Prüfe den freien Arbeitsspeicher und den freien Speicher jeder GPU.
2. Sende eine kurze Frage in **Chat**. Für Bilder wählst du in **Settings** ein Bildmodell und den passenden Projektor und hängst das Bild an.
3. Kopiere für andere Apps die Adresse und die Modell-ID aus **Serving**. Behalte für den lokalen Zugriff `127.0.0.1` bei.

## Gemischte GGUF-Dateien in 0.20.0

Der mit CMake erstellte Universal-Decoder liest **37 Speicherformate für Tensoren**. Eine Datei mit `Q4_K_M` im Namen kann auch `Q6_K` enthalten. Für jeden Tensor werden Typ, Dimensionen und Bytebereich in der jeweiligen Teildatei geprüft.

Ein unabhängiger FP64-Decoder prüft Stichproben der gespeicherten Gewichte. Der Fehler gegenüber den ursprünglichen Gewichten lässt sich so nicht bestimmen. Für die Inferenz muss die Engine auch Architektur und Transformationen unterstützen. Gyro- oder Prism-Modelle mit rotierten Aktivierungen benötigen eine passende spezielle Engine.

Mit den Änderungen aus [Strata 0.2.45](https://github.com/Niko1221/Strata/releases/tag/v0.2.45) lassen sich Benchmarks als PNG exportieren. Für die Aufteilung von Muse-Glimmer nach Schichten nutzt die integrierte Engine `--tp 0`. Im [Vergleich mit Strata und FP64](engine/tests/muse_glimmer/strata_oracle/README.md) haben wir Hakuas C11-, C++20- und CUDA-13.5-Code für 37 Formate mit FP64 und für 26 mit dem CPU-Code von Strata geprüft.

[Formate und Grenzen](engine/src/universal_gguf/ORACLE_LAYERS.md) · [FP64-Prüfung wiederholen](engine/tests/muse_glimmer/FP64_AUDIT.md)

## Terminal

Wenn `strata` im Suchpfad liegt, zeigt der erste Befehl den Startplan für Muse-Glimmer mit abgeschaltetem Engram an. Er startet keine Inferenz. Der zweite Befehl zeigt den Serverstatus.

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype off
strata launch --status
```

### Muse-Glimmer und Q4D4

Lass **DSV4.1 Engram source** in den Modelleinstellungen für den normalen Betrieb auf **Off**. Für eine lokale Tabelle wählst du **Local Q8_0**. Erst mit **Hugging Face Q8_0 (range reads)** ruft die Engine einzelne Zeilen einer festgelegten Revision über HTTPS ab. Der Anbieter sieht die von deiner Eingabe abhängigen Zeilenpositionen.

Verwende eine einzelne Sitzung und einen passenden mHC-Adapter für Muse. Falls die Q4D4-Tabelle mit den Rangfolgen für die Tokenisierung nicht eingebettet ist, gib sie separat an. Ersetze für die Vorschau der Online-Option die Beispielnamen durch deine Dateipfade.

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype hf-q8 --engram-corr "muse-adapter.gguf" --q4d4-map "muse.q4d4"
```

Prüfe den Plan auf Modell- und Engine-Downloads. Entferne `--plan` erst zum Starten. Um Engram abzuschalten, lass beide Dateioptionen weg und starte mit `--engram-dtype off`.

### Experimentelle Einstellungen

- **Muse resident KV (BasinKV)** ist standardmäßig aus. `--resident-kv all` bewertet alle geeigneten Seiten, `--resident-kv rotate256` pro Schritt bis zu 256 je Attention-Kopf. Beide Verfahren nutzen Sparse Attention und halten den Verlauf als INT8 im Arbeitsspeicher. Antworten können abweichen und der RAM-Bedarf wächst mit dem Kontext. Nutze eine Sitzung und Auto oder FP16 für KV. Deaktiviere Drafting, Textvorschau und QSA-Index. Vergleiche mit `--resident-kv off`.
- **Lichtkegelauswahl** ist für unterstützte QSA-Schichten standardmäßig aktiv, **Residualmischung mit doppelt stochastischen Matrizen** für kompatible Schichten mit vier Datenströmen. Mit `--hp-lightcone off --hp-residual off` deaktivierst du beides.

### QSA indexer

[`MGQSA001`](docs/MUSE_MOE4.md#qsa-indexer) und `SFQSA002` sind zwei unterschiedliche optionale Indexformate. Übergib die Datei an `strata-glimmer` mit `--qsa-index FILE`. Nutze für `SFQSA002` nur eine Sitzung ohne Drafting oder Lookahead. Vergleiche denselben Prompt mit `--qsa-index off`.

## Bauen und prüfen

Führe `python tools/check` im Projektstamm aus. Nutze in `app/host` nacheinander `npm ci`, `npm run typecheck`, `npm test` und `npm run build`. Prüfe Browser und GPU-Inferenz getrennt.

[Terminal](docs/TERMINAL_LAUNCH.md) · [Installation aus dem Quellcode](docs/SOURCE_INSTALL.md) · [Mehrere GPUs](docs/MULTI_GPU.md) · [Upstream-Strata](https://github.com/Niko1221/Strata) · [MIT-Lizenz](LICENSE)

Für Modellgewichte und mitgelieferte Bibliotheken gelten eigene Lizenzen.
