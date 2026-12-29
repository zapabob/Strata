# Hakua / Strata

[English](README.md) · [日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [简体中文](README.zh-CN.md)

Use um modelo de linguagem no seu PC pelo **Chat**, pelo terminal ou por uma API local. Com um modelo compatível, você também pode anexar imagens. O **Monitor** mostra o uso de memória e separa a velocidade de processamento da entrada da velocidade de geração. Para comparar resultados, mantenha o mesmo modelo, texto, limite de contexto, modo de rascunho e temperatura.

[Versões](https://github.com/zapabob/Strata/releases) · [Notas da v0.20.0](https://github.com/zapabob/Strata/releases/tag/v0.20.0) · [Hardware e modelos](docs/AI_REFERENCE.md) · [Solução de problemas](docs/TROUBLESHOOTING.md)

## Primeiros passos no Windows x64

Confira se **v0.20.0** aparece na lista de versões antes de usar os links abaixo. Escolha um pacote. Os arquivos do Windows não têm assinatura digital. Instale o driver da NVIDIA e baixe os pesos do modelo separadamente.

| Pacote | Uso e instalação |
| --- | --- |
| [`Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip) | **Aplicativo e motores CUDA 13.5.** Feche o Strata, extraia o conteúdo para uma pasta local com caminho curto e execute `Start-Strata.cmd`. Na primeira inicialização, o programa prepara uma cópia para sua conta. |
| [`Strata-0.20.0-windows-x64-setup.exe`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-0.20.0-windows-x64-setup.exe) | **Atualização do aplicativo.** Faça backup das conversas e configurações, feche o Strata e escolha a pasta atual de instalação. Instale o motor separadamente. |
| [`Strata-0.20.0-windows-x64-portable.zip`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-0.20.0-windows-x64-portable.zip) | **Aplicativo portátil.** Extraia todo o arquivo em uma pasta nova e execute `strata-desktop.exe`. Instale o motor separadamente. |
| [`Strata-glimmer-v0.20.0-windows-x64-cuda135.exe`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-glimmer-v0.20.0-windows-x64-cuda135.exe) | **Apenas o motor Muse-Glimmer.** Para quem já configurou o ambiente CUDA. Na primeira instalação, prefira o pacote All-in-One. |

Antes de abrir o arquivo, compare o SHA-256 completo com a linha de mesmo nome em [`SHA256SUMS`](https://github.com/zapabob/Strata/releases/download/v0.20.0/SHA256SUMS) da mesma versão. Este exemplo do PowerShell verifica o ZIP All-in-One.

```powershell
Get-FileHash .\Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip -Algorithm SHA256
```

## Primeira conversa

1. Em **Models**, escolha um modelo compatível ou importe um GGUF local. Verifique a memória disponível em cada GPU e a RAM livre do sistema.
2. Envie uma pergunta curta no **Chat**. Para anexar uma imagem, escolha um modelo de visão e o projetor correspondente em **Settings**.
3. Para conectar outro aplicativo, copie o endereço e o identificador do modelo em **Serving**. Mantenha `127.0.0.1` para acesso apenas neste computador.

## Arquivos GGUF mistos na versão 0.20.0

O decodificador Universal compilado com CMake lê **37 formatos de armazenamento de tensores**. Um arquivo com `Q4_K_M` no nome também pode conter tensores `Q6_K`. O leitor confere o tipo, as dimensões e o intervalo de bytes de cada tensor na parte do arquivo que o contém.

Um decodificador FP64 independente verifica amostras dos pesos armazenados. Esse teste não mede a diferença em relação aos pesos originais. A inferência também requer suporte à arquitetura e às transformações do modelo. Modelos Gyro ou Prism que exigem rotação das ativações precisam de um motor específico compatível.

Com as mudanças do [Strata 0.2.45](https://github.com/Niko1221/Strata/releases/tag/v0.2.45), você pode exportar os resultados dos testes de desempenho em PNG. No mecanismo integrado, use `--tp 0` para dividir o Muse-Glimmer por camadas. A [comparação com o Strata e FP64](engine/tests/muse_glimmer/strata_oracle/README.md) cobre o código C11, C++20 e CUDA 13.5 do Hakua em 37 formatos com FP64 e em 26 com a versão do Strata para CPU.

[Formatos e limites](engine/src/universal_gguf/ORACLE_LAYERS.md) · [Reproduzir a verificação FP64](engine/tests/muse_glimmer/FP64_AUDIT.md)

## Terminal

Com `strata` no PATH, o primeiro comando mostra o plano de inicialização do Muse-Glimmer com o Engram desligado, sem iniciar a inferência. O segundo consulta o estado do servidor.

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype off
strata launch --status
```

### Muse-Glimmer e Q4D4

Nas configurações do modelo, mantenha **DSV4.1 Engram source** em **Off** para o uso comum. Escolha **Local Q8_0** para uma tabela local. Só a opção **Hugging Face Q8_0 (range reads)** solicita linhas por HTTPS a partir de uma revisão fixa. O serviço vê as posições das linhas, que dependem da sua entrada.

Use uma única sessão e um adaptador mHC compatível com o Muse. Se o adaptador não incluir o mapa Q4D4 com a ordem de combinação dos tokens, forneça-o separadamente. Substitua os nomes de exemplo pelos caminhos dos seus arquivos para ver o plano da opção online.

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype hf-q8 --engram-corr "muse-adapter.gguf" --q4d4-map "muse.q4d4"
```

Confira o plano e os possíveis downloads do modelo e do motor. Remova `--plan` apenas quando quiser iniciar. Para desligar o Engram, omita as duas opções de arquivo e use `--engram-dtype off`.

### Configurações experimentais

- **Muse resident KV (BasinKV)** vem desativado. `--resident-kv all` avalia todas as páginas elegíveis e `--resident-kv rotate256` examina até 256 por cabeça de atenção a cada passo. Os dois modos usam atenção esparsa e armazenam o histórico em INT8 na RAM do sistema. As respostas podem mudar e o consumo de RAM cresce com o contexto. Use uma sessão e KV em Auto ou FP16. Desative o rascunho, a antecipação de texto e o índice QSA. Compare com `--resident-kv off`.
- A **seleção por cone de luz** nas camadas QSA compatíveis e a **mistura residual por matrizes duplamente estocásticas** nas camadas compatíveis de quatro fluxos vêm ativadas. Para desligar ambas, acrescente `--hp-lightcone off --hp-residual off`.

### QSA indexer

[`MGQSA001`](docs/MUSE_MOE4.md#qsa-indexer) e `SFQSA002` são dois formatos de índice opcionais. O motor nativo `strata-glimmer` aceita `--qsa-index FILE`. Para `SFQSA002`, use uma sessão sem rascunho nem antecipação. Compare a mesma entrada com `--qsa-index off`.

## Compilar e verificar

Execute `python tools/check` na raiz do repositório. Em `app/host`, execute `npm ci`, `npm run typecheck`, `npm test` e `npm run build`. Verifique separadamente a interface no navegador e a inferência na GPU.

[Terminal](docs/TERMINAL_LAUNCH.md) · [Instalação pelo código-fonte](docs/SOURCE_INSTALL.md) · [Várias GPUs](docs/MULTI_GPU.md) · [Projeto Strata original](https://github.com/Niko1221/Strata) · [Licença MIT](LICENSE)

Os pesos dos modelos e as bibliotecas incluídas têm licenças próprias.
