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

## Quitar el plugin (23 de diciembre)

Tres fallos al quitar el plugin o cerrar el DAW. Los dos primeros salieron con el ordenador muy cargado; el tercero, al probar el CLAP:

1. **El DAW podía quedarse colgado para siempre.** Si el plugin se quitaba nada más empezar un análisis, `juce::ThreadPool` esperaba medio segundo a su hilo y lo mataba a la fuerza. Windows arranca cada hilo con el cerrojo de carga de DLL cogido: si el hilo moría en ese momento, el cerrojo no se soltaba nunca. Reproducido siempre con un arranque lento forzado (`UICheck cerrar`). Ahora el hilo es `AnalysisThread`, que siempre espera, y el análisis se cancela antes.
2. **El DAW se quedaba congelado mientras acababa el análisis.** El segundo oído no se podía interrumpir. Ahora todos los trozos largos preguntan si siguen haciendo falta (`dsp/Cancellation.h`).
3. **El programa podía no terminar nunca al cerrarlo.** Los ajustes del usuario vivían en una variable estática con un temporizador dentro. Si el DAW cierra sin descargar el plugin, Windows ya ha matado el hilo de los temporizadores y la variable lo esperaba para siempre. Estaba desde la primera versión. Ahora `UserSettings` es `juce::DeletedAtShutdown`: se destruye al quitar la última copia del plugin. `ClapCheck` se quedaba colgado siempre al salir; ahora termina.

| Quitar el plugin en el peor momento | Antes | Ahora |
|---|---|---|
| Con 4 núcleos | 18,9 s | 1,9 s |
| Con 1 núcleo | 64,5 s | 2,3 s |

El rato que queda es la primera carga de las redes, una vez por sesión. Con ellas cargadas, un análisis para en una décima de segundo (`CancelCheck`). Con el ordenador saturado por otros programas, HQ ha llegado a pasar 1 s sin preguntar. Las huellas de `GoldenCheck` son idénticas antes y después: el sonido no cambia.

## El CLAP con la pantalla ampliada (23 de diciembre)

Con la escala de Windows al 300 %, el contenido salía 9 veces más grande que la ventana (3 × 3) y solo se veía una esquina. El adaptador `clap-juce-extensions` corrige esa doble escala, pero solo la activaba con JUCE 9, y JUCE 8.0.16 ya se comporta igual. Un cambio de dos líneas en `external/clap-juce-extensions/src/wrapper/clap-juce-wrapper.cpp`, marcado en el código: al actualizar el adaptador hay que comprobar si sigue haciendo falta. (Con JUCE 9 ya no hace falta y se ha quitado: el adaptador vuelve a ser el original.) Medido con `ClapCheck`: ventana de 3450 × 2448, contenido de 10350 × 7344 antes y de 3450 × 2448 ahora. El VST3 no pasa por ese adaptador.

## Validadores y rendimiento de la 0.16.0 (23 de diciembre)

| Validador | Resultado |
|---|---|
| Steinberg, normal y extensivo | 47 de 47 y 537 de 537 |
| pluginval, nivel 10 | pasa |
| clap-validator | 0 fallos, 30 pasan, 2 avisos, 12 no se aplican |

- `clap-validator` encontró un fallo: el texto «Silencio» de la perilla de Salida se leía como 0 dB. Un DAW que lo convirtiera pasaba de silencio a volumen normal. Ahora se lee como silencio (`AudioCheck`, sección «Perilla de salida»).
- Primer aviso: el plugin acepta un proyecto corrupto sin decir que no vale. El adaptador no puede avisar al DAW porque JUCE no lo comunica. El plugin lo ignora y sigue como estaba.
- Segundo aviso: 2,5 veces más lento con números denormales. No es del plugin: medido directamente tarda 0,65 µs por bloque con ellos y 0,67 µs con ruido.
- Ventana abierta y quieta: 0,00 % de un núcleo. El tour de bienvenida, mientras está abierto, gasta un 2,5 % por el contorno que late. La medida anterior (1,9 %) era del tour: la prueba lo abría sin querer.

## Paso a JUCE 9 (27 de diciembre)

De JUCE 8.0.16 a 9.0.7. El código del plugin compila sin cambios; se quitan dos parches que solo hacían falta con JUCE 8 (las propiedades del archivo y la escala del CLAP).

| Qué se compara, JUCE 8 con JUCE 9 | Resultado |
|---|---|
| 8 loops, 34 huellas cada uno: golpes, capas de FAST, HQ y STEM, kits, patrones, WAV, MIDI y proyecto | idénticas bit a bit |
| 24 proyectos guardados con cada versión y abiertos con la otra | idénticos en los dos sentidos |
| Clips WAV, AIFF y FLAC | idénticos bit a bit |
| Clips OGG | cambian −132 dB |
| Clips Opus | antes no se cargaban, ahora sí |
| Ventana vacía, mandos y tour | idénticos píxel a píxel |
| Identificadores del VST3 | los mismos: el DAW lo encuentra igual |
| Steinberg, pluginval 10 y clap-validator | mismo resultado que la 0.16.0 |
| Gasto de procesador y memoria | sin diferencia apreciable; medido con el ordenador al 100 % por otros programas, así que varía mucho |
| Tamaño del VST3 | de 11,9 a 14,4 MB, por lo que JUCE 9 trae de serie |

La comparación destapó dos cosas en los clips:

1. **Los MP3 entraban tarde, desde siempre.** El formato pone un silencio delante y nadie lo quitaba: 39 ms a 44,1 kHz y hasta 144 ms a 8 kHz. Ahora se recorren las tramas y se lee solo el audio de verdad. En 44 variantes, las 40 que llevan el dato de LAME entran con 0 muestras de desfase. Las 4 que no lo llevan se quedan en 576 muestras (13 ms a 44,1 kHz): ese retraso no está escrito en el archivo.
2. **JUCE 9 rechazaba MP3 que antes se cargaban:** los de 24 kHz o menos y los cortados. Arreglado con lo anterior.

Un WAV o un AIFF cortado (una copia a medias) antes se cargaba con el resto en silencio. JUCE 9 ya no lo lee, por seguridad, y el plugin avisa de que está incompleto.

## Lo que queda

- `separateLayers` (unas 670 líneas), `HitClassifier::extract` (585) y `PatternGenerator.cpp` (2.900) siguen siendo grandes.
- 14 avisos del compilador en herramientas de prueba, ninguno en el plugin.
- `DemucsCheck` compara con referencias de la red anterior: no se ha pasado con la red nueva.
- El único parámetro automatizable es el volumen de salida, así que los validadores solo han podido probar ese.
- Mac: el 23 de diciembre GitHub compiló VST3, AU y CLAP universales; pasan las pruebas del motor y de la interfaz y `auval`, también con lo instalado desde el `.dmg`. Todo se ejecutó en un Mac Intel: la parte de Apple Silicon está compilada, pero no ejecutada, y ningún DAW de Mac lo ha abierto.
- ThreadSanitizer no existe en Windows con MSVC: la concurrencia se ha revisado leyendo el código.
- Nada se ha escuchado ni probado en Ableton.

Los siguientes pasos están en [HOJA_DE_RUTA.md](HOJA_DE_RUTA.md).

## HQ con dos redes (28-12-2026)

La red grande (HT-RoFormer afinada, 6 pistas) separa, y HTDemucs ayuda con el hi-hat. Medido con los mismos audios antes y después:

| Cuánto queda del golpe en su pista | Antes | Ahora |
|---|---|---|
| Caja bajo el kick, mezclas del usuario (31 golpes) | 40 % | 89 % |
| Hat bajo la caja, mezclas del usuario (22) | 64 % | 80 % |
| Hat bajo la caja, IDMT (111) | 56 % | 81 % |
| Hat bajo el kick, IDMT (96) | 87 % | 97 % |

SDR de los stems exportados: mezclas del usuario, kick 16,3 a 22,0, caja 8,7 a 13,7, toms 12,2 a 17,3, hat 6,6 a 6,9 dB. IDMT (12 loops), kick 23,0 a 25,7, caja 8,1 a 11,2, hat 3,9 a 5,4 dB. StemGMD, batería acústica (10 grabaciones): kick 27,6 a 30,3, caja 24,3 a 25,0, toms 15,9 a 19,7, hat 4,3 a 5,0 dB.

Lo que empeora: con kick, caja y hat a la vez la caja baja del 94 al 70 % (solo 2 golpes medidos); el detector no encuentra más hats bajo la caja (sobre el 63 %); HQ tarda unas 3,5 veces más.

Sin el archivo de la red grande, las huellas de `GoldenCheck` son idénticas a las de antes. La combinación en C++ coincide con la de Python a -104 dB o menos (`BeatShufflerRoformerCheck --combina`).

## Programa suelto (0.21.0)

La ventana de serie de JUCE guardaba la sesión en `%APPDATA%\BeatShuffler\BeatShuffler.settings`, el archivo de los ajustes del plugin: uno borraba lo del otro. `Source/StandaloneApp.cpp` usa `BeatShuffler-programa.settings`. Prueba: `BeatShufflerUICheck <carpeta> suelto` (transporte, tempo, grabación y barra).
