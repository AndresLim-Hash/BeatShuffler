# Ronda 6: kick y caja a la vez (loops acústicos reales)

Solo Windows. Lo que dijiste al probar el paquete e2: kicks y hats separan casi perfecto, las cajas
suaves salen en su carril, pero **cuando el kick y la caja suenan a la vez el kick desaparece, suena
raro o suena a caja**. Me pasaste 8 loops acústicos reales (`LOOPS ACUSTICOS`, 2-4 compases, 75-118
BPM). Esos archivos **no están en el repositorio** (parecen de una librería comercial) y todo lo que
sale de ellos queda fuera, en `BeatShufflerTraining\audit\loops_usuario` y `audit\kickcaja`.

Todo lo de abajo sale de mediciones ejecutadas. No hay pruebas de escucha.

## 1. Cómo se examinó: `BeatShufflerLoopTrace`

Herramienta nueva (`tests/LoopTrace.cpp`) que analiza un loop como el plugin (FAST y HQ) y saca una
tabla **golpe a golpe**:

- **Referencia**: qué suena en cada golpe según los stems de kick y caja de LarsNet (una red de
  separación, no la verdad: en los loops de cinta saturados se equivoca, ver 3.4) y el detector de
  inicios.
- **Detector**: lo que ve el detector por instrumento de E2 en ±30 ms (`!` = pasa su umbral).
- **Plugin**: tipo y capas del golpe, cómo se separó y **por qué** (la misma traza que usa el
  diagnóstico de la ronda 5, con los valores de cada prueba).
- **Medidas**: cuánto del kick de referencia queda en el carril del kick, cuánta caja se cuela en él,
  y lo mismo para el carril de la caja. Además, en este documento, una medida directa que no depende
  de LarsNet: **qué parte del grave (< 90 Hz) de cada golpe va a cada carril**.

```
BeatShufflerLoopTrace <loop.wav> <carpeta de salida> [--bpm N] [--modos fast,hq]
```

Escribe la tabla (`.md`), los carriles del plugin y las referencias en WAV.

## 2. Qué pasaba con E2 (el paquete que probaste)

En 7 de los 8 loops los golpes kick + caja ya salían bien o no los hay. El problema está en el de
disco a 118 BPM (`Classic_Disco_Beat_02`): kick a negras, caja en 2 y 4 (siempre con kick) y un kick
una semicorchea antes de la caja del 4. De sus 8 golpes kick + caja:

| Golpe | Grave del golpe en el carril del kick (E2) | Qué hacía el plugin |
|---|---|---|
| 1,00 | −10,0 dB | caja + kick (red), pero la caja se queda con la mayor parte del kick |
| 3,00 | −25,8 dB | solo caja: el kick entero va al carril de la caja |
| 5,00 | 0,0 dB | solo kick: **la caja entera va al carril del kick** |
| 6,99 | −8,4 dB | caja + kick (presencia), la mayor parte del kick en la caja |
| 9,00 | −14,5 dB | caja + kick (red), igual |
| 11,00 | −6,5 dB | caja + kick (presencia), igual |
| 13,00 | −24,3 dB | solo caja |
| 15,02 | −40,0 dB | solo caja |

Encaja con lo que describiste: el kick «desaparece» (se va a la caja) o el kick «suena a caja»
(5,00, con la caja dentro).

### Causas comprobadas

**A. El kick bajo la caja llega tarde y más suave.** La prueba del kick bajo una caja mira el grave
nuevo de los primeros 40 ms frente a los kicks de la grabación (umbral 0,4). En este loop el kick
debajo de la caja llega ~20 ms después del ataque de la caja y 4-8 dB más suave que los kicks solos
(en la caja del 4, además, encima de la cola del kick de la semicorchea anterior): grave nuevo
0,0-0,3. Nunca pasaba; y con 0,0 se descartaba incluso el kick que la red sí oía (13,00, red 0,60).
(Se probó a extrapolar la cola del kick anterior para medir mejor el grave nuevo: los valores no
cambiaron, 0,23-0,27; descartado.)

**B. La plantilla de la caja llevaba kick.** Con el kick a negras **ninguna caja suena sola**. Las
cajas en las que no se veía el kick contaban como golpes «limpios» y la plantilla de la caja se hacía
con el kick dentro. Al separar caja + kick con plantillas, la caja se quedaba con el kick (los
−8 a −15 dB de la tabla). Por eso HQ daba lo mismo que FAST: las plantillas «funcionaban».

**C. La caja encima de un kick que la red no oye** (5,00): la red dice kick, la caja no se ve y va
toda al carril del kick. El detector por instrumento sí la ve (caja 0,96), pero el detector solo no
basta: en kicks solos con cuerpo da caja 0,64-0,73 en este mismo loop.

## 3. Cambios

### 3.1 Kick bajo la caja también por el pico del grave (`DrumAnalyzer`)

Además del grave nuevo de los primeros 40 ms, se mide el **pico del grave (< 90 Hz) entre 10 y 80 ms**
y cuánto sube sobre lo que ya sonaba (mínimo entre −10 y +30 ms). Una caja lleva kick debajo si ese
pico llega a **−6 dB de los kicks claros de la grabación**, sube al menos 6 dB, y la red oye algo de
kick (≥ 0,15, como antes).

Cómo se eligió (no a ciegas): se registraron los valores en los kicks reales bajo la caja de este
loop (pico −3,6 a −5,1 dB, suben 11-18 dB) y en las cajas solas de la auditoría a las que se les
inventaba kick (cajas graves de máquinas: casi todas de −3 a −12 dB, muchas subiendo 40-90 dB desde
el silencio). Una primera versión con −12 dB, o con el detector por instrumento en vez de la red,
**inventaba kicks en cajas graves** (del 2-5 % al 6-11 % de las cajas solas): rechazada. También se
midió la «forma» del grave (energía < 60 Hz frente a < 150 Hz) por si separaba un kick de una caja
grave: no separa (cajas inventadas de −16 a +13 dB, kicks reales de −18 a +1 dB); descartada.

### 3.2 La caja como resto en la separación (`LayerSeparator`)

Cuando ya se ve el kick bajo cada caja, esas cajas dejan de contar como limpias y, si todas llevan
kick, **la caja se queda sin plantilla**. Antes eso impedía separar el golpe. Ahora una caja (palmas,
aro) sin plantilla puede ser el **resto**: el kick se ajusta con su plantilla solo en el grave
profundo (30-150 Hz, donde la caja casi no suena), un hat en 5-16 kHz, y la caja es lo que sobra.
Igual que ya se hacía al revés (kick sin plantilla bajo agudos con plantilla).

### 3.3 Caja encima de un kick: detector y medios (`DrumAnalyzer`)

Un kick lleva una caja encima si el detector por instrumento ve una caja (su umbral) **y** el golpe
tiene al menos 6 dB más de medios y agudos (300 Hz - 5 kHz frente a < 150 Hz) que los kicks de su
mismo sonido. Lo segundo es lo que evita las cajas inventadas en kicks con cuerpo.

### 3.4 Probado y quitado

- **Caja debajo de un hat** (loops de cinta, golpe 7,52: sale solo hat): el detector la ve (0,80),
  pero esa caja está ~18 dB por debajo de las del redoble y el hat la tapa (cuerpo frente a agudo
  −9,9 dB, frente a +9 a +20 dB en los demás golpes). La prueba equivalente a 3.3 (cuerpo frente a los
  hats de su sonido) no la cogía y no se activaba en ningún otro loop. Quitada: solo añadía riesgo.
- En los loops de cinta, la medida de LarsNet decía que el carril de la caja llevaba kick (+3 dB) en
  los golpes kick + caja. La medida directa lo desmiente: el grave de esos golpes va entero al carril
  del kick (−0,0 dB) y en el de la caja queda a −24/−30 dB. Lo que falla ahí es la referencia de
  LarsNet con esa grabación saturada, no el plugin; no se cambió nada por eso.

## 4. Antes / después

E2 (commit d47f03a, el paquete que probaste) frente a esta ronda, con las mismas entradas. FAST y HQ
dan lo mismo en tus loops y en el GMD; en la auditoría se indica cuando difieren.

### 4.1 Tus loops

Loop de disco 118, grave (< 90 Hz) de cada golpe kick + caja que va al carril del kick (0 dB = todo)
y al de la caja:

| Golpe | E2: carril kick | E2: carril caja | Ahora: carril kick | Ahora: carril caja |
|---|---|---|---|---|
| 1,00 | −10,0 | −2,4 | −0,2 | −18,7 |
| 3,00 | −25,8 | 0,0 | −0,4 | −17,0 |
| 5,00 | 0,0 (con la caja dentro) | − | −0,3 (caja aparte) | −19,1 |
| 6,99 | −8,4 | −1,7 | −1,1 | −13,8 |
| 9,00 | −14,5 | −0,9 | −0,4 | −17,9 |
| 11,00 | −6,5 | −2,2 | **−34,2** | 0,0 |
| 13,00 | −24,3 | 0,0 | −1,1 | −14,1 |
| 15,02 | −40,0 | 0,0 | −1,0 | −14,1 |

Con la referencia de LarsNet, en el mismo loop: kicks perdidos (< −10 dB) 5 → 1 de 8; caja en el
carril del kick −8,3 → −19,8 dB; kick en el carril de la caja −6,1 → −23,8 dB; caja conservada
−15,0 → +0,2 dB.

**Los otros 7 loops salen idénticos a E2** en los tres carriles (kick, caja y hat: diferencia de
−120 a −156 dB, ruido numérico). En el de disco, el carril del hat solo cambia en el golpe 5,00.

### 4.2 Groove MIDI Dataset (partición test, batería tocada)

| | E2 | Ahora |
|---|---|---|
| Kick encontrado / precisión / F1 | 89,6 % / 87,9 % / 88,7 | 89,7 % / 87,7 % / 88,7 |
| Caja encontrada / precisión / F1 | 73,8 % / 95,9 % / 83,4 | 74,1 % / 95,8 % / 83,6 |
| Hat (F1) | 85,5 | 85,5 |
| Tom (F1) | 84,4 | 84,6 |
| **Kick y caja a la vez: kick encontrado** | 88,8 % | **89,9 %** |
| **Kick y caja a la vez: caja encontrada** | 39,3 % | **42,9 %** |
| Kick inventado sobre cajas solas | 1,7 % | 1,8 % |
| Cajas fantasma (velocidad 1-31) encontradas | 33,9 % | 34,5 % |

La prueba de «caja bajo un hat» que se quitó (3.4) añadía aquí unas 25 cajas reales y 23 falsas.

### 4.3 Auditoría (loops con samples de máquinas que ninguna red vio al entrenar)

Detección:

| | E2 | Ahora |
|---|---|---|
| Kick: precisión / recall / F1 | 87,5 / 80,0 / 83,6 | 87,4 / 81,4 / 84,3 |
| Caja: precisión / recall / F1 | 74,7 / 60,3 / 66,7 | 74,9 / 63,9 / 69,0 |
| Palmas F1 | 37,6 | 39,5 |
| Hat cerrado F1 | 81,4 | 81,7 |
| Escenario kick + hat (F1) | 77,7 | 79,8 |
| Escenario reverb (F1) | 69,5 | 70,7 |
| Hats inventados en kicks solos | 0,0 % | 0,0 % |

Kick + caja (FAST; semillas 0 y 300 se usaron para elegir el criterio, la 600 no):

| Escenario y semilla | Kick inventado en caja sola (E2 → ahora) | Kick perdido en kick + caja (E2 → ahora) |
|---|---|---|
| caja grave, 0 | 2,0 → 2,7 % | 15,4 → 15,4 % |
| caja grave, 300 | 5,0 → 5,0 % | 10,3 → 10,3 % |
| caja grave, 600 | 0,6 → 0,6 % | 14,3 → 14,3 % |
| mezcla, 0 | 9,4 → 11,3 % | 27,0 → 24,7 % |
| mezcla, 300 | 2,0 → 4,0 % | 28,3 → 27,4 % |
| mezcla, 600 | 6,5 → 6,5 % | 13,7 → 11,8 % |
| fantasmas, 0 | 2,2 → 2,5 % | 0 → 0 % |
| fantasmas, 300 | 2,1 → 2,1 % | 0 → 0 % |
| fantasmas, 600 | 1,4 → 1,7 % | 0 → 0 % |

Separación con verdad exacta (kick + caja sintéticos, «con caja en lugar de hat»):

| Semilla | Golpes separados, FAST (E2 → ahora) | HQ (E2 → ahora) | SDR de la capa de kick, FAST |
|---|---|---|---|
| 0 | 0,0 → 21,1 % | 18,4 → 31,6 % | 3,9 → 4,5 dB |
| 300 | 0,0 → 18,4 % | 10,5 → 18,4 % | 4,2 → 4,6 dB |
| 600 | 5,4 → 21,6 % | 16,2 → 21,6 % | 3,3 → 4,4 dB |

Diagnóstico por etapas (escenario kick + hat, FAST), golpes kick + caja reales: salen con kick **y**
caja 0 % → 34 %; kick encontrado 71 → 86 %, caja encontrada 26 → 46 %. Coste: una caja inventada en
86 golpes kick + hat (1,2 %); los hats solos, igual (99,6 %).

En la semilla 0, el grave del kick que se quedaba en el carril de la caja pasa de +10,1 / +4,2 dB
(bandas sub y grave) a −8,3 / −9,2 dB. Kick + hat: igual en las semillas 0 y 300; en la 600, SDR del
kick −0,2/−0,3 dB.

### 4.4 Pruebas

`BeatShufflerTests` (todas), comprobación de la interfaz (loop de 22 golpes, todo correcto) y carga
del VST3: bien.

## 5. Lo que queda

- **Golpe 11,00 del loop de disco**: la red oye kick 0,14 (el umbral es 0,15) y no se añade.
  Con E2 la prueba de presencia le ponía medio kick (−6,5 dB en su carril); ahora esa prueba no se
  hace porque la caja ya no tiene plantilla limpia, y el kick se va entero a la caja (−34 dB). Bajar el
  0,15 sería tocar un número para un golpe; lo que haría falta es una prueba de presencia del kick que
  funcione con la caja como resto (la idea de 3.2 aplicada a la detección).
- **Caja suave debajo de un hat fuerte** (loops de cinta, 7,52 y 7,53): sale solo hat (3.4).
- En la auditoría, escenario «mezcla»: un kick inventado más en cajas solas en dos de las tres
  semillas (y una caja contaminada más en la 300); en «caja grave», semilla 0, +0,7 puntos.
- No hay pruebas de escucha.

## 6. ¿Empezar de cero?

No hace falta, y no lo recomiendo ahora. Lo que funciona (inicios, clasificación, plantillas de la
propia grabación, separación de kicks y hats, y el detector por instrumento) está medido y lo
confirmaste al probarlo. Lo que se complica es **una parte concreta**: decidir qué suena a la vez en
cada golpe (paso 4 del análisis). Ahí se han ido sumando pruebas sueltas en cada ronda (red ≥ 0,5,
kick bajo caja, presencia con plantillas, agudo sobre grave, hat del detector, caja sobre kick), cada
una con su umbral. Lo razonable es **rehacer solo esa parte**: una sola decisión por golpe tomada por
el detector por instrumento (que ya ve kick, caja y hat a la vez cada 10 ms), entrenado con muchos
más golpes kick + caja reales (el GMD los tiene), y la separación detrás. Se puede hacer por pasos
con las mismas mediciones (auditoría, GMD, y ahora tus loops golpe a golpe), sustituyendo pruebas en
vez de añadir más.

## 7. Cómo repetirlo

```
BeatShufflerLoopTrace "<LOOPS ACUSTICOS>\<loop>.wav" <salida>
BeatShufflerGmdEval <groove> salida.md --particion test            (--separacion hq)
BeatShufflerAudit catalog.csv <29kSamplesDrumsDataset> --secciones deteccion,hats,sensibilidad --loops 30
BeatShufflerAudit catalog.csv <29kSamplesDrumsDataset> --secciones cajakick,separacion --modos fast,hq --loops 30 --semilla 0|300|600
```

Con `BS_KS_DEBUG=1`, la auditoría de `cajakick` escribe los valores de la prueba del kick bajo la caja
en cada golpe kick + caja real y en cada caja sola a la que se le inventa un kick.

Salidas: `BeatShufflerTraining\audit\kickcaja\final` (las de este documento), `audit\e2\final2`
(E2 de referencia) y `audit\loops_usuario` (las tablas de tus loops con E2).
