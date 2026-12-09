# Hakua / Strata 0.11.13

> Esta traduccion es un resumen. Los cambios completos estan en el [README en ingles](README.md).

El fork de Strata orientado a Windows para chats locales, analisis de archivos y tareas de agente.

Esta version cierra la laguna de correccion documentada del light-cone y la demuestra a nivel de
prueba unitaria: la seleccion light-cone v2.3 ahora puntua los bloques exactamente como el
`qsa_index_kernel` denso - `sum_h ReLU(dot_h) + bias[b]` - de modo que un bloque cuyo bias lo
lleva al top-K denso ya no puede podarse. El engine wired se recompilo e instalo sobre el
componente (los hashes del manifiesto se actualizaron junto con el - leccion que enseno este
deploy), la evaluacion emparejada estilo RULER se volvio a ejecutar en condiciones de respuesta
no nula, y el Pagoda Bench y la prueba del pelican-bicycle se anaden a las mediciones
registradas de este fork. `releaseQualified` sigue en false; sin firma Authenticode de Windows -
la misma base honesta de cada release de este fork.

## Instalacion y actualizacion

Termina las solicitudes en curso, cierra Strata desde la bandeja y compara la suma SHA-256.

{links} - [Guia de instalacion](docs/HAKUA_INSTALL.md)
