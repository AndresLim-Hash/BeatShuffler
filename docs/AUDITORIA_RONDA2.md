# Ronda 2: fills musicales, sensibilidad y precisión de detección y separación (25-10-2026)

Todas las cifras salen de herramientas que se ejecutaron. **No hay pruebas de escucha**:
las medidas son numéricas, sobre audio sintético hecho con samples reales (máquinas que
la red no vio al entrenar y golpes acústicos de Zenodo) y sobre los fills del *Groove MIDI
Dataset*. Hay demos en WAV para escuchar antes y después (ver el final), pero no las he
escuchado y no afirmo nada sobre cómo suenan.

- **Antes** = versión `88d0f41` (la ronda 1), compilada con la misma herramienta de
  auditoría (`tests/Audit.cpp` de ahora; las opciones nuevas están protegidas con
  `BS_AUDIT_R1`).
- **Ahora** = esta versión.
- Herramientas: `BeatShufflerAudit` (secciones `deteccion`, `recorte`, `hats`,
  `cajakick`, `sensibilidad`, `graves`, `fills`, `intensidad`, `singenero`, `generador`,
  `demos`), `BeatShufflerValidate` (200 loops), `BeatShufflerBench` (48 loops
  sintéticos), `BeatShufflerTests` (motor), `BeatShufflerUICheck` (interfaz) y
  `BeatShufflerLoadCheck` (carga del VST3).

## 0. Correcciones del método de medida

Antes de fiarme de las cifras, encontré y corregí fallos de las propias medidas. Algunos
hacían que la ronda 1 pareciera **peor** de lo que era:

| Problema de la medida | Corrección |
|---|---|
| Samples con un roce largo antes del golpe: el golpe detectado en el ataque principal contaba como «falso» | Se compara con el ataque principal (primer valor > 25 % del pico), no con el primer roce. Las cifras de trozos falsos de `docs/AUDITORIA.md` (ronda 1) eran pesimistas por esto. |
| «Fantasmas tras la caja»: golpes de hat unos 110 ms después de otros | Son **segundos golpes dentro de los propios samples** de hat de la biblioteca (suenan de verdad). El detector nuevo los ve; no son errores del plugin. |
| El banco (`BeatShufflerBench`) tenía 11 golpes falsos nuevos, todos en loops latinos | Los sonidos sintéticos del banco acababan **en seco** (cencerro y congas a unos −24 dB): el corte es un clic con agudos, y el criterio nuevo de agudos lo ve. Comprobado: los 11 caen a 4–13 ms del final de un sonido. Ahora el banco pone un fundido de 5 ms al final (`--cortes` lo quita). Con el fundido, la versión anterior da lo mismo que antes. |
| Una validación de esta ronda se ejecutó desde una copia del programa y no encontró la biblioteca de referencias | Repetida desde su sitio, con la biblioteca (como la de antes). |

## 1. Causas raíz

| Problema | Causa encontrada |
|---|---|
| Fills poco musicales | Los fills «por función» de la ronda 1 combinaban celdas con reglas propias. Comparados con fills reales de bateristas, solo el 56,9 % se parecía a alguno; en jazz y salsa, ninguno. En jazz seguía sonando el ride durante el fill, cuando en los fills reales de jazz los platos son el 5 % de los golpes. Datos de los fills reales: los redobles de caja son solo el 4–9 %, el 82–90 % lleva toms y del 21 % al 46 % lleva notas fantasma (`docs/FILLS_DATOS.md`). |
| Hats suaves perdidos | **En el detector de inicios**, no en la clasificación. El umbral usaba la **media** local del flujo espectral: en una línea de semicorcheas, los golpes fuertes vecinos la suben tanto que los suaves quedan debajo. Además, cada banda se normalizaba por su **máximo**: el agudo de una caja o de un crash fuerte aplastaba los hats. El detector solo veía el 60,5 % de los hats de −18 a −27 dB y el 28,5 % de los de −27 a −36 dB. |
| Perilla SENSIBILIDAD poco eficaz | Al detector se le sumaba 0,2 y se recortaba a 1: **de 0,8 a 1 la perilla no hacía nada** (de 0,75 a 1, de 28,8 a 29,2 trozos por loop). El descarte de golpes falsos de la red (fijo en 0,7) y el nivel mínimo de las notas fantasma no dependían de la perilla. |
| Grave de la caja en el stem de kick | 1) El grupo de golpes iguales se decidía por el sonido dominante: en un grupo de kick + caja, las **cajas solas** salían como kick y luego se partían en kick + caja, con el **cuerpo de la caja dentro del kick**. 2) Los grupos de cajas graves en el 2 y el 4 se decidían como kick. 3) En los golpes kick + caja, una regla por golpe quitaba el kick. 4) (Encontrado en esta ronda) En un stem de caja, la referencia de «cómo es un kick aquí» se calculaba con las propias cajas mal etiquetadas: se comparaban consigo mismas. |
| Sin género poco creativo | Solo adornaba lo grabado: cambio de 0,14 / 0,32 / 0,48 con riesgo de 30 / 60 / 90 %. |
| INTENSIDAD con género | El groove elegido daba un salto a partir del 30 %; de 0 a 25 % casi no cambiaba nada. |
| INTENSIDAD en Sin género (encontrado al final de esta ronda) | La fusión entraba en todos los compases ya con 0 %: cambiaba el 31 % del patrón, y de 0 a 25 % casi no había diferencia (0,31 → 0,33). |

## 2. Cambios en el código

| Archivo | Cambio |
|---|---|
| `tests/GmdFills.h` (nuevo) | Lector del *Groove MIDI Dataset*: fills de un compás en 4/4, mapa de notas Roland/GM a líneas del plugin (kick, caja, aro, 3 toms, hats, ride, crash), niveles y desfase humano. |
| `tools/FillCorpus.cpp` (nuevo, `BeatShufflerFillCorpus`) | Genera `Source/gen/FillMotifs.inc` con los 517 fills de entrenamiento y las estadísticas de `docs/FILLS_DATOS.md`. |
| `Source/gen/FillMotifs.h/.cpp/.inc` (nuevos) | Los fills reales como datos del plugin (unos 260 KB de fuente). |
| `Source/gen/PatternGenerator.cpp/.h` | **Fills reales** (`motifFill`): se eligen por tempo, densidad según la intensidad (relativa al estilo), sensación binaria o ternaria, toms grabados y subestilo; entre los 20 que mejor encajan, al azar según lo bien que encajan. **Variaciones** de fills: final de otro fill que encaja (siguiendo la bajada de toms, la subdivisión y la densidad) o un tiempo en otros tambores; no en jazz. **Sin género nuevo** (`freeVariation`): fusión de líneas de géneros que comparten los apoyos, transformaciones con riesgo, coherencia y forma de frase; la fusión entra de forma gradual (0 % = ninguna). **Intensidad gradual con género**: abanico de grooves que se abre poco a poco, variantes de frase desde el 10 %, adornos desde el 30 %. Con Sin género y poca intensidad, el cambio garantizado no toca kick ni backbeat. `setRealFillShare` para las pruebas. |
| `Source/gen/Styles.cpp` | Jazz: durante el fill sigue el hat, no el ride. |
| `Source/dsp/OnsetDetector.cpp` | **Criterio de banda aguda**: compara con la mediana local (no con la media) y normaliza con un pico típico de la banda (percentil 80). **Puerta de agudos nuevos**: un inicio que solo se ve en los agudos tiene que traer energía nueva por encima de 6 kHz (de +3 a +0,8 dB según la perilla). Un pico agudo justo antes de un golpe claro solo vale si es su principio (≤ 10 ms, el clic de un kick). |
| `Source/dsp/DrumAnalyzer.cpp/.h` | **Perilla**: `detectorSensitivity` sin zona muerta (0,5 → 0,7 como antes; 1 → 1), `falseHitThreshold` (0,5 a 0,9; 0,7 en el centro, el elegido por `BeatShufflerValidate`), nivel mínimo de fantasma de −30 a −70 dB. **Kick y caja**: el grave profundo (< 90 Hz, filtro de 4.º orden) decide; la regla del backbeat consulta ese grave; la decisión por golpe ya no quita el kick de un kick + caja; paso 2c con referencia solo si hay un kick claro (si no, el propio grave frente a la energía por debajo de 2 kHz; menos del 3 %, no es kick); nunca se le quita el kick a un golpe que la red da como kick con 0,7 o más; capa de kick bajo una caja solo con grave nuevo y la red ≥ 0,15. Nuevos contadores en `AnalysisResult`. |
| `Source/dsp/LayerSeparator.cpp/.h` | La capa grave «residual» vale para cualquier sonido grave sin plantilla (no solo el kick), con ajuste por bandas. |
| `Source/ui/MainView.cpp`, `README.md` | Textos de ayuda de SENSIBILIDAD e INTENSIDAD con su función exacta; Sin género y fills reales; atribución del GMD (CC BY 4.0). |
| `docs/GENEROS.md`, `docs/FILLS_DATOS.md` | Fills reales, variaciones, Sin género. |
| `tests/Audit.cpp` | Escenarios `hats-suaves` y `caja-grave`; secciones `hats`, `cajakick` (proyecciones tipo BSS: caja en el stem de kick, SDR, SIR), `sensibilidad`, `intensidad`, `fills` (kNN de 29 rasgos frente a fills reales de evaluación, con techo por familia), `singenero`, `graves`, `demos`; opción `--escenarios`. |
| `tests/ClassifierBench.cpp`, `tests/DrumSynth.h` | Fundido al final de los sonidos sintéticos del banco; `--misses` lista también los golpes falsos y a cuánto queda el final de un sonido. |

## 3. Alternativas investigadas y por qué se decidió así

### Fills

| Opción | Reconocido como su estilo | Parece un fill real | Fills distintos (de 48) | Decisión |
|---|---|---|---|---|
| Fills por función de la ronda 1 | 28,0 % | 56,9 % | 39,6 | sustituida |
| Solo fills por función, con el código de ahora (`--fillsreales 0`) | 31,2 % | 57,0 % | — | se queda como el 15 % de las tiradas y para los géneros sin datos |
| Fills reales elegidos por el contexto | 40,6 % | 69,7 % | 33,1 | **base** |
| + variaciones (final de otro fill, reorquestar) en todos | 41,0 % | 68,5 % | 39,0 | jazz cae del 83 % al 69 % |
| + solo empalmes | 40,5 % | 68,5 % | 41,2 | jazz sigue en 69 % |
| + empalmes que respetan la subdivisión | 40,9 % | 68,3 % | 39,0 | jazz 71 %: no era la subdivisión |
| **+ variaciones, salvo en jazz** | **40,7 %** | **69,0 %** | **38,2** | **elegida** |

- «Reconocido» tiene techo: un fill **real** se reconoce por su estilo el 50 % de las
  veces (rock 71 %, funk 50 %, latino 39 %, jazz 23 %, hip hop y reggae 0 %, con solo 7
  y 3 fills de evaluación). En esos géneros la cifra no dice nada.
- **No implementé ni medí** un modelo generativo por género (Markov, red neuronal). Con
  13 fills de reggae y 40 de jazz para entrenar, un modelo así o copiaría los fills o
  haría combinaciones poco creíbles. Los empalmes hacen esa recombinación de forma
  controlada y medible. Es un razonamiento, no una prueba.

### Hats suaves

- **Bajar todos los umbrales** (la perilla al máximo con el detector de antes): solo
  llegaba al 34 % de los hats de −27 a −36 dB. Descartado.
- **Criterio de banda aguda con mediana local**: elegido. Sin puerta, los hats de −27 a
  −36 dB reconocidos subían del 20,7 % al 48,1 %, pero los trozos falsos en mezcla
  pasaban del 4,2 % al 9,0 % (28,9 % con la perilla al máximo).
- **Puerta de agudos nuevos**: la estricta (2,5 − s) bajaba los hats de −27 a −36 dB al
  33,6 % sin reducir los «fantasmas» (que resultaron ser golpes reales de los samples).
  La suave (2,0 − 0,8·s) se queda.
- **Pico agudo antes de un golpe fuerte**: descartarlo siempre recuperaba las cajas del
  banco, pero el stem de kick volvía a 6 kicks como caja y 15 % de ataques en el
  fundido (perdía el clic del kick). Con el límite de 10 ms, las dos cosas bien.

### Caja y kick

- **Grave relativo** (por debajo de 250 Hz): descartado; el cuerpo de una caja grave
  vive ahí.
- **Grave profundo nuevo** (< 90 Hz), comparado con los kicks de la propia grabación:
  elegido.
- **Definir «kick claro» por su grave** (≥ 5 %): descartado. Algunos kicks agudos o de
  clic apenas tienen grave (el 25 % de los kicks acústicos de prueba, menos del 1,2 %);
  el stem de kick inventaba 13 instrumentos.
- **Proporción de grave frente a toda la energía**: un hat encima la diluye. Frente a la
  energía por debajo de 2 kHz, un kick con hat queda como un kick solo (percentil 25:
  0,118 frente a 0,144).
- **Proteger los golpes que la red da como kick**: desde 0,6, kick+hat recupera el
  86,4 %, pero en mezcla el kick inventado en caja sola vuelve al 7,9 %. Desde 0,7, los
  dos bien (86,4 % y 6,6 %). Elegido 0,7.

### Sin género

- Adornar lo grabado (antes): poco cambio (0,48 con riesgo de 90 %).
- **Fusión de líneas** de géneros que comparten los apoyos, con transformaciones y
  coherencia: elegida. Queda claramente separada de Caos (tabla 4.6).

## 4. Resultados antes y después

### 4.1 Fills (48 fills por género, intensidades 30 / 60 / 90 %)

| Género | Reconocido antes → ahora | Parece real antes → ahora | Distintos antes → ahora |
|---|---|---|---|
| Disco | 14,6 → 31,2 % | 66,7 → 79,2 % | 40 → 39 |
| Hip hop | 0,0 → 6,2 % | 69,6 → 60,4 % | 35 → 39 |
| Dancehall | 0,0 → 6,2 % | 76,6 → 93,8 % | 39 → 36 |
| Reggae | 0,0 → 12,5 % | 83,0 → 93,8 % | 36 → 33 |
| Salsa | 8,3 → 66,7 % | 0,0 → 0,0 % | 44 → 42 |
| Cha-cha-chá | 4,2 → 45,8 % | 27,1 → 39,6 % | 40 → 39 |
| Bolero | 10,4 → 62,5 % | 27,1 → 25,0 % | 41 → 40 |
| Bossa nova | 20,8 → 54,2 % | 25,0 → 60,4 % | 31 → 36 |
| Samba | 33,3 → 50,0 % | 14,6 → 62,5 % | 37 → 37 |
| Pop | 10,4 → 35,4 % | 79,2 → 89,6 % | 44 → 42 |
| Rock | 78,7 → 62,5 % | 85,1 → 85,4 % | 42 → 44 |
| Indie | 81,2 → 56,2 % | 81,2 → 85,4 % | 40 → 40 |
| Punk | 79,2 → 62,5 % | 85,4 → 81,2 % | 38 → 36 |
| Metal | 47,9 → 54,2 % | 56,2 → 60,4 % | 40 → 39 |
| Funk / Soul | 18,8 → 47,9 % | 87,5 → 85,4 % | 41 → 42 |
| Afrobeat | 2,1 → 45,8 % | 87,2 → 77,1 % | 43 → 42 |
| Jazz | 85,4 → 4,2 % | 0,0 → 83,3 % | 40 → 26 |
| Blues shuffle | 8,3 → 29,2 % | 72,9 → 79,2 % | 41 → 36 |
| **Media** | **28,0 → 40,7 %** | **56,9 → 69,0 %** | **39,6 → 38,2** |

- Distancia al fill real más cercano de su estilo: 4,78 → 4,25.
- Redobles de caja: 2,9 % → 3,1 %; en los fills reales son el 4–9 %.
- Empeoran en «parece real»:
  - hip hop: −9 puntos;
  - afrobeat: −10 puntos;
  - punk: −4 puntos.
- Rock, indie y jazz bajan en «reconocido»: los fills de antes eran muy típicos para el
  clasificador, pero no se parecían a los reales (jazz, 0 %).
- **Salsa sigue en 0 % de «parece real»**: la clave sigue sonando debajo del fill, y los
  fills del GMD son de batería sola.

### 4.2 Hats suaves (40 loops con hats de tres niveles, sensibilidad 0,5)

| Nivel del hat | Detector antes → ahora | Reconocidos como hat antes → ahora |
|---|---|---|
| −6 a −18 dB | 92,5 → 96,1 % | 85,5 → 89,4 % |
| −18 a −27 dB | 60,5 → 78,1 % | 51,7 → 67,3 % |
| −27 a −36 dB | 28,5 → 55,9 % | 20,7 → 44,1 % |
| Hat a la vez que kick o caja | — | 36,0 → 39,2 % |
| Golpes sin hat que salen con hat | — | 0,0 → 0,0 % |

### 4.3 Perilla de sensibilidad (20 loops de mezcla, 20 de hats suaves, 20 con fantasmas)

| Sensibilidad | Trozos/loop antes → ahora | Encontrados | Trozos falsos | F1 | Hats −18/−27 dB | Hats −27/−36 dB | Fantasmas |
|---|---|---|---|---|---|---|---|
| 0 | 23,4 → 26,1 | 84,2 → 91,3 % | 1,6 → 0,0 % | 67,6 → 74,7 | 22,5 → 48,6 % | 2,7 → 20,5 % | 38,8 → 40,5 % |
| 0,25 | 25,6 → 27,2 | 89,9 → 94,7 % | 1,2 → 0,0 % | 71,8 → 75,8 | 31,7 → 57,0 % | 5,5 → 25,3 % | 44,0 → 43,1 % |
| 0,5 | 27,8 → 29,4 | 95,2 → 97,0 % | 1,1 → 2,0 % | 75,1 → 76,1 | 47,2 → 68,3 % | 13,7 → 33,6 % | 54,3 → 57,8 % |
| 0,75 | 28,8 → 31,8 | 96,3 → 98,9 % | 3,7 → 7,1 % | 74,2 → 74,5 | 66,9 → 69,7 % | 28,1 → 37,7 % | 69,8 → 62,9 % |
| 1 | 29,2 → 35,2 | 96,6 → 98,6 % | 5,2 → 13,6 % | 73,4 → 72,4 | 69,7 → 76,8 % | 34,2 → 46,6 % | 71,6 → 82,8 % |

La perilla ya tiene efecto en todo su recorrido (de 26 a 35 trozos por loop) y hace una
sola cosa, que se puede comprobar: **lo suave que puede ser un golpe para contarlo**.
Al máximo, el 13,6 % de los trozos son falsos: es el extremo para buscar golpes muy
suaves.

### 4.4 Caja y kick (separación FAST, la de por defecto; 40 loops, 20 en los stems)

| Escenario | Kick inventado en caja sola | Caja en el stem de kick | Kick perdido en kick + caja | Cajas contaminadas | SIR caja del stem de kick |
|---|---|---|---|---|---|
| caja-grave | 3,9 → 2,0 % | −19,0 → −26,0 dB | 9,4 → 12,5 % | 2,4 → 1,0 % | 22,2 → 25,6 dB |
| mezcla | 7,9 → 6,6 % | −10,6 → −13,6 dB | 29,1 → 24,4 % | 9,2 → 9,2 % | 11,4 → 11,6 dB |
| fantasmas | 3,8 → 3,0 % | −17,7 → −17,8 dB | — | 4,0 → 3,8 % | 27,7 → 27,9 dB |
| stem-caja | 0,7 → 0,7 % | −30,5 → −30,6 dB | — | 2,0 → 2,0 % | — |
| stem-kick | 0 → 0 % | — | — | — | SDR 10,2 → 10,2 dB |

Con separación HQ:

| Escenario | Kick inventado en caja sola | Caja en el stem de kick | Kick perdido en kick + caja | SIR caja |
|---|---|---|---|---|
| caja-grave | 2,4 → 3,9 % | −39,8 → −34,4 dB | 21,9 → 15,6 % | 26,3 → 27,2 dB |
| mezcla | 3,9 → 3,9 % | −15,6 → −20,3 dB | 33,9 → 30,7 % | 12,3 → 12,6 dB |

### 4.5 Detección general (FAST, 40 loops por escenario, 20 en los stems)

| Escenario | Encontrados | Trozos falsos | F1 | Instrumentos inventados | Ataque dentro del fundido |
|---|---|---|---|---|---|
| mezcla | 92,0 → 92,8 % | 4,2 → 4,8 % | 69,4 → 69,8 | 16 → 15 | 5,5 → 4,9 % |
| kick + hat | 97,3 → 98,3 % | 5,3 → 5,6 % | 75,2 → 74,9 | 53 → 57 | 6,7 → 6,7 % |
| fantasmas | 84,1 → 86,6 % | 4,2 → 4,1 % | 73,5 → 74,3 | 34 → 38 | 6,4 → 6,2 % |
| reverb | 92,0 → 92,6 % | 7,0 → 8,2 % | 68,2 → 67,8 | 29 → 30 | 8,1 → 8,0 % |
| denso | 77,1 → 83,0 % | 0,6 → 0,5 % | 69,9 → 72,4 | 13 → 24 | 6,4 → 6,0 % |
| percusión | 98,7 → 98,9 % | 0,6 → 1,1 % | 69,6 → 69,7 | 63 → 66 | 7,1 → 7,1 % |
| stem-hat | 79,7 → 81,9 % | 0,4 → 0,4 % | 88,0 → 88,9 | 5 → 8 | 7,5 → 8,0 % |
| stem-caja | 98,7 → 100 % | 1,9 → 1,9 % | 94,6 → 94,6 | 6 → 7 | 1,9 → 3,2 % |
| stem-kick | 100 → 100 % | 11,0 → 11,0 % | 89,4 → 94,1 | 6 → 0 | 15,0 → 11,7 % |

- Kick y hat a la vez:
  - hat reconocido: 66,4 → 65,5 %;
  - kick reconocido: 86,4 → 86,4 %;
  - kicks solos con un hat inventado: 6,1 → 6,1 %.
- Notas fantasma:
  - encontradas: 47,2 → 54,5 %;
  - reconocidas como caja: 35,2 → 41,2 %.
- F1 por instrumento:
  - kick: 84,5 → 84,4;
  - caja: 63,3 → 64,6;
  - hat cerrado: 78,6 → 79,9.
- Recorte: la fidelidad del patrón original no cambia (44,2 → 44,1 dB); golpes con
  pérdida de ataque > 1 dB, 0,2 %.

### 4.6 Sin género frente a Caos (24 tiradas)

| Modo y riesgo | Cambio | Apoyos (kick del 1, backbeat) | Síncopa | Golpes | Repetición entre compases |
|---|---|---|---|---|---|
| Sin género 30 %, antes → ahora | 0,14 → 0,28 | 98,3 → 96,9 % | 28,9 → 27,3 % | ×1,00 → ×1,00 | 0,78 → 0,72 |
| Sin género 60 % | 0,32 → 0,52 | 95,8 → 96,9 % | 32,9 → 30,3 % | ×1,02 → ×1,18 | 0,59 → 0,73 |
| Sin género 90 % | 0,48 → 0,70 | 89,6 → 93,8 % | 37,0 → 34,0 % | ×1,07 → ×1,39 | 0,44 → 0,58 |
| Caos 30 / 60 / 90 % (sin cambios) | 0,89 / 0,91 / 0,93 | 51 / 50 / 22 % | 23 / 38 / 49 % | ×0,94 / 1,21 / 1,41 | 0,12 / 0,09 / 0,08 |

Sin género cambia más que antes y mantiene los apoyos y la forma de frase (repetición de
0,58 a 0,73). Caos, en cambio, no repite nada (0,08 a 0,12) ni respeta los apoyos.
Golpes amontonados (dos del mismo papel a menos de una fusa) por tirada al 90 %:
0,2 → 0,7 (Caos 1,6).

### 4.7 Intensidad

Cuánto cambia el ritmo frente al de intensidad 0 %, con intensidad de 0 / 25 / 50 / 75 /
100 % (0 = igual, 1 = todo distinto; media de 24 tiradas):

| Género y modo | Antes | Ahora |
|---|---|---|
| Sin género, variación | 0 / 0,12 / 0,43 / 0,54 / 0,68 | 0 / 0,30 / 0,55 / 0,65 / 0,74 |
| Sin género, variación: cambio frente a lo grabado con 0 % | 0,05 | 0,04 |
| House, variación | 0 / 0,02 / 0,66 / 0,55 / 0,64 | 0 / 0,01 / 0,20 / 0,55 / 0,62 |
| Rock, variación | 0 / 0,05 / 0,23 / 0,39 / 0,49 | 0 / 0,07 / 0,20 / 0,48 / 0,45 |
| Hip hop, variación | 0 / 0,06 / 0,18 / 0,50 / 0,49 | 0 / 0,10 / 0,22 / 0,56 / 0,58 |
| Salsa, variación | 0 / 0,02 / 0,03 / 0,39 / 0,42 | 0 / 0,04 / 0,18 / 0,28 / 0,46 |
| Rock, fill: golpes del fill frente a los del compás, de 0 a 100 % | 0,46 → 0,88 | 0,53 → 1,18 |
| Salsa, fill: ídem | 1,90 → 2,00 | 1,88 → 2,67 |

- Con fill, cualquier cambio de intensidad elige otro fill real. Por eso «frente a 0 %»
  salta en seguida (rock: 0 / 0,77 / 0,83 / 0,92 / 0,92); lo que se gradúa es la
  densidad.
- House sigue casi igual de 0 a 25 % (0,01): sus líneas fijas (kick a negras, palmas)
  dejan poco que variar.

### 4.8 Validación de 200 loops y banco

`BeatShufflerValidate` (200 loops de 2 compases, de extremo a extremo, con la biblioteca
de referencias):

| Configuración | Encontrados | Trozos falsos | Familia correcta | Papel rítmico |
|---|---|---|---|---|
| Plugin por defecto, antes | 90,0 % | 9,6 % | 88,8 % | 91,3 % |
| Plugin por defecto, ahora | 90,7 % | 9,8 % | 88,5 % | 91,0 % |
| Ahora, con el descarte por defecto de una versión intermedia (0,725) | 90,9 % | 10,8 % | 88,5 % | 91,0 % |

Una versión intermedia de esta ronda ponía el descarte de la red en 0,725 con la perilla
en el centro, y eso explicaba casi todo el aumento de trozos falsos. Ahora el centro es
0,70, el umbral que elige la propia validación. Queda una diferencia de unas décimas:
+0,7 encontrados, +0,2 falsos, −0,3 familia y −0,3 papel rítmico.

Banco (`BeatShufflerBench`, 48 loops sintéticos, con el fundido al final de los sonidos;
la versión anterior medida igual):

| | Antes | Ahora |
|---|---|---|
| Acierto dentro de loops | 94,3 % | 95,0 % |
| Golpes detectados | 97,6 % | 98,5 % |
| Golpes falsos | 14 | 14 |
| Hat cerrado (dentro de loops) | 87 % (13 sin detectar) | 92 % (6 sin detectar) |
| Hat abierto | 91 de 96 bien, 2 sin detectar | 91 de 96 bien, 0 sin detectar (5 como cerrado) |
| Objetivo (principales ≥ 95 %) | CUMPLIDO | **NO CUMPLIDO** (hat abierto 94,8 %) |

Los dos hats abiertos que antes no se detectaban ahora se detectan como cerrados. Son del
mismo loop y del mismo sonido sintético, cuyo tercer golpe ya salía como cerrado en las
dos versiones. Sin el fundido (`--cortes`), el banco da 24 golpes falsos (antes, 14).

### 4.9 Pruebas automáticas

`BeatShufflerTests` (motor, incluidos 14.112 compases y unos 2.600 fills de los 49
géneros), `BeatShufflerUICheck` y `BeatShufflerLoadCheck`: **TODO CORRECTO**.

## 5. Limitaciones pendientes

- **Kick + caja a la vez en mezcla**: el kick se pierde en el 24,4 % y el stem de kick
  tiene una SIR de caja de solo 11,6 dB. La separación FAST no llega más lejos con
  plantillas; haría falta una separación mejor entrenada. En caja-grave el kick
  perdido sube del 9,4 % al 12,5 %; son pocos golpes dobles, así que es 1 golpe más.
- **Un poco más de trozos falsos**: con reverb +1,2 puntos, en mezcla +0,6 y en kick +
  hat +0,3. Es el precio de ver los hats suaves.
- **Instrumentos inventados**: casi como antes; hat abierto, tom y güiro son los más
  comunes. El hat abierto en loops reales tiene muy poca exhaustividad (9,5 %).
- **HQ en caja-grave**: el kick inventado en caja sola sube del 2,4 % al 3,9 %.
- **Generador**: «casi duplicados» de 6,5 % a 8,0 % (ritmos distintos de 19,7 a 21,4
  de 24).
- **Géneros sin datos de bateristas** (electrónica, urbano latino, merengue, bachata,
  cumbia, afro, amapiano): siguen con fills por función.
- **Salsa**: sus fills no se parecen a los del GMD (la clave sigue debajo; el GMD es de
  batería sola).
- **El reconocimiento de estilo de los fills tiene techo**: 50 % de media, 0 % en hip
  hop y reggae.
- **Todo es audio sintético**: no hay pruebas con grabaciones reales completas ni de
  escucha.

## 6. Audio que necesito

En WAV, 24 bits, 44,1 o 48 kHz, de 4 a 8 compases, con el tempo y el compás. Si puede
ser, con los stems por instrumento o al menos el kick y la caja aparte.

1. **Cajas con mucho cuerpo y golpes de kick + caja a la vez** (rock, pop, hip hop con
   808): para comprobar con grabaciones reales cuánta caja queda en el stem de kick.
2. **Hats y notas fantasma muy suaves** (funk, soul, jazz con escobillas): para ver si
   el detector nuevo los encuentra sin inventar golpes.
3. **Hats abiertos** (disco, house): la exhaustividad del hat abierto es muy baja.
4. **Baterías con reverb o mucha sala**: para medir los trozos falsos con colas reales.
5. **Tu escucha de las demos** (abajo): qué fills, Sin género y géneros suenan mejor o
   peor.

## 7. Demos y cómo reproducir

Demos en `Downloads\BeatShuffler-demos-ronda2\antes` y `...\ahora`:
- un loop de 4 compases con samples de máquinas no vistas (kick, caja, hats, toms,
  crash, ride, conga y cencerro);
- para cada uno de 11 modos (Sin género, Rock, Funk, Jazz, Hip hop, Reggae, Salsa,
  Bossa nova, House, Trap, Drum & Bass), dos tiradas de variación al 60 % con un fill
  de un compás, que suenan dos veces.

```
BeatShufflerAudit <catalog.csv> <29kSamplesDrumsDataset> --secciones deteccion,recorte,hats,cajakick,sensibilidad --modos fast,hq --md det.md
BeatShufflerAudit <catalog.csv> <29kSamplesDrumsDataset> --secciones generador,intensidad,fills,singenero --md gen.md
BeatShufflerAudit <catalog.csv> <29kSamplesDrumsDataset> --secciones demos --demos <carpeta>
BeatShufflerValidate <catalog.csv> <29kSamplesDrumsDataset> 200
BeatShufflerBench            (--cortes: sonidos sin fundido; --misses: lista de fallos y golpes falsos)
```

Para la versión anterior: compilar `88d0f41` con el `tests/Audit.cpp` de ahora (la
definición `BS_AUDIT_R1` desactiva las opciones que aquella versión no tenía).
