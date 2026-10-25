# Ronda 3: la biblioteca MIDI de EZdrummer en el dado (25-10-2026)

Todo lo que sigue se midió con las herramientas del repositorio. **No hay pruebas de escucha.**
Distingo lo medido, lo que dicen las fuentes y lo que es hipótesis o trabajo pendiente.

> **Licencia.** Los grooves y fills que lleva ahora el plugin salen de bibliotecas MIDI
> comerciales con licencia a tu nombre (Toontrack, Groove Monkee, Platinum Samples,
> Ugritone...). Por tu decisión, van dentro del plugin y del repositorio privado. **Solo para
> uso privado: no distribuir** el plugin compilado ni el repositorio. Los archivos de datos
> (`Source/gen/LibraryGrooves.inc`, `Source/gen/LibraryFills.inc`) lo dicen en su cabecera.
> Los MIDI originales no se copian ni se modifican: siguen en tu carpeta de EZdrummer.

## 1. La arquitectura que encontré

- **Géneros**: 49 (`StyleId` en `Source/gen/Styles.h`). Cada uno tiene en `Styles.cpp`:
  - su carácter: líneas fijas (identidad), de núcleo y libres;
  - las líneas que siguen sonando en los fills;
  - la probabilidad de fantasmas, rolls y flams;
  - el tempo y las fuentes.
- **Base de datos musical**:
  - `GrooveLibrary.cpp`: grooves escritos a mano en semicorcheas (de 2 a 14 por género; jazz y blues, solo 2) y sus fills escritos;
  - `FillMotifs.inc`: 517 fills reales del *Groove MIDI Dataset* (ronda 2).
- **El dado** (`PatternGenerator.cpp`), con género:
  - ordena los grooves del género por parecido con lo grabado y la intensidad abre el abanico;
  - en cada compás coloca las líneas fijas y de núcleo del groove principal y las libres de un groove compatible (misma familia y backbeat);
  - luego añade variantes de frase, adornos y fills (reales del GMD o por función).
- **Hueco que tenía**:
  - los golpes generados caían **exactos en la rejilla**: ni swing real ni microtiming, solo volumen;
  - los grooves eran **prototipos** (pocos por género).
- **MIDI, audio e instrumentos**: el dado no toca notas MIDI, sino los recortes de la grabación del usuario. Cada línea del groove (`K S H O R Y T P B W Z V I C A`) se resuelve al sonido grabado más adecuado (`chainFor`). Un MIDI aporta **dónde y con qué fuerza** suena cada papel, no el sonido.

## 2. Los MIDI procesados

| | |
|---|---|
| Archivos MIDI | 175.603 en 265 bibliotecas (225 MB), de `C:\ProgramData\Toontrack\EZdrummer\MIDI` |
| Leídos | 175.603 con el importador en Python (el lector de JUCE falló en 2 que el otro sí leyó) |
| Vacíos | 15 |
| Duplicados | 28.383 con el mismo contenido una vez pasado a las líneas del plugin (7.912 copias idénticas al byte); únicos: 147.220 |
| Con metadatos de Toontrack (`midiDB`) | 88.825 únicos. Cada MIDI trae género, tipo (Beat, Fill, Ending), toque (Straight, Swing, Half Time...), tempo, intensidad, compás y cabecera |
| Solo con lo que dicen las carpetas | 58.380 únicos (Groove Monkee, Platinum, Ugritone, SSD...) |
| Mapa de notas | 214 archivos `kitpieces` (nota → pieza) dan el mapa propio de 107.169 archivos. Los demás usan el mapa estándar de Toontrack (del de Superior Drummer 3), marcado como «mapa supuesto» |
| Notas con línea del plugin | 99,0 %. Sin línea: cajón, timbales de orquesta, castañuelas, efectos |
| Compases | 4/4 el 83 %; también 6/8, 3/4, 12/8, 7/8, 5/4... |
| Tempo | Del `midiDB`, del archivo o del nombre de la carpeta; sin tempo, 882 únicos |

**Herramientas** (reproducibles e idempotentes; leen la biblioteca en solo lectura, con las
`midiDB` abiertas como inmutables):

```
BeatShufflerMidiScan <carpeta MIDI> indice.tsv notas.tsv                  # inventario rápido (58 s)
python -I tools/midilib/importar.py <carpeta MIDI> corpus.jsonl.gz       # patrones con metadatos
python -I tools/midilib/estadisticas.py corpus.jsonl.gz docs/MIDI_BIBLIOTECA.md
python -I tools/midilib/exportar.py corpus.jsonl.gz <repo> <carpeta de evaluacion>
```

**Clasificación por género** (`tools/midilib/generos.py`):
- En este orden:
  1. el subestilo que nombran la cabecera, las carpetas o el archivo, como palabra entera («Bossa», «Songo», «One-Drop»...);
  2. el género de Toontrack;
  3. el nombre de la biblioteca, si no mezcla géneros.
- Cada asignación lleva confianza y motivo.
- Lo dudoso se queda sin género, con su motivo: «no está en el plugin: country, ska, R&B, fusión, progresivo, gospel» o «género Latin sin subestilo».
- Falsos positivos corregidos tras revisarlos:
  - «Stone House» (una canción de funk);
  - «Traps Second Line» (los *traps* son la batería en el jazz);
  - «jungle» dentro de un pack de jazz;
  - «breakbeat» dentro de un pack de country.
- Una palabra electrónica en un pack o género no electrónico, o un subestilo dentro de un pack de un género que el plugin no tiene, pasa a confianza baja.

**Criterios para entrar en el plugin** (`exportar.py`, resumen en `docs/MIDI_EXPORTACION.md`):
- **Patrones**:
  - únicos, confianza alta o media;
  - 4/4, o 12/8 pasado a 4/4 de tresillos;
  - al menos el 90 % de sus notas con línea.
- **Grooves**:
  - función «beat»;
  - de 1, 2 o 4 compases; los de 8 o más, en bloques de 4;
  - batería completa: kick, backbeat y pulso. En jazz no se exige kick; en los latinos vale la percusión sola.
- **Partición** por carpeta (canción o sección): 85 % para el plugin, 15 % para las pruebas. Las variaciones de una canción no quedan en los dos lados.
- **Tipicidad**: parte de los 10 grooves más parecidos, de otras canciones, que son de su mismo estilo.
  - Se eligen los más típicos de cada género, con un mínimo de 0,1 y como mucho 6 por carpeta, hasta 150 por género.
  - Un género con menos de 8 grooves típicos no recibe ninguno.
- **Fills**: su último compás; como mucho 150 por género.
- **Salsa y bossa nova** se pasan a la escala del plugin (dos compases reales de semicorcheas en uno de corcheas). Su sensación se mide en el original.
- **En el plugin** (`GrooveLibrary.cpp`), un groove de la biblioteca solo entra en un género si:
  - tiene todas sus líneas fijas;
  - incluye los golpes que comparten todos los grooves escritos del género en esas líneas, cuando son al menos 3 (el kick a negras del house).

**Lo que entró** (inventario completo en `docs/GENEROS_ESPECIFICACION.md`):
- **150 grooves** en blues, disco (90), funk, hip hop, indie, metal, pop, punk, reggae (145) y rock.
- **Menos grooves**:
  - jazz 35, bossa 58, dnb 22, synthwave 19;
  - samba, techno y dubstep 13; jungle 12; dancehall 11; soca 1.
- **Ninguno**:
  - salsa: sus grooves de batería no llevan la clave, que la toca la percusión;
  - house, trance, UK garage, breakbeat, trap, reggaeton, cumbia, merengue y bolero: ningún groove típico o menos de 8.
- **Fills**: 150 en la mayoría de géneros con datos. Por primera vez hay fills reales en:
  - techno 88, breakbeat 47, dnb 47, jungle 42, trance 39, house 38, UK garage 34;
  - soca 112, cha-cha-chá 52, reggaeton 12.

## 3. Cambios en la base de datos y en la lógica del dado

| Dónde | Cambio |
|---|---|
| `GrooveLibrary.h/.cpp` | `GrooveTemplate` gana `bpm` y `GrooveFeel` (swing de corcheas, swing de semicorcheas y desfase medio por línea). Por defecto no cambian nada. `LibraryGroove`; `feelOffset` y `feelAtTempo` (el swing se adapta al tempo de la grabación, como en Friberg y Sundström 2002). Carga de los grooves de la biblioteca con el filtro de identidad. |
| `LibraryGrooves.inc`, `LibraryFills.inc` (nuevos, generados) | 1,3 MB y 1,2 MB de fuente. |
| `FillMotifs.cpp/.h` | Fills del GMD y de la biblioteca en una sola tabla (`family` = estilo, `style` = "lib"). |
| `PatternGenerator.cpp` | Cada golpe se coloca con la sensación de su groove, salvo en las líneas fijas, que suenan exactas. La elección del groove pesa el tempo (también a medio y doble tiempo). El abanico de la intensidad se abre por parecido, no por número de grooves. El pulso del groove sustituye al grabado (ride en vez de hat). Cada género usa sus fills de la biblioteca: peso 0,5 si también tiene fills del GMD, 1 si no. Sin toms, los fills latinos tocan los toms con las congas (por categoría). |
| `Styles.h/.cpp`, `ui/MainView.cpp` | `getPendingReason`: 6 géneros pendientes de investigación, al final del menú y desactivados. |
| `tools/MidiScan.cpp`, `tools/midilib/` (nuevos) | Inventario, importación, reglas de género, estadísticas y exportación. |
| `tests/Audit.cpp` | Secciones `grooves` (frente a grooves reales apartados), `fillsbib` (frente a fills reales de la biblioteca), `catalogo` y `graves`. Prueba de dos muestras y variedad. |
| `tests/EngineTest.cpp` | La comprobación de las líneas fijas y de núcleo usa la misma sensación que el generador. |

## 4. Fuentes y especificación por género

Están en `docs/GENEROS_ESPECIFICACION.md`, con datos medidos, fuentes y estado de cada
género. Lo más importante:
- **Swing y tempo**: Friberg y Sundström 2002; Honing y de Haas 2008.
- **Caja retrasada**: Danielsen et al. 2015; Câmara et al. 2020.
- **Semicorcheas adelantadas en la samba**: Gouyon 2007; Naveda et al. 2011.
- **Swing de semicorcheas** (Roger Linn y la MPC).
- **Reggae** escrito a doble tiempo.
- **Clave y cáscara** en dos compases.
- **Bossa nova**: clave con el aro, bombo de surdo.
- **Blues shuffle**: tresillo sin la nota central.
- **Blast beats**: desde 180 BPM en semicorcheas.

Coinciden con lo medido en la biblioteca:
- jazz con swing 2:1 a 130 BPM;
- hip hop con semicorcheas a +25 ms;
- samba con semicorcheas impares a −5 ms;
- reggae con mediana de 140 BPM.

## 5. Géneros conservados y pendientes

- **Activos**: 43.
- **Pendientes de investigación**: 6 (Afro House, Gqom, Phonk, Afrobeats, Neo Mambo, Bachata). Criterio: patrones aproximados, ningún groove de la biblioteca y ningún fill real.
- **Recuperables**:
  - Dancehall, Soca y Samba también eran aproximados, pero ahora tienen datos reales y siguen activos;
  - para los 6 pendientes, la especificación dice qué audio haría falta.
- **Nada se ha borrado**: siguen en el código y los proyectos que los usan funcionan igual.
- **No retiré** House, Trance, Trap o Reggaeton aunque no tengan grooves de la biblioteca: sus patrones salen de fuentes sólidas (*Pocket Operations*, Wikipedia) y cumplen sus pruebas de identidad.

## 6. Pruebas y resultados

**Referencia de evaluación**:
- grooves y fills reales que el plugin no ve, apartados por canción;
- como mucho 200 por estilo y 8 por carpeta (15 en fills), repartidos entre bibliotecas.
- 1.704 grooves de 22 estilos y 1.248 fills.
- Antes = `83bc6d5` (ronda 2), medida con la misma auditoría (`baseline_r3`).

| Grooves (medias de 15 géneros) | Antes | Ahora |
|---|---|---|
| Reconocidos como su estilo (un groove real: 43,8 %) | 31,2 % | 36,9 % |
| Parecen un groove real (vecino más cercano, sin su canción) | 77,5 % | 80,6 % |
| Distancia al groove real más cercano de su estilo | 4,88 | 4,77 |
| **Se distinguen de los reales** (prueba de dos muestras; 50 % = no se distinguen) | 94,1 % | 88,7 % |
| **Variedad** frente a la de los reales (1 = la misma) | 0,59 | 0,73 |

| Género | Reconocido, antes → ahora | Se distingue de los reales | Variedad | Compases con groove de la biblioteca |
|---|---|---|---|---|
| Metal | 41,7 → 83,3 % | 92,4 → 80,6 % | 0,96 → 0,86 | 98 % |
| Funk / Soul | 0,0 → 41,7 % | 88,2 → 78,5 % | 0,56 → 0,75 | 56 % |
| Jazz | 68,8 → 85,4 % | 95,8 → 91,7 % | 0,43 → 0,64 | 40 % |
| Bossa nova | 83,3 → 95,8 % | 100 → 87,0 % | 0,50 → 0,58 | 96 % |
| Pop | 2,1 → 14,6 % | 89,6 → 82,6 % | 0,42 → 0,74 | 60 % |
| Rock | 64,6 → 43,8 % | 89,6 → 77,8 % | 0,53 → 0,80 | 40 % |
| Reggae | 100 → 81,2 % | 95,7 → 85,3 % | 0,33 → 0,65 | 38 % |
| Blues | 25,0 → 27,1 % | 95,1 → 87,5 % | 0,54 → 0,83 | 38 % |
| Hip hop | 12,5 → 6,2 % | 85,4 → 88,2 % | 0,50 → 0,55 | 31 % |
| Salsa | 41,7 → 43,8 % | 100 → 100 % | 0,67 → 0,66 | 0 % |

- **Rock y reggae** bajan en «reconocido» porque sus grooves escritos eran prototipos: el reggae se reconocía el 100 %, más que los reggaes reales (35 %). Pero ahora se distinguen menos de los reales y tienen más variedad.
- **Hip hop** empeora un poco en todo; queda como limitación.

| Fills (medias) | Antes | Ahora |
|---|---|---|
| Frente a fills del GMD: parecen reales | 69,0 % | 65,0 % |
| Frente a fills del GMD: reconocidos | 40,7 % | 37,6 % |
| Frente a fills de la biblioteca: parecen reales | 37,5 % | 38,8 % |
| Frente a fills de la biblioteca: se distinguen (50 % = no) | 93,6 % | 89,9 % |

Los fills de la biblioteca son otro «dialecto» real: con el mismo peso que los del GMD, el
realismo frente al GMD bajaba al 55 % y frente a la biblioteca subía al 46 %. Con medio peso
donde hay GMD, se pierden 4 puntos frente al GMD y se ganan 1–4 frente a la biblioteca.
Los géneros que antes solo tenían fills por función (techno, house, dnb, trance...) tienen
ahora fills reales.

| Intensidad (cambio frente a 0 %, a 0 / 25 / 50 / 75 / 100 %) | Antes | Ahora |
|---|---|---|
| Rock | 0 / 0,07 / 0,20 / 0,48 / 0,45 | 0 / 0,06 / 0,23 / 0,61 / 0,73 |
| Hip hop | 0 / 0,10 / 0,22 / 0,56 / 0,58 | 0 / 0,10 / 0,21 / 0,55 / 0,64 |
| House, salsa | sin cambios | sin cambios |
| Generador: ritmos distintos de 24 / casi duplicados | 21,4 / 8,0 % | 20,9 / 7,2 % |

Otras comprobaciones:
- **Pruebas automáticas**: `BeatShufflerTests` (14.112 compases y unos 2.640 fills de los 49 géneros; líneas fijas exactas, núcleo presente, kick a negras del house), `BeatShufflerUICheck` y `BeatShufflerLoadCheck`: **TODO CORRECTO**.
- **Detección y separación**: sin cambios. Esta ronda no toca `Source/dsp`, así que las medidas de la ronda 2 siguen valiendo.

## 7. Impacto

- **Calidad musical (medida, no escuchada)**:
  - los grooves con género se parecen más a los reales en conjunto (prueba de dos muestras) y tienen más variedad;
  - se mantienen reconocibles como su género;
  - los golpes generados llevan ahora swing y microtiming reales de bateristas;
  - el ride sustituye al hat grabado cuando el groove lo pide.
- **Coste**:
  - el VST3 pasa de 8,18 a 10,08 MB;
  - el mismo lote de tiradas de la auditoría tarda el doble (8 s frente a 4 s), por ordenar unos 150 grooves por género en cada tirada; por tirada son milisegundos (no lo medí tirada a tirada);
  - la carga del VST3 no empeora (580 frente a 684 ms; la diferencia es ruido);
  - la compilación de los datos añade unos segundos.
- **Mantenimiento**:
  - los datos se regeneran con los cuatro comandos del apartado 2;
  - las reglas de género están en un solo archivo (`generos.py`), con sus motivos;
  - la auditoría compara siempre con grooves y fills reales que el plugin no ve.

## 8. Audio que necesito de ti

En WAV, 24 bits, 44,1 o 48 kHz, de 4 a 8 compases, con el tempo (y si puede ser, los stems):

1. **Un loop de salsa tuyo** (batería y percusión, 8 compases), con el tempo al que lo
   cuentas. Sirve para decidir la escala de salsa y bossa (la clave en uno o en dos compases).
2. **Dos o tres loops de hip hop boom bap** con el swing que te gusta. El hip hop es el único
   género que empeora un poco; quiero ver si el swing de la biblioteca (+25 ms) es el tuyo.
3. **Loops de los géneros pendientes** que quieras recuperar (afro house, gqom, phonk,
   afrobeats, bachata): 2–3 temas de cada uno, con las percusiones separadas si es posible.
4. **Tu escucha de unas tiradas** de rock, metal, funk, jazz y reggae con el plugin nuevo:
   si el swing y los grooves suenan a lo que esperas. Es lo que las métricas no miden.

## 9. Limitaciones y siguientes pasos

- **No hay escucha**: todo es medido sobre patrones. Las métricas de realismo comparan
  patrones, no cómo suenan con tus samples.
- **Electrónica**: la biblioteca solo tiene interpretaciones de batería acústica. Para house,
  techno, trap o reggaeton harían falta MIDI de producción electrónica.
- **Salsa**: sin grooves de la biblioteca (no llevan clave). Su comparación con lo real sigue
  lejos (distancia 7,8) porque el plugin la toca como conjunto de percusión y la biblioteca
  como batería.
- **Confianza de las etiquetas**: lo que viene solo de carpetas (58.380 archivos) se
  clasifica por palabras clave; los falsos positivos encontrados se corrigieron, pero puede
  haber más.
- **Mapa supuesto** para 40.036 archivos sin `kitpieces` (el estándar de Toontrack), y tono
  de los toms aproximado en los toms extra (notas 72–82).
- **Los grooves de la biblioteca se cuantizan a semicorcheas** (con `s` para el swing y `r`
  para las fusas). La sensación recupera el swing y los desfases medios, no cada golpe.
- **Siguientes pasos**:
  1. resolver la escala de salsa y bossa con tu audio;
  2. MIDI de producción para los géneros electrónicos;
  3. un modelo de transiciones entre las variaciones de una misma canción (la biblioteca
     agrupa VERSE, CHORUS, FILL...) para frases más largas;
  4. revisar hip hop.

### Correcciones de método (para que las cifras se puedan creer)

- **Fallos míos encontrados y corregidos**:
  - el exportador no sumaba el compás al pasar los golpes a casillas, así que los grooves de 2 y 4 compases se amontonaban en el primero;
  - el primer filtro de identidad era demasiado estricto: rock 7 de 150, jazz 0;
  - la sensación de salsa y bossa se medía después de convertir la escala.
- **Sesgos de la medida corregidos**:
  - la referencia tomaba los 200 primeros grooves de cada estilo en el orden del archivo (pocas bibliotecas);
  - el techo dejaba usar como vecinos las variaciones de la misma canción;
  - las métricas de vecino más cercano premian los prototipos, y por eso se añadió la prueba de dos muestras.
