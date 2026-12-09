# Hakua / Strata 0.11.13

> Esta traducao e um resumo. As mudancas completas estao no [README em ingles](README.md).

O fork do Strata orientado a Windows para chats locais, analise de arquivos e tarefas de agente.

Esta versao fecha a lacuna de correcao documentada do light-cone e a prova no nivel de teste
unitario: a selecao light-cone v2.3 agora pontua os blocos exatamente como o `qsa_index_kernel`
denso - `sum_h ReLU(dot_h) + bias[b]` - de modo que um bloco cujo bias o leva ao top-K denso nao
pode mais ser podado. O engine wired foi recompilado e instalado sobre o componente (os hashes do
manifesto atualizados junto - licao que este deploy ensinou), a avaliacao pareada estilo RULER foi
refeita em condicoes de resposta nao nula, e o Pagoda Bench e a prova do pelican-bicycle entram
nas medicoes registradas deste fork. `releaseQualified` continua false; sem assinatura
Authenticode do Windows - a mesma base honesta de todo release deste fork.

## Instalacao e atualizacao

Conclua as solicitacoes em andamento, feche o Strata pela bandeja e compare o hash SHA-256.

{links} - [Guia de instalacao](docs/HAKUA_INSTALL.md)
