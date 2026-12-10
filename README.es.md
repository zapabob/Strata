# Hakua / Strata 0.11.15

> Esta traduccion es un resumen. Los cambios completos estan en el [README en ingles](README.md).

El fork de Strata orientado a Windows para chats locales, analisis de archivos y tareas de agente.

Esta version entrega la alineacion bias[b] del light-cone en el motor - la seleccion exacta ahora
puntua los bloques con la misma formula que el `qsa_index_kernel` denso (`sum_h ReLU(dot_h) +
bias[b]`), probada unitariamente para mantener el top-K denso sesgado con cero falsos negativos -
y la fundamenta en una campana completa de mediciones: la escalera de profundidad de fresh prefill
hasta 1M en esta maquina (131K 2.790 / 262K 979 / 524K 1.436 / 1M 1.097 tok/s, no monotona con un
meseta desde 264K), el perfil GPU de 27 fases que localizo el cuello de botella real (las lecturas
de filas PLE al 59,2%, no el indexador QSA al 0,04%), la matriz A/B de modo de E/S y pipeline
(todos mas lentos que el predeterminado, ninguno adoptado), y la reutilizacion de prefix medida en
89-100x con su umbral de RAM libre encontrado en los registros. La barrera de divergencia gr_mix ya
estaba presente. La verificacion formal PhotonMHC se reprodujo en Windows. `releaseQualified`
sigue en false; sin firma Authenticode de Windows - la misma base honesta de cada release de este fork.

## Instalacion y actualizacion

Termina las solicitudes en curso, cierra Strata desde la bandeja y compara la suma SHA-256.

[Release files](https://github.com/zapabob/Strata/releases/tag/v0.11.15) - [English](README.md) - [日本語](README.ja.md) - [Guia de instalacion](docs/HAKUA_INSTALL.md)
