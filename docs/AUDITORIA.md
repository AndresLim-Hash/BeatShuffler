# Auditoría y mejora integral (25-10-2026)

Todas las cifras de este documento salen de herramientas que se ejecutaron. No hay
pruebas de escucha: las medidas son numéricas, sobre audio sintético hecho con
samples reales.

- **`BeatShufflerAudit`** (`tests/Audit.cpp`, nueva). Crea loops con samples de
  máquinas que la red **no vio al entrenar** (2.815 sonidos) y golpes acústicos
  (Zenodo). Conoce dónde está cada golpe y qué instrumentos suenan. Pasa los loops
  por el analizador completo del plugin con sus opciones por defecto (separación
  FAST) y renderiza con el reproductor real. Usa 10 escenarios de 40 loops (20 en
  los stems).
- **Antes** = versión `2dc1f77` (último commit antes de la auditoría), compilada
  con la misma herramienta. Las cifras se pueden reproducir:

  ```
  BeatShufflerAudit <catalog.csv> <29kSamplesDrumsDataset> --md salida.md
  ```

- Además: `BeatShufflerTests` (motor), `BeatShufflerUICheck` (interfaz),
  `BeatShufflerLoadCheck` (carga del VST3), `BeatShufflerValidate` (200 loops de
  extremo a extremo) y `BeatShufflerBench`.

## 1. Fallos encontrados y su causa

| Problema | Causa en el código |
|---|---|
| Ataques suavizados o cortados al reordenar | `OnsetDetector`: el recorte empezaba 1 ms antes del punto del 15 % de la subida, y el fundido de entrada del reproductor duraba también 1 ms. En los golpes de subida suave o que salen de una cola, el fundido caía **sobre el transitorio**: en el 50–78 % de los golpes según el escenario. |
| Hueco antes de cada golpe | `PatternPlayer`: el fundido de salida (hasta 6 ms) iba **dentro** del final del recorte y el de entrada del siguiente empezaba después. El patrón original no sumaba la grabación (19,6 dB de fidelidad). |
| Hat tomado por kick cuando suenan a la vez | 1) La red rara vez da ≥ 0,5 al hat que suena debajo de un kick. 2) La separación FAST necesita una plantilla limpia de cada sonido: si **todos** los kicks llevan hat encima (lo normal con hats a corcheas), no hay kick limpio y la separación se descartaba entera. 3) La plantilla del kick se hacía con los kicks más fuertes, que suelen llevar hat, así que ya «explicaba» el hat. |
| Notas fantasma perdidas o convertidas en otro instrumento | El detector no ve muchas fantasmas, y las que ve se clasifican aparte (salían como tom, timbal…). |
| Hats cerrados que salen como abiertos | `decideNeural` daba prioridad al instrumento de más «peso rítmico» entre los que superan 0,5. Esa regla es para sonidos distintos (kick sobre hat), pero se aplicaba también dentro de una familia: con cerrado y abierto casi empatados, ganaba siempre el abierto. |
| Capas inventadas (un tom debajo de kick + caja + hat) | Se añadía como capa cualquier tipo con probabilidad ≥ 0,5, aunque no sonara solo en ninguna parte de la grabación. |
| El dado «solo cambia el sample» | `Context::voice` elegía al azar el sample principal de cada línea en cada tirada. Con intensidad baja, el género devolvía su groove canónico (el mismo ritmo) con otro sample. |
| Tiradas repetidas y dado «atascado» | No había historial ni distancia mínima. Al tirar sobre el propio resultado, el ritmo no cambiaba en el 7,7 % de las tiradas (14,8 % a intensidad 20 %). |
| Pocos fills distintos | Cada género tenía de 3 a 8 fills escritos. En 24 tiradas salían de media 5 fills distintos. |
| Solo | `toggleSolo` hacía un XOR del bit, sin modificadores. Además, el solo anulaba el mute: un carril en mute sonaba si estaba en solo. |

## 2. Archivos modificados y por qué

| Archivo | Cambio |
|---|---|
| `Source/model/SessionState.h/.cpp` | `Slice::attack`: muestras del inicio del recorte al ataque. Se guarda con el proyecto; los proyectos antiguos se leen con `attack = 0` y suenan como antes. `crossfadeSamples()`. |
| `Source/dsp/DrumAnalyzer.h/.cpp` | **3b. Margen antes del ataque**: busca muestra a muestra dónde empieza de verdad el golpe (hasta el valle con la cola anterior) y empieza el recorte 2 ms antes. **Capas**: presencia de agudos sobre graves, separación aunque el kick no tenga plantilla, plantillas con los golpes más puros, pista rítmica de los hats. **2b. Notas fantasma**. **Evidencia**: sin capas de sonidos que no suenan solos (salvo probabilidad ≥ 0,8), dentro de una familia gana el más probable, hat abierto solo si suena largo. **2a. Modo STEM**. La red analiza los golpes en el mismo punto que antes, así que no hubo que reentrenarla. |
| `Source/dsp/LayerSeparator.h/.cpp` | `presence()` (NMF con divergencia KL), `highPresence()` (agudos 5–16 kHz a partir de ~10 ms), `templateCount()`, alineación de plantillas con el ataque y capa grave «residual» sin plantilla. |
| `Source/dsp/PatternPlayer.h/.cpp` | Fundido cruzado: entrada en el margen antes del ataque y salida en el margen del recorte siguiente, con curvas complementarias que suman 1. Al arrancar a mitad de un golpe, la entrada acaba en el ataque. Los proyectos antiguos usan los fundidos de antes. |
| `Source/model/Pattern.h/.cpp` | La posición de un golpe es la de su **ataque**: el recorte suena `attack` muestras antes, así lo que cae en la cuadrícula es el golpe y no el margen. `MixState::clickSolo` y el mute manda en `isAudible`. |
| `Source/export/Exporter.cpp` | MIDI en el ataque real (y el desfase de 1 ms solo en proyectos antiguos). |
| `Source/gen/PatternGenerator.h/.cpp` | Sample principal fijo (el más usado), fills por función de cada género, cambio mínimo garantizado sin tocar las líneas fijas, `rhythmDistance`, `minimumChange`, `generateDistinct`. |
| `Source/PluginProcessor.h/.cpp` | Historial de las 6 últimas tiradas (el dado, las propuestas y «Evolucionar» no se repiten); las 4 propuestas se evitan entre sí. `toggleSolo (clase, Ctrl/Cmd)`. |
| `Source/ui/PatternView.cpp` | El botón S pasa el Ctrl/Cmd del clic. |
| `Source/ui/MainView.h/.cpp` | Botón **STEM** en «Separar capas». |
| `tests/Audit.cpp`, `CMakeLists.txt` | Herramienta de auditoría `BeatShufflerAudit`. |
| `tests/EngineTest.cpp`, `tests/UICheck.cpp` | Pruebas del solo (8 casos), del recorte (reconstrucción > 60 dB) y del MIDI en el ataque. |
| `docs/GENEROS.md` | Fills y variaciones por género, con fuentes y enlaces. |

## 3. Antes y después

### Recorte y fundidos

Se renderiza el patrón original con el reproductor y se compara con la entrada,
golpe a golpe (escenario «mezcla», 40 loops, 909 golpes).

| | Antes | Después |
|---|---|---|
| Fidelidad del patrón original (SNR) | 19,6 dB | **44,2 dB** |
| Golpes que pierden > 1 dB en sus primeros 3 ms | 28,3 % | **0,2 %** |
| Pérdida en los primeros 3 ms, peor 5 % | −15,5 dB | **−0,0 dB** |
| Golpes cuyo ataque real cae dentro del fundido de entrada (lo que se oiría al reordenar), según escenario | 47–83 % | **2–15 %** |
| Prueba del motor: reconstrucción del loop de prueba | — | **63,4 dB** |

Lo que cae en la cuadrícula es el punto donde el golpe llega al 15 % de su subida.
Se compara con el primer instante en que el sample supera el 3 % de su pico; la
mediana, según el escenario:
- en las mezclas, de 0,1 a 1,4 ms después (antes, de 0,9 ms antes a 0,4 ms después);
- en los stems, de 0,0 a 2,4 ms después.

Antes, lo que caía en la cuadrícula era el inicio del recorte, 1 ms antes de ese
punto. En el 5 % de los golpes (sobre todo hats y shakers con un roce antes del
golpe principal), el golpe principal llega 7–10 ms después de ese roce. El roce
ahora queda dentro del recorte.

### Detección (loops con máquinas no vistas)

| Escenario | F1 antes | F1 después | Golpes encontrados antes → después |
|---|---|---|---|
| Mezcla (3–9 sonidos) | 59,8 | **65,1** | 85,4 → 85,0 % |
| Kick + hat a la vez | 61,3 | **67,9** | 89,4 → 89,1 % |
| Notas fantasma | 63,7 | **70,9** | 77,5 → 80,4 % |
| Colas de reverb | 58,1 | **62,3** | 82,2 → 82,0 % |
| Denso (150–175 BPM, rolls) | 57,9 | **65,2** | 68,8 → 69,0 % |
| Percusión latina real | 69,1 | 69,8 | 98,5 → 98,7 % |
| Stem de hat | 66,7 | 68,3 | 58,1 → 58,8 % |
| Stem de caja | 84,3 | 84,2 | 86,5 → 87,8 % |
| Stem de kick (modo STEM) | 90,6 | 89,1 | 100 → 100 % |
| Stem de tom (modo STEM) | 69,4 | **74,1** | 100 → 100 % |

| Medida concreta | Antes | Después |
|---|---|---|
| Hat reconocido cuando suena con el kick | 29,1 % | **66,4 %** |
| Kicks solos a los que se inventa un hat | 6,8 % | 7,1 % |
| Notas fantasma encontradas | 33,9 % | **44,2 %** |
| … y reconocidas como caja | 24,0 % | **33,9 %** |
| Hat cerrado: precisión / recall | 79,5 / 48,1 % | **82,6 / 59,7 %** |
| Tom: precisión / recall | 66,5 / 51,0 % | **69,5 / 54,3 %** |
| Instrumentos inventados (ausentes del loop), total de los 10 escenarios | 294 | 284 |
| … en la mezcla | 22 | **16** |

F1 es la media armónica de precisión y recall por instrumento, contando todos los
instrumentos que suenan en cada golpe (un kick + hat cuenta dos). Por eso es más
exigente que la «familia correcta» de `BeatShufflerValidate`, que mira el sonido
principal.

`BeatShufflerValidate` (200 loops de extremo a extremo, opciones por defecto del analizador, sin capas): sin retrocesos, con golpes encontrados 89,5 → **90,0 %**, trozos falsos 9,8 → **9,6 %**, familia correcta 88,7 → **88,8 %** y papel rítmico 91,2 → **91,3 %**.

`BeatShufflerBench` (48 loops sintéticos): acierto dentro de loops 93,8 → **94,3 %** y aislados 96,7 % (igual). La detección pasa de 97,8 a 97,6 % y los golpes falsos de 12 a 14 (el pase de notas fantasma acepta alguno de más). Hat cerrado y abierto entre los principales: de 100 y 99 % a 97 y 97 %. El objetivo del banco (principales ≥ 95 %, total ≥ 85 %, detección ≥ 95 %) se sigue cumpliendo.

### Dado (49 géneros + sin género × intensidades 20/50/80 %, 24 tiradas cada uno, desde un groove grabado de 4 compases)

Se mide el **ritmo**: dónde suena cada papel a resolución de semicorchea y de
tresillo, sin contar el sample ni el volumen. «Después» es como tira el plugin, con
historial de tiradas.

| Intensidad | Ritmos distintos (de 24) | Pares casi iguales (< 5 % de diferencia) | Dado atascado | Fills distintos (de 24) |
|---|---|---|---|---|
| 20 % | 8,1 → **14,4** | 20,8 → **15,3 %** | 14,8 → **0 %** | 4,8 → **17,4** |
| 50 % | 15,7 → **21,3** | 10,0 → **3,3 %** | 6,3 → **0 %** | 5,1 → **19,3** |
| 80 % | 20,2 → **23,4** | 5,0 → **0,8 %** | 2,0 → **0 %** | 5,1 → **20,1** |

- **Respeto del género:** la prueba del motor comprueba, en los 49 géneros, que las
  líneas fijas suenan exactas compás a compás y que lo que el género no deja de
  tocar sigue durante los fills. Pasa en 14.112 compases y 2.619 fills.
- **Tiradas que solo cambian el sample** (mismo ritmo y volúmenes, otro sample):
  0 % antes y después. La sensación de «solo cambia el sample» venía de los
  casi-duplicados y de las tiradas atascadas, que eran ritmos casi iguales sonando
  con otro sample. Ahora el sample es fijo y el ritmo es el que cambia.

### Solo

8 casos en `BeatShufflerTests` y 2 en `BeatShufflerUICheck` (clic real en la
interfaz con Ctrl): clic exclusivo, clic en otro carril, Ctrl/Cmd + clic para añadir
y para quitar uno manteniendo los demás, clic normal con varios en solo, otro clic
en el único en solo, vuelta a la escucha normal con los mutes intactos y carril en
mute que no suena aunque esté en solo. Todos pasan.

## 4. Pendientes y riesgos

- **Instrumentos inventados**: apenas bajan (294 → 284). Los que quedan son sobre
  todo hats abiertos (70) donde el sample de «hat cerrado» del catálogo suena
  400 ms y la red duda; toms (42) en golpes compuestos y stems de tom; y crashes,
  güiros y panderetas en colas de reverb. Hace falta entrenar la red con más mezclas
  (golpes compuestos y colas) y con etiquetas revisadas; las reglas no lo arreglan
  sin riesgo.
- **Notas fantasma**: el 56 % de las fantasmas a −20/−28 dB sigue sin detectarse.
  Bajar más el umbral del detector añade golpes falsos.
- **Modo STEM**: elige la familia por mayoría. Si la red se equivoca en la mayoría de
  los golpes de un stem, se equivoca el loop entero. Mejora los stems de tom
  (F1 69,4 → 74,1), pero empeora un poco los de kick (90,6 → 89,1). Es una opción
  que elige el usuario; por defecto sigue FAST.
- **Colas**: un recorte acaba donde empieza el siguiente golpe más 1 ms de fundido.
  La cola que suena debajo del golpe siguiente se queda en ese golpe; para tener
  colas limpias haría falta separar la grabación entera (HQ) y tomar cada cola de su
  pista. No se ha hecho.
- **Pesos de los fills** por género: son decisiones de diseño basadas en las
  fuentes, no medidas de canciones reales.
- **Datos sintéticos**: la auditoría usa loops hechos con samples reales, no
  grabaciones de bandas reales. Los resultados con grabaciones reales pueden ser
  distintos.

## 5. Material que serviría

Solo lo que tendría un efecto medible:

1. **5–10 loops tuyos donde falle algo concreto** (un hat tomado por kick, una
   fantasma perdida, un instrumento inventado), en WAV y con una línea de qué está
   mal. Se añaden a la auditoría como casos reales.
2. **Stems reales de batería** (caja, toms, overheads) de una o dos canciones. Con
   ellos se mide el modo STEM y las colas con audio real en lugar de sintético.
3. Para los géneros marcados como «aprox.» en `docs/GENEROS.md` (afro house, gqom,
   phonk, dancehall, afrobeats, soca, bachata, samba, neo mambo), **2–3 canciones de
   referencia por género** que consideres típicas, para ajustar sus fills.

## 6. Próximos pasos

1. Reentrenar la red con golpes compuestos y colas generados como en la auditoría
   (el mayor margen para reducir instrumentos inventados).
2. Colas limpias en HQ: tomar la cola de cada golpe de su pista LarsNet.
3. Afinar los pesos de los fills con escucha de los ejemplos del punto 5.
