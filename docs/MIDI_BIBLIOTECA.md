# Biblioteca MIDI de EZdrummer: que hay y que dice de cada genero

Generado por `tools/midilib/estadisticas.py` a partir del corpus de `tools/midilib/importar.py`.
Datos derivados de bibliotecas MIDI comerciales con licencia del usuario (Toontrack, Groove Monkee, Platinum Samples, Ugritone...): **solo para uso privado, no distribuir**.

## Archivos procesados

| | Archivos |
|---|---|
| archivos | 175603 |
| error | 0 |
| duplicados | 28383 |
| unicos | 147220 |
| vacios | 15 |
| sin tempo | 882 |
| midiDB | 88825 |
| solo carpetas | 58380 |
| mapa propio | 107169 |
| mapa supuesto | 40036 |
| notas con linea del plugin | 99.0 % |

Sin estilo del plugin (unicos):

| Motivo | Patrones |
|---|---|
| sin datos de genero | 14583 |
| no esta en el plugin | 6396 |
| biblioteca de country | 4269 |
| genero Electronic sin subestilo | 3077 |
| genero Fusion sin subestilo | 2529 |
| genero Latin sin subestilo | 1814 |
| biblioteca de progresivo | 1400 |
| biblioteca de gospel | 844 |
| genero Experimental sin subestilo | 618 |
| genero Any sin subestilo | 549 |
| genero Modern R&B sin subestilo | 491 |
| biblioteca de fusion | 379 |
| biblioteca de orquestal | 199 |
| genero Orchestral sin subestilo | 187 |
| biblioteca de rnb | 35 |

Patrones unicos por estilo y confianza:

| Estilo | Alta | Media | Baja |
|---|---|---|---|
| Rock | 3706 | 18752 | 18175 |
| Metal | 1652 | 14780 | 8248 |
| Funk / Soul | 443 | 6522 | 3012 |
| Pop | 927 | 7289 | 6 |
| Blues | 4357 | 1905 | 1000 |
| Jazz | 2171 | 4398 | 675 |
| Punk | 212 | 1920 | 52 |
| Salsa / Son | 1348 | 450 | 153 |
| Reggae | 282 | 1346 | 0 |
| Hip hop | 563 | 352 | 160 |
| Disco | 172 | 663 | 64 |
| Indie | 70 | 602 | 0 |
| Samba | 214 | 174 | 95 |
| Techno | 0 | 476 | 0 |
| jungle | 4 | 234 | 88 |
| Drum & Bass | 20 | 216 | 28 |
| Bossa nova | 109 | 147 | 0 |
| Soca | 67 | 139 | 43 |
| House | 26 | 146 | 63 |
| Breakbeat | 0 | 235 | 0 |
| Cha-cha-cha | 147 | 80 | 0 |
| Trance | 2 | 163 | 0 |
| UK Garage | 0 | 136 | 6 |
| Merengue | 57 | 15 | 0 |
| Trap | 47 | 0 | 0 |
| Bolero | 15 | 30 | 0 |
| Cumbia | 23 | 20 | 0 |
| Synthwave | 0 | 40 | 0 |
| Reggaeton | 32 | 0 | 0 |
| Dancehall | 12 | 20 | 0 |
| dubstep | 20 | 12 | 0 |
| bachata | 5 | 0 | 0 |
| deephouse | 2 | 0 | 0 |

## Grooves (4/4, confianza alta o media, unicos)

| Estilo | Grooves | BPM p10 / p50 / p90 | Golpes por compas K / S / H / O / R | Fantasmas de caja | Acentos | Swing de corcheas (mediana; 0,5 recto, 0,67 tresillo) | Con swing (> 0,58) | Swing de semicorcheas, ms | Caja frente al pulso, ms | Cuantizados |
|---|---|---|---|---|---|---|---|---|---|---|
| Rock | 11342 | 84 / 120 / 152 | 3.8 / 3.7 / 3.6 / 1.4 / 1.6 | 17 % | 51 % | 0.51 | 24 % | 1.8 | -0.9 | 1 % |
| Metal | 10778 | 110 / 140 / 200 | 7.0 / 3.5 / 0.8 / 1.9 / 1.8 | 5 % | 73 % | 0.51 | 27 % | 0.0 | -1.1 | 0 % |
| Pop | 4901 | 92 / 120 / 130 | 3.9 / 4.0 / 5.1 / 1.7 / 1.8 | 25 % | 38 % | 0.51 | 36 % | 9.4 | -1.7 | 4 % |
| Funk / Soul | 3895 | 97 / 110 / 122 | 3.2 / 5.0 / 5.2 / 2.0 / 2.0 | 27 % | 42 % | 0.50 | 12 % | 18.9 | -1.3 | 0 % |
| Blues | 3865 | 78 / 115 / 157 | 3.8 / 6.4 / 5.0 / 0.6 / 2.7 | 40 % | 34 % | 0.60 | 55 % | 5.3 | +0.1 | 0 % |
| Jazz | 3472 | 85 / 130 / 220 | 3.1 / 5.8 / 2.6 / 0.5 / 3.0 | 35 % | 23 % | 0.66 | 73 % | 3.4 | +2.4 | 0 % |
| Punk | 1360 | 137 / 170 / 200 | 4.5 / 3.4 / 1.2 / 1.4 / 0.9 | 7 % | 58 % | 0.50 | 10 % | -0.3 | -0.0 | 4 % |
| Reggae | 1190 | 89 / 140 / 180 | 3.2 / 4.0 / 6.1 / 0.1 / 0.2 | 26 % | 45 % | 0.55 | 39 % | 3.4 | -0.2 | 0 % |
| Salsa / Son | 966 | 90 / 105 / 140 | 2.2 / 3.1 / 3.5 / 0.7 / 2.5 | 35 % | 30 % | 0.56 | 41 % | -2.8 | +1.2 | 1 % |
| Hip hop | 746 | 75 / 90 / 100 | 4.8 / 3.9 / 6.6 / 0.4 / 0.8 | 17 % | 44 % | 0.52 | 26 % | 24.7 | -3.0 | 3 % |
| Disco | 412 | 85 / 108 / 132 | 4.1 / 4.0 / 6.4 / 1.9 / 2.1 | 23 % | 51 % | 0.56 | 43 % | 12.7 | -1.0 | 3 % |
| Indie | 278 | 75 / 122 / 140 | 3.1 / 4.0 / 3.5 / 0.6 / 1.2 | 14 % | 54 % | 0.61 | 55 % | 2.9 | -0.3 | 6 % |
| Techno | 272 | 130 / 140 / 150 | 5.8 / 2.4 / 5.3 / 1.5 / 1.1 | 15 % | 50 % | 0.58 | 41 % | 0.0 | +0.0 | 41 % |
| Samba | 201 | 78 / 120 / 131 | 5.3 / 5.0 / 5.5 / 1.0 / 2.7 | 29 % | 18 % | 0.55 | 41 % | -4.8 | -4.9 | 1 % |
| jungle | 178 | 135 / 150 / 170 | 5.1 / 6.0 / 6.4 / 0.3 / 1.7 | 23 % | 37 % | 0.54 | 29 % | 4.5 | +0.0 | 0 % |
| Breakbeat | 166 | 80 / 110 / 130 | 5.6 / 5.8 / 6.4 / 0.5 / 0.2 | 23 % | 44 % | 0.52 | 22 % | 30.3 | +0.3 | 0 % |
| Drum & Bass | 165 | 160 / 160 / 160 | 3.6 / 4.8 / 7.5 / 0.3 / 0.7 | 16 % | 44 % | 0.50 | 6 % | 3.5 | +2.5 | 0 % |
| Cha-cha-cha | 155 | 110 / 130 / 137 | 2.4 / 2.5 / 3.1 / 0.3 / 2.5 | 33 % | 26 % | 0.50 | 11 % | -2.9 | -0.7 | 1 % |
| Bossa nova | 119 | 100 / 113 / 121 | 4.0 / 3.3 / 4.0 / 0.7 / 4.1 | 21 % | 20 % | 0.51 | 8 % | -2.5 | +2.7 | 2 % |
| House | 119 | 124 / 140 / 150 | 4.1 / 3.3 / 6.8 / 1.8 / 1.1 | 4 % | 48 % | 0.53 | 26 % | 1.0 | +5.1 | 13 % |
| Trance | 107 | 140 / 140 / 145 | 3.0 / 5.6 / 5.9 / 3.2 / 0.2 | 2 % | 48 % | 0.58 | 48 % | 1.4 | -1.2 | 1 % |
| UK Garage | 81 | 135 / 135 / 135 | 3.1 / 3.0 / 6.3 / 1.7 / 0.0 | 3 % | 29 % | 0.51 | 2 % | 21.7 | -0.9 | 1 % |
| Soca | 63 | 104 / 130 / 130 | 3.8 / 5.5 / 4.1 / 2.5 / 1.1 | 23 % | 38 % | 0.51 | 8 % | 20.7 | -9.5 | 0 % |
| Trap | 47 | 70 / 85 / 125 | 4.9 / 4.8 / 12.0 / 0.3 / 0.0 | 20 % | 47 % | 0.61 | 76 % | 1.4 | -0.1 | 11 % |
| Merengue | 42 | 110 / 110 / 150 | 3.0 / 5.3 / 5.0 / 0.2 / 1.0 | 39 % | 20 % | 0.54 | 4 % | -4.9 | +6.2 | 0 % |
| Synthwave | 40 | 85 / 114 / 160 | 3.4 / 2.0 / 6.7 / 0.6 / 0.4 | 2 % | 65 % | 0.50 | 32 % | 0.0 | +0.0 | 65 % |
| Cumbia | 29 | 90 / 90 / 104 | 0.8 / 1.5 / 0.5 / 1.5 / 0.4 | 14 % | 51 % | 0.62 | 100 % | 0.0 | +2.6 | 0 % |
| Dancehall | 28 | 105 / 115 / 130 | 3.9 / 5.1 / 6.1 / 0.2 / 0.0 | 14 % | 66 % | 0.60 | 73 % | 0.0 | +0.0 | 36 % |
| dubstep | 28 | 128 / 135 / 140 | 4.1 / 1.8 / 6.3 / 0.8 / 0.0 | 7 % | 61 % | 0.57 | 48 % | 28.1 | +0.0 | 50 % |
| Bolero | 27 | 100 / 105 / 105 | 0.0 / 0.0 / 1.3 / 2.3 / 0.0 | 0 % | 19 % | 0.57 | 0 % | -3.8 | +0.0 | 0 % |
| Reggaeton | 13 | 88 / 88 / 88 | 3.9 / 4.4 / 7.0 / 0.4 / 0.8 | 8 % | 50 % | 0.59 | 80 % | -21.3 | -1.1 | 0 % |
| bachata | 2 | 68 / 68 / 68 | 0.0 / 0.0 / 0.0 / 0.0 / 0.0 | 0 % | 18 % | 0.00 | 0 % | 0.0 | +0.0 | 0 % |
| deephouse | 2 | 124 / 124 / 124 | 4.0 / 1.6 / 2.0 / 3.0 / 0.0 | 5 % | 31 % | 0.58 | 100 % | 0.0 | +0.0 | 50 % |

## Fills (unicos)

| Estilo | Fills | Golpes por compas | Toms | Caja | Compases (mediana) |
|---|---|---|---|---|---|
| Rock | 6746 | 17.2 | 18 % | 38 % | 1 |
| Metal | 3694 | 19.2 | 24 % | 30 % | 1 |
| Pop | 1501 | 17.4 | 21 % | 34 % | 1 |
| Blues | 1129 | 19.2 | 10 % | 40 % | 2 |
| Funk / Soul | 1056 | 17.9 | 15 % | 42 % | 1 |
| Jazz | 938 | 17.5 | 15 % | 35 % | 1 |
| Salsa / Son | 550 | 16.9 | 17 % | 14 % | 1 |
| Punk | 443 | 14.8 | 19 % | 42 % | 1 |
| Reggae | 381 | 13.0 | 24 % | 34 % | 1 |
| Disco | 337 | 19.3 | 14 % | 42 % | 1 |
| Indie | 149 | 14.6 | 22 % | 41 % | 1 |
| Samba | 147 | 14.9 | 4 % | 17 % | 1 |
| Techno | 128 | 24.2 | 5 % | 20 % | 1 |
| Soca | 123 | 19.8 | 17 % | 52 % | 1 |
| Hip hop | 102 | 17.9 | 9 % | 40 % | 1 |
| Bossa nova | 93 | 16.8 | 20 % | 31 % | 1 |
| Drum & Bass | 71 | 18.5 | 1 % | 34 % | 2 |
| Breakbeat | 69 | 19.8 | 4 % | 26 % | 2 |
| Cha-cha-cha | 62 | 15.3 | 22 % | 24 % | 1 |
| jungle | 60 | 18.3 | 5 % | 33 % | 2 |
| Trance | 58 | 16.9 | 4 % | 30 % | 2 |
| House | 53 | 20.1 | 1 % | 24 % | 2 |
| UK Garage | 50 | 16.3 | 3 % | 28 % | 2 |
| Merengue | 25 | 23.8 | 24 % | 19 % | 1 |
| Reggaeton | 12 | 12.0 | 13 % | 67 % | 1 |
| Dancehall | 4 | 16.2 | 39 % | 6 % | 1 |
| bachata | 3 | 23.1 | 0 % | 0 % | 4 |

## De donde salen

- **Rock**: GROOVE_MONKEE_ROCK_ESSENTIAL_2 (2883), GROOVE_MONKEE_ROCK_ESSENTIAL_1 (1848), EZX_VINTAGE_ROCK (1450), GROOVE_MONKEE_ROCK (987), GROOVE_MONKEE_ROCK_2 (810), GROOVE_MONKEE_POWER_ROCK (625); cabeceras: Arena 100 BPM (97), Glimmer Drums /113BPM (83), Slithe 142 BPM (80), Favor 180 BPM (80), Joey 82 BPM (78), Pretenders 173 BPM (74)
- **Metal**: EZX_DRUMKIT_FROM_HELL (3541), GROOVE_MONKEE_METAL_2 (1754), METAL_BEATS (1021), THE_METAL_FOUNDRY (670), GROOVE_MONKEE_METAL (631), EZX_METAL! (548); cabeceras: 110-175 BPM (1962), 140-175 BPM (585), 130-190 BPM (549), 80-110 BPM (285), Song 01 89 BPM (168), 100-145 BPM (140)
- **Pop**: EZD_POP#ROCK (4137), HITMAKER (556), SIXTIES_POP_GROOVES (532), EIGHTIES_POP_GROOVES (528), MODERN_POP_GROOVES (477), UK_POP_GROOVES (446); cabeceras: No1 Hits (136), Swingy Pop 92 BPM (70), Lost Number 162 BPM (63), Living Slow 55 BPM (62), DREAM POP (62), Angels 54 BPM (61)
- **Funk / Soul**: EZD_POP#ROCK (2463), EZX_LATIN_PERCUSSION (1458), DETROIT_SOUL_GROOVES (552), MODERN_FUNK_GROOVES (458), SOUL_GROOVES (388), FUNK (324); cabeceras: Straight Marvin (672), Swing Marvin (672), Basic Kit Grooves (82), I Come Running 90 BPM (68), Blissed 55 BPM (65), Soulful 198 BPM (59)
- **Jazz**: REAL_JAZZ (2063), EZX_JAZZ (797), GROOVE_MONKEE_JAZZ (743), BIG_BAND_GROOVES (467), BASIC_JAZZ (424), URBAN_JAZZ_GROOVES (421); cabeceras: Song 01 150 BPM (163), Medium Swing 128 BPM (161), Song 03 216 BPM (131), Medium Big Band 132 BPM (113), Medium Up Toms 220 BPM (108), Song 01 120 BPM (103)
- **Blues**: REAL_BLUES (4312), GROOVE_MONKEE_BLUES (775), EZX_THE_BLUES (349), BLUES (270), PLATINUM_GROOVES (138), GROOVE_MONKEE_ROCK (120); cabeceras: Blues in D 114 BPM (53), Black in Blues 117 BPM (49), UPTEMPO STRAIGHT 150 BPM (43), MIDTEMPO SWING 122 BPM (42), Midtempo 130 BPM (39), Chicago Blues 70 BPM (38)
- **Punk**: GROOVE_MONKEE_PUNK (645), EZDRUMMER_3 (196), EMOCORE_ESSENTIALS (158), STREET_PUNK_ESSENTIALS (142), SKATE_PUNK_ESSENTIALS (132), LIBRARY_OF_THE_EXTREME_II (131); cabeceras: Pop Punk 137 BPM (74), Swing Punk 85 BPM (62), Uptempo Punk 186 BPM (60), 200 BPM D Beat (44), 220 BPM D Beat (44), 180 BPM D Beat Classic (43)
- **Salsa / Son**: SALSA_GROOVES (377), EZX_LATIN_PERCUSSION (265), LATIN_RHYTHMS (232), EZX_LATIN_CUBAN_PERCUSSION (231), LATIN_JAZZ_GROOVES (183), EZX_LATIN_CUBAN_DRUMS (178); cabeceras: 104 BPM (120), Conga Fills (100), Bongo Fills (100), Medium Latin Songo 104 BPM (58), Songo in 7/8 110 BPM (58), Son 100 BPM (55)
- **Reggae**: REAL_REGGAE (1145), REGGAE_BEATS (182), PLATINUM_GROOVES (105), EZX_IN_THE_POCKET (40), EZX_REGGAE (35), EZDRUMMER_3 (32); cabeceras: Roots Slow 100 BPM (42), Modern Reggae 120 BPM (40), Roots Mid 120 BPM (36), Roots Fast 132 BPM (34), Roots Fast 148 BPM (32), One-Drop 140 BPM (32)
- **Hip hop**: HIP-HOP_GROOVES (168), HIP-HOP_OFFBEATS (150), EZX_HIP-HOP! (107), EZX_IN_THE_POCKET (83), EZX_POP! (52), LOOP_LAYERS (50); cabeceras: Hip-Hop! (107), Low Lo-Fi 85 BPM (43), Organic Hip-Hop 80 BPM (40), Hip-Hop Fusion 100 BPM (38), Funky Breaks (38), Basic Kit Grooves (37)
- **Disco**: DISCO_GROOVES (494), EZX_VINTAGE_ROCK (84), POCKET_GROOVES (80), GROOVE_MONKEE_RB1 (75), FIELDS_OF_ROCK (36), EZX_POP! (28); cabeceras: Disco /90BPM (63), Fever in the Night 109 BPM (60), Love Has Gone 72 BPM (56), Dance the Queen 101 BPM (51), Upper Downside 108 BPM (51), Wonderstitious 99 BPM (51)
- **Indie**: EZX_INDIE_FOLK (540), EZX_SINGER-SONGWRITER (45), GLEN_SOBEL_GROOVES (28), SONGWRITERS_PACK_4 (25), EZX_NUMBER_1_HITS (21), SSD_DELUXE_GROOVES (13); cabeceras: Coer 198 BPM (46), Sparks 140 BPM (45), Acoustic Indie Kit 116 BPM (45), Water 64 BPM (40), Finner 100 BPM (39), Hellas 122 BPM (38)
- **Techno**: TECHNO_TEXTURES (333), GROOVE_MONKEE_ELECTRONIC (143); cabeceras: Zebra 128 BPM (9), Deeper 130 BPM (9), Distorted 130 BPM (9), Quinto 128 BPM (9), Nonstop 134 BPM (9), Houses 135 BPM (9)
- **Samba**: GROOVE_MONKEE_WORLDBEATS (89), EZX_LATIN_PERCUSSION (80), EZX_VINTAGE_ROCK (69), LATIN_JAZZ_GROOVES (43), GROOVE_MONKEE_JAZZ (36), JACQUES MATHIAS (35); cabeceras: Samba 120 BPM (43), Conga Fills (36), Bongo Fills (36), Fast Samba /131BPM (35), Samba /131BPM (34), 4/4 Styles (22)
- **Bossa nova**: GROOVE_MONKEE_WORLDBEATS (64), BIG_BAND_GROOVES (61), DECADES (45), EZX_VINTAGE_ROCK (37), ROOTS (24), GROOVE_MONKEE_JAZZ (19); cabeceras: Medium Latin Bossa 110 BPM (61), Latin Bossa Jazz 113 BPM (45), Slow Bossa /121BPM (37), Copa Bossa 114 BPM (24), Airy Loop 95 BPM (3), Additional Caxixi (3)
- **jungle**: GROOVE_MONKEE_ELECTRONIC (128), PLATINUM_GROOVES (106), EZX_ELEMENTS (4); cabeceras: Earth 70-135 BPM (4)
- **Drum & Bass**: GROOVE_MONKEE_ELECTRONIC (186), GROOVE_MONKEE_TWISTED (30), DRUM_BEATS (20); cabeceras: 140 BPM (5), 160 BPM (5), 170 BPM (5), 180 BPM (5)
- **Breakbeat**: GROOVE_MONKEE_ELECTRONIC (183), PLATINUM_GROOVES (52)
- **Cha-cha-cha**: SALSA_GROOVES (47), PLATINUM_GROOVES (46), LATIN_JAZZ_GROOVES (37), GROOVE_MONKEE_WORLDBEATS (32), LATIN_RHYTHMS (30), EZX_LATIN_CUBAN_PERCUSSION (21); cabeceras: Cha Cha Cha 120 BPM (47), Cha Cha Cha 130 BPM (37), Cha Cha Cha 118 BPM (30), Cha Cha Cha 137 BPM (18), 118 BPM (12), Basic Cha Cha Cha 137 BPM (3)
- **Soca**: GROOVE_MONKEE_RB1 (71), GROOVE_MONKEE_ELECTRONIC (68), FUSION_FILLS (67); cabeceras: Soca Fusion 115 BPM (67)
- **House**: GROOVE_MONKEE_ELECTRONIC (106), GROOVE_MONKEE_FUNK_HIP_HOP_RB (40), EZX_DANCE (26); cabeceras: Afro House (2), Bass House (2), Classic House 1 (2), Classic House 2 (2), Commercial House (2), French House (2)
- **Trance**: GROOVE_MONKEE_ELECTRONIC (163), EZX_DANCE (2); cabeceras: Trance (2)
- **UK Garage**: GROOVE_MONKEE_ELECTRONIC (136)
- **Merengue**: LATIN_RHYTHMS (44), GROOVE_MONKEE_WORLDBEATS (15), EZX_LATIN_CUBAN_DRUMS (8), EZX_LATIN_CUBAN_PERCUSSION (5); cabeceras: Merengue 110 BPM (44), 150 BPM (8), Merengue 142 BPM (5)
- **Trap**: DRUM_BEATS (20), LOOP_LAYERS (13), HIP-HOP_GROOVES (9), EZX_HIP-HOP! (5); cabeceras: Hip-Hop Trap 75 BPM (8), 70 BPM (5), 75 BPM (5), 85 BPM (5), 95 BPM (5), Hip-Hop Trap Pop 80 BPM (5)
- **Bolero**: GROOVE_MONKEE_WORLDBEATS (30), EZX_LATIN_PERCUSSION (15); cabeceras: Straight (11), Swing (4)
- **Cumbia**: EZX_LATIN_CUBAN_PERCUSSION (23), SSD_DELUXE_GROOVES (20); cabeceras: Cumbia Columbia 90 BPM (8), Cumbia 90 BPM (7), Cumbia 104 BPM (5), Cumbia 120 BPM (3)
- **Synthwave**: EZX_SYNTHWAVE (40); cabeceras: Blue Lights 123 BPM (2), Kiss 110 BPM (2), My Love 100 BPM (2), Stargate 100 BPM (2), All Night 156 BPM (1), All Night 170 BPM (1)
- **Dancehall**: DRUM_BEATS (20), REGGAE_BEATS (12); cabeceras: Dancehall 130 BPM (12), 105 BPM (5), 112 BPM (5), 115 BPM (5), 120 BPM (5)
- **dubstep**: DRUM_BEATS (20), SSD_DELUXE_GROOVES (12); cabeceras: 128 BPM (5), 135 BPM (5), 140 BPM (5), 130 BPM (5)
- **Reggaeton**: EZDRUMMER_3 (32); cabeceras: Reggaeton 88 BPM (32)
- **bachata**: EZX_LATIN_CUBAN_PERCUSSION (5); cabeceras: Bachata 68 BPM (5)
- **deephouse**: EZX_DANCE (2); cabeceras: Commercial Deep House (2)
