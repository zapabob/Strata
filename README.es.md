# Hakua / Strata

[English](README.md) · [日本語](README.ja.md) · [Deutsch](README.de.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português do Brasil](README.pt-BR.md) · [简体中文](README.zh-CN.md)

Ejecuta un modelo de lenguaje en tu PC desde **Chat**, la terminal o una API local. Con un modelo compatible también puedes adjuntar imágenes. **Monitor** muestra el consumo de memoria y las velocidades de procesamiento de la entrada y de generación por separado. Para comparar resultados, mantén el mismo modelo, mensaje, límite de contexto, modo de borrador y temperatura.

[Versiones](https://github.com/zapabob/Strata/releases) · [Notas de la v0.20.0](https://github.com/zapabob/Strata/releases/tag/v0.20.0) · [Hardware y modelos](docs/AI_REFERENCE.md) · [Solución de problemas](docs/TROUBLESHOOTING.md)

## Primeros pasos en Windows x64

Comprueba que **v0.20.0** figure en la lista de versiones antes de usar estos enlaces. Elige un paquete. Los archivos para Windows no están firmados. Instala el controlador de NVIDIA y descarga los pesos del modelo por separado.

| Paquete | Uso e instalación |
| --- | --- |
| [`Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip) | **Aplicación y motores CUDA 13.5.** Cierra Strata, extrae todo en una ruta local corta y ejecuta `Start-Strata.cmd`. El primer inicio prepara una copia para tu cuenta. |
| [`Strata-0.20.0-windows-x64-setup.exe`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-0.20.0-windows-x64-setup.exe) | **Actualizar la aplicación de escritorio.** Guarda una copia de los chats y ajustes, cierra Strata y selecciona la carpeta actual de instalación. Instala el motor por separado. |
| [`Strata-0.20.0-windows-x64-portable.zip`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-0.20.0-windows-x64-portable.zip) | **Aplicación portátil.** Extrae todo el archivo en una carpeta nueva y ejecuta `strata-desktop.exe`. Instala el motor por separado. |
| [`Strata-glimmer-v0.20.0-windows-x64-cuda135.exe`](https://github.com/zapabob/Strata/releases/download/v0.20.0/Strata-glimmer-v0.20.0-windows-x64-cuda135.exe) | **Solo el motor Muse-Glimmer.** Para entornos CUDA ya configurados. En la primera instalación, usa el paquete All-in-One. |

Antes de abrir el archivo, compara su SHA-256 completo con la entrada del mismo nombre en [`SHA256SUMS`](https://github.com/zapabob/Strata/releases/download/v0.20.0/SHA256SUMS) de esa versión. Este ejemplo de PowerShell comprueba el ZIP All-in-One.

```powershell
Get-FileHash .\Strata-All-in-One-v0.20.0-windows-x64-cuda135.zip -Algorithm SHA256
```

## Primera conversación

1. Elige un modelo compatible en **Models** o importa un GGUF local. Comprueba la memoria disponible en cada GPU y la RAM del sistema.
2. Envía una pregunta breve en **Chat**. Para adjuntar imágenes, selecciona un modelo de visión y el proyector correspondiente en **Settings**.
3. Para conectar otra aplicación, copia la dirección y el identificador del modelo desde **Serving**. Mantén `127.0.0.1` para el acceso desde este PC.

## Archivos GGUF mixtos en 0.20.0

El decodificador Universal compilado con CMake lee **37 formatos de almacenamiento de tensores**. Un archivo con `Q4_K_M` en el nombre también puede contener tensores `Q6_K`. El lector valida el tipo, las dimensiones y el intervalo de bytes de cada tensor en el fragmento que lo contiene.

Un decodificador FP64 independiente comprueba muestras de los pesos almacenados. No mide la pérdida respecto a los pesos originales. Para la inferencia, el motor debe admitir la arquitectura y sus transformaciones. Los modelos Gyro o Prism que requieran rotar las activaciones necesitan un motor específico compatible.

Con los cambios de [Strata 0.2.45](https://github.com/Niko1221/Strata/releases/tag/v0.2.45) puedes exportar los resultados del banco de pruebas en PNG. El motor integrado permite repartir Muse-Glimmer por capas con `--tp 0`. En la [comparación con Strata y FP64](engine/tests/muse_glimmer/strata_oracle/README.md) comprobamos el código de Hakua en C11, C++20 y CUDA 13.5 para 37 formatos con FP64 y 26 con la implementación de Strata para CPU.

[Formatos y límites](engine/src/universal_gguf/ORACLE_LAYERS.md) · [Reproducir la comprobación FP64](engine/tests/muse_glimmer/FP64_AUDIT.md)

## Terminal

Si `strata` está en el PATH, el primer comando muestra el plan de inicio de Muse-Glimmer con Engram desactivado, sin iniciar la inferencia. El segundo consulta el estado del servidor.

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype off
strata launch --status
```

### Muse-Glimmer y Q4D4

En la configuración del modelo, deja **DSV4.1 Engram source** en **Off** para el uso habitual. Elige **Local Q8_0** para una tabla local. Solo **Hugging Face Q8_0 (range reads)** solicita filas por HTTPS desde una revisión fija. El servicio ve las posiciones de las filas, que dependen de tu entrada.

Usa una sola sesión y un adaptador mHC compatible con Muse. Si el adaptador no incluye el mapa Q4D4 con las prioridades de tokenización, indícalo por separado. Sustituye estos nombres por tus rutas para consultar el plan de la opción en línea.

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype hf-q8 --engram-corr "muse-adapter.gguf" --q4d4-map "muse.q4d4"
```

Revisa el plan y las descargas de modelos o motores. Quita `--plan` solo cuando quieras iniciar. Para desactivar Engram, omite las dos opciones de archivo y usa `--engram-dtype off`.

### Ajustes experimentales

- **Muse resident KV (BasinKV)** viene desactivado. `--resident-kv all` puntúa todas las páginas válidas y `--resident-kv rotate256` revisa hasta 256 por cabeza de atención en cada paso. Ambos aplican atención dispersa y almacenan el historial INT8 en la RAM del sistema. Las respuestas pueden variar y el consumo de RAM crece con el contexto. Usa una sesión y KV en Auto o FP16. Desactiva el borrador, la anticipación de texto y el índice QSA. Compara con `--resident-kv off`.
- La **selección por cono de luz** en capas QSA compatibles y la **mezcla residual con matrices doblemente estocásticas** en capas compatibles de cuatro flujos vienen activadas. Para desactivarlas, añade `--hp-lightcone off --hp-residual off`.

### QSA indexer

[`MGQSA001`](docs/MUSE_MOE4.md#qsa-indexer) y `SFQSA002` son formatos distintos de índice opcional. El motor nativo `strata-glimmer` acepta `--qsa-index FILE`. Para `SFQSA002` usa una sesión sin borrador ni anticipación de texto. Compara la misma entrada con `--qsa-index off`.

## Compilar y verificar

Ejecuta `python tools/check` en la raíz del repositorio. En `app/host` ejecuta `npm ci`, `npm run typecheck`, `npm test` y `npm run build`. Verifica por separado el navegador y la inferencia en GPU.

[Terminal](docs/TERMINAL_LAUNCH.md) · [Instalación desde el código fuente](docs/SOURCE_INSTALL.md) · [Varias GPU](docs/MULTI_GPU.md) · [Strata original](https://github.com/Niko1221/Strata) · [Licencia MIT](LICENSE)

Los pesos de modelos y las bibliotecas incluidas tienen licencias propias.
