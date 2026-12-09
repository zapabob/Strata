# Hakua / Strata 0.11.12

> Esta traduccion es un resumen. Los cambios completos estan en el [README en ingles](README.md).

El fork de Strata orientado a Windows para chats locales, analisis de archivos y tareas de agente.

Esta version convierte las mediciones de benchmark guardadas en una funcion de primera clase de
la aplicacion de escritorio: el host sirve el registro de resultados (`/api/benchmarks`, un
archivo, las estadisticas emparejadas de dos archivos), y la nueva pantalla Benchmarks lista las
mediciones, muestra las estadisticas emparejadas (prueba t emparejada, dz de Cohen, IC del 95%)
y exporta lo mostrado como JSON o CSV. El mismo release refuerza las cabeceras del host (la pagina
del token no se enmarca ni es enmarcada: XFO DENY, CSP `frame-ancestors 'none'`, nosniff,
no-referrer, COOP same-origin), y las cifras de la evaluacion emparejada estilo RULER aterrizan en
[PR #8925](https://github.com/Niko1221/Strata/pull/8925) (agujas agrupadas: 4,25 s -> 2,15 s,
p = 0.0078, dz = 0.80, ~1.98x). La ruta del flag `strata launch --hp-lightcone` esta verificada de
extremo a extremo. `releaseQualified` sigue en false; sin firma Authenticode de Windows - la misma
base honesta de cada release de este fork.

## Instalacion y actualizacion

Los archivos del instalador abajo siguen siendo los de 0.11.11 - este release es el codigo y el
tag; la siguiente compilacion del instalador incorpora el nuevo host. Termina las solicitudes en
curso, cierra Strata desde la bandeja y compara la suma SHA-256.

{links} - [Guia de instalacion](docs/HAKUA_INSTALL.md)
