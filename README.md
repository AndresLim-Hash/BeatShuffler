# BeatShuffler

Plugin VST3 y CLAP (y AU en Mac), y programa suelto, que graba un loop de batería desde tu DAW, lo recorta golpe a golpe, identifica cada sonido y lo reorganiza en patrones nuevos.

## Estado: fase 7 (IA ampliada y compilación de Mac)

| Hecho | Pendiente |
|---|---|
| Grabación sincronizada de 2, 4, 8 o 16 compases, empezando en el compás | Reentrenar la red HQ con las librerías nuevas |
| **Soltar un clip de audio** en la ventana, desde el explorador o desde el DAW (WAV, AIFF, FLAC, MP3, OGG) | Probar el arrastre desde Ableton |
| **IA local** (sin conexión): 23 familias, 21 variantes, acústico/electrónico y descarte de golpes falsos, entrenada con ~63.000 samples | |
| **Separación de capas** (kick + hat a la vez → dos golpes): modos **FAST** y **HQ** (dos redes en C++: HT-RoFormer y HTDemucs) | |
| **Stems continuos**: cada instrumento en su pista a lo largo de todo el loop, que suman la grabación | |
| **Aprende de tus correcciones** y puede corregir todos los golpes iguales de una vez | |
| Reproducción sincronizada, con corte por instrumento y fundidos cruzados que no tocan el ataque (el recorte empieza 2 ms antes de donde sube el golpe) | |
| Editor con vista de **Onda** y de **Carriles**, rejilla, swing, deshacer, **mute y solo** por carril y **zoom** | |
| **Dado** 3D con **49 géneros** (o *Sin género*), que respetan sus patrones en variación, frase y fill | |
| **Arrastrar al DAW**: audio, MIDI, MIDI original y stems; botón **Exportar todo** | |
| **Ableton Live, con MASTER LINK** (Max for Live, va en el instalador): *Clip de Live* carga el clip de audio seleccionado, *Fill de sección* toca un fill antes de cada localizador, *Patrón por escena* da a cada escena el suyo, *MIDI a Live* crea el del patrón y *A Live*, en la barra de propuestas, uno por cada propuesta. Lo que se exporta lleva delante la canción y la sección. `Source/link/MasterLink` y `tools/instalador/master_link` son copias de la carpeta `MasterLink`: los cambios se hacen allí | Probarlo dentro de Live |
| **Programa suelto**, para usarlo sin DAW: transporte propio (tocar, parar, tempo), clips soltados y grabación por la tarjeta de sonido | Probarlo en Mac |
| **Interfaz de la familia Blackpanda** (la de Reanima y apeSCape): modo noche y modo día, ventana escalable, medidores, tour, guía rápida, guía de cada sección y dos manuales en PDF | |
| Todo se guarda con el proyecto (audio y capas en FLAC) | |

## Reconocimiento con IA (local, sin internet)

Cada golpe pasa por una red neuronal (110 rasgos → 192 → 96 → 46 salidas) compilada dentro del plugin. Ve el espectro, **cómo evoluciona en los primeros 150 ms** (así distingue una caja con bordón de un kick) y **cuánta energía nueva aparece en el inicio** (así reconoce los golpes falsos del detector). Después se decide por grupos de golpes iguales y su posición rítmica.

**Qué reconoce:** 23 familias (kick, caja, palmas, aro, tom, hat cerrado y abierto, ride, crash, cencerro, conga, bongo, shaker, pandereta, claves/bloque, timbal, agogó, triángulo, chasquido, güiro, tambores del mundo, efectos percusivos y otras percusiones), 21 variantes (808/sub, escobillas, piccolo, hat de pedal, campana del ride, china, splash, gong, cabasa, silbato, cuica, vibraslap, campanas, tabla, djembe, surdo, taiko, zap/láser, ruido, click, scratch), si el sonido es **acústico o electrónico**, y si un trozo **no es un golpe**. Pasa el ratón por un golpe para verlo, junto al sample de la colección que más se le parece.

**Con qué se entrenó** (detalle completo en [docs/DATASHEET.md](docs/DATASHEET.md); muestra a muestra en [docs/catalogo.csv](docs/catalogo.csv)):
- 48.868 samples de 470 cajas de ritmos y sintetizadores, catalogados con `tools/catalog_samples.py`. Etiquetas por nombre, carpeta y `names.txt`; los bucles, frases, notas y voces se descartan. 2.193 samples sin nombre útil los etiquetó la propia red (confianza ≥ 95 %) y se usaron porque mejoraron la validación.
- 14.700 golpes de batería acústica real (*29kSamplesDrumsDataset*, Zenodo, CC BY 4.0) y golpes sintéticos.
- 123.560 golpes falsos del detector, para aprender a descartarlos.
- Todo, suelto y dentro de loops que pasan por el mismo detector que el plugin. La prueba se hace con **máquinas que la red nunca vio**.

**Biblioteca de referencias:** la «huella» de 33.436 samples etiquetados va dentro del plugin (`Contents/Resources/references.bsref`, 3,6 MB). Los 5 samples más parecidos votan con un 20 % de peso (medido: mejora la validación).

**Resultados de extremo a extremo** (`BeatShufflerValidate`: 200 loops con máquinas no vistas, analizador completo del plugin):

| | Versión con reglas | Ahora |
|---|---|---|
| Familia correcta | 65,1 % | **88,8 %** |
| Papel rítmico correcto | 71,8 % | **91,3 %** |
| Golpes reales encontrados | 89,8 % | 90,0 % |
| Trozos falsos | 16,5 % | **9,6 %** |
| Batería acústica real, golpes sueltos / en loops | 44 % / 46 % | **98 % / 92 %** |
| Variante correcta / origen acústico-electrónico | – | **93 % / 95 %** |

**Auditoría** (`BeatShufflerAudit`): escenarios concretos (kick + hat a la vez, notas fantasma, reverb, golpes densos, percusión latina, stems), recorte y fundidos, y variedad del dado, comparados con la versión anterior en [docs/AUDITORIA.md](docs/AUDITORIA.md).

Para reentrenar: `python -I tools/catalog_samples.py <colección> catalog.csv` y `BeatShufflerTrain --zenodo <carpeta> --catalog catalog.csv --out Source/dsp/ClassifierModel.inc --refs models/references.bsref --docs docs --root <colección>`.
### Aprende de tus correcciones

Clic derecho en un golpe → elige el tipo. Con **Todos los iguales (N golpes)** cambias de una vez todos los golpes del mismo sonido. Cada corrección se guarda en `%APPDATA%\BeatShuffler\learned.bin` (nada sale del ordenador): la próxima vez que grabes ese mismo sonido saldrá ya bien. Engranaje → *Olvidar lo aprendido* para empezar de cero.

## Separar capas (golpes que suenan a la vez)

| Modo | Qué hace |
|---|---|
| **NO** | Cada golpe tal cual |
| **FAST** | Aprende el sonido de cada instrumento de sus golpes limpios en tu propia grabación y separa los golpes con capas (NMF con plantillas + máscaras de Wiener). Rápido |
| **HQ** | Separa toda la grabación con **dos redes** implementadas en C++ dentro del plugin, en kick, caja, toms, hi-hat, platos y percusión, y saca los stems de esas pistas. Un HT-RoFormer afinado para batería hace la separación, y nuestra HTDemucs ayuda con el hi-hat, donde es mejor en cajas de ritmos. Si falta el archivo grande (`roformer_drums.bsnn`) separa solo HTDemucs, sin pista de percusión. Es el modo de mejor calidad y funciona a cualquier frecuencia de muestreo (el plugin convierte a 44,1 kHz para la red y vuelve, sin que los stems dejen de sumar la grabación). Corre en segundo plano con la mitad de los hilos del procesador, para dejar los demás al DAW; se puede cancelar y tarda más de lo que dura la grabación. Si no encuentra el modelo usa **FAST** |
| **STEM** | La grabación es **un solo instrumento** (una pista de caja, de toms, de hats...): no se separan capas y todos los golpes quedan en la misma familia (la de la mayoría). Evita, por ejemplo, que un tom grave salga como kick |

**Cambiar de modo sin esperar:** lo generado con cada modo se queda en memoria, con tus ediciones, y volver a ese modo es instantáneo. Se vuelve a generar si cambias la sensibilidad o reabres el proyecto, porque en el proyecto solo se guarda el modo activo. Al cambiar la sensibilidad en HQ la separación de la red tampoco se repite: solo la detección de golpes (32 s de audio: de 22,3 a 2,7 s, con un resultado idéntico). Una grabación o un clip nuevos empiezan de cero. El historial de deshacer se vacía al cambiar de modo, y con audios muy largos se guardan menos modos (1 GB como máximo).

Cada capa aparece como un golpe propio en su carril (puedes moverla o borrarla) y las capas suman exactamente el golpe original. 

El hat que suena **a la vez que el kick** se busca también cuando la red no lo ve: se mide en los agudos (5-16 kHz, a partir de ~10 ms, donde el kick ya casi no suena) contra los hats limpios de la grabación. Así funciona aunque **todos** los kicks lleven un hat encima. Las **notas fantasma** de caja se buscan con un pase más sensible y solo se aceptan si tienen el timbre de la caja grabada; los golpes suaves que la red llamaba tom o timbal y suenan como la caja pasan a ser caja.

**Fills:** van a la rejilla y toman la sensación del groove que suena, y se eligen para que no dejen tiempos vacíos ni se apaguen antes de llegar al 1. Si tu loop no tiene toms, el selector **TOMS** decide con qué se tocan: **Creados** (un tambor afinado con el ataque de tu caja y tu kick) o una batería sampleada (**Estudio**, **Grandes** o **Vintage**, de StemGMD, CC BY 4.0). Esos toms solo suenan en los fills y se guardan con el proyecto.

**Percusión:** los géneros que la llevan (salsa, cumbia, samba, merengue, afro, dembow...) usan sus instrumentos en el groove y en los fills aunque tu loop no los tenga. El selector **PERCUSIÓN** decide de dónde salen: **Acústica** y **Máquina** son samples, **Creada** sale de tus sonidos y **Apagada** la quita. Cada género usa solo los suyos: ver [docs/PERCUSION.md](docs/PERCUSION.md).

**Lo inventado suena tocado:** cada sonido añadido, toms incluidos, tiene 6 golpes distintos y no repite el anterior; los fuertes suenan más brillantes. La fuerza y el vaivén de cada semicorchea salen de cómo se toca de verdad cada instrumento, medido en loops (`Source/gen/PercFeel.inc`, generado con `tools/extract_perc.py`), y cuánto se nota depende del género: mucho en lo tocado, poco en lo programado. El tono y la sala se igualan a tu grabación, para que parezca grabado junto.

**Fills reales:** *Groove MIDI Dataset*, J. Gillick, A. Roberts, J. Engel, D. Eck y D. Bamman, «Learning to Groove with Inverse Sequence Transformations» (ICML 2019), Google LLC, licencia **CC BY 4.0** (https://magenta.tensorflow.org/datasets/groove). Los 517 fills de entrenamiento van dentro del plugin como datos (`Source/gen/FillMotifs.inc`, generado con `tools/FillCorpus.cpp`).

**Grooves y fills de la biblioteca MIDI de EZdrummer** (ronda 3): 1.632 grooves y 2.438 fills tocados, elegidos de los 175.603 MIDI de la carpeta de EZdrummer del usuario (Toontrack, Groove Monkee, Platinum Samples, Ugritone...), van dentro del plugin como datos (`Source/gen/LibraryGrooves.inc` y `LibraryFills.inc`, generados con `tools/midilib/`). Son contenido comercial con licencia del usuario: **solo uso privado; no distribuir el plugin compilado ni el repositorio**. Ver `docs/BIBLIOTECA_MIDI_RONDA3.md`.

**Calidad de los stems** (`BeatShufflerStemEval`; SDR en dB frente a la pista real, más es mejor):

| | Kick | Caja | Hat | Tom |
|---|---|---|---|---|
| IDMT-SMT-Drums, 60 grabaciones, FAST | 15,2 | 2,9 | 3,0 | – |
| IDMT-SMT-Drums, 60 grabaciones, HQ | **21,2** | **8,5** | **8,7** | – |
| StemGMD, 80 grabaciones no vistas, FAST | 22,1 | 20,8 | 3,3 | 7,5 |
| StemGMD, 80 grabaciones no vistas, HQ | **27,2** | **23,7** | **5,2** | **15,7** |

Límite conocido: con kicks sueltos de máquina la red mete algunos enteros en la pista del hat o de los platos; se ataca con datos de entrenamiento, no con reglas.

**Golpes a la vez (kick + caja + hat):** la red se reentrenó con mezclas que fuerzan esas coincidencias, y después del análisis `CoincidenceRepair` (`repairCoincidences`) corrige lo que queda:

- En **máquinas**, el mismo sample suena limpio en otro punto de la grabación: se resta exacto de la pista donde cayó y se pone en la suya, y los stems siguen sumando la grabación.
- En **batería tocada** no hay dos golpes iguales, así que la pista no se toca: el golpe aparece en su carril aunque la pista lo tenga flojo, con el nivel que tenía.
- **Reconstrucción** (`rebuildCoincidences`): si ese golpe flojo se mueve de su sitio, suena con un golpe limpio de la misma grabación, elegido por el nivel más cercano a su acento y, a igualdad, por el mismo punto del compás. En su sitio suena siempre lo grabado.

`BeatShufflerCoincideEval` lo mide por combinación (`--reparar 0|1`, `--reconstruir 0|1`). Hat encontrado en su carril bajo la caja, sin y con reparación: StemGMD 46 → 80 %, IDMT 36 → 48 %, máquinas 36 → 74 %, batería tocada 19 → 66 %.

La percusión no tiene pista en la red y toma la que más suena en su ataque, pero nunca una que tenga su propio golpe en ese momento. Si ninguna pista libre suena de verdad (20 dB por debajo de la más fuerte), ese golpe se quita: no era un sonido aparte, solo lo que ya tocaban los demás.

**Colas limpias:** ni la red ni las máscaras separan del todo un ataque, y en la cola de un kick o una caja quedaba un chasquido del instrumento siguiente. `TailCleaner` lo quita de esa pista y lo pasa a la del instrumento que atacó, así que los stems siguen sumando la grabación. `BeatShufflerTailCheck --loops` lo mide en loops reales.

Límite conocido: en batería tocada alrededor del 63 % del hat que coincide con caja sigue en la pista de la caja y no se puede quitar de ahí (SDR del hat bajo la caja: 1-2 dB). Si todas las cajas del loop llevan hat encima no hay golpe limpio con el que reconstruir.

**Segundo oído** (`HitListener`, opción `secondEar`, en FAST y HQ): la red ADTOF escucha la mezcla entera y dice cada 10 ms si empieza un kick, una caja, un hat, un tom o un plato, varios a la vez. No separa nada: su voto se une al del análisis.

- **Añade** golpes que el análisis no tiene, sobre todo cajas que caen sobre un kick. Un instrumento que no aparece en ningún otro sitio de la grabación necesita una prueba tres veces más fuerte.
- **Quita** golpes que no oye: lo que se cuela de un instrumento en la pista de otro. Un hat solo se quita si suena otro golpe a la vez, porque hay hats que esa red no oye nunca.
- **Cambia** un hat por un plato si lo oye claro como plato. Si el plato se repite a una negra o menos, es un ride.
- **En loops electrónicos** pesa menos, porque se entrenó con canciones: no añade kicks si ya hay 3, no cambia hats por platos y no quita un hat que el ritmo pide.

Sigue la perilla de sensibilidad. Sin `adtof_drums.bsnn` junto al plugin, el análisis queda como antes. `BeatShufflerHitListenerCheck` comprueba que la versión en C++ da lo mismo que la original, y `--oido 0|1` en `BeatShufflerCoincideEval` y `BeatShufflerGmdEval` mide lo que aporta (resultados en [docs/SEGUNDO_OIDO.md](docs/SEGUNDO_OIDO.md)).

Red HQ: arquitectura Hybrid Transformer Demucs (S. Rouard, F. Massa, A. Défossez, ICASSP 2023; código original MIT) con inferencia propia en C++. Pesos entrenados para este proyecto: **solo uso personal y de investigación, no se distribuyen** (`models/HTDEMUCS_DRUMS_LICENSE.txt`). La segunda red es un HT-RoFormer afinado a partir de unos pesos públicos cuyo autor no permite el uso comercial, con las mismas condiciones (`models/ROFORMER_DRUMS_LICENSE.txt`).

Red del segundo oído: ADTOF, Frame_RNN (M. Zehren, M. Alunno y P. Bientinesi, *Signals* 2023), con inferencia propia en C++. Pesos originales con licencia **CC BY-NC-SA 4.0: solo uso no comercial** (`models/ADTOF_LICENSE.txt`).

## Interfaz

| Qué | Cómo |
|---|---|
| Modo día y tamaño (75-150 %) | **Modo día** en el botón **?** y en la rueda dentada; vale para todas las ventanas abiertas. El tamaño, en la rueda dentada o estirando la ventana: todo crece en proporción y la letra pequeña nunca baja de 9,5 píxeles |
| Tour, guías y manuales | Botón **?**: tour de bienvenida, *Guía rápida: tu primer patrón*, la guía de cada sección (también en el **?** de su título) y los dos PDF. El tour se abre solo en cada instancia nueva hasta que se marca que no |
| En qué está | La palabra de la cabecera: LISTO, ARMADO, GRABANDO, ANALIZANDO, *N* GOLPES, HECHO o AVISO, con su explicación |
| Qué hace cada control | Pasa el ratón por encima: lo explica la barra de abajo y un tooltip |
| Zoom en el patrón | **Ctrl + rueda**; rueda para desplazarse; **Ctrl+0** para verlo entero |
| Mute / solo / candado de un carril | Botones **M**, **S** y candado en la etiqueta de la fila (vista Carriles). Clic en el nombre: selecciona la fila |
| Solo como en Ableton | Clic en **S**: solo ese carril (sustituye a los demás). **Ctrl** (Windows) o **Cmd** (Mac) + clic: añade o quita ese carril del solo sin tocar los otros. Otro clic en el único carril en solo lo quita. Al quitar el último solo vuelve la escucha normal, con los mutes como estaban. Un carril en mute no suena aunque esté en solo |
| Medidores | ENTRADA = lo que llega de la pista, SALIDA = lo que sale. Amarillo desde −6 dB, rojo al llegar a 0. Clic para ponerlos a cero |
| SENSIBILIDAD | Lo suave que puede ser un golpe para contarlo. Mueve a la vez el detector (también la banda aguda, para los hats suaves), el descarte de golpes dudosos de la IA y el nivel mínimo de una nota fantasma (de −30 a −70 dB). En el centro, como antes; al cambiarla se vuelve a analizar |
| INTENSIDAD | Cuánto se aparta la tirada. Con género: abre poco a poco el abanico de grooves del género (0 % = el más parecido a lo grabado) y añade variantes de frase, adornos y fills. Sin género: el riesgo de la fusión. En FILL: lo complejo del fill (sencillo o denso para su estilo). En CAOS: cuántos golpes |

**Estilo.** Los colores, la letra (Segoe UI) y los controles son los de Reanima (`Reanima/Source/Look.h`) y están en `Source/ui/BeatShufflerLookAndFeel.*`: dos paletas con los mismos papeles, noche y día. Cada sección tiene su color. Los textos de ayuda siguen el reparto de la familia: el tooltip dice qué hace un control, el tour dónde está cada cosa, la guía rápida lleva al primer resultado y la guía de sección cuenta para qué sirve (`Source/ui/EditorHelp.cpp`).

**Manuales.** `docs/manual`: HTML con las imágenes del propio plugin. Para rehacerlos: `BeatShufflerUICheck docs/manual/capturas manual` y `python docs/manual/construir.py`. Los PDF se copian dentro del plugin al compilar.

## Cómo genera el dado

**Sin género** (por defecto) es libertad con coherencia: lee los apoyos de lo grabado (dónde cae el backbeat, si hay kick en el 1) y no los toca; mezcla líneas de grooves de **distintos géneros que comparten esos apoyos** (el pulso de uno, las síncopas de kick de otro, la percusión de un tercero) y, con más intensidad, se arriesga con desplazamientos, agrupaciones 3+3+2, medio o doble tiempo y huecos, en forma de frase A A A B. Los fills son reales, del estilo que encaja con el tempo y la densidad. **Caos**, en cambio, no sigue reglas.

Con un **género**, sus patrones mandan (`Source/gen/GrooveLibrary.cpp`, escritos como semicorcheas por instrumento, de 1, 2 o 4 compases):
- Cada línea es **fija** (suena exactamente igual en cada compás: el kick a negras del house, el dembow, la clave), **núcleo** (siempre está; admite notas fantasma) o **libre** (adornos que pueden cambiar por los de otro groove del mismo género).
- **Frase**: en bloques de 4 compases, el último (y con intensidad alta, el segundo) puede llevar una variante compatible del mismo género; nunca se mezclan clave 2-3 y 3-2 ni grooves de distinto backbeat.
- **Fill**: los fills son del género y lo que el género no deja de tocar sigue sonando debajo (el kick del house y del reggaeton, la clave y la güira de la salsa, el llamador de la cumbia...). Tras el fill puede entrar un crash si el género lo usa. En los géneros de batería tocada (rock, pop, funk, hip hop, jazz, reggae, latinos...), el fill sale casi siempre de **fills reales de bateristas** (*Groove MIDI Dataset*), elegidos por el tempo, la densidad que pide la intensidad y la sensación binaria o ternaria; a veces con el final de otro fill o con un tiempo en otros tambores, para no repetirse. **El fill solo usa los instrumentos que grabaste**: una nota sin su instrumento no suena (los toms no pasan a la caja ni a las congas, el crash no pasa al hat abierto); solo cambia dentro de su familia (hat abierto → hat cerrado, crash → ride). Se eligen los fills reales que se pueden tocar casi enteros con lo grabado, sin golpes duplicados y con el mismo sample que el groove. En los demás, el dado **construye el fill con la función que usa cada género** (subida de caja o palmas, bajada de toms, parada, redoble de hats, llamada de percusión, lineal, tresillo, carrera de kicks): ver [docs/GENEROS.md](docs/GENEROS.md), con las fuentes de cada género.
- **Grooves tocados** (ronda 3): además de los escritos, cada género con datos tiene hasta 150 grooves reales de la biblioteca MIDI de EZdrummer, los más típicos de su género, con su tempo y su **sensación** (swing real, semicorcheas retrasadas, caja detrás del pulso). El swing se adapta al tempo de la grabación (más largo despacio, casi recto deprisa). Las líneas fijas del género suenan siempre exactas. Si el groove lleva el pulso en el ride, el hat grabado se calla.
- **Intensidad**: cuánta variación hay *dentro* del género. 0 % = su groove más parecido a lo grabado (y a su tempo), tal cual; el abanico se abre por parecido, poco a poco.
- **Géneros pendientes de investigación** (al final del menú, desactivados): Afro House, Gqom, Phonk, Afrobeats, Neo Mambo y Bachata. Son aproximados y no tienen grooves ni fills reales; un proyecto que ya los usa sigue funcionando. Ver `docs/GENEROS_ESPECIFICACION.md`.
- **Caos** no sigue reglas.
- **Cambia el ritmo, no el sample**: cada línea usa el sample que más suena en el patrón. Si una variación deja el ritmo casi igual, se añaden adornos que el género admite (redobles de hat, hat abierto al final de frase, notas fantasma, anacrusa de kick) sin tocar las líneas fijas.
- **Sin repeticiones**: cada tirada se aleja de lo que sonaba y de las 6 anteriores (se prueban hasta 10 semillas); las 4 propuestas también son distintas entre sí.

La prueba automática comprueba **14.112 compases y 2.619 fills** de los 49 géneros: las líneas fijas exactas, el núcleo presente y la base sonando durante los fills.

### Géneros

| | Con patrones de fuente sólida | Aproximados (fuentes parciales) |
|---|---|---|
| Electrónica | House, Deep House, Techno, Trance, Hardstyle, Disco / Nu-Disco, Electro, Miami Bass, UK Garage / 2-Step, Dubstep, Drum & Bass, Jungle (Amen completo), Breakbeat / Big Beat, Footwork / Juke, Jersey Club, Synthwave / 80s, Amapiano | Afro House, Gqom |
| Hip hop y urbano | Hip Hop / Boom Bap, Trap, UK Drill, Reggaeton, Dembow dominicano, Funk brasileño, Reggae / Dub | Phonk, Dancehall, Afrobeats, Soca |
| Latino | Salsa / Son (clave 2-3 y 3-2, cáscara, tumbao, martillo), Cha-cha-chá, Bolero, Merengue, Cumbia, Bossa Nova | Bachata, Samba, Neo Mambo |
| Rock, pop, funk y otros | Pop, Rock, Indie, Punk, Metal, Funk / Soul, Afrobeat (Tony Allen), Jazz (swing), Blues shuffle, Afro tradicional (Gahu, Shiko, Bouton, Soukous) | |

Fuentes principales: *Pocket Operations* (más de 200 patrones clásicos), Wikipedia (merengue, funk carioca, bolero, dembow, UK drill), Roland (amapiano), DancehallMag, la transcripción del primer patrón de Tony Allen (Joe Ospalla) y métodos de percusión afrocubana. No encontré información suficiente para **Kizomba**, así que no está.

Salsa, son y bossa nova se escriben como en *Pocket Operations*: un compás de 16 = dos compases de corcheas (la clave entera cabe en un compás).

Siempre usa tus sonidos grabados; si un género pide un instrumento que no grabaste, usa el más parecido (por ejemplo, congas → toms), pero nunca encima del sonido de una línea fija.

## Arrastrar al DAW

Abajo, en **ARRASTRA AL DAW**, arrastra una ficha directamente a Ableton:

| Ficha | Qué crea |
|---|---|
| **AUDIO** | El patrón en WAV 24 bits, duración exacta del loop. Las colas que pasan del final suenan al principio, así enlaza sin cortes al repetirse |
| **MIDI** | El patrón editado: una nota por golpe con el mapeo de Drum Rack / General MIDI (C1 kick, D1 caja, F#1 hat cerrado...), canal 10, con el tempo del proyecto |
| **MIDI ORIGINAL** | Los golpes tal y como se grabaron |
| **STEMS** | Un WAV por sonido (kick, caja, hats...), del mismo largo. Sumados dan exactamente la mezcla. En Ableton, mantén **Ctrl** al soltar para que vayan a pistas separadas |

Los archivos se guardan en `Documentos\BeatShuffler\Exports` (botón **CARPETA**). Con *Archivo → Recopilar todo y guardar*, Ableton los copia dentro del proyecto. **EXPORTAR TODO...** guarda los cuatro en la carpeta que elijas.

## Precisión del reconocimiento

Con datos reales, ver la tabla de *Reconocimiento con IA* más arriba. `BeatShufflerBench` mide además el análisis completo con 48 loops sintéticos de pop/rock, house, latino y hip hop: con la red, el acierto dentro de loops sube del 87,8 % al **95,0 %**, la detección del 96,6 % al **98,5 %**, los golpes falsos bajan de 23 a **14**, kick, caja y palmas llegan al **100 %**, el hat cerrado al **97 %** y el abierto al **95 %** (de los detectados). Desde la ronda 2 los sonidos sintéticos del banco acaban con un fundido de 5 ms: sin él, su corte en seco es un clic que el detector de agudos ve como golpe (ver `docs/AUDITORIA_RONDA2.md`). Tabla de la versión anterior (solo reglas), como referencia:

| | Aislados | Dentro de loops |
|---|---|---|
| Kick / Caja / Palmas | 98 / 95 / 100 % | 98 / 96 / 100 % |
| Hat cerrado / abierto | 100 / 100 % | 97 / 100 % (de los detectados) |
| Tom / Conga / Bongo | 95 / 98 / 100 % | 96 / 98 / 96 % |
| Ride / Crash / Cowbell / Rimshot | 100 / 100 / 90 / 88 % | 100 / 100 / 91 / 75 % |
| Total | 96,7 % | 87,8 % (95,9 % por papel rítmico) |

El shaker dentro de un loop suele salir como hat cerrado (mismo papel rítmico para el dado). Con el clic derecho se corrige cualquier golpe.

## El dado

| Control | Qué hace |
|---|---|
| Clic en el dado | Patrón nuevo al momento (Ctrl+Z para volver) |
| Mayús + clic, o mantener pulsado | 4 propuestas: escucha A, B, C, D; **OK** para quedarte con una, **X** para descartar; con MASTER LINK, **A Live** crea un clip con cada una |
| **VARIACIÓN** | Cambia el patrón siguiendo el estilo, manteniendo sus apoyos (kick, backbeat) |
| **FILL** | Remate al final de la zona (o del loop): 1 tiempo, 2 tiempos o 1 compás |
| **CAOS** | Reorganiza sin reglas, con fusas y tresillos a intensidad alta |
| **GÉNERO** | *Sin género* (varía lo grabado) o uno de los 49 géneros, agrupados por familias |
| **INTENSIDAD** | Sin género: el riesgo de la fusión (0 % casi igual; 100 %, cambia mucho pero mantiene los apoyos). Con género: cuánta variación dentro del género |
| Candado | Clic en la etiqueta de la fila (Carriles) o en la leyenda de abajo: el dado no toca ese sonido |
| **EVOLUCIONAR** | Mientras suena, cambia el patrón cada N compases, justo al empezar el compás. Al pararlo te quedas con lo que suena (Ctrl+Z vuelve a antes) |
| **Fill de sección** | Solo con MASTER LINK. Los fills de todos los localizadores se preparan de antemano y el reproductor los cambia en su muestra: también al exportar la canción. No toca el patrón; los localizadores se guardan con el proyecto |
| **Patrón por escena** | Solo con MASTER LINK. Al lanzar una escena, su patrón se deja en cola y entra en su compás (`/ml/next`); con un dispositivo anterior al 28-12-2026, en cuanto suena. Se edita siempre el de la escena que suena. `Source/model/ScenePatterns.h` |

El dado solo actúa dentro de la **zona de trabajo** si hay una marcada. Puede mover, añadir (redobles, notas fantasma, rolls de hats, flams) y quitar golpes, pero siempre usando los sonidos que grabaste.

## Edición

| Acción | Cómo |
|---|---|
| Escuchar un golpe | Clic |
| Mover | Arrastrar (se ajusta a la rejilla). Encima de otro golpe: se **intercambian** |
| Cambiar el sonido | En **Carriles**, arrastrar el golpe a otra fila |
| Duplicar | **Alt** + arrastrar |
| Volumen | **Mayús** + arrastrar arriba/abajo (10 px = 1 dB) |
| Seleccionar varios | Recuadro en un hueco, o **Ctrl** + clic |
| Borrar | Doble clic, **Supr** o la papelera |
| Cambiar el tipo | Clic derecho |
| Zona de trabajo | Arrastrar en la regla (o **Mayús** + arrastrar en un hueco). Doble clic en la regla: todo. **Esc**: quitar |
| Deshacer / rehacer | **Ctrl+Z** / **Ctrl+Y** o los botones |

Cambiar la **Sensibilidad** vuelve a analizar y devuelve el patrón al original.

## Instalar en Windows

Cierra Ableton y abre `dist\Instalar BeatShuffler <versión>.exe`. Pide permiso de administrador e instala, todo elegible:

| Qué | Dónde |
|---|---|
| VST3 | `C:\Program Files\Common Files\VST3\Blackpanda\BeatShuffler.vst3` |
| CLAP | `C:\Program Files\Common Files\CLAP\Blackpanda\BeatShuffler.clap` y su carpeta `BeatShuffler.resources` |
| Programa suelto | `C:\Program Files\Blackpanda\BeatShuffler\BeatShuffler.exe`, en el menú Inicio |
| Manuales y desinstalador | `C:\Program Files\Blackpanda\BeatShuffler` |

La versión que hubiera se guarda en `%LOCALAPPDATA%\Blackpanda\BeatShuffler\copia_anterior`. Después, en Ableton: *Preferencias → Plug-ins → Rescan*. Ableton no usa CLAP: ese formato es para Bitwig, REAPER o FL Studio.

Para hacer el instalador: compila `BeatShuffler_VST3`, `BeatShuffler_CLAP` y `BeatShuffler_Standalone` y ejecuta `empaquetar.ps1` (necesita Inno Setup 7). La versión sale de `CMakeLists.txt`. Se puede probar sin tocar el sistema: `"Instalar BeatShuffler.exe" /CURRENTUSER /PRUEBA=C:\carpeta /DIR=C:\carpeta\app /VERYSILENT`. Mientras se desarrolla, `install.ps1` copia solo el VST3.

El programa suelto es el mismo plugin con un transporte propio (`dsp/StandaloneTransport`) y una barra encima (`ui/StandaloneBar`): 4/4, de 40 a 240 BPM, y toma el tempo del clip o de la sesión que se abre. Las redes y los sonidos van una sola vez en el instalador y se copian con cada formato (unos 450 MB cada uno).

## Instalar en Mac

Abre el `.dmg` y haz doble clic en *Instalar BeatShuffler.pkg*: VST3, Audio Unit, CLAP y programa suelto, binario universal (Intel y Apple Silicon, macOS 11 o posterior). No está firmado por Apple: la primera vez, clic derecho sobre el `.pkg` → *Abrir*.

El `.dmg` lo hace GitHub en cada subida a `main` (`.github/workflows/build.yml`, que llama a `build_mac.sh`): compila, pasa las pruebas y `auval`, lo instala como un usuario, comprueba lo instalado y lo publica en la pestaña *Releases* del repositorio, que es privado. En un Mac propio basta con `./build_mac.sh`.

Los kits de percusión (`models/perc_*.flac`) son sonidos del usuario. Están en el repositorio, que es privado, con su permiso: si algún día se hace público, hay que sacarlos antes, también del historial.

## Cargar un clip sin grabar

Arrastra un archivo de audio a cualquier punto de la ventana (WAV, AIFF, FLAC, MP3 u OGG, de hasta 10 minutos) y se analiza como una grabación: sustituye lo que hubiera, se guarda con el proyecto y se convierte a la frecuencia del proyecto. Con varios archivos se carga el primero que sirva. Un archivo con más de dos canales usa los dos primeros.

Del DAW llega el archivo entero: los recortes, el warp y los efectos del clip no se aplican. Para cargar justo lo que suena, consolida o exporta el clip antes.

El tempo se busca en este orden, y la barra de estado dice de dónde sale:

| Origen | Cuándo | Aviso |
|---|---|---|
| Nombre con «92 BPM» | Siempre | *del nombre* |
| Metadatos ACID del WAV | Si la duración encaja en compases enteros | *del archivo* |
| Nombre que acaba en un número de 60 a 200 (`Loop_115`) | Si la duración encaja | *del nombre* |
| Tempo del proyecto | Si la duración encaja | *del proyecto* |
| Ritmo del propio audio | Si no hay nada de lo anterior | *estimado* |

Si el tempo estimado está mal, pon el proyecto al tempo correcto y vuelve a soltar el clip, o escribe el tempo en el nombre del archivo.

Medido solo con el ritmo del audio, sin nombre y sin que encaje con el proyecto (`BeatShufflerDropCheck --bucles`):

| Audio | Tempo correcto | Correcto, doble, mitad o 3/2 |
|---|---|---|
| 8 loops comerciales, proyecto a 100 BPM | 100 % | 100 % |
| Los mismos, proyecto a 140 BPM | 62,5 % | 100 % |
| 150 fragmentos de 4 compases tocados (GMD) | 78,7 % | 93,3 % |
| 150 fragmentos de 8 compases tocados (GMD) | 75,3 % | 94,7 % |
| 100 interpretaciones largas (GMD) | 73,0 % | 88,0 % |

## Uso en Ableton

1. Pon **BeatShuffler** como efecto en la pista de batería (o en el grupo de batería).
2. Elige cuántos compases grabar y pulsa el botón rojo: queda **armado**.
3. Dale a Play. La grabación empieza en el siguiente compás y termina sola.
4. El plugin recorta y clasifica los golpes. Con **NUEVO** oirás el patrón del plugin en sincronía. Con **ENTRADA**, la pista original.
5. **Clic** en un golpe para escucharlo; **clic derecho** para cambiar su tipo.
6. **Sensibilidad**: súbela si faltan golpes suaves, bájala si corta de más.

**Resampling:** si usas una pista con entrada *Resampling*, pon su salida en *Sends Only* (o silencia lo demás) para que el patrón del plugin no vuelva a entrar en la grabación.

## Volumen de salida

La perilla **SALIDA** ajusta lo que sale del plugin y lo que exportas, de silencio a +6 dB. Se puede automatizar en el DAW y se guarda con el proyecto. Fuera de 0 dB los stems exportados dejan de sumar la grabación. El MIDI no cambia.

## Calidad del plugin

Pasa el validador de Steinberg y pluginval en su nivel más estricto. No añade latencia ni cambia fase, polaridad o imagen estéreo: ver [docs/AUDITORIA_CODIGO.md](docs/AUDITORIA_CODIGO.md). Los siguientes pasos están en [docs/HOJA_DE_RUTA.md](docs/HOJA_DE_RUTA.md).

## Estructura

```
Source/
  PluginProcessor.*      une grabación, análisis y reproducción
  PluginEditor.*         ventana del plugin
  dsp/SyncRecorder       graba N compases exactos (sin reservar memoria en el hilo de audio)
  dsp/OnsetDetector      detecta el inicio de cada golpe (flujo espectral + afinado temporal)
  dsp/HitClassifier      rasgos acústicos + reglas -> tipo de sonido
  dsp/PatternPlayer      reproduce el patrón al tempo del DAW
  model/SessionState     datos de la sesión y guardado en el proyecto
  dsp/HitListener        el segundo oído: la red ADTOF en C++
  AnalysisThread, dsp/Cancellation   el hilo del análisis: nunca muere a la fuerza y se puede dejar a medias
  ui/                    aspecto, ventana, forma de onda, guías y tour (EditorHelp, Guide)
tools/instalador/        el instalador de Windows (Inno Setup) y sus gráficos
docs/manual/             los dos manuales: textos, capturas y el programa que hace los PDF
tests/
  EngineTest.cpp         prueba del motor con un loop sintético (grabar, detectar, clasificar, reproducir, guardar)
  UICheck.cpp            sesión simulada con el plugin real; guarda capturas PNG de la interfaz (y las del manual). Por partes: vista, soltar, memoria, toms, cerrar
  CancelCheck.cpp        un análisis se puede dejar a medias en décimas de segundo, y poder hacerlo no cambia el resultado
  instalador.ps1         instala, actualiza y desinstala en una carpeta aparte, sin tocar el sistema
  FakeLive.h             un MASTER LINK simulado, para probar los botones de Live sin Live
  ClapCheck.cpp          graba, analiza y suena con el .clap compilado, como un DAW
  PluginLoadCheck.cpp    carga el .vst3 compilado como lo haría un DAW
  AudioCheck.cpp         latencia, fase, polaridad y estéreo del plugin real; con --rendimiento, CPU y memoria
  GoldenCheck.cpp        huella exacta de golpes, capas, patrones y audio: una limpieza no puede cambiarla
```

Herramientas: JUCE 9.0.7 (en `external/JUCE`, no se sube), clap-juce-extensions (en `external/`), CMake, Visual Studio Build Tools 2026.
