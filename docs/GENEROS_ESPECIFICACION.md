# Especificación práctica de los géneros (ronda 3)

Qué sabe el plugin de cada género, de dónde sale y cómo lo usa el dado. Cada dato lleva su
origen:

- **M**: medido en la biblioteca MIDI de EZdrummer (`docs/MIDI_BIBLIOTECA.md`; grooves
  únicos en 4/4 con confianza alta o media).
- **F**: fuentes externas (enlaces al final; las de la ronda 1 están en `docs/GENEROS.md`).
- **D**: decisión de diseño del plugin (`Source/gen/Styles.cpp`, `GrooveLibrary.cpp`): una
  hipótesis razonable, no un hecho medido.

Nada de esto se ha comprobado escuchando: son medidas y fuentes.

## 1. Hallazgos que valen para varios géneros

| Hallazgo | Respaldo | Qué hace el plugin |
|---|---|---|
| La proporción de swing **baja al subir el tempo**: unos 2:1 hacia 200 BPM, más larga despacio, casi recta muy deprisa. | F: Friberg y Sundström 2002 (bateristas de jazz, ride), Honing y de Haas 2008. M: jazz, mediana 0,66 (2:1) a una mediana de 130 BPM. | `feelAtTempo`: un groove tocado adapta su swing al tempo de la grabación (0,01 de proporción por BPM, entre 1:1 y 3,5:1). |
| Swing de **semicorcheas** (las pares, retrasadas): rasgo del hip hop y del funk. | F: Roger Linn (MPC: 50 % recto, 66 % tresillo; 50–70 % útil); funk temprano con swing de semicorcheas en casi todos los temas. M: hip hop, 24,7 ms de retraso (≈ 57 % en una MPC a 90 BPM); funk 18,9 ms; breakbeat 30,3 ms; UK garage 21,7 ms. | Cada groove de la biblioteca guarda su `swing16`. |
| Caja **detrás del pulso** («laid-back»): los bateristas la retrasan (unos 17 ms al pedírselo, a 96 BPM). | F: Danielsen et al. 2015; Câmara et al. 2020. M: en la biblioteca el desfase de la caja frente al hat es pequeño (−3 a +6 ms; muchos MIDI comerciales están editados). | Desfase medio por línea de cada groove (`lag`); no se impone un valor por género. |
| **Samba**: semicorcheas 3.ª y 4.ª de cada tiempo adelantadas. | F: Gouyon 2007; Naveda et al. 2011. M: −4,8 ms en las semicorcheas impares. | Coherente con lo medido; viene en el `swing16` (negativo) de cada groove. |
| **Reggae** escrito a doble tiempo: se siente a 60–90 BPM, pero se programa a 130–165. | F: guías de programación de one drop. M: mediana 140 BPM, frente a 60–90 en el plugin. | La elección del groove compara también a medio y doble tiempo (con un poco de castigo). |
| **Clave y cáscara en dos compases** de 4/4 (salsa); clave con el aro en la bossa nova (3-2, invertible). | F: Soundbrenner (cáscara), guías de bossa nova. M: la biblioteca escribe así la salsa (mediana 105 BPM) y la bossa (113). | El plugin escribe salsa y bossa como *Pocket Operations* (la clave en un compás); los grooves de la biblioteca se convierten a esa escala. **Pregunta abierta**: con un loop a 100 BPM, la clave del plugin dura un compás; en la biblioteca, dos (ver 4). |
| Los grooves reales de rock, pop e indie **se parecen mucho entre sí**. | M: tipicidad (parte de los 10 grooves más parecidos que son del mismo estilo) de rock 0,12, pop 0,18, indie 0,29; frente a metal 0,53, reggae 0,58, bossa 0,78. | El plugin elige los grooves más típicos de cada género (rock 0,26, metal 0,90, reggae 0,91), para que no sean intercambiables. |

## 2. Datos medidos por género (biblioteca MIDI)

Swing de corcheas: 0,5 recto, 0,67 tresillo. Golpes por compás de kick / caja / hat cerrado /
hat abierto / ride.

| Género | Grooves | BPM p10 / p50 / p90 | Golpes por compás K / S / H / O / R | Fantasmas de caja | Swing de corcheas (mediana) | Con swing | Swing de semicorcheas |
|---|---|---|---|---|---|---|---|
| Rock | 11.342 | 84 / 120 / 152 | 3,8 / 3,7 / 3,6 / 1,4 / 1,6 | 17 % | 0,51 | 24 % | 1,8 ms |
| Metal | 10.778 | 110 / 140 / 200 | 7,0 / 3,5 / 0,8 / 1,9 / 1,8 | 5 % | 0,51 | 27 % | 0 |
| Pop | 4.901 | 92 / 120 / 130 | 3,9 / 4,0 / 5,1 / 1,7 / 1,8 | 25 % | 0,51 | 36 % | 9,4 ms |
| Funk / Soul | 3.895 | 97 / 110 / 122 | 3,2 / 5,0 / 5,2 / 2,0 / 2,0 | 27 % | 0,50 | 12 % | 18,9 ms |
| Blues | 3.865 | 78 / 115 / 157 | 3,8 / 6,4 / 5,0 / 0,6 / 2,7 | 40 % | 0,60 | 55 % | 5,3 ms |
| Jazz | 3.472 | 85 / 130 / 220 | 3,1 / 5,8 / 2,6 / 0,5 / 3,0 | 35 % | 0,66 | 73 % | 3,4 ms |
| Punk | 1.360 | 137 / 170 / 200 | 4,5 / 3,4 / 1,2 / 1,4 / 0,9 | 7 % | 0,50 | 10 % | 0 |
| Reggae | 1.190 | 89 / 140 / 180 | 3,2 / 4,0 / 6,1 / 0,1 / 0,2 | 26 % | 0,55 | 39 % | 3,4 ms |
| Salsa / Son | 966 | 90 / 105 / 140 | 2,2 / 3,1 / 3,5 / 0,7 / 2,5 | 35 % | 0,56 | 41 % | −2,8 ms |
| Hip hop | 746 | 75 / 90 / 100 | 4,8 / 3,9 / 6,6 / 0,4 / 0,8 | 17 % | 0,52 | 26 % | 24,7 ms |
| Disco | 412 | 85 / 108 / 132 | 4,1 / 4,0 / 6,4 / 1,9 / 2,1 | 23 % | 0,56 | 43 % | 12,7 ms |
| Indie | 278 | 75 / 122 / 140 | 3,1 / 4,0 / 3,5 / 0,6 / 1,2 | 14 % | 0,61 | 55 % | 2,9 ms |
| Techno | 272 | 130 / 140 / 150 | 5,8 / 2,4 / 5,3 / 1,5 / 1,1 | 15 % | 0,58 | 41 % | 0 |
| Samba | 201 | 78 / 120 / 131 | 5,3 / 5,0 / 5,5 / 1,0 / 2,7 | 29 % | 0,55 | 41 % | −4,8 ms |
| Jungle | 178 | 135 / 150 / 170 | 5,1 / 6,0 / 6,4 / 0,3 / 1,7 | 23 % | 0,54 | 29 % | 4,5 ms |
| Breakbeat | 166 | 80 / 110 / 130 | 5,6 / 5,8 / 6,4 / 0,5 / 0,2 | 23 % | 0,52 | 22 % | 30,3 ms |
| Drum & Bass | 165 | 160 / 160 / 160 | 3,6 / 4,8 / 7,5 / 0,3 / 0,7 | 16 % | 0,50 | 6 % | 3,5 ms |
| Cha-cha-chá | 155 | 110 / 130 / 137 | 2,4 / 2,5 / 3,1 / 0,3 / 2,5 | 33 % | 0,50 | 11 % | −2,9 ms |
| Bossa nova | 119 | 100 / 113 / 121 | 4,0 / 3,3 / 4,0 / 0,7 / 4,1 | 21 % | 0,51 | 8 % | −2,5 ms |
| House | 119 | 124 / 140 / 150 | 4,1 / 3,3 / 6,8 / 1,8 / 1,1 | 4 % | 0,53 | 26 % | 1,0 ms |
| Trance | 107 | 140 / 140 / 145 | 3,0 / 5,6 / 5,9 / 3,2 / 0,2 | 2 % | 0,58 | 48 % | 1,4 ms |
| UK Garage | 81 | 135 / 135 / 135 | 3,1 / 3,0 / 6,3 / 1,7 / 0 | 3 % | 0,51 | 2 % | 21,7 ms |
| Soca | 63 | 104 / 130 / 130 | 3,8 / 5,5 / 4,1 / 2,5 / 1,1 | 23 % | 0,51 | 8 % | 20,7 ms |
| Trap | 47 | 70 / 85 / 125 | 4,9 / 4,8 / 12,0 / 0,3 / 0 | 20 % | 0,61 | 76 % | 1,4 ms |
| Merengue | 42 | 110 / 110 / 150 | 3,0 / 5,3 / 5,0 / 0,2 / 1,0 | 39 % | 0,54 | 4 % | −4,9 ms |
| Synthwave | 40 | 85 / 114 / 160 | 3,4 / 2,0 / 6,7 / 0,6 / 0,4 | 2 % | 0,50 | 32 % | 0 |

Con menos de 40 grooves, las cifras son orientativas: cumbia (29), dancehall (28), dubstep
(28), bolero (27), reggaeton (13). Lo de «electrónica» en esta biblioteca son
**interpretaciones de batería acústica** (Groove Monkee Electronic, EZX Electronic...), no
grooves de producción: sus grooves casi no se distinguen del rock y el pop (tipicidad de 0
a 0,2) y por eso el plugin no los usa como grooves (sí sus fills).

## 3. Ficha por género

**Identidad**: las líneas que el género no cambia (fijas) y las que siempre están (núcleo).
**Datos** (inventario de `BeatShufflerAudit --secciones catalogo`):
- grooves escritos + grooves de la biblioteca;
- fills escritos + fills de la biblioteca;
- «GMD»: además, fills reales del *Groove MIDI Dataset*.

### Electrónica

| Género | Tempo (plugin; M) | Sensación e identidad | Datos | Estado |
|---|---|---|---|---|
| House | 118–128 | Kick a negras fijo (F, D); palmas o caja en 2 y 4; hat abierto a contratiempo. | 8+0 grooves; 8+38 fills | activo |
| Deep House | 115–124 | Como house, más espacio y swing suave (D). | 4+0; 7+0 | activo |
| Techno | 125–140; M 130–150 | Kick a negras fijo; sin backbeat obligatorio. M: 41 % de los grooves con algo de swing. | 6+13; 7+88 | activo |
| Trance | 128–140 | Kick a negras; caja en 2 y 4 o redobles de subida. | 4+0; 5+39 | activo |
| Hardstyle | 145–160 | Kick a negras fijo. | 3+0; 4+0 | activo |
| Disco / Nu-Disco | 110–125; M 85–132 | Kick a negras; hat abierto a contratiempo. M: 43 % con swing ligero, semicorcheas +12,7 ms. | 3+90; 6+150 (GMD funk) | activo |
| Electro, Miami Bass | 110–140 | Kick sincopado fijo (808). | 7+0 / 4+0; 6+0 / 5+0 | activo |
| UK Garage / 2-Step | 128–136; M 135 | Kick sincopado (2-step), semicorcheas con swing (F: 50–60 %; M: +21,7 ms). | 6+0; 5+34 | activo |
| Dubstep | 138–142 | Medio tiempo: caja en el 3 (D, F de la ronda 1). | 4+13; 5+0 | activo |
| Drum & Bass, Jungle | 160–178; M 160 / 135–170 | Kick y caja fijos (two-step, Amen). | 8+22 / 5+12; 6+47 / 5+42 | activo |
| Breakbeat / Big Beat | 110–140; M 80–130 | Breaks de funk; semicorcheas con mucho swing (M: +30 ms). | 8+0; 8+47 | activo |
| Footwork, Jersey Club, Synthwave, Amapiano | ver `Styles.cpp` | Patrones de fuentes de producción (ronda 1). | 2–3 grooves escritos; synthwave +19 | activo |
| Afro House, Gqom | 118–130 | Construidos o con fuentes parciales. | 2+0 / 3+0; sin fills reales | **pendiente** |

### Hip hop y urbano

| Género | Tempo | Sensación e identidad | Datos | Estado |
|---|---|---|---|---|
| Hip Hop / Boom Bap | 80–98; M 75–100 | Kick fijo del groove, caja en 2 y 4; semicorcheas con swing (F: MPC; M: +24,7 ms). | 14+150; 7+75 (GMD hiphop) | activo |
| Trap | 130–160; M 70–125 (la biblioteca lo escribe más lento) | Hats a semicorcheas con redobles de tresillo (M: 12 golpes de hat por compás, 76 % con tresillos). | 5+0; 7+0 | activo |
| UK Drill | 138–145 | Caja en el 3 del compás de medio tiempo, hats de tresillo, kick deslizado (ronda 1). | 3+0; 4+0 | activo |
| Reggaeton, Dembow | 88–100 / 115–135 | Dembow fijo (kick a negras + caja 3-3-2). El dembow dominicano añade güira y tambora (D). | 5+0 / 3+0; 5+12 / 4+0 | activo |
| Funk brasileño | 125–150 | Tamborzão fijo (ronda 1). | 4+0; 5+0 | activo |
| Dancehall | 85–105; M 105–130 | Kick fijo, swing de corcheas (M: 73 % con swing, pocos datos). | 3+11; 4+3 | activo (aprox.) |
| Reggae / Dub | 60–90; M 140 a doble tiempo | One drop (kick y caja en el 3, el 1 vacío), rockers, steppers (F). Hats con swing a menudo (F; M: 39 %). | 4+145; 5+150 (GMD reggae) | activo |
| Phonk | 130–160 | Fuentes parciales. | 3+0; 4+0 | **pendiente** |
| Afrobeats | 98–115 | Fuentes parciales; la biblioteca solo tiene el afrobeat de Fela (otro género). | 3+0; 4+0 | **pendiente** |
| Soca | 140–160; M 104–130 | Kick a negras; caja sincopada (pocos datos). | 2+1; 3+112 | activo (aprox.) |

### Latino

| Género | Tempo | Sensación e identidad | Datos | Estado |
|---|---|---|---|---|
| Salsa / Son | 85–105 (escala *Pocket Operations*); M 90–140 en dos compases | Clave fija (3-2 o 2-3, no cambia dentro de un tema, F); tumbao, cáscara, campana, güiro. | 4+0 (los grooves de batería de la biblioteca no llevan la clave); 6+150 (GMD latino) | activo |
| Cha-cha-chá | 110–125; M 110–137 | Campana a negras fija, güiro, conga. | 3+0; 4+52 | activo |
| Bolero | 70–90 | Bongó, maracas; cross-stick en 2 y 4. | 3+0; 4+0 | activo |
| Merengue | 120–160; M 110–150 | Güira a semicorcheas, tambora. M: 39 % de fantasmas en la caja. | 3+0; 4+2 | activo |
| Cumbia | 85–105; M 90–104 | Llamador a contratiempo fijo (ronda 1), guacharaca. | 2+0; 4+0 | activo |
| Bossa Nova | 120–140 (escala PO); M 100–121 en dos compases | Bombo de surdo fijo, clave con el aro (3-2, invertible, F), hat o ride a corcheas. | 2+58; 3+77 | activo |
| Samba | 95–110; M 78–131 | Surdo en el 2, partido alto; semicorcheas 3.ª y 4.ª adelantadas (F y M). | 2+13; 3+147 | activo (aprox.) |
| Bachata | 120–140 | Descripciones parciales; la biblioteca solo tiene 5 patrones de percusión. | 3+0; 3+3 | **pendiente** |
| Neo Mambo | 125–140 | Construido a partir del mambo y el dembow. | 3+0; 4+0 | **pendiente** |

### Rock, pop, funk y otros

| Género | Tempo | Sensación e identidad | Datos | Estado |
|---|---|---|---|---|
| Pop | 90–125; M 92–130 | Kick fijo del groove, caja en 2 y 4; semicorcheas algo retrasadas (M: +9,4 ms). | 5+150; 15+150 (GMD funk/pop) | activo |
| Rock | 90–150; M 84–152 | Kick fijo, caja en 2 y 4. Muy parecido a pop e indie (M: tipicidad 0,12). | 8+150; 15+150 (GMD rock) | activo |
| Indie | 100–140; M 75–140 | Como rock, más swing (M: 55 % con swing). | 5+150; 6+120 | activo |
| Punk | 150–200; M 137–200 | Kick y caja fijos (skank, d-beat); muy pocos fantasmas (M: 7 %). | 4+150; 5+150 | activo |
| Metal | 100–220; M 110–200 | Doble bombo (M: 7 golpes de kick por compás), blast beats desde 180 en semicorcheas (F). Muy reconocible (M: tipicidad 0,53). | 5+150; 6+150 | activo |
| Funk / Soul | 90–115; M 97–122 | Muchos fantasmas (M: 27 %), semicorcheas con swing (M: +18,9 ms). | 11+150; 6+150 (GMD funk) | activo |
| Afrobeat (Fela) | 100–125 | Tony Allen: kick y caja fijos (ronda 1). Pocos datos (18 grooves). | 2+0; 3+0 | activo |
| Jazz (swing) | 100–220; M 85–220 | Ride fijo (spang-a-lang), pie del hat en 2 y 4; swing que depende del tempo (F y M). | 2+35; 4+150 (GMD jazz) | activo |
| Blues shuffle | 80–130; M 78–157 | Shuffle: tresillo sin la nota central (F); 55 % con swing, 40 % de fantasmas (M). | 2+150; 4+150 | activo |
| Afro tradicional | 100–130 | Gahu, Shiko, Bouton, Soukous (*Pocket Operations*). | 4+0; 3+0 | activo |

## 4. Géneros pendientes de investigación

Criterio: patrones **aproximados** (fuentes parciales o construidos), **ningún groove** de la
biblioteca MIDI y **ningún fill real** (ni del GMD ni de la biblioteca). Siguen en el código y
en los proyectos guardados; el menú los muestra al final, desactivados.

| Género | Motivo | Qué haría falta para recuperarlo |
|---|---|---|
| Afro House | Construido (house + células afro). | Loops o MIDI de afro house de referencia (2–3 temas), con las percusiones separadas. |
| Gqom | Fuentes parciales. | Loops de gqom (kick roto de 3 pasos), 2–3 temas. |
| Phonk | Guías de producción, sin datos. | Loops de phonk de Memphis y de drift, separados. |
| Afrobeats | Guías parciales; la biblioteca solo tiene el afrobeat de los 70. | Loops de afrobeats actuales (kick 3+3+2, shaker), 2–3 temas. |
| Neo Mambo | Construido a partir de otros dos géneros. | Confirmar que existe como estilo con su nombre y conseguir referencias; si no, se queda fuera. |
| Bachata | Descripciones parciales; en la biblioteca, 5 patrones de percusión y 3 fills. | Grabaciones de bachata con bongó, güira y bajo, separadas (derecho y mambo). |

Pregunta abierta, **sin cambiar el comportamiento**: salsa y bossa nova se escriben a escala
*Pocket Operations* (la clave entera en un compás). Si tus loops de salsa están a 180–210 BPM
contando negras, esa escala da la mitad de velocidad de lo que se oye; si están a 90–105, es
la que se oye. Hace falta un loop de salsa tuyo para decidirlo (ver el informe de la ronda 3).

## 5. Fuentes

Nuevas en la ronda 3:

- Friberg, A. y Sundström, A. (2002). *Swing ratios and ensemble timing in jazz performance:
  evidence for a common rhythmic pattern*. Music Perception 19(3). Resumen en
  [jazztheory.ssac.carleton.ca](https://jazztheory.ssac.carleton.ca/view.php?id=198) y en
  [acoustics.org](https://acoustics.org/pressroom/httpdocs/137th/friberg.html).
- Honing, H. y de Haas, W. B. (2008). *Swing once more* ([PDF](https://mcg.uva.nl/mcg-2023/papers/honing-haas-2008.pdf)).
- Danielsen, A. et al. (2015), Câmara, G. et al. (2020): tiempo «laid-back», «pushed» y
  «on-beat» en bateristas ([Câmara, UiO](https://duo.uio.no/bitstream/handle/10852/79965/MP3801_01_Camara.pdf?sequence=1);
  [Birmingham](https://research.birmingham.ac.uk/en/publications/effects-of-instructed-timing-and-tempo-on-snare-drum-sound-in-dru/)).
- Naveda, L. et al. (2011). *Microtiming patterns and interactions with musical properties
  in samba music*. JNMR 40(3) ([INESC TEC](https://repositorio.inesctec.pt/items/4f0d72f7-f117-403e-842e-5a38a4e235df/full));
  Gouyon, F. (2007), *Microtiming in "Samba de Roda"* ([PDF](https://compmus.ime.usp.br/sbcm/2007/papers/sbcm-2007-17.pdf)).
- Roger Linn sobre el swing de la MPC ([brettworks.com](https://brettworks.com/2013/07/23/roger-linn-on-drum-machine-groove-and-j-dillas-off-beat-sound/));
  microtiming en el funk temprano ([Solent](https://pure.solent.ac.uk/en/publications/microtiming-in-early-funk-a-microrhythmic-analysis-of-fourteen-in/)).
- One drop: [Wikipedia](https://en.wikipedia.org/wiki/One_drop_rhythm),
  [MusicRadar](https://www.musicradar.com/how-to/how-to-program-a-typical-one-drop-reggae-beat-and-add-fills),
  [dubroom](https://www.dubroom.org/studio/tutorials-computerdub05.htm), tempos de 60–90
  frente a 130–165 al programar.
- Cáscara y clave: [Soundbrenner](https://www.soundbrenner.com/blogs/articles/cascara),
  [scphillips.com](https://scphillips.com/dance/salsarhythm.html).
- Bossa nova en la batería: [NMEA (PDF)](https://www.nmeanebraska.org/assets/docs/All-State/Jazz-Band/Jazz-Scales/Set-C/Drum%20Kit%20Styles%20Set%20C.pdf),
  [drumhelper.com](https://drumhelper.com/?p=14819).
- UK garage: [Native Instruments](https://blog.native-instruments.com/uk-garage-music/),
  [Sample Focus](https://samplefocus.com/blog/how-to-produce-uk-garage-music),
  [The Producer School](https://theproducerschool.com/blogs/featured-blogs/how-to-program-uk-garage-drums-complete-guide-for-producers).
- Blues shuffle: [Soundbrenner](https://www.soundbrenner.com/blogs/articles/blues-shuffle),
  [happybluesman.com](https://happybluesman.com/blues-rhythms-blues-shuffle/).
- Blast beats: [Wikipedia](https://en.wikipedia.org/wiki/Blast_beat).
- Groove MIDI Dataset: Gillick et al. 2019 ([arXiv](https://arxiv.org/pdf/1905.06118)).

Fuentes de la ronda 1 (patrones y fills de cada género): `docs/GENEROS.md`.
