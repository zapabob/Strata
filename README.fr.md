# Hakua / Strata 0.11.14

> Cette traduction est un resume. Les changements complets sont dans le [README anglais](README.md).

Le fork de Strata oriente Windows pour les chats locaux, l'analyse de fichiers et les taches d'agent.

Cette version livre l'alignement bias[b] du light-cone dans le moteur - la selection exacte note
desormais les blocs avec la meme formule que le `qsa_index_kernel` dense (`sum_h ReLU(dot_h) +
bias[b]`), prouvee au niveau unitaire pour conserver le top-K dense biaise avec zero faux negatifs -
et l'appuie sur une campagne complete de mesures : l'echelle de profondeur de fresh prefill jusqu'a
1M sur cette machine (131K 2.790 / 262K 979 / 524K 1.436 / 1M 1.097 tok/s, non monotone avec un
plateau des 264K), le profil GPU a 27 phases qui a localise le vrai goulot (les lectures de lignes
PLE a 59,2 %, pas l'indexeur QSA a 0,04 %), la matrice A/B des modes d'E/S et du pipeline (tous plus
lents que le defaut, aucun retenu), et la reutilisation de prefix mesuree a 89-100x avec son seuil
de RAM libre trouve dans les journaux. La garde de divergence gr_mix etait deja la. La verification
formelle PhotonMHC a ete reproduite sur Windows. `releaseQualified` reste false ; pas de signature
Authenticode Windows - la meme base honnete que chaque release de ce fork.

## Installation et mise a jour

Terminez les requetes en cours, quittez Strata via la zone de notification et comparez l'empreinte
SHA-256.

[Release files](https://github.com/zapabob/Strata/releases/tag/v0.11.14) - [English](README.md) - [日本語](README.ja.md) - [Guide d'installation](docs/HAKUA_INSTALL.md)
