# Hakua / Strata

[English](README.md) · [日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português (Brasil)](README.pt-BR.md) · [简体中文](README.zh-CN.md)

Ejecuta un modelo de IA en tu PC, haz preguntas en **Chat** y observa el uso de memoria y la velocidad de generación en **Monitor**. Otras aplicaciones pueden conectarse a través de la API local compatible con OpenAI o Anthropic.

[Descargas](https://github.com/zapabob/Strata/releases) · [Notas de la versión v0.17.0](_docs/RELEASE_NOTES_v0.17.0.md) · [Solución de problemas](docs/TROUBLESHOOTING.md)

## Novedades en v0.17.0

- **Interpolación hiperbólica de 4 tokens + HorizonKV `SBOX-8` Sparse O(1) KV + `SalienceNeedleVault`**: Interpolación hiperbólica cerrada alineada en fase por bloques de 4 tokens (`Z_4` / `M_4`, error **4,41×10⁻¹⁰** frente a **2,17×10⁻²** del centroide), banco asociativo O(1) de 4 vías `SalienceNeedleVault` para datos exactos en contexto medio y selección dispersa de presupuesto fijo `QBox × KBox` (`SBOX-8`, MIT HorizonKV) con anillo frío INT8 en RAM (`ri=16`, **0 B** de crecimiento de VRAM en RTX 3080 y RTX 5060 Ti).

- **Sincronización 3-way con upstream (`Niko1221/Strata` v0.2.44 / motor 0.1.96)**: **Hy4.1-Flash GGUF** nativo en 4 fabricantes (CUDA / HIP / Metal / SYCL, DFly2.1 + Vision, SWA ring KV 30×512, contexto 4K–1M, `--parallel`), optimizaciones CUDA Stage 1 y 2 para **NemoChonk GSQ-RCO** y correcciones de descarga TUI/CLI manteniendo intactas todas las funciones propias de Hakua.
- **DSV4.1 Engram (N-gram) en GUI y CLI (GLM-5.4, Meta Glimmer y Qwen4)**: Integración completa de `DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file` y tablas BF16 en motores C++, GUI (`NativeSettings`) y CLI (`--engram-dtype`, `--dsv41-shard3` / `--ngram-table`, `--engram-corr`).
- **Búsqueda O(1) + ocultación de lecturas en Prefill**: Caché O(1) asociativa de 4 vías + hilo residente + flujo CUDA H2D no bloqueante que ocultan el **100,0 %** de la latencia de lectura de Engram tras los GEMM de Prefill de la Capa 0 (**0 µs** de espera expuesta, **512/512** aciertos en caliente, exactitud bit a bit en RTX 3080 y RTX 5060 Ti).
- **Suite Cleanroom MIT CUDA 13.5 / C++20 y Oracle GGUF (`tools/`)**: Capa software **MXFP4/NVFP4** para RTX 3080 (`sm_86`) (**201,5 / 279,1 GB/s** Decode, **69,9 TFLOPS** Prefill), **GPU Soft-MCU** (**6,92×–8,09×**), **Hierarchical O(1) KV**, RTX 3080 FP16-accum (**105,8 TFLOPS**) y **Oracle GGUF** revisado.

## Elige un paquete para Windows x64

La versión de escritorio v0.17.0 no está firmada. Haz una copia de seguridad de tus chats y ajustes antes de actualizar. Consulta primero los [requisitos de hardware](docs/AI_REFERENCE.md) y los [tamaños de modelo](docs/MODELS.md). Instala el controlador de la GPU y descarga los pesos del modelo por separado.

| Paquete | Cómo iniciar |
| --- | --- |
| `Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip` | Extrae todo en una ruta local corta, cierra Strata y ejecuta `Start-Strata.cmd`. |
| `Strata-0.19.0-windows-x64-setup.exe` | Ejecuta el instalador para tu cuenta de Windows y abre Strata. |
| `Strata-0.19.0-windows-x64-portable.zip` | Extrae el ZIP en una carpeta nueva y abre `Strata\strata-desktop.exe`. |

Antes de abrir un paquete, descarga `SHA256SUMS` de la misma versión. En PowerShell, ejecuta el comando correspondiente en tu carpeta de descargas y compara el valor **Hash** completo con la entrada de ese nombre de archivo.

```powershell
Get-FileHash .\Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip -Algorithm SHA256
Get-FileHash .\Strata-0.19.0-windows-x64-setup.exe -Algorithm SHA256
Get-FileHash .\Strata-0.19.0-windows-x64-portable.zip -Algorithm SHA256
```

## Ubuntu 24.04 x86_64

Los paquetes de Ubuntu no forman parte de la versión v0.17.0; compílalos en Ubuntu 24.04 con `tools/release/build_ubuntu.py`. Un archivo All-in-One de Ubuntu incluye la interfaz en el navegador, Node, Control y ambos motores CUDA 13.5. Instala un controlador NVIDIA compatible y descarga el archivo y `SHA256SUMS` de la misma versión. Ejecuta estos comandos en tu carpeta de descargas.

```sh
archive=Strata-All-in-One-v0.17.0-ubuntu-x86_64-cuda135.tar.gz
grep -F "  $archive" SHA256SUMS | sha256sum --check --strict - &&
mkdir strata-0.17.0 &&
tar -xzf "$archive" -C strata-0.17.0 &&
./strata-0.17.0/start-strata.sh
```

Abre `http://127.0.0.1:8791` en este PC. Mantén abierta la terminal mientras uses Strata. Pulsa Ctrl+C en ella para detener el servidor. Descarga el modelo aparte.

## Inicia una conversación

1. Si usas el instalador independiente o el ZIP portátil, abre **Settings → Update engine** para obtener el motor para tu GPU. En todas las ediciones, elige un modelo compatible en **Models**. Usa **Settings** para ajustar las preferencias del modelo o [repartir el trabajo entre varias GPU](docs/MULTI_GPU.md).
2. En **Chat**, envía un mensaje breve. Para preguntas sobre imágenes, elige un modelo de visión y selecciona **+ → Take a photo**. Espera a la vista previa antes de pulsar **Capture**. Si la cámara falla, prueba **Flip camera**. La foto se adjunta como JPEG.
3. Revisa **Monitor** para ver el uso de memoria y el historial de solicitudes. Para conectar otra aplicación, abre **Serving** y copia el endpoint. Mantén `127.0.0.1` para permitir el acceso solo desde este PC.

## Ejecutar las pruebas de regresión de la GUI

Usa Node 24.22.3 y Edge o Chromium. En `app/host`, ejecuta lo siguiente en PowerShell.

```powershell
npm ci
npm run typecheck
npm run build
node tests/browser/camera-capture.mjs
node tests/browser/hakua-nav-regression.mjs
npm run serve
```

Deja el host en ejecución. En otra terminal dentro de `app/host`, ejecuta `node scripts/pw-real-e2e.mjs`. Define `STRATA_URL` si el host usa una dirección distinta de `http://127.0.0.1:8791`.

Playwright comprueba Chat, Models, Settings, Monitor y Serving, además del chat de Hakua y la captura con cámara mediante un flujo de vídeo simulado. La inferencia real con GPU requiere una validación aparte. Consulta las [pruebas experimentales de CUDA para GLM-5.4](engine/tests/glm54/README.md). La mera inspección de un paquete DFlash2 no verifica la decodificación especulativa.

[Terminal](docs/TERMINAL_LAUNCH.md) · [Instalación desde el código fuente](docs/SOURCE_INSTALL.md) · [Strata original](https://github.com/Niko1221/Strata) · [Licencia MIT](LICENSE)

Las licencias de los modelos se aplican por separado.
