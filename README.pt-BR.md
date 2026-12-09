# Hakua / Strata 0.11.12

> Esta traducao e um resumo. As mudancas completas estao no [README em ingles](README.md).

O fork do Strata orientado a Windows para chats locais, analise de arquivos e tarefas de agente.

Esta versao transforma as medicoes de benchmark salvas em parte integrante do aplicativo desktop:
o host serve o registro de resultados (`/api/benchmarks`, um arquivo, as estatisticas pareadas de
dois arquivos), e a nova tela Benchmarks lista as medicoes, exibe as estatisticas pareadas
(teste t pareado, dz de Cohen, IC de 95%) e exporta o que e mostrado como JSON ou CSV. O mesmo
release endurece os cabecalhos do host (a pagina do token nao emoldura nada nem e emoldurada:
XFO DENY, CSP `frame-ancestors 'none'`, nosniff, no-referrer, COOP same-origin), e os numeros da
avaliacao pareada estilo RULER pousam em
[PR #8925](https://github.com/Niko1221/Strata/pull/8925) (agulhas agrupadas: 4,25 s -> 2,15 s,
p = 0.0078, dz = 0.80, ~1.98x). O caminho da flag `strata launch --hp-lightcone` esta verificado
de ponta a ponta. `releaseQualified` continua false; sem assinatura Authenticode do Windows - a
mesma base honesta de todo release deste fork.

## Instalacao e atualizacao

Os arquivos do instalador abaixo continuam sendo os da 0.11.11 - este release e o codigo e a tag;
a proxima compilacao do instalador incorpora o novo host. Conclua as solicitacoes em andamento,
feche o Strata pela bandeja e compare o hash SHA-256.

{links} - [Guia de instalacao](docs/HAKUA_INSTALL.md)
