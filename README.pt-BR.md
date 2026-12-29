# Hakua / Strata

[English](README.md) · [日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português (Brasil)](README.pt-BR.md) · [简体中文](README.zh-CN.md)

Execute um modelo de IA no seu PC, faça perguntas em **Chat** e acompanhe o uso de memória e a velocidade de geração em **Monitor**. Outros aplicativos podem se conectar pela API local compatível com OpenAI ou Anthropic.

[Downloads](https://github.com/zapabob/Strata/releases) · [Notas da versão v0.17.0](_docs/RELEASE_NOTES_v0.17.0.md) · [Solução de problemas](docs/TROUBLESHOOTING.md)

## Novidades na v0.17.0

- **Interpolação hiperbólica de 4 tokens + HorizonKV `SBOX-8` Sparse O(1) KV + `SalienceNeedleVault`**: Interpolação hiperbólica fechada alinhada por fase em blocos de 4 tokens (`Z_4` / `M_4`, erro de **4,41×10⁻¹⁰** vs **2,17×10⁻²** no centroide), cofre associativo O(1) de 4 vias `SalienceNeedleVault` para fatos exatos no meio do contexto e seleção esparsa de orçamento fixo `QBox × KBox` (`SBOX-8`, MIT HorizonKV) com anel frio INT8 em RAM (`ri=16`, **0 B** de crescimento de VRAM na RTX 3080 e RTX 5060 Ti).

- **Sincronização 3-way completa com o upstream (`Niko1221/Strata` v0.2.44 / motor 0.1.96)**: **Hy4.1-Flash GGUF** nativo em 4 fabricantes (CUDA / HIP / Metal / SYCL, DFly2.1 + Vision, SWA ring KV 30×512, contexto 4K–1M, `--parallel`), otimizações CUDA Stage 1 e 2 para **NemoChonk GSQ-RCO** e correções de download TUI/CLI preservando todos os recursos exclusivos do Hakua.
- **DSV4.1 Engram (N-gram) em GUI e CLI (GLM-5.4, Meta Glimmer e Qwen4)**: Integração ponta a ponta de `DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file` e tabelas BF16 nos motores C++, GUI (`NativeSettings`) e CLI (`--engram-dtype`, `--dsv41-shard3` / `--ngram-table`, `--engram-corr`).
- **Busca O(1) + ocultação de leitura no Prefill**: Cache O(1) associativo de 4 vias + worker residente + stream CUDA H2D não bloqueante ocultam **100,0%** da latência de leitura do Engram atrás dos GEMMs da Camada 0 (**0 µs** de espera exposta, **512/512** acertos quentes, exato bit a bit na RTX 3080 e RTX 5060 Ti).
- **Suíte Cleanroom MIT CUDA 13.5 / C++20 e Oracle GGUF (`tools/`)**: Camada software **MXFP4/NVFP4** para RTX 3080 (`sm_86`) (**201,5 / 279,1 GB/s** Decode, **69,9 TFLOPS** Prefill), **GPU Soft-MCU** (**6,92×–8,09×**), **Hierarchical O(1) KV**, RTX 3080 FP16-accum (**105,8 TFLOPS**) e **Oracle GGUF** revisado.

## Escolha um pacote para Windows x64

A versão para desktop v0.17.0 não é assinada. Faça backup das conversas e configurações antes de atualizar. Verifique primeiro os [requisitos de hardware](docs/AI_REFERENCE.md) e os [tamanhos dos modelos](docs/MODELS.md). Instale o driver da GPU e baixe os pesos do modelo separadamente.

| Pacote | Como iniciar |
| --- | --- |
| `Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip` | Extraia tudo em um caminho local curto, feche o Strata e execute `Start-Strata.cmd`. |
| `Strata-0.19.0-windows-x64-setup.exe` | Execute o instalador para a sua conta do Windows e abra o Strata. |
| `Strata-0.19.0-windows-x64-portable.zip` | Extraia para uma pasta nova e abra `Strata\strata-desktop.exe`. |

Antes de abrir um pacote, baixe o `SHA256SUMS` da mesma versão. No PowerShell, execute o comando correspondente na pasta de downloads e compare o valor **Hash** completo com a linha desse nome de arquivo.

```powershell
Get-FileHash .\Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip -Algorithm SHA256
Get-FileHash .\Strata-0.19.0-windows-x64-setup.exe -Algorithm SHA256
Get-FileHash .\Strata-0.19.0-windows-x64-portable.zip -Algorithm SHA256
```

## Ubuntu 24.04 x86_64

Os pacotes para Ubuntu não fazem parte da versão v0.17.0; compile-os no Ubuntu 24.04 com `tools/release/build_ubuntu.py`. Um arquivo All-in-One do Ubuntu inclui a interface no navegador, Node, Control e os dois motores CUDA 13.5. Instale um driver NVIDIA compatível e baixe o arquivo e o `SHA256SUMS` da mesma versão. Execute estes comandos na pasta de downloads.

```sh
archive=Strata-All-in-One-v0.17.0-ubuntu-x86_64-cuda135.tar.gz
grep -F "  $archive" SHA256SUMS | sha256sum --check --strict - &&
mkdir strata-0.17.0 &&
tar -xzf "$archive" -C strata-0.17.0 &&
./strata-0.17.0/start-strata.sh
```

Abra `http://127.0.0.1:8791` neste PC. Mantenha o terminal aberto enquanto usa o Strata. Pressione Ctrl+C nele para parar o servidor. Baixe o modelo separadamente.

## Inicie uma conversa

1. No instalador autônomo ou no ZIP portátil, use **Settings → Update engine** para obter o motor para a sua GPU. Em todas as edições, escolha um modelo compatível em **Models**. Use **Settings** para ajustar as preferências do modelo ou [dividir o trabalho entre várias GPUs](docs/MULTI_GPU.md).
2. Em **Chat**, envie uma mensagem curta. Para perguntas sobre imagens, escolha um modelo de visão e selecione **+ → Take a photo**. Aguarde a prévia antes de pressionar **Capture**. Se a câmera falhar, tente **Flip camera**. A foto é anexada como JPEG.
3. Verifique em **Monitor** o uso de memória e o histórico de solicitações. Para conectar outro aplicativo, abra **Serving** e copie o endpoint. Mantenha `127.0.0.1` para permitir acesso apenas deste PC.

## Execute os testes de regressão da GUI

Use Node 24.22.3 e Edge ou Chromium. Em `app/host`, execute o seguinte no PowerShell.

```powershell
npm ci
npm run typecheck
npm run build
node tests/browser/camera-capture.mjs
node tests/browser/hakua-nav-regression.mjs
npm run serve
```

Deixe o host em execução. Em outro terminal, dentro de `app/host`, execute `node scripts/pw-real-e2e.mjs`. Defina `STRATA_URL` se o host usar outro endereço além de `http://127.0.0.1:8791`.

O Playwright verifica Chat, Models, Settings, Monitor e Serving, além do chat do Hakua e da captura pela câmera com um fluxo de vídeo simulado. A inferência real na GPU exige validação separada. Consulte os [testes CUDA experimentais do GLM-5.4](engine/tests/glm54/README.md). Apenas inspecionar um pacote DFlash2 não comprova a decodificação especulativa.

[Terminal](docs/TERMINAL_LAUNCH.md) · [Instalação a partir do código-fonte](docs/SOURCE_INSTALL.md) · [Strata original](https://github.com/Niko1221/Strata) · [Licença MIT](LICENSE)

As licenças dos modelos se aplicam separadamente.
