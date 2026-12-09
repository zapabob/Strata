# Hakua / Strata 0.11.11

> Esta traduccion es un resumen. Los cambios completos estan en el [README en ingles](README.md).

El fork de Strata orientado a Windows para chats locales, analisis de archivos y tareas de agentes.

Esta version cablea la seleccion exacta Light-Cone v2.3 en la ruta de servicio QSA (la puerta opt-in STRATA_HP_LIGHTCONE=1; sin la puerta, la ruta es identica byte a byte al release), incluye la prueba Lean HyperPhotonTheory v31 (4,043 lineas, Lean 4.36.0, verificada en 11,8 s, exit 0) y restaura las tolerancias del cargador de servicio que el intake 0.2.29 habia vuelto fatales - la configuracion canonica v2-AD vuelve a cargar. Las mediciones A/B y needle estan en curso; sus cifras llegaran a la PR #8925.

## Instalacion y actualizacion

Deja terminar las solicitudes en curso, cierra Strata desde la bandeja y compara la suma SHA-256. Luego ejecuta el Setup con tu cuenta habitual de Windows. Los modelos y los motores adicionales se entregan por separado.

[Release files](https://github.com/zapabob/Strata/releases/tag/v0.11.11) - [English](README.md) - [日本語](README.ja.md)
 - [Guia de instalacion](docs/HAKUA_INSTALL.md)
