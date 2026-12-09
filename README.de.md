# Hakua / Strata 0.11.13

> Diese Ubersetzung ist eine Zusammenfassung. Die vollstandigen Anderungen stehen im [englischen README](README.md).

Der Windows-orientierte Strata-Fork fur lokale Chats, Dateianalyse und Agentenaufgaben.

Diese Version schliesst die dokumentierte Korrektheitslucke des Light-Cone und beweist sie auf
Unit-Ebene: die Light-Cone-v2.3-Auswahl bewertet Blotze genau wie der dichte
`qsa_index_kernel` - `sum_h ReLU(dot_h) + bias[b]` - sodass ein Block, dessen Bias ihn in das
dichte Top-K tragt, nicht mehr beschnitten werden kann. Der Wired-Engine wurde neu gebaut und
uber die Komponente installiert (die Manifest-Hashes wurden mit aktualisiert - eine Lektion,
die dieser Deploy gelehrt hat), die RULER-artige gepaarte Auswertung lief unter
Nicht-Null-Antwort-Bedingungen erneut, und Pagoda Bench sowie die Pelikan-Fahrrad-Prufung
erganzen die gemessenen Werte dieses Forks. `releaseQualified` bleibt false; ohne
Windows-Authenticode-Signatur - der ehrliche Stand jedes Fork-Releases.

## Installation und Update

Laufende Anfragen abschlieen, Strata uber den Infobereich beenden und die SHA-256-Prufsumme
vergleichen.

{links} - [Installationsanleitung](docs/HAKUA_INSTALL.md)
