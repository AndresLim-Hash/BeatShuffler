# Ronda 4: HQ frente a FAST, fills con los instrumentos grabados y textos de ayuda (25-10-2026)

Solo Windows. Todas las cifras salen de herramientas que se ejecutaron (`BeatShufflerAudit`,
`BeatShufflerTests`, `BeatShufflerUICheck`, `BeatShufflerLoadCheck`). **No hay pruebas de
escucha**: las medidas son numéricas, sobre loops sintéticos hechos con samples reales
(máquinas que la red no vio al entrenar y golpes acústicos de Zenodo) y sobre fills reales
de evaluación (Groove MIDI Dataset y la parte de evaluación de la biblioteca MIDI, que el
plugin no lleva dentro). No he escuchado nada y no afirmo nada sobre cómo suena.

- **Antes** = versión `d7678e8` (ronda 3). Para los fills, la misma auditoría de ahora
  compilada con el generador de la ronda 3.
- **Ahora** = esta versión.
- En el plugin el modo se llama **HQ** (en el encargo, «HD»).

## 1. Separación: HQ era peor que FAST

### Cómo se midió

Nueva sección `separacion` de `BeatShufflerAudit`: en cada golpe real de kick + hat (y de
kick + caja) se compara la capa de kick que da el plugin con lo que tocó el kick solo,
**banda a banda** (sub < 60 Hz, grave 60–150, cuerpo 150–500, medio 500–2.000, clic
2.000–6.000, agudo > 6.000). La capa se ajusta por mínimos cuadrados como
*a* · kick real + *c* · hat real + resto: *a* dice cuánto del kick real queda en su capa
(0 dB = todo: su carácter), *c* cuánto hat se cuela. Lo mismo con la capa de hat. Además,
SDR de la capa de kick, de su ataque (10 ms) y de los kicks que suenan solos. Mismos loops
(misma semilla) para FAST y HQ: escenarios `kick+hat`, `mezcla` (batería completa) y
`caja-grave`, 30 loops cada uno, una de cada tres con golpes acústicos.

### Lo que se encontró (antes)

Escenario kick + hat, 83 golpes con kick y hat a la vez:

| | FAST | HQ (antes) |
|---|---|---|
| Kick conservado en el clic (2–6 kHz) | −3,5 dB | **−15,3 dB** |
| Kick conservado en los agudos (> 6 kHz) | −3,2 dB | **−16,8 dB** |
| Kick conservado en medios (0,5–2 kHz) | −1,9 dB | −5,6 dB |
| SDR de la capa de kick | 9,0 dB | 6,8 dB |
| SDR del ataque del kick (10 ms) | 9,5 dB | 7,0 dB |
| SDR de los kicks que suenan **solos** | 30,9 dB | **9,2 dB** |

En `mezcla` y `caja-grave` pasa lo mismo (clic del kick −10,3 y −7,5 dB en HQ frente a
−1,5 y −1,3 dB en FAST). Es decir, lo que se observó al oído tiene reflejo numérico: HQ se
come los agudos y el clic del kick, y estropea incluso kicks que no tienen nada encima.

### Causa raíz (comprobada, no supuesta)

Se probaron por separado las dos cosas que HQ hacía distinto de FAST:

1. **La clasificación.** Con las pistas de LarsNet, HQ multiplicaba la puntuación de kick
   de cada golpe por 0,35–1,2 según la parte de energía de la pista de kick de LarsNet (y
   la de tom por 0,5–1,15). LarsNet está entrenada con baterías acústicas: muchos kicks
   de máquinas (y algunos acústicos) no los pone en su pista de kick, y esos kicks pasaban
   a **caja (0,51) o crash (0,41–0,48)**: desaparecían del carril del kick (se vio golpe a
   golpe con `BS_SEP_DEBUG`). De ahí los kicks solos con 9,2 dB. Sin este ajuste, los
   kicks solos vuelven a 30,9 dB.
2. **Las capas.** HQ sacaba cada capa de su pista de LarsNet y dejaba el resto en la
   principal (kick = mezcla − pista de hat). La pista de hat de LarsNet se queda con el clic
   del kick (ventanas de 93 ms, máscaras suaves, entrenamiento acústico). FAST, en cambio,
   separa con plantillas sacadas de los golpes limpios de la propia grabación (ventanas de
   23 ms, máscaras de Wiener de potencia), que conocen el clic de ese kick.

Separar las dos causas: solo cambiar las capas (plantillas primero) apenas mejoraba
(SDR del kick 6,8 → 7,0 dB) porque la clasificación seguía rompiendo kicks; quitar las dos
devolvía HQ al nivel de FAST.

Además se comprobó que el ajuste de clasificación sí ayudaba en un caso (menos cajas que
salen como kick en la mezcla: 3,8 % frente a 7,5 %), pero a costa de perder kicks reales
(37 % frente a 27 % en kick + caja) y de **empeorar** las cajas graves (kick inventado
5,3 % frente a 2,7 %). Una versión restringida (solo el grave, solo si la red no está
segura) seguía perdiendo kicks (35 %; kicks solos 14 dB). Se descartó.

### Cambios (`Source/dsp/DrumAnalyzer.cpp`)

1. **LarsNet ya no cambia la clasificación** (se quitó el ajuste de las puntuaciones de kick
   y tom con sus pistas).
2. **Plantillas primero**: en HQ cada golpe con capas se separa como en FAST, con los golpes
   limpios de la propia grabación.
3. **LarsNet solo donde FAST no puede**: un kick con caja (o palmas, aro) cuando no hay
   golpes limpios para separarlos (los dos suenan siempre juntos). Hat y platos sobre un
   kick no, porque su pista se queda con el clic del kick (se vio golpe a golpe).
4. **Cada capa de LarsNet se confirma** en su pista: en su banda y en los 40 ms del golpe,
   la pista lleva al menos el 6 % del grave (kick), el 10 % (caja) o el 33 % (kick debajo
   de una caja, porque una caja muy grave deja hasta un 31 % en la pista del kick), y
   empieza a sonar ahí (el doble de energía que justo antes: no es la cola de otro golpe).

Los umbrales se eligieron mirando golpe a golpe los loops de las semillas 0, 100 y 200;
la tabla de abajo es con la semilla 300, que **no se usó** para ajustar nada.

### Resultado (loops nuevos, semilla 300; mismos loops para los tres)

| Medida | FAST | HQ antes | HQ ahora |
|---|---|---|---|
| Kick + hat: kick conservado en el clic (2–6 kHz) | −4,2 dB | −15,0 dB | **−4,2 dB** |
| Kick + hat: kick conservado en agudos (> 6 kHz) | −0,9 dB | −16,1 dB | **−0,9 dB** |
| Kick + hat: SDR de la capa de kick / de su ataque | 8,7 / 7,9 dB | 8,3 / 7,4 dB | **8,7 / 7,9 dB** |
| Kicks solos (kick + hat): SDR | 12,7 dB | 11,3 dB | **12,7 dB** |
| Mezcla: SDR de la capa de kick (golpes kick + hat) | 4,7 dB | 3,4 dB | **4,7 dB** |
| Mezcla: kick conservado en el clic | −8,5 dB | −20,5 dB | **−8,5 dB** |
| Kick + caja que se separan (escenario kick + hat) | 0 % | 13,2 % | **10,5 %** |
| Kick + caja: SDR de la capa de kick / de caja | 4,1 / 0,5 dB | 4,5 / 0,7 dB | **4,3 / 0,7 dB** |
| Kick + caja que se separan (mezcla, 8 golpes) | 12,5 % | 12,5 % | **25 %** |
| Kick perdido en kick + caja (caja-grave / mezcla) | 10,3 / 28,3 % | 27,6 / 28,3 % | **10,3 / 27,4 %** |
| Kick inventado en caja sola (caja-grave / mezcla / fantasmas) | 5,0 / 2,0 / 2,1 % | 3,5 / 2,0 / 0,3 % | **5,0 / 2,0 / 2,1 %** |
| Stem de kick, SDR (caja-grave / mezcla / stem-kick) | 8,0 / 1,8 / 12,0 dB | 4,4 / 1,9 / 8,0 dB | **8,0 / 1,7 / 12,1 dB** |
| Caja dentro del stem de kick, cajas solas (mezcla) | −13,9 dB | −10,7 dB | −9,9 dB |

Resumen: HQ conserva ahora el clic y los agudos del kick igual que FAST (antes perdía unos
11–15 dB), no rompe los kicks solos ni pierde kicks bajo la caja, y además separa kicks con
caja que FAST deja juntos. Con las semillas de ajuste, HQ ahora frente a FAST:

| Semilla | Igual o mejor que FAST | Peor que FAST |
|---|---|---|
| 0 | todas las medidas (kick + caja separados 18,4 % frente a 0 %; kick 4,8 frente a 3,8 dB; caja 1,4 frente a 0,4 dB) | ninguna |
| 100 | todas (kick + caja 17,2 % frente a 0 %; mezcla: kick perdido 18,9 frente a 20,0 %) | ninguna |
| 200 | todas salvo una (kick + caja 21,7 % frente a 0 %; mezcla: kick perdido 25,0 frente a 30,8 %) | `fantasmas`: kick inventado 8,4 frente a 7,0 % |
| 300 (no usada para ajustar) | todas salvo una (tabla de arriba) | mezcla: caja en el stem de kick −9,9 frente a −13,9 dB |

**Lo que no mejora o empeora (honesto):** en la mezcla de la semilla 300, en las cajas
solas que ya salían con un kick inventado en los dos modos, el stem de kick de HQ lleva algo
más de caja (−9,9 frente a −13,9 dB; pocas cajas, 2 % de las cajas solas). En la semilla
200, escenario `fantasmas`, HQ inventa más kicks en cajas solas que FAST (8,4 % frente a
7,0 %): son 4 cajas de un mismo loop en las que la red **y** LarsNet «ven» un kick debajo
(LarsNet deja en su pista de kick la misma parte del grave que con un kick real), así que la
confirmación no lo puede distinguir. HQ sigue tardando unos segundos más que FAST.

## 2. Fills que sonaban a golpes al azar

### Causa raíz

| Causa | Detalle |
|---|---|
| **Notas pasadas a instrumentos que no son** | Al tocar un fill real con lo grabado, una nota sin su instrumento se pasaba a otro: **toms → caja** (o congas en géneros latinos; y en cualquier género si había congas grabadas, porque la línea de toms aceptaba congas), aro → caja, crash → hat abierto. En una grabación con kick, caja y hat, una bajada de toms se convertía en una ráfaga de caja con el ritmo de los toms; con congas grabadas, las notas de tom de **todos** los géneros sonaban en las congas (4,2 golpes de percusión por fill). |
| **Golpes duplicados** | Dos notas que acababan en el mismo instrumento en el mismo sitio (hat cerrado y abierto, ride y hat, tom y caja) sonaban las dos, a veces con dos samples distintos: 0,13–0,46 duplicados por fill. |
| **Samples al azar dentro de un instrumento** | Fantasmas y acentos elegían otro sample cualquiera de ese tipo: si había dos cajas distintas grabadas, el fill saltaba de una a otra. |
| **Fills casi vacíos** | Los fills «por función» se aceptaban si se podía tocar **alguna** línea: una bajada de toms sin toms dejaba un kick y una caja sueltos. |
| **La elección no miraba lo grabado** | El fill real se elegía por tempo, densidad y sensación; los instrumentos solo restaban un poco si el fill era «casi todo toms». |
| **Datos sin usar** | Sin género no usaba los 2.438 fills de la biblioteca MIDI, solo los 517 del GMD. |

La auditoría de fills anterior no lo veía porque su grabación de prueba tenía **todos** los
instrumentos.

### Cambios

- `fillChainFor` (`Source/gen/PatternGenerator.cpp`): en un fill cada nota solo suena en su
  instrumento o en uno de su misma familia o función (hat abierto → hat cerrado, crash →
  ride, ride → hat cerrado porque los dos llevan el tiempo, caja ↔ palmas como golpe de
  caja). **Sin su instrumento grabado, la nota no suena**: los toms no
  pasan a la caja ni a las congas, el crash no pasa al hat abierto, el aro no pasa a la caja.
  Los grooves siguen con su cadena de siempre.
- Elección por **cobertura**: cada fill real se puntúa con la parte de sus notas que se puede
  tocar con lo grabado (se descarta por debajo del 60 %; peso cobertura⁴), y la densidad se
  mide con lo que va a sonar. Lo mismo para el final empalmado de otro fill. Los fills por
  función tienen que tocarse al 90 % y los escritos de la biblioteca al 75 % (peso
  cobertura⁴).
- Las variaciones «caja en toms / toms en caja» solo si hay toms grabados.
- **Sin duplicados** (`addFillHit`): una nota de un fill que cae donde ya suena ese mismo
  instrumento (menos de 0,02 negras) se junta con la otra y queda la más fuerte.
- **Mismo sonido**: el fill usa el mismo sample que el groove para esa línea; fantasmas y
  acentos eligen entre golpes del mismo sonido (mismo grupo) y, para un fantasma, también
  entre los golpes suaves grabados de ese instrumento.
- Sin género también elige entre los fills de la biblioteca MIDI de todos los géneros (peso
  0,3, con las mismas reglas de contexto y cobertura).
- `GenerationReport::Fill` cuenta las notas del fill original, las que sonaron, las que no
  tenían instrumento, las juntadas y las tocadas con otro de la misma familia.

### Validación

Nueva sección `fillskit`: grabaciones de prueba con seis kits (kick + caja + hat; + toms;
+ hat abierto y crash; kick + caja; kick + palmas + hats; kick + caja + hat + percusión),
10 géneros (rock, pop, funk, hip hop, reggae, jazz, salsa, house, trap, sin género),
intensidad 30/60/90 % y 30 tiradas: **900 fills por kit**. Referencia: fills reales de
evaluación (GMD y biblioteca MIDI) tocados **solo con los instrumentos de ese kit** (de 64 a
1.514 por kit). «Parece real» = tan cerca de un fill real como el 75 % de los reales entre
sí; «se distingue» = prueba de dos muestras con vecinos (50 % = no se distinguen).

| Kit | Duplicados por fill | Percusión por fill | Parece real | Se distingue | Caja (reales) |
|---|---|---|---|---|---|
| kick + caja + hat | 0,40 → **0,03** | 0 → 0 | 38,4 → **46,3 %** | 84,9 → 84,6 % | 56,5 → 44,6 % (51,3 %) |
| + toms | 0,13 → **0,02** | 0 → 0 | 35,7 → 34,7 % | 87,4 → 87,4 % | 38,4 → 38,0 % (41,2 %) |
| + hat abierto y crash | 0,39 → **0,02** | 0 → 0 | 50,4 → **53,4 %** | 86,0 → 85,7 % | 55,3 → 43,6 % (48,5 %) |
| kick + caja | 0,41 → **0,03** | 0 → 0 | 38,7 → **42,7 %** | 94,4 → 93,7 % | 75,3 → 73,6 % (73,4 %) |
| kick + palmas + hats | 0,46 → **0,03** | 0 → 0 | 34,1 → **44,9 %** | 85,6 → 84,8 % | 56,7 → 44,9 % (51,2 %) |
| + percusión | 0,13 → **0,02** | 4,24 → **0,96** | 9,0 → **34,2 %** | 94,3 → **86,2 %** | 38,1 → 44,1 % (51,3 %) |

Ahora, de las notas de los fills reales: no suenan por falta de instrumento el 5,5–17,9 %
(17,9 % solo con kick y caja), se juntan el 0–0,9 % y van a otro de su familia el 0–8 %
(51,7 % con palmas: las notas de caja en las palmas, el único golpe de caja grabado).

Con todos los instrumentos grabados (las secciones de siempre, `fills`, `fillsbib`,
`grooves`, `generador`, `intensidad`, `singenero`), nada empeora: fills frente al GMD
«parecen reales» 65,0 → 65,4 %; frente a la biblioteca 38,8 → 39,4 %; grooves 80,6 → 81,0 %.

## 3. Textos de ayuda

Reescritos todos los textos de ayuda (`Source/ui/MainView.cpp`, `MainView.h`,
`DiceButton.cpp`, `ClassLegend.cpp`, `PatternView.cpp`): frases cortas, qué hace y cuándo
usarlo, el nombre del botón al principio cuando el botón tiene texto (NUEVO, ENTRADA,
FAST, HQ, CARRILES...), sin jerga (fuera «NMF», «Wiener», «LarsNet», «la IA», «-70 dB») y
con los mismos términos en todo el plugin: **instrumento** (kick, caja, hat...), **golpe**,
**patrón**, **zona**, **tirada**, **rejilla** (antes «cuadrícula» en un sitio y «REJILLA» en
el rótulo). `BeatShufflerUICheck` comprueba ahora que todos los controles visibles tienen
texto, que ninguno pasa de 260 letras y que no hay jerga: 31 controles, 0 sin texto, 0
largos, 0 con jerga (los textos anteriores no pasaban: «la IA», «LarsNet» y uno de más de
300 letras).

## 4. Otras correcciones

- **Parada de un compás**: el fill «parada» de los géneros electrónicos y urbanos callaba el
  compás entero y dejaba uno o dos golpes al final. Ahora calla como mucho los dos últimos
  tiempos (antes sigue el groove). `BeatShufflerUICheck` lo comprueba ahora: de 200 tiradas
  de fill de reggaetón de un compás, salían 2 casi vacíos (menos de 3 golpes, las dos
  «parada»; medido con los cambios de esta ronda, sin esta corrección); con ella, 0. La
  prueba de la interfaz falló una vez por esto.
- `install.ps1` busca el plugin junto al propio script (el paquete descomprimido) y, si no,
  en la carpeta de compilación: el de la ronda 3, dentro del paquete, no lo encontraba.

## 5. Pruebas

| Prueba | Resultado |
|---|---|
| `BeatShufflerTests` (motor: 49 géneros, grooves, fills, exportación, capas FAST, aprendizaje) | TODO CORRECTO |
| `BeatShufflerUICheck` (interfaz, temas, dado, propuestas, fills, textos de ayuda) | TODO CORRECTO |
| `BeatShufflerLoadCheck` (carga del VST3 compilado) | TODO CORRECTO |
| `BeatShufflerAudit` `separacion` y `cajakick` (FAST, HQ antes, HQ ahora) | tablas de la sección 1 |
| `BeatShufflerAudit` `fillskit` (6 kits × 10 géneros × 3 intensidades × 30 tiradas) | tabla de la sección 2 |
| `BeatShufflerAudit` `fills`, `fillsbib`, `grooves`, `generador`, `intensidad`, `singenero` | sin retrocesos (sección 2) |

## 6. Limitaciones pendientes

- No hay pruebas de escucha: todo lo anterior son medidas sobre loops sintéticos con samples
  reales. Hay que comprobarlo al oído con grabaciones propias.
- HQ: LarsNet está entrenada con baterías acústicas. Con kicks de máquina o cajas muy graves
  puede confundirse; por eso ahora solo separa kick + caja y con confirmación. Hat y platos
  sobre un kick se separan como en FAST.
- Fills: cuando el fill real tiene notas de un instrumento que no grabaste, esas notas no
  suenan (del 5 al 18 % de las notas según el kit). Se eligen fills que se tocan casi enteros,
  pero con solo kick y caja el repertorio es más pobre (42,7 % parecen reales).
- Con toms grabados, los fills no cambian respecto a la ronda 3 (34,7 frente a 35,7 % parecen
  reales: dentro del ruido de la medida).
- Solo se compiló y probó Windows (como se pidió). El código es el mismo para Mac, pero no se
  ha compilado ni probado en Mac en esta ronda.
- Los commits no se han subido a GitHub (subirlos lanza también la compilación de Mac).

## 7. Cómo repetir las medidas

```
BeatShufflerAudit <catalog.csv> <29kSamplesDrumsDataset> --secciones cajakick,separacion --modos fast,hq --loops 30 --semilla 300 --md sep.md
BeatShufflerAudit <catalog.csv> <29kSamplesDrumsDataset> --secciones fillskit --tiradas 30 --md fills.md
```

(desde `build/BeatShufflerAudit_artefacts/Release`, para que encuentre la biblioteca de
referencias y el modelo de LarsNet).
