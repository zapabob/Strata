# Hakua / Strata 0.11.14

> Diese Ubersetzung ist eine Zusammenfassung. Die vollstandigen Anderungen stehen im [englischen README](README.md).

Der Windows-orientierte Strata-Fork fur lokale Chats, Dateianalyse und Agentenaufgaben.

Diese Version liefert die Bias[b]-Angleichung des Light-Cone in der Engine - die exakte
Auswahl bewertet Blocke jetzt mit derselben Formel wie der dichte `qsa_index_kernel`
(`sum_h ReLU(dot_h) + bias[b]`), einheitlich bewiesen mit null falsch negativen gegen das
biased dense Top-K - und stutzt sie auf eine volle Messkampagne: die Fresh-Prefill-
Tiefenleiter bis 1M auf dieser Maschine (131K 2.790 / 262K 979 / 524K 1.436 / 1M 1.097
tok/s, nicht-monoton mit einem Plateau ab 264K), das 27-Phasen-GPU-Profil, das den
echten Engpass lokalisierte (die PLE-Zeilenlesen bei 59,2%, nicht der QSA-Indexer bei
0,04%), die I/O-Modus- und Pipeline-A/B-Matrix (alle langsamer als der Standard, keiner
uberommen) und die Prefix-Wiederverwendung mit 89-100x samt ihrer Free-RAM-Schwelle.
Die gr_mix-Divergenzsperre war bereits vorhanden. Die PhotonMHC-Formalverifikation
wurde auf Windows reproduziert. `releaseQualified` bleibt false; ohne Windows-
Authenticode-Signatur - der ehrliche Stand jedes Fork-Releases.

## Installation und Update

Laufende Anfragen abschlieen, Strata uber den Infobereich beenden und die SHA-256-
Prufsumme vergleichen.

[Release files](https://github.com/zapabob/Strata/releases/tag/v0.11.14) - [English](README.md) - [日本語](README.ja.md) - [Installationsanleitung](docs/HAKUA_INSTALL.md)
