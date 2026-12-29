# Hakua / Strata

[English](README.md) · [日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Polski](README.pl.md) · [Português do Brasil](README.pt-BR.md) · [简体中文](README.zh-CN.md)

Utilisez un modèle de langage sur votre PC depuis **Chat**, le terminal ou une API locale. Avec un modèle compatible, vous pouvez joindre des images. **Monitor** distingue la mémoire utilisée, la vitesse de traitement de la demande et la vitesse de génération. Pour comparer les performances, gardez le même modèle, la même consigne, la même limite de contexte, le même mode de brouillon et la même température.

[Versions](https://github.com/zapabob/Strata/releases) · [Notes de la v0.20.0](https://github.com/zapabob/Strata/releases/tag/v0.20.0) · [Matériel et modèles](docs/AI_REFERENCE.md) · [Dépannage](docs/TROUBLESHOOTING.md)

## Démarrer sous Windows x64

Vérifiez que **v0.20.0** figure dans la liste des versions avant de suivre ces liens. Choisissez un paquet. Les fichiers Windows ne sont pas signés. Installez le pilote NVIDIA et téléchargez les poids du modèle séparément.

| Paquet | Utilisation |
| --- | --- |
| [`Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip) | **Application et moteurs CUDA 13.5.** Fermez Strata, décompressez toute l’archive dans un dossier local au chemin court et lancez `Start-Strata.cmd`. Le premier démarrage prépare une copie pour votre compte. |
| [`Strata-0.20.0-windows-x64-setup.exe`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-0.20.0-windows-x64-setup.exe) | **Mise à jour de l’application de bureau.** Sauvegardez les conversations et les réglages, fermez Strata et choisissez le dossier d’installation actuel. Installez le moteur séparément. |
| [`Strata-0.20.0-windows-x64-portable.zip`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-0.20.0-windows-x64-portable.zip) | **Application portable.** Décompressez toute l’archive dans un nouveau dossier et ouvrez `strata-desktop.exe`. Installez le moteur séparément. |
| [`Strata-glimmer-v0.20.0-windows-x64-cuda135.exe`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-glimmer-v0.20.0-windows-x64-cuda135.exe) | **Moteur Muse-Glimmer seul.** Pour un environnement CUDA déjà configuré. Pour une première installation, choisissez l’archive All-in-One. |

Avant d’ouvrir le fichier, comparez son empreinte SHA-256 complète à l’entrée du même nom dans le fichier [`SHA256SUMS`](https://github.com/zapabob/Strata/releases/download/v0.20.0/SHA256SUMS) de cette version. Cet exemple PowerShell vérifie l’archive All-in-One.

```powershell
Get-FileHash .\Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip -Algorithm SHA256
```

## Première conversation

1. Dans **Models**, choisissez un modèle compatible ou importez un fichier GGUF local. Vérifiez la mémoire libre de chaque GPU et la mémoire vive du PC.
2. Envoyez une courte question dans **Chat**. Pour joindre une image, sélectionnez dans **Settings** un modèle de vision et son projecteur.
3. Pour connecter une autre application, copiez l’adresse et l’identifiant du modèle depuis **Serving**. Gardez `127.0.0.1` pour un accès limité à ce PC.

## Fichiers GGUF mixtes dans la version 0.20.0

Le décodeur Universal compilé avec CMake lit **37 formats de stockage des tenseurs**. Un fichier dont le nom contient `Q4_K_M` peut aussi renfermer des tenseurs `Q6_K`. Le lecteur vérifie le type, les dimensions et la plage d’octets de chaque tenseur dans le fragment qui le contient.

Un décodeur FP64 indépendant vérifie des échantillons des poids enregistrés. Ce test ne mesure pas l’écart avec les poids d’origine. L’inférence exige aussi un moteur compatible avec l’architecture et les transformations du modèle. Les modèles Gyro ou Prism qui appliquent une rotation aux activations nécessitent un moteur spécialisé.

Les nouveautés de [Strata 0.2.45](https://github.com/Niko1221/Strata/releases/tag/v0.2.45) permettent d’exporter les résultats des tests de performance en PNG. Dans le moteur intégré, `--tp 0` répartit Muse-Glimmer par couches. La [comparaison avec Strata et FP64](engine/tests/muse_glimmer/strata_oracle/README.md) porte sur le code C11, C++20 et CUDA 13.5 de Hakua. Elle couvre 37 formats avec FP64 et 26 avec la version CPU de Strata.

[Formats et limites](engine/src/universal_gguf/ORACLE_LAYERS.md) · [Reproduire la vérification FP64](engine/tests/muse_glimmer/FP64_AUDIT.md)

## Terminal

Lorsque `strata` est dans votre PATH, la première commande affiche le plan de lancement de Muse-Glimmer avec Engram désactivé, sans démarrer l’inférence. La seconde indique l’état du serveur.

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype off
strata launch --status
```

### Muse-Glimmer et Q4D4

Dans les réglages du modèle, laissez **DSV4.1 Engram source** sur **Off** en usage courant. Choisissez **Local Q8_0** pour une table locale. Seule l’option **Hugging Face Q8_0 (range reads)** demande des lignes par HTTPS depuis une révision fixe. Le service voit les positions des lignes, qui dépendent de votre saisie.

Utilisez une seule session et un adaptateur mHC adapté à Muse. Si la table Q4D4 avec les rangs de fusion des jetons n’est pas intégrée à l’adaptateur, fournissez-la séparément. Remplacez les noms d’exemple par les chemins de vos fichiers pour prévisualiser l’option en ligne.

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype hf-q8 --engram-corr "muse-adapter.gguf" --q4d4-map "muse.q4d4"
```

Vérifiez le plan et les éventuels téléchargements de modèles ou de moteurs. Retirez `--plan` au moment du lancement. Pour désactiver Engram, retirez les deux options de fichier et lancez avec `--engram-dtype off`.

### Réglages expérimentaux

- **Muse resident KV (BasinKV)** est désactivé par défaut. `--resident-kv all` évalue toutes les pages admissibles et `--resident-kv rotate256` en examine jusqu’à 256 par tête d’attention à chaque étape. Les deux modes utilisent l’attention éparse et conservent l’historique INT8 en mémoire vive. Les réponses peuvent changer et la mémoire requise augmente avec le contexte. Utilisez une session et le cache KV en mode Auto ou FP16. Désactivez le brouillon, l’anticipation du texte et l’index QSA. Comparez avec `--resident-kv off`.
- La **sélection par cône de lumière** et le **mélange résiduel par matrices bistochastiques** sont actifs par défaut, respectivement pour les couches QSA et les couches à quatre flux compatibles. Ajoutez `--hp-lightcone off --hp-residual off` pour les désactiver.

### QSA indexer

[`MGQSA001`](docs/MUSE_MOE4.md#qsa-indexer) et `SFQSA002` sont deux formats d’index facultatifs. Le moteur natif `strata-glimmer` accepte `--qsa-index FILE`. Pour `SFQSA002`, utilisez une seule session sans brouillon ni anticipation. Comparez la même consigne avec `--qsa-index off`.

## Compilation et vérification

Exécutez `python tools/check` à la racine du dépôt. Dans `app/host`, lancez `npm ci`, `npm run typecheck`, `npm test` et `npm run build`. Vérifiez séparément l’interface dans le navigateur et l’inférence sur GPU.

[Terminal](docs/TERMINAL_LAUNCH.md) · [Installation depuis les sources](docs/SOURCE_INSTALL.md) · [Plusieurs GPU](docs/MULTI_GPU.md) · [Projet Strata d’origine](https://github.com/Niko1221/Strata) · [Licence MIT](LICENSE)

Les poids des modèles et les bibliothèques incluses ont leurs propres licences.
