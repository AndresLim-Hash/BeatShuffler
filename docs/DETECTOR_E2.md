# E2: detector de golpes por instrumento

Solo Windows. Es el experimento E2 del plan de `docs/DIAGNOSTICO_RONDA5.md`: un detector aprendido
que dice, cada 10 ms, si ahí **empieza** un kick, una caja, un hat, un tom o un plato (varios a la
vez), separado de la separación del audio. Ataca las dos causas que la ronda 5 dejó sin resolver:
el hat que no se detecta encima de un kick o una caja (A1) y las cajas suaves que el detector de
inicios no ve y cuyo sonido se queda en el trozo del hat anterior (B1).

Todo lo de abajo sale de mediciones ejecutadas: la auditoría (`BeatShufflerAudit`, loops con samples
de máquinas que ninguna red vio al entrenar) y el Groove MIDI Dataset con audio (`BeatShufflerGmdEval`,
partición **test**, que no se usó ni para entrenar ni para elegir nada). No hay pruebas de escucha.

## 1. Cómo es

- **Rasgos** (`Source/dsp/OnsetNet.cpp`): 48 bandas logarítmicas de 30 Hz a 16 kHz, 100 tramas por
  segundo; ventana de ~46 ms en las bandas graves (< 1 kHz) y de ~12 ms en las agudas. La red ve el
  espectro de 20 ms antes a 70 ms después de cada trama y la **energía nueva** de cada banda (lo que
  sube respecto a la trama anterior): un hat debajo de un kick sube en sus bandas aunque el kick
  domine el trozo. Cada grabación se normaliza a su pico (solo cuentan los niveles relativos).
- **Red**: perceptrón 672-256-128-5 (unos 205.000 pesos, ~2,6 MB de código compilado), salida
  sigmoide por familia; picos por familia con un umbral propio (elegido en validación).
- **Entrenamiento** (`tools/TrainDetector.cpp`, ~16 min en esta máquina, sin descargas ni
  dependencias nuevas): 3.000 loops sintéticos con verdad exacta, hechos con samples de las
  máquinas de **entrenamiento** del catálogo y de la batería acústica de Zenodo (incluidas sus
  combinaciones grabadas a la vez, `hh+kd`, `hh+sd`...), más la partición train del GMD (846
  interpretaciones). Golpes simultáneos, desfases de ±12 ms, cajas fantasma de −36 a −14 dB,
  hats suaves, kicks y cajas con y sin hat encima, reverb en el 30 % de los loops. Para elegir la
  época y los umbrales: máquinas de validación + GMD validation. El umbral del hat se elige con un
  límite de hats inventados en kicks y cajas solos.

## 2. Cómo entra en el plugin (`DrumAnalyzer`)

1. **Golpes nuevos de caja y de hat**: donde el detector ve un inicio a más de 30 ms de cualquiera
   del detector de inicios, se crea un trozo. Ese trozo **conserva la familia del detector**: una
   caja pasa a ser la caja de la grabación (como nota fantasma), un hat el hat de la grabación.
2. **Capa de hat** sobre un kick, un tom o una caja cuando el detector ve un hat que empieza a la vez
   (±25 ms). En las cajas (palmas, aros), solo si esa caja tiene al menos 3 dB más de agudo que las
   cajas de su mismo sonido en las que el detector no ve hat.
3. Un golpe con el hat del detector deja de contar como golpe «limpio» para la plantilla de su
   sonido (la causa A2), salvo que ese sonido se quede sin plantillas.
4. La perilla de sensibilidad mueve los umbrales del detector (0,5 = los de entrenamiento). En modo
   STEM (una pista de un solo instrumento) el detector no actúa. Sin pesos entrenados, el analizador
   se comporta exactamente como en la ronda 5.

Opciones nuevas del análisis (`AnalysisOptions`): `learnedOnsets`, `learnedLayers`,
`learnedOnsetFamilies`; la auditoría y el evaluador del GMD aceptan `--golpes-red 0/1`,
`--capas-red 0/1` y `--detector solo` (la red sola, sin el analizador).

## 3. Iteraciones (cada una con su prueba)

| # | Cambio | Resultado medido | Decisión |
|---|---|---|---|
| 1 | Primer detector (S: solo sintéticos; SG: + GMD train), golpes nuevos de todas las familias y capas de hat | GMD test: hat sobre kick 56 → 91 %, fantasmas 7 → 24 %. **Pero** en la auditoría, **hat inventado en el 47,6 % de los kicks solos** (ronda 5: 0 %); kicks falsos en el GMD (408 → 487) y palmas 26,6 → 15,6 % | No vale así |
| 2 | ¿De dónde salen? Prueba aislada | Sin capas, los hats inventados vuelven a 0,0 %: vienen de la capa del detector. Golpes nuevos por familia (GMD): los de **caja** traen los kicks y toms falsos (la red por trozos los llamaba kick o tom) y los de **hat**, las cajas falsas; kick, tom y platos no hacen daño | Causas comprobadas |
| 3 | Los golpes nuevos conservan la familia del detector (caja = la caja de la grabación) | Kicks falsos 487 → 417 (ronda 5: 408), toms falsos 130 → 88 (99) | **Adoptado** |
| 4 | Datos sin la correlación «kick o caja → hat» (en cada loop, el hat acompaña al kick y a la caja con probabilidad 0-1; en un 30 %, nunca) y umbral del hat limitado (≤ 2 % inventados en kicks solos, ≤ 3 % en cajas solas) | Kicks solos con hat inventado 47,6 → **0,0 %** en la auditoría. Pero con umbral 0,5 la red sigue viendo hat en el 22-32 % de los kicks solos y el 35-49 % de las cajas solas de máquinas no vistas: la confusión es acústica (clic del kick, bordones), no solo de los datos | **Adoptado** (umbral 0,85-0,9) |
| 5 | Comprobación por contraste para todas las capas (agudo frente al de su mismo sonido sin hat) | Auditoría igual; en el GMD el hat sobre kick baja de 83,3 a 76,6 % | Descartado para el kick |
| 6 | Golpes nuevos solo de caja y hat | Lo que se pierde (kick, tom, platos) no aportaba nada en el GMD | **Adoptado** |
| 7 | Sin detector en modo STEM | `stem-caja`: trozos falsos 4,5 → 0,9 %; `stem-tom` 9,5 → 6,7 % (= ronda 5) | **Adoptado** |
| 8 | Reverb en el 30 % de los loops de entrenamiento | Trozos falsos en `reverb` 9,5 → 8,6 % (ronda 5: 6,7 %) | **Adoptado** |
| 9 | Ventana corta (12 ms) en los agudos para que el clic no parezca un hat | Hipótesis «emborronado» refutada: la red sola no inventa menos hats (en cajas solas, más: 8,0 frente a 4,1 %). Comparada con una sola ventana (todo lo demás igual), en el analizador mejora el hat: GMD hat sobre caja 71,1 → 75,5 %, auditoría hat con kick o caja 39,3 → 42,3 %; kick en kick + hat 83,7 → 82,7 % | **Adoptado**, con la comprobación del punto 11 para las cajas |
| 10 | Plantillas: si un sonido se queda con menos de 2 golpes limpios, valen los que solo llevan el hat del detector | Registro golpe a golpe: palmas perdidas bajo el kick porque se quedaban sin plantilla. Palmas 21,9 → 25,0 % (ronda 5: 26,6 %); GMD hat sobre caja 71,3 → 75,5 % | **Adoptado** |
| 11 | Capa de hat sobre una caja solo con 3 dB más de agudo que sus cajas sin hat | La prueba de interfaz encontró hat inventado en 2 de las 4 cajas (de ruido) de su loop; con esto, 0 | **Adoptado** (solo cajas) |

## 4. Resultados finales (ronda 5 frente a E2)

### 4.1 Batería tocada: GMD, partición test (103 interpretaciones, 142 trozos, 36 min)

Nada de esta partición se usó para entrenar ni para elegir umbrales. **FAST y HQ dan lo mismo.**

| | Ronda 5 | E2 |
|---|---|---|
| Hat encontrado sobre un kick / sobre una caja | 55,8 / 38,5 % | **81,9 / 56,1 %** |
| Hat: F1 (recall / precisión) | 77,7 (68,1 / 90,4 %) | **85,5** (80,6 / 91,0 %) |
| Caja: F1 (recall / precisión) | 72,8 (58,7 / 95,8 %) | **83,4** (73,8 / 95,9 %) |
| Cajas fantasma encontradas, velocidad 1-31 / 32-63 | 7,2 / 34,9 % | **33,9 / 70,5 %** |
| Fantasmas (1-31) que suenan en el carril del hat / del kick | 30,3 / 16,3 % | **16,6 / 9,2 %** |
| Kick: F1 (precisión) | 89,0 (88,2 %) | 88,7 (87,9 %) |
| Tom: F1 | 85,1 | 84,4 |
| Kick inventado sobre cajas solas | 1,4 % | 1,7 % |
| Tiempo de análisis FAST por trozo de 8 compases | 0,68 s | 1,08 s |

El detector solo (sin el analizador) llega más lejos: F1 de kick 94,4, caja 91,2, hat 90,0, tom
94,5 y **platos 85,2** (el analizador actual, 0,7). Pero se entrenó con la partición train de este
mismo dataset (otros bateristas, mismos sonidos del Roland TD-11), así que en el GMD juega con
ventaja.

### 4.2 Máquinas que ninguna red vio: auditoría

| | Ronda 5 | E2 |
|---|---|---|
| Notas fantasma encontradas / reconocidas como caja | 57,2 / 50,0 % | **69,7 / 61,2 %** |
| Cajas solas como caja en `fantasmas` (−18/−24, −24/−30 dB) | 48,8 / 39,5 % | **63,8 / 70,4 %** |
| …y como hat | 11,2 / 4,9 % | 15,0 / 6,2 % |
| Cajas solas como caja en `caja-suave` (−18/−24, −24/−30 dB); como hat sin cambio | 34,0 / 21,6 % | **47,2 / 32,4 %** |
| Hat con un kick o una caja reconocido (`hats`) | 37,0 % | **42,3 %** |
| Hats muy suaves (−27/−36 dB) como hat | 36,5 % | **41,7 %** |
| Hat reconocido en kick + hat a la vez | 66,3 % | 66,3 % |
| Kicks solos con un hat inventado / golpes sin hat que salen con hat | 0,0 / 0,0 % | 0,0 / 0,0 % |
| F1 `fantasmas` / `denso` / `mezcla` / `kick+hat` | 73,6 / 72,6 / 68,9 / 77,9 | **76,5 / 73,6** / 69,0 / 77,7 |
| Trozos falsos `mezcla` / `kick+hat` / `reverb` | 4,7 / 7,0 / 6,7 % | 5,6 / 7,7 / 8,6 % |
| F1 kick / caja / palmas / hat cerrado | 84,0 / 65,6 / 39,5 / 80,7 | 83,6 / 66,7 / 37,6 / 81,4 |
| Kick encontrado en kick + hat | 83,7 % | 82,7 % |
| Perilla en 0,5: fantasmas encontradas / F1 `mezcla` | 56,2 % / 76,7 | **80,8 %** / 76,8 |
| Perilla en 1: trozos falsos | 10,8 % | 12,6 % |
| Separación, semilla 300: capa de kick / hat en `kick+hat` (SDR) | 10,4 / 1,6 dB | 10,4 / 1,6 dB |
| Separación, semilla 300: SIR del hat en el stem de kick, `mezcla` | 14,4 dB | 15,8 dB |
| Separación, semilla 0: kick inventado en cajas solas, `mezcla` | 7,5 % | 9,4 % |

Pruebas: motor (132 comprobaciones), interfaz (47, el loop de la prueba se analiza igual que en la
ronda 5: 22 golpes) y carga del VST3: TODO CORRECTO.

## 5. Lo que significa

- **Cajas suaves (B1): mejora clara en los dos mundos.** En batería tocada se encuentran casi 5
  veces más fantasmas, y las que suenan en el carril del hat bajan casi a la mitad (del 30 al 17 %
  de todas). En máquinas no vistas, de 5 a 31 puntos más como caja según el nivel. Coste: unas
  pocas más salen como hat en `fantasmas` (+1,3 a +3,8 puntos) y algún trozo falso más.
- **Hat sobre el kick o la caja (A1): mejora en batería tocada, no en máquinas no vistas.** En el
  GMD pasa del 56 al 82 % sobre el kick. En la auditoría, el hat sobre el kick se queda igual (66 %):
  con los kicks con clic y las cajas de ruido de máquinas que no vio, la red confunde lo propio del
  golpe con un hat, y para no inventar hats su umbral tiene que ser muy alto (0,9). El criterio de
  aceptación de E2 (hats vistos ≥ 90 % con ≤ 5 % de falsos) **no se cumple**: 82 % en el GMD y 66 %
  en la auditoría, con 0 % de falsos.
- **Lo que no cambia y se comprobó:** cero hats inventados en kicks solos, FAST = HQ, la
  separación del kick + hat igual que en la ronda 5.

## 6. Limitaciones y siguiente paso

- La red no distingue bien, en sonidos que no conoce, el clic de un kick o el ruido de una caja de
  un hat encima. Es la misma ambigüedad que la causa A1, ahora dentro de la red. Lo que más ayudaría:
  más variedad de kicks con clic y cajas de ruido etiquetados como golpes solos, y tus archivos con
  pistas separadas (puntos 1-6 de la lista de material).
- Pequeños costes medidos: trozos falsos +0,7 a +1,9 puntos en tres escenarios, palmas −1,6
  puntos de recall, kick F1 −0,4, el análisis un 60 % más lento.
- El detector reconoce bien los platos (F1 85 en el GMD), pero no se usa para ellos: los golpes
  nuevos están limitados a caja y hat. Es una vía para el problema de los platos (ver
  `docs/DIAGNOSTICO_PLATOS.md` en su rama).
- No hay pruebas de escucha ni con tus grabaciones.

## 7. Cómo repetirlo

```
BeatShufflerTrainDetector --catalog catalog.csv --zenodo <29kSamplesDrumsDataset> --gmd <groove> --out Source/dsp/OnsetNetModel.inc
BeatShufflerGmdEval <groove> salida.md --particion test            (--detector solo, --golpes-red 0, --capas-red 0)
BeatShufflerAudit catalog.csv <29kSamplesDrumsDataset> --secciones deteccion,hats,sensibilidad --loops 30   (--golpes-red 0 / --capas-red 0)
```

Salidas: `BeatShufflerTraining\audit\e2` (todas las iteraciones) y `audit\e2\final2` (las de esta
tabla).
