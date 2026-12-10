# Hakua / Strata 0.11.15

> Esta traducao e um resumo. As mudancas completas estao no [README em ingles](README.md).

O fork do Strata orientado a Windows para chats locais, analise de arquivos e tarefas de agente.

Esta versao entrega o alinhamento bias[b] do light-cone no motor - a selecao exata agora pontua os
blocos com a mesma formula do `qsa_index_kernel` denso (`sum_h ReLU(dot_h) + bias[b]`), provada em
teste unitario para manter o top-K denso enviesado com zero falsos negativos - e a fundamenta em
uma campanha completa de medicoes: a escada de profundidade de fresh prefill ate 1M nesta maquina
(131K 2.790 / 262K 979 / 524K 1.436 / 1M 1.097 tok/s, nao monotona com um plato a partir de 264K),
o perfil GPU de 27 fases que localizou o verdadeiro gargalo (as leituras de linhas PLE em 59,2%,
nao o indexador QSA em 0,04%), a matriz A/B de modo de E/S e pipeline (todos mais lentos que o
padrao, nenhum adotado), e a reutilizacao de prefix medida em 89-100x com seu piso de RAM livre
encontrado nos logs. A barreira de divergencia gr_mix ja existia. A verificacao formal PhotonMHC
foi reproduzida no Windows. `releaseQualified` continua false; sem assinatura Authenticode do
Windows - a mesma base honesta de todo release deste fork.

## Instalacao e atualizacao

Conclua as solicitacoes em andamento, feche o Strata pela bandeja e compare o hash SHA-256.

[Release files](https://github.com/zapabob/Strata/releases/tag/v0.11.15) - [English](README.md) - [日本語](README.ja.md) - [Guia de instalacao](docs/HAKUA_INSTALL.md)
