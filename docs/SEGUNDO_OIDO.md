# Segundo oído

Diciembre de 2026. El análisis tiene ahora dos detectores: el de siempre, que busca golpes en las pistas separadas, y la red ADTOF, que oye la mezcla entera. Este documento dice cómo se unen, qué mejora, qué empeora y qué sigue sin arreglar. No ha hecho falta entrenar nada.

## Por qué

La separación deja muchas cajas dentro de la pista del kick cuando los dos suenan a la vez. Ahí nuestro detector no las encuentra: en las 4 mezclas exactas veía 2 de 31. ADTOF no separa nada, así que ese fallo no le afecta. A cambio, no distingue hat abierto de cerrado, no conoce palmas ni percusión y con cajas de ritmos se confunde, porque se entrenó con canciones.

## Cómo se unen

Orden de los pasos en `Analysis::fuseWithSecondEar` (`Source/dsp/DrumAnalyzer.cpp`; los umbrales están en `namespace SecondEar`):

1. **Hats que son platos.** Un hat cerrado pasa a plato si lo oye claro como plato y casi nada como hat. Los que suenan encima de otro golpe solo cambian si también lo hace la mayoría de los que suenan solos. Si son electrónicos no cambia ninguno.
2. **Golpes que no oye.** Se quitan kicks, cajas y hats que no oye, porque suelen ser lo que se cuela de otro instrumento. No se quitan si esa red apenas reconoce ese sonido en la grabación, ni los hats que suenan solos, ni los que el ritmo pide en un loop electrónico.
3. **Golpes que faltan.** Se añaden los que solo oye ella. Si el instrumento no aparece en ningún otro sitio, la prueba tiene que ser tres veces más fuerte. En un loop electrónico con 3 kicks o más no se añaden kicks.
4. **Confusiones.** Si las cajas nuevas caen sobre más de la mitad de los golpes de otro instrumento, y las oye más flojas que las de verdad, no son cajas. Con los kicks el límite es el 80 %.
5. **Ride o crash.** Un plato que se repite a una negra o menos es un ride.

La reconstrucción de golpes simultáneos (`CoincidenceRepair`) también lo usa: antes solo actuaba donde el ritmo pedía un golpe, y ahora también donde se oye.

El loop es circular: distancias y escucha dan la vuelta. Todo sigue la perilla de sensibilidad. Sin `adtof_drums.bsnn`, o con `AnalysisOptions::secondEar = false`, el análisis queda como antes.

## Con qué se eligió y con qué se midió

| Material | Uso |
|---|---|
| 14 mezclas tuyas, partición `validation` del Groove MIDI Dataset, 82 loops de cajas de ritmos | Elegir reglas y umbrales |
| 7 mezclas tuyas (4 exactas y 3 del mismo kit), partición `test` del Groove, 48 loops de otras 48 máquinas, 16 loops acústicos sintéticos | Solo medir |

Dos avisos sobre el material de medir:

- Las mezclas reservadas, el Groove `test` y los loops acústicos se midieron también con versiones anteriores de las reglas. Ningún cambio se decidió por ellos.
- 32 de los 82 loops de máquinas (los 08-15 y 24 al azar) eran de medir. Descubrieron un fallo, 24 kicks falsos en un solo loop, y pasaron a ser de ajuste. Por eso se sacaron 48 máquinas nuevas, que se midieron una vez.

## Resultados con material reservado

F1 en %, golpes encontrados y golpes falsos, antes → después.

| Material | Instrumento | Reales | Encontrados | Falsos | F1 |
|---|---|---|---|---|---|
| 7 mezclas tuyas (HQ) | Kick | 179 | 178 → 179 | 37 → 21 | 90,4 → **94,5** |
| | Caja | 150 | 121 → 138 | 12 → 6 | 85,5 → **93,9** |
| | Hat | 306 | 251 → 288 | 57 → 27 | 81,8 → **92,8** |
| Groove, batería tocada (FAST) | Kick | 2048 | 90,0 → 92,7 % | 227 → 90 | 89,5 → **94,1** |
| | Caja | 2748 | 69,5 → 71,0 % | 78 → 62 | 80,7 → **82,0** |
| | Hat | 4339 | 81,5 → 87,3 % | 405 → 190 | 85,4 → **91,1** |
| | Tom | 348 | 85,1 → 93,1 % | 23 → 27 | 88,8 → **92,7** |
| | Platos | 744 | 0,3 → 91,3 % | 0 → 30 | 0,5 → **93,5** |
| 16 loops acústicos (HQ) | Kick | 631 | 608 → 619 | 77 → 38 | 92,4 → **96,1** |
| | Caja | 388 | 355 → 356 | 198 → 38 | 75,5 → **91,0** |
| | Hat | 1164 | 936 → 1137 | 106 → 156 | 84,9 → **92,6** |
| 48 cajas de ritmos (HQ) | Kick | 155 | 141 → 144 | 75 → 66 | 76,0 → **78,9** |
| | Caja | 222 | 185 → 183 | 55 → 28 | 80,1 → **84,5** |
| | Hat | 737 | 656 → 668 | 41 → 43 | 91,5 → **92,3** |

Golpes que suenan a la vez, en las 4 mezclas exactas:

| Suenan a la vez | Instrumento | Encontrado antes | Después |
|---|---|---|---|
| Kick + caja | Caja | 2 de 31 | 19 de 31 |
| Caja + hat | Hat | 11 de 22 | 14 de 22 |
| Kick + hat | Hat | 31 de 34 | 31 de 34 |

### Sonido de los stems

SDR en dB frente a las pistas reales (más es mejor), con las mismas 20 grabaciones de IDMT-SMT-Drums, que solo se usa para medir:

| | Kick | Caja | Hat |
|---|---|---|---|
| FAST, antes → después | 15,1 → 14,6 | 2,4 → **3,8** | 2,4 → **2,7** |
| HQ, antes → después | 21,8 → 21,8 | 8,1 → 8,2 | 8,4 → 8,6 |

En 8 grabaciones de StemGMD (batería sampleada, HQ) el resultado es el mismo: ninguna pista cambia más de 0,2 dB.

En dos de las 20 grabaciones, el segundo oído llama ride a un hat medio abierto. En HQ, el hat de la tabla cuenta los dos carriles juntos; si solo se mira el carril del hat, baja de 8,4 a 5,7 por esas dos.

**Un fallo que salió al medir esto.** Al cambiar todos los hats de una grabación por rides, la pista de hats de la red HQ se quedaba sin ningún golpe suyo, y su sonido acababa en el kick y en la caja: en una grabación la caja pasaba de 13,9 a −0,7 dB. Ahora un plato que ataca en la pista de hats, sin ningún hat a la vez, se queda también con esa pista (y al revés). En esa grabación la caja vuelve a 13,9.

## Qué empeora

- **Hats solos en batería tocada:** del 91,9 al 87,5 %. Casi todos son hats de pedal mientras suena un ride, y esa red los oye como parte del ride.
- **Cajas muy flojas** (velocidad 1-31): del 33,8 al 32,0 %.
- **Cajas de ritmos difíciles.** En 42 loops, 34 de ellos elegidos porque esa red falla en ellos, los hats encontrados bajan de 558 a 540 de 632 y las cajas falsas suben de 39 a 48. En los 82 de ajuste juntos, el F1 del hat baja de 92,8 a 91,8.
- **Hats falsos en los loops acústicos:** de 106 a 156, a cambio de 201 aciertos más.
- **Hats medio abiertos:** en 2 de 20 grabaciones de IDMT-SMT-Drums pasan a llamarse ride. Suenan igual, en otro carril.
- **Tiempo:** el análisis tarda unos 2,5 s más por cada loop de 15 s.

## Qué sigue sin arreglar

- **Encontrar no es separar.** Una caja recuperada bajo un kick suena floja si la red de separación la dejó en la pista del kick. En los golpes con kick, caja y hat a la vez de las mezclas de ajuste queda 11 dB por debajo. Eso solo se arregla entrenando el separador.
- **12 de 31 cajas bajo kick** siguen sin encontrarse en las mezclas exactas.
- **Kicks falsos en cajas de ritmos:** 66 en 48 loops. Ya estaban: son del detector propio.

## Lo que se probó y no sirve

- Distinguir plato de hat por lo que tarda en apagarse: hay hats cerrados de máquina que duran más que un ride.
- No quitar nada en loops electrónicos, o subir ahí los umbrales: pierde más de lo que gana.
- Añadir cajas en loops electrónicos solo si caen bajo un kick: baja el F1 de la caja de 88 a 85 y de 97 a 93 en los dos grupos de máquinas.

## Cómo repetirlo

- `BeatShufflerCoincideEval --carpeta <mezclas con pistas> --oido 0|1`: golpes encontrados y falsos por combinación.
- `BeatShufflerGmdEval <groove> <salida.md> --particion test --separacion fast --oido 0|1 --max 60`: batería tocada. `--parte 1/4` reparte la medida; `--max` limita el total de archivos, no los de cada parte.
- `BeatShufflerStemEval`: cada tabla trae las filas con y sin el segundo oído.
- `BeatShufflerHitListenerCheck <audio.wav> <referencias.bsrf>`: la red en C++ frente a la original. Las referencias las crea `tools/convert_adtof.py`.

Red: ADTOF, Frame_RNN (M. Zehren, M. Alunno y P. Bientinesi, *Signals* 2023). Pesos **CC BY-NC-SA 4.0, solo uso no comercial**: ver `models/ADTOF_LICENSE.txt`.
