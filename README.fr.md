# Hakua / Strata 0.11.13

> Cette traduction est un resume. Les changements complets sont dans le [README anglais](README.md).

Le fork de Strata oriente Windows pour les chats locaux, l'analyse de fichiers et les taches d'agent.

Cette version clot la lacune de correction documentee du light-cone et la prouve au niveau du
test unitaire : la selection light-cone v2.3 note desormais les blocs exactement comme le
`qsa_index_kernel` dense - `sum_h ReLU(dot_h) + bias[b]` - donc un bloc dont le bias le porte
dans le top-K dense ne peut plus etre elague. Le moteur wired a ete recompile et installe par-dessus
le composant (les hash du manifeste mis a jour avec - une lecon que ce deploiement a enseignee),
l'evaluation appariee style RULER a ete relancee en conditions de reponses non nulles, et le Pagoda
Bench et l'epreuve pelican-bicycle rejoignent les mesures enregistrees de ce fork.
`releaseQualified` reste false ; pas de signature Authenticode Windows - la meme base honnete que
chaque release de ce fork.

## Installation et mise a jour

Terminez les requetes en cours, quittez Strata via la zone de notification et comparez l'empreinte
SHA-256.

{links} - [Guide d'installation](docs/HAKUA_INSTALL.md)
