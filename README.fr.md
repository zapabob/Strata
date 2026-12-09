# Hakua / Strata 0.11.11

> Cette traduction est un resume. Les changements complets sont dans le [README anglais](README.md).

Le fork de Strata oriente Windows pour les chats locaux, l'analyse de fichiers et les taches d'agentes.

Cette version cable la selection exacte Light-Cone v2.3 dans le chemin de service QSA (la porte opt-in STRATA_HP_LIGHTCONE=1 ; sans la porte, le chemin est identique octet par octet au release), embarque la preuve Lean HyperPhotonTheory v31 (4,043 lignes, Lean 4.36.0, verifiee en 11,8 s, exit 0) et restaure les tolerances du chargeur de service que l'intake 0.2.29 avait rendu fatales - la configuration v2-AD canonique se charge a nouveau. Les mesures A/B et needle sont en cours ; leurs chiffres arrivent dans la PR #8925.

## Installation et mise a jour

Laisser les requetes en cours se terminer, quitter Strata depuis la zone de notification et comparer la somme SHA-256. Puis lancer le Setup avec le compte Windows habituel. Les modeles et les moteurs supplementaires sont fournis separement.

[Release files](https://github.com/zapabob/Strata/releases/tag/v0.11.11) - [English](README.md) - [日本語](README.ja.md)
 - [Guide d'installation](docs/HAKUA_INSTALL.md)
