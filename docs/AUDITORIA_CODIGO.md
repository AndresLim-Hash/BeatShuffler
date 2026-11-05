# Auditoría de código

5 de noviembre de 2026. Las medidas y sus salidas están en `D:\BeatShufflerData\medidas\auditoria`.

## Validación externa

| Prueba | Antes | Ahora |
|---|---|---|
| Validador de Steinberg (VST3 SDK 3.8.1), modo extensivo | 536 correctas, 1 fallo | 537 correctas, 0 fallos |
| pluginval 1.0.4, nivel 10 (el máximo) | Correcto | Correcto |
| Avisos del compilador en el plugin | 0 | 0 |

El fallo de Steinberg era que el programa por defecto no tenía nombre.

**AddressSanitizer** (accesos a memoria incorrectos): sin errores en `BeatShufflerTests` (138 comprobaciones) y `AudioCheck` (114) sobre la versión final. `HqCheck` se pasó sobre el código anterior a la limpieza y no llegó a terminar por el reinicio del equipo: tampoco dio errores hasta ese punto.

## Latencia, fase y estéreo

Lo mide `BeatShufflerAudioCheck` con el procesador real: graba un loop estéreo pensado para delatar cada problema, lo analiza, lo reproduce y lo compara muestra a muestra con lo que entró.

| Comprobación | Resultado |
|---|---|
| Latencia declarada y paso directo (44,1, 48 y 96 kHz; bloques de 32, 511 y 1024) | 0 muestras; la entrada sale exacta |
| Desfase del patrón original (NO, FAST, HQ, STEM) | 0 muestras en todos |
| Polaridad | Correcta en todos |
| Nulo contra la grabación | De -69 a -94 dB según el modo |
| Exportado y suma de stems | Igual que en directo |
| Imagen estéreo (balance, correlación, diferencia de tiempo L/R) | Se conserva |
| Tamaño de bloque (de 16 a 4096) | Mismo resultado: -126 dB de diferencia |

Dos fallos reales encontrados y corregidos:

- **Proyecto estéreo en pista mono:** solo sonaba el canal izquierdo. Ahora suena la mezcla L+R (nulo de -8 a -83 dB).
- **Proyecto abierto a otra frecuencia de muestreo:** la interpolación lineal perdía unos 3 dB de agudos, y cada golpe se movía hasta media muestra. Ahora usa un filtro sinc y coloca los golpes entre muestras: agudos +0,09 dB, nulo -39,9 dB hasta 15 kHz. No llega a los niveles de la misma frecuencia, y en parte es por el filtro de referencia. El límite de esta prueba es -35 dB.

## Recursos

| Medida | Antes | Ahora |
|---|---|---|
| Audio, patrón original (bloque de 256) | 6,29 µs | 0,66 µs |
| Audio, patrón con 6 veces más golpes | 20,98 µs | 1,87 µs |
| Peor bloque, patrón denso | 120,6 µs | 88,1 µs |
| Interfaz quieta | 4,06 % de un núcleo | 0,94 % |
| Interfaz con el patrón sonando | 34,7 % | 8-9 % |
| Tamaño del plugin | 165 MB | 68 MB |

Lo que costaba era la interfaz, no el audio. Con el patrón sonando redibujaba cada golpe 60 veces por segundo. Ahora guarda el fondo y solo repinta el cursor y los golpes que se iluminan.

**Cambios que se notan:** la interfaz va a 30 fps en vez de 60 y el brillo de los golpes al sonar es algo más simple.

## Limpieza

- **LarsNet fuera:** 98 MB, su licencia no comercial y el código de su red. `StemSeparator.cpp` pasa de 799 a 216 líneas. Si falta nuestro modelo, HQ pasa a FAST.
- **`DrumAnalyzer::analyze`:** de una función de 1.966 líneas a una clase `Analysis` con una etapa por método.
- **`CMakeLists.txt`:** de 431 a unas 180 líneas, con una función para todas las herramientas.
- Fuera: código sin uso, macros de versiones antiguas, BOM en 4 archivos y comentarios que hablaban de LarsNet.
- Herramientas nuevas: `AudioCheck` y `GoldenCheck`.

**Cómo se ha comprobado que la limpieza no cambia nada:** `GoldenCheck` guarda la huella exacta de golpes, capas, audio renderizado y patrones de los 49 géneros, sobre 4 loops y todos los modos. Las huellas salen idénticas antes y después, y también las medidas de coincidencias y de IDMT.

## Revisión de concurrencia

Sin hallazgos. El hilo de audio no reserva memoria ni espera bloqueos, los datos compartidos son atómicos o van por intercambio sin espera, y los patrones viejos se liberan fuera del audio.

## Lo que queda

- `separateLayers` (unas 670 líneas), `HitClassifier::extract` (585) y `PatternGenerator.cpp` (2.900) siguen siendo grandes.
- 14 avisos del compilador en herramientas de prueba, ninguno en el plugin.
- `DemucsCheck` compara con referencias de la red anterior: no se ha pasado con la red nueva.
- El plugin no tiene parámetros automatizables, así que pluginval no ha podido probar ninguno.
- Mac y AU no se han compilado ni validado tras estos cambios.
- ThreadSanitizer no existe en Windows con MSVC: la concurrencia se ha revisado leyendo el código.
- Nada se ha escuchado ni probado en Ableton.

Los siguientes pasos están en [HOJA_DE_RUTA.md](HOJA_DE_RUTA.md).
