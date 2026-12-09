# Hakua / Strata 0.11.12

> Cette traduction est un resume. Les changements complets sont dans le [README anglais](README.md).

Le fork de Strata oriente Windows pour les chats locaux, l'analyse de fichiers et les taches d'agent.

Cette version fait des mesures de benchmark sauvegardees une fonction a part entiere de l'appli de
bureau : l'hote sert le registre de resultats (`/api/benchmarks`, un fichier, les statistiques
appariees de deux fichiers), et le nouvel ecran Benchmarks liste les mesures, affiche les
statistiques appariees (t-test apparie, dz de Cohen, IC a 95 %) et exporte l'affichage en JSON ou
CSV. Le meme durcit les en-tetes de l'hote (la page du token n'encadre rien et n'est encadree par
rien : XFO DENY, CSP `frame-ancestors 'none'`, nosniff, no-referrer, COOP same-origin), et les
chiffres de l'evaluation appariee style RULER atterrissent dans
[PR #8925](https://github.com/Niko1221/Strata/pull/8925) (aiguilles groupees : 4,25 s -> 2,15 s,
p = 0.0078, dz = 0.80, ~1,98x). Le chemin du drapeau `strata launch --hp-lightcone` est verifie de
bout en bout. `releaseQualified` reste false ; pas de signature Authenticode Windows - la meme
base honnete que chaque release de ce fork.

## Installation et mise a jour

Les fichiers d'installation ci-dessous restent ceux de 0.11.11 - cette release est le code source
et le tag ; le prochain build de l'installeur integrera le nouvel hote. Terminez les requetes en
cours, quittez Strata via la zone de notification et comparez l'empreinte SHA-256.

{links} - [Guide d'installation](docs/HAKUA_INSTALL.md)
