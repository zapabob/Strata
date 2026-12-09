# Hakua / Strata 0.11.12

> Diese Ubersetzung ist eine Zusammenfassung. Die vollstandigen Anderungen stehen im [englischen README](README.md).

Der Windows-orientierte Strata-Fork fur lokale Chats, Dateianalyse und Agentenaufgaben.

Diese Version macht die gespeicherten Benchmark-Messungen zum festen Bestandteil der
Desktop-App: der Host stellt die Ergebnis-Registry bereit (`/api/benchmarks`, eine Datei,
die gepaarten Statistiken zweier Dateien), und der neue Benchmarks-Bildschirm listet die
Messungen, zeigt die gepaarten Statistiken (gepaarter t-Test, Cohens dz, 95%-KI) und
exportiert die Anzeige als JSON oder CSV. Denselben Release harten die Antwort-Header des
Hosts (die Token-Seite rahmt nichts und wird von nichts gerahmt: XFO DENY, CSP
`frame-ancestors 'none'`, nosniff, no-referrer, COOP same-origin), und die Zahlen der
RULER-artigen gepaarten Auswertung landen in [PR #8925](https://github.com/Niko1221/Strata/pull/8925)
(gepoolte Nadeln: 4,25 s -> 2,15 s, p = 0.0078, dz = 0.80, rund 1.98x). Der
`strata launch --hp-lightcone`-Flag-Pfad ist Ende-zu-Ende verifiziert. `releaseQualified`
bleibt false; Windows Authenticode signiert nicht - der ehrliche Stand jedes Fork-Releases.

## Installation und Update

Die Installer-Dateien unten bleiben die von 0.11.11 - dieser Release ist Quelle und Tag; der
nachste Installer-Bau nimmt den neuen Host auf. Laufende Anfragen abschlieen, Strata uber
den Infobereich beenden und die SHA-256-Prufsumme vergleichen.

{links} - [Installationsanleitung](docs/HAKUA_INSTALL.md)
