# Géneros: variaciones y fills del dado

Este documento explica qué hace el dado en cada género y en qué fuentes se apoya.
Los patrones base (grooves) de cada género están en `Source/gen/GrooveLibrary.cpp` y
sus reglas (líneas fijas, de núcleo y libres) en `Source/gen/Styles.cpp`. Este
documento cubre lo que se añadió en la auditoría: **fills construidos por función**
y **variación con cambio garantizado y sin repeticiones**.

Las fuentes se consultaron el 25-10-2026. Casi todas son tutoriales de producción o
lecciones de batería, no estudios académicos. Cuando una fuente solo cubre parte de
lo que el plugin hace, se indica como «aprox.».

## Cómo varía el dado ahora

1. **El ritmo cambia, no el sample.** Antes, cada tirada elegía al azar qué sample
   tocaba cada línea, así que dos tiradas con el mismo ritmo sonaban distintas solo
   por el sonido. Ahora cada línea usa el sample que más suena en el patrón. Solo con
   intensidad ≥ 75 % hay a veces un cambio de sonido buscado (25 % de las tiradas).
2. **Cambio mínimo garantizado.** Si una variación deja el ritmo casi igual al que
   sonaba (el género manda y su groove ya era ese), se añaden adornos que el género
   admite hasta que el ritmo cambie al menos un `3 % + 20 % × intensidad`.
   Están, por orden de preferencia, en los compases 2 y 4 de cada frase:
   - redoble de hat (dos fusas o un tresillo);
   - hat abierto en el último contratiempo;
   - nota fantasma de caja (solo en géneros con fantasmas);
   - anacrusa de kick en la última semicorchea;
   - quitar semicorcheas débiles de hat;
   - desplazar la percusión libre media parte.

   Las líneas **fijas** del género no se tocan nunca. En las de **núcleo** solo se
   añaden golpes. Las **libres** se pueden también quitar o mover.
3. **Sin repeticiones.** Cada tirada prueba hasta 10 semillas y se queda con la
   primera que se aleja lo bastante de lo que sonaba y de las 6 tiradas anteriores.
   Si ninguna lo consigue, se queda con la más distinta. Las 4 propuestas
   (Mayús + clic) también se evitan entre sí, y lo mismo hace «Evolucionar».
4. **La distancia se mide en ritmo:** dónde suena cada papel (kick, backbeat, hats,
   toms, platos, percusión) a resolución de semicorchea y de tresillo. El sample y el
   volumen no cuentan. Es `PatternGenerator::rhythmDistance`.

## Biblioteca MIDI de EZdrummer (ronda 3)

Desde la ronda 3, cada género con datos tiene también grooves y fills tocados de la
biblioteca MIDI de EZdrummer del usuario, con su sensación (swing y desfases reales). Qué hay
de cada género, de dónde sale y qué géneros quedan pendientes de investigación:
`docs/GENEROS_ESPECIFICACION.md`. El informe de la ronda: `docs/BIBLIOTECA_MIDI_RONDA3.md`.

## Fills reales (ronda 2)

Para los géneros de batería tocada, el fill sale ahora de **fills reales** tocados
por bateristas: los 517 fills de entrenamiento del *Groove MIDI Dataset*. Más
información:
- Cómo son esos fills por estilo: `docs/FILLS_DATOS.md`.
- Cómo se eligen y se miden: `docs/AUDITORIA_RONDA2.md`.

**Cómo se elige y se adapta el fill (`motifFill` en `PatternGenerator.cpp`):**
- **Contexto:** se valora el tempo parecido, la densidad que pide la intensidad (relativa al estilo), la sensación ternaria o binaria, si hay toms grabados y el subestilo. Entre los 20 que mejor encajan, se elige al azar según lo bien que encajan.
- **Adaptación:** se usa el final del fill si la zona es más corta. Con poca intensidad, menos notas fantasma. Se orquesta con los sonidos grabados (sin toms, los toms pasan a congas en estilos latinos o a la caja). Conserva el 60 % del desfase humano real.
- **Variaciones** (del 20 % al 60 % de las veces; más en las familias con pocos fills grabados, como reggae con 13): el último tiempo sale de otro fill real que también encaja, si sigue la bajada de los toms, la subdivisión y una densidad parecida; o un tiempo de caja se toca en los toms (o al revés) con el mismo ritmo. En jazz no hay variaciones: empalmados, sus fills se parecían mucho menos a los reales (del 83 % al 69–71 %). Con ellas, los fills distintos en 48 tiradas pasan de 33 a 38 de media (reggae de 23 a 33) y los que parecen reales, del 69,7 % al 69,0 %.

| Géneros | Fills reales de |
|---|---|
| Rock, Indie, Punk, Metal | rock (con punk) |
| Pop, Disco | funk / soul / motown |
| Funk, Afrobeat, Blues | funk, New Orleans, Purdie shuffle (+ jazz en blues) |
| Hip Hop, Breakbeat | hip hop (+ funk en breakbeat) |
| Jazz | jazz |
| Reggae, Dancehall | reggae |
| Salsa, Cha-cha-chá, Bolero | afrocubano (bembé, rumba) |
| Samba, Bossa Nova | samba, baião |
| Sin género | todos, según tempo y densidad |

El 15 % de las tiradas usa los fills por función de abajo, para variar. Los géneros
sin datos de bateristas usan siempre los fills por función: electrónica, urbano
latino, merengue, bachata, cumbia, afro y amapiano.

**Cambio de regla con datos:** en jazz, durante el fill seguía sonando el **ride**.
En los fills reales de jazz los platos son solo el 5 % de los golpes y el hat de pie
el 16 %, así que ahora sigue el **hat**. Los fills de jazz que «parecen reales»
pasaron del 4 % al 83 %.

## Fills por función

En los géneros sin datos reales, y en una parte de las tiradas de los demás, el
fill se construye combinando celdas con una función musical. A veces se usa un fill
escrito de la biblioteca del género. Las líneas que el género no deja de tocar (el
kick del house, la clave, la güira…) siguen sonando debajo, igual que antes.

| Función | Qué hace | Base |
|---|---|---|
| Subida | Caja o palmas de corcheas a semicorcheas, fusas al final, crescendo y acentos sincopados 3+3+2 opcionales | Attack Magazine, MusicRadar |
| Anacrusa | Frase corta en el último tiempo (y algo del anterior) que lleva al 1 | Guías generales de fills (Native Instruments) |
| Toms | De la caja a los toms, de agudo a grave; kick en el 1 y crash al volver | Modern Drummer, Gear4music, Mixdown |
| Parada | Todo calla y un golpe (o kick + caja) cierra antes de volver | Paradinha (samba), *drops* (hip hop) |
| Redoble de hats | Semicorcheas con fusas o tresillos, y a veces un hat abierto al final | Guías de trap y drill |
| Llamada | Frase sincopada de percusión con redoble o carrera al final (abanico, chamada, repique) | Wikipedia (*Timbales*, *Repinique*), glosarios de samba |
| Lineal | Una voz cada vez (caja, tom, kick) como un paradiddle repartido | Wikipedia (*Linear drumming*), Mixdown |
| Tresillo | Fills ternarios (swing, shuffle) | Modern Drummer (*Jazz Drummer's Workshop*), FreeDrumLessons |
| Kicks | Carrera de kicks (metal, hardstyle), patrón de 5 kicks (jersey club) y tresillos (footwork) | Native Instruments, Orphiq, Modern Drummer |

## Por género

En «Funciones», el número es el peso relativo de cada función en ese género.

### Electrónica

| Género | Funciones de fill | Notas | Fuentes |
|---|---|---|---|
| House, Deep House, Techno, Trance, Hardstyle | Subida 3, anacrusa 2, parada 1,5, redoble de hats 1, kicks 0,5 (trance 1, hardstyle 2) | Palmas en el backbeat; el resto del groove sigue sonando durante la subida. La subida va de semicorcheas a fusas con velocidad creciente. | [Attack Magazine: 10 snare rolls for the drop](https://www.attackmagazine.com/technique/tutorials/10-snare-rolls-for-the-drop/), [MusicRadar: how to program the perfect drum roll](https://musicradar.com/how-to/how-to-program-the-perfect-drum-roll-part-1), [MusicRadar: 6 beat programming tricks](https://www.musicradar.com/how-to/6-beat-programming-tricks-that-will-spice-up-your-arrangements) |
| Disco / Nu-Disco, Synthwave | Toms 2, anacrusa 2, subida 1,5, parada 1 | Fills cortos y tensos para no frenar el groove. | [MusicRadar: typical disco drum beat](https://www.musicradar.com/how-to/how-to-program-a-typical-disco-drum-beat) |
| Electro, Miami Bass | Anacrusa 2, parada 2, kicks 1,5, lineal 1, subida 1 | aprox.: no se encontró una fuente específica de fills de electro. | Guías generales ([Native Instruments: drum fills](https://blog.native-instruments.com/drum-fills/)) |
| UK Garage / 2-Step | Anacrusa 2, redoble de hats 2, lineal 1, parada 1, subida 1 | Hats a semicorcheas con swing del 50–60 %; variación en el segundo compás. | [MusicRadar: UK garage beat](https://www.musicradar.com/how-to/uk-garage-tutorial), [Native Instruments: UK garage](https://blog.native-instruments.com/uk-garage-music/) |
| Dubstep | Parada 2, subida 2, redoble de hats 1,5, lineal 1 | aprox. | Guías generales |
| Drum & Bass, Jungle, Breakbeat | Lineal 3 (edits), subida 2, anacrusa 1,5, parada 1, toms 0,3 (breakbeat 1) | Los fills reordenan trozos del break, con kick en el 1 y ráfagas de caja. | [Loopmasters: making a drum & bass track](https://www.loopmasters.com/articles/2417-Making-A-Drum-Bass-Track-Part-1), [MPC Forums (chops de amen)](https://www.mpc-forums.com/viewtopic.php?p=130559) |
| Footwork / Juke, Jersey Club | Kicks 3, redoble de hats 1,5, parada 1, anacrusa 1 | Jersey club: 5 kicks por compás en las semicorcheas 1, 5, 9, 12 y 15; footwork: kicks en tresillo. | [Native Instruments: Jersey club](https://blog.native-instruments.com/jersey-club/), [Orphiq: what is Jersey club](https://orphiq.com/resources/what-is-jersey-club) |
| Amapiano, Afro House, Gqom | Llamada 3 (congas o percusión), anacrusa 1,5, redoble de shaker 1, parada 1, subida 0,5 | Percusión que entra y sale un compás; los aros responden al ritmo principal. | [Roland: creating amapiano tracks](https://articles.roland.com/?p=67237), [RouteNote: amapiano beat](https://create.routenote.com/blog/beatmakers-guide-how-to-make-an-amapiano-beat/) |

### Hip hop y urbano

| Género | Funciones de fill | Notas | Fuentes |
|---|---|---|---|
| Hip Hop / Boom Bap | Parada 2,5, anacrusa 2, lineal 1, toms 0,5 | Pocos fills. Los cambios son huecos de hat, *drops* y un kick extra en el segundo compás. Solo el 50 % de los fills son construidos. | [Native Instruments: what is boom bap](https://blog.native-instruments.com/what-is-boom-bap/), [Beatstorapon: boom bap](https://beatstorapon.com/blog/how-to-make-a-boom-bap-beat/) |
| Trap, UK Drill, Phonk | Redoble de hats 3,5, parada 2, tresillo 1,5, kicks 1, anacrusa 1 | Redobles a fusas o tresillos al final de la frase o hacia el tiempo 3, sin pisar kick ni caja. | [eMastered: trap drum patterns](https://emastered.com/blog/trap-drum-patterns), [Attack Magazine: UK drill](https://www.attackmagazine.com/technique/beat-dissected/uk-drill/), [Unison: hi-hat rolls](https://unison.audio/how-to-create-hi-hat-rolls/) |
| Reggaeton, Dembow, Funk brasileño, Neo Mambo | Anacrusa 2,5, llamada 2 (timbal), parada 1,5, subida 1 (dembow 1,5) | El cambio más claro entre secciones de 8 compases suele ser la caja; percusión latina encima. | [MusicRadar: reggaeton tips](https://www.musicradar.com/tuition/tech/23-reggaeton-tips-33748), [UJAM: dembow groove](https://www.ujam.com/tutorials/how-to-make-a-dembow-groove/) |
| Dancehall, Reggae | Toms 2, anacrusa 2, parada 1, llamada 0,5 | Backbeat de aro (*cross-stick*); en el one drop, kick y aro juntos en el 3. | [Wikipedia: one drop rhythm](https://en.wikipedia.org/wiki/One_drop_rhythm), [MusicRadar: one drop with fills](https://www.musicradar.com/how-to/how-to-program-a-typical-one-drop-reggae-beat-and-add-fills) |
| Afrobeats, Soca | Llamada 2,5 (percusión), anacrusa 1,5, redoble de shaker 1, parada 1 | Shaker continuo a semicorcheas; percusión en pregunta y respuesta. aprox. | [Violet Recording: afrobeats](https://violetrecording.com/how-to-make-afrobeats/) |

### Latino

| Género | Funciones de fill | Notas | Fuentes |
|---|---|---|---|
| Salsa / Son, Cha-cha-cha | Llamada 4 (timbal), anacrusa 1 | El timbalero avisa la vuelta con el abanico (redoble abierto que lleva al groove), en 3-2 o 2-3 según la clave. | [Wikipedia: Timbales](https://en.wikipedia.org/wiki/Timbales), [Cruise Ship Drummer: the abanico](https://cruiseshipdrummer.com/?p=3217), [Wikipedia: Mambo section](https://en.wikipedia.org/wiki/Mambo_section) |
| Bolero, Bachata | Llamada 3 (bongó), anacrusa 1 | En bachata, el bongó remarca el tiempo 4 con un redoble antes de la sección siguiente. | [Ubisoft Rocksmith+: breaking down bachata, percussion](https://www.ubisoft.com/en-gb/game/rocksmith/plus/news-updates/3DgS3IltlNGQk5RL2CvHgZ/breaking-down-bachata-part-2-percussion) |
| Merengue | Llamada 3 (tambora: carreras de semicorcheas), anacrusa 1, parada 1 | La tambora marca el ciclo con semicorcheas en la segunda parte; el jaleo, con figuras repetidas. | [Wikipedia: Tambora (Dominican drum)](https://en.wikipedia.org/wiki/Tambora_(Dominican_drum)), [Wikipedia: Merengue típico](https://en.wikipedia.org/wiki/Merengue_t%C3%ADpico) |
| Cumbia, Afro tradicional | Llamada 3 (congas o tambora), anacrusa 1 | aprox.: no se encontró una fuente de fills de cumbia; se usa la llamada genérica de percusión. | [Musicwill: cumbia lessons (PDF)](https://jamzone.musicwill.org/wp-content/uploads/2021/04/Cumbia-Print-Lessons-2.pdf) |
| Samba | Llamada 3 (chamada del repinique), parada 1,5 (paradinha), anacrusa 1 | El repinique llama y la batería responde; la paradinha corta el groove y vuelve. | [Wikipedia: Repinique](https://en.wikipedia.org/wiki/Repinique), [Virada Drums: glossary of samba terminology](https://viradadrums.com/glossary-of-samba-terminology/) |
| Bossa Nova | Anacrusa 2 (aro), toms 1, llamada 0,5 | Pocos fills, ligeros, con *cross-stick*; un fill al final de cada frase de 8 compases. | [Drumhelper: bossa nova](https://drumhelper.com/?p=14819), [NMEA: drum kit styles (PDF)](https://www.nmeanebraska.org/assets/docs/All-State/Jazz-Band/Jazz-Scales/Set-C/Drum%20Kit%20Styles%20Set%20C.pdf) |

### Rock, pop, funk y otros

| Género | Funciones de fill | Notas | Fuentes |
|---|---|---|---|
| Pop, Rock, Indie | Toms 3, anacrusa 2, subida 1, parada 0,7, lineal 0,5 | El fill típico es un compás de semicorcheas de la caja a los toms; los crashes también sirven de fill. | [Modern Drummer: crashes in your fills](https://www.moderndrummer.com/article/crashes-in-your-fills), [Gear4music: drum fills](https://www.gear4music.com/blog/drum-fills/), [Mixdown: on the other hand](https://mixdownmag.com.au/features/columns/on-the-other-hand/) |
| Punk | Toms 2, subida 2, anacrusa 1,5 | aprox. | Mismas fuentes de rock |
| Metal | Kicks 2,5 (doble bombo), toms 2, subida 1,5, tresillo 1 (seisillos) | Fills de semicorcheas, seisillos y fusas sobre doble bombo, enlazados con el crash del 1. | [Modern Drummer: double bass fills, part 2](https://www.moderndrummer.com/article/july-2013-rock-n-jazz-clinic-double-bass-fills-part-2/), [Drumeo / FreeDrumLessons: heavy metal drumming](https://freedrumlessons.com/drum-lessons/heavy-metal-drumming.php) |
| Funk / Soul, Afrobeat | Lineal 3, anacrusa 2, toms 1, parada 1, llamada 1 (afrobeat) | Fills lineales (una voz cada vez) y notas fantasma muy suaves. | [Wikipedia: Linear drumming](https://en.wikipedia.org/wiki/Linear_drumming), [Mixdown: linear grooves](https://mixdownmag.com.au/features/columns/drum-lesson-linear-grooves/), [Funky Drummer: lesson 11](https://www.funkydrummer.com/school-of-funk/lesson-11) |
| Jazz, Blues shuffle | Tresillo 3, anacrusa 2 (*setups* de kick y caja), toms 1 (blues 1,5) | Los fills de jazz se construyen sobre tresillos; el shuffle toca la 1.ª y 3.ª nota de cada tresillo. | [Modern Drummer: jazz triplet fill concepts](https://www.moderndrummer.com/?p=60817), [FreeDrumLessons: jazz drum fills](https://www.freedrumlessons.com/drum-lessons/jazz-drum-fills.php), [Vic Firth: lesson 23 (PDF)](https://ae.vicfirth.com/wp-content/uploads/FADrumset-lesson23.pdf) |

### Sin género (ronda 2: fusión con coherencia)

Sin género ya no es un adorno del patrón grabado. Así funciona (`freeVariation` en
`PatternGenerator.cpp`):

1. **Apoyos:** se leen de lo grabado (dónde cae el backbeat y si hay kick en el 1) y
   no se tocan.
2. **Donantes:** de los 49 géneros, solo los grooves que comparten esos apoyos. Por
   ejemplo, con caja en 2 y 4: rock, pop, funk, house con palmas en 2 y 4, hip hop…
3. **Mezcla:** se cambian líneas de **géneros distintos**: el pulso (hats, shaker o
   ride) de uno, las síncopas de kick de otro y la percusión de un tercero. Con
   intensidad baja 1 línea, media 2 y alta 3. La fusión entra poco a poco: con 0 %, en
   ningún compás (casi igual que lo grabado); con poca intensidad, primero en el último
   compás de la frase; desde el 35 %, en todos.
4. **Transformaciones con riesgo** (desde el 15 %) en el último compás de la frase (y
   en el segundo con riesgo alto):
   - desplazar la línea una semicorchea;
   - agrupar el pulso en 3+3+2;
   - medio o doble tiempo;
   - otro instrumento para el pulso;
   - un hueco en la segunda mitad.
5. **Coherencia:**
   - sin dos golpes del mismo papel a menos de una fusa (salvo los redobles de hat);
   - como mucho 1,5 veces los golpes que había;
   - forma de frase A A A B (A B A C con mucho riesgo).
6. **Fills:** reales, de cualquier estilo que encaje con el tempo y la densidad.

Caos no cambia: sigue tirando golpes sin reglas.

Fills por función que usa en el 15 % restante: toms 2, anacrusa 2, subida 1,
parada 1, lineal 1, redoble de hats 1.

## Límites conocidos

- Los pesos de cada función son decisiones de diseño basadas en las fuentes; ninguna
  fuente da porcentajes. Se pueden afinar escuchando ejemplos reales de cada género.
- La «llamada» de percusión es la misma estructura para todos los géneros latinos y
  afro (frase sincopada y redoble final). Solo cambian el instrumento y la celda final
  (redoble de bongó en bachata y bolero, carrera de tambora en merengue). No es una
  transcripción de abanicos o chamadas reales.
- Con intensidad baja en géneros casi fijos (bossa nova, cumbia, bachata, son), el
  género deja poco margen. Las variaciones son pequeñas y se repiten más (ver la
  auditoría).
