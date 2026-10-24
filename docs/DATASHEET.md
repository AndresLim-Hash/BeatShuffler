# BeatShuffler: ficha tecnica de la IA de percusion

Generada por `tools/TrainClassifier.cpp` a partir de las muestras reales. Todo lo necesario va dentro del plugin (pesos de la red en `Source/dsp/ClassifierModel.inc`, biblioteca de referencias en `BeatShuffler.vst3/Contents/Resources/references.bsref`): funciona sin conexion.

## Datos

| Fuente | Muestras |
|---|---|
| Coleccion de cajas de ritmos y sintetizadores (470 maquinas) | 48868 leidas |
| &nbsp;&nbsp;descartadas por nombre ambiguo | 432 |
| &nbsp;&nbsp;etiquetadas por su carpeta | 1846 |
| &nbsp;&nbsp;etiquetadas por names.txt | 25 |
| &nbsp;&nbsp;etiquetadas por el nombre del archivo | 31629 |
| &nbsp;&nbsp;descartadas (bucles, frases, notas, voces) | 1474 |
| &nbsp;&nbsp;sin nombre util (2193 de ellas etiquetadas despues por la propia IA con confianza >= 95 %) | 13543 |
| Bateria acustica real (29kSamplesDrumsDataset, Zenodo, CC BY 4.0) | 14700 |
| Golpes sinteticos | 33507 ejemplos |
| Ejemplos totales (sueltos, con aumentos y dentro de loops) | 636709 |
| Golpes falsos del detector usados para ensenar a descartarlos | 125804 |

Las etiquetas salen del nombre del archivo, de sus carpetas y de los `names.txt` (`tools/catalog_samples.py`). Los loops, frases, notas de instrumentos y voces se descartan (1906 archivos rechazados o ambiguos). 2193 samples sin nombre util autoetiquetados (confianza >= 95 %) mejoraron la validacion: 70.31 % -> 70.84 %. La validacion separa las muestras **por maquina**: las de prueba son de maquinas que la red nunca vio.

El catalogo completo, muestra a muestra, esta en [`catalogo.csv`](catalogo.csv) (familia, variante, origen, prediccion de la IA y descriptores acusticos).

## Taxonomia

| Familia | Nota MIDI | Muestras | Maquinas | Acustico / electronico | Variantes |
|---|---|---|---|---|---|
| **Kick** | 36 | 5855 | 363 | 1118 / 1920 | 808 / sub largo (192) |
| **Snare** | 38 | 6826 | 370 | 1275 / 1864 | con escobillas (47), piccolo (35) |
| **Clap** | 39 | 1104 | 200 | 17 / 575 |  |
| **Rimshot** | 37 | 796 | 191 | 59 / 254 |  |
| **Tom** | 45 | 6528 | 269 | 2620 / 1400 |  |
| **Closed Hat** | 42 | 3593 | 326 | 777 / 1022 | de pedal (109) |
| **Open Hat** | 46 | 1060 | 223 | 93 / 388 |  |
| **Ride** | 51 | 1505 | 152 | 751 / 140 | campana del ride (44) |
| **Crash** | 49 | 2517 | 224 | 760 / 592 | china (78), splash (62), gong (49) |
| **Cowbell** | 56 | 479 | 157 | 5 / 159 |  |
| **Conga** | 63 | 739 | 114 | 13 / 238 |  |
| **Bongo** | 60 | 324 | 77 | 6 / 45 |  |
| **Shaker** | 70 | 577 | 128 | 8 / 100 | cabasa (132) |
| **Perc** | 77 | 3319 | 145 | 331 / 906 | silbato (88), cuica (68), vibraslap (24), campanas (298) |
| **Tambourine** | 54 | 384 | 113 | 4 / 33 |  |
| **Wood Block** | 75 | 439 | 122 | 26 / 113 |  |
| **Timbale** | 65 | 224 | 65 | 2 / 16 |  |
| **Agogo** | 67 | 144 | 61 | 2 / 14 |  |
| **Triangle** | 81 | 137 | 57 | 4 / 4 |  |
| **Snap** | 28 | 102 | 47 | 2 / 18 |  |
| **Guiro** | 73 | 134 | 50 | 6 / 6 |  |
| **World Drum** | 87 | 580 | 44 | 7 / 12 | tabla (220), djembe (63), surdo (61), taiko / timpani (70) |
| **FX** | 27 | 1670 | 111 | 17 / 621 | zap / laser (171), ruido (169), click (72), scratch (212) |

## Ficha de cada familia

Valores: mediana (cuartil 25-75) de las muestras sueltas. Acierto: conjunto de prueba (maquinas no vistas), sueltos y en loops.

### Kick

Bombo. Energia concentrada por debajo de 150 Hz, ataque con click de 1-5 kHz y caida del tono (pitch drop) en los primeros 40 ms. Los 808 tienen cola larga y casi sinusoidal.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.45 (0.25-0.80) s | 1482.99 (708.789-2432.28) Hz | 122 (69-227) ms | 13.0 (8.0-25.0) ms | 82.0312 (58.5938-105.469) Hz | 0.01 (0.00-0.03) | -21.8 (-32.4--14.7) dB | 20.4 (16.1-25.4) dB |

Acierto en prueba: **94.5326 %** (reglas antiguas: 81.2781 %). Se confunde a veces con: Tom (3.1 %).

### Snare

Caja. Cuerpo de 150-300 Hz mas ruido del bordon de 2-10 kHz que sigue sonando cuando el cuerpo ya cayo. Las electronicas suelen ser tono + ruido filtrado.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.43 (0.25-0.75) s | 4063.25 (3306.46-5137.29) Hz | 93 (66-132) ms | 7.0 (5.0-12.0) ms | 222.656 (175.781-292.969) Hz | 0.05 (0.02-0.12) | -6.8 (-11.1--1.7) dB | 16.3 (13.7-19.7) dB |

Acierto en prueba: **92.6614 %** (reglas antiguas: 69.1161 %). Se confunde a veces con: Tom (4.7 %), Closed Hat (4.3 %), Kick (2.3 %).

### Clap

Palmas. Varias rafagas de ruido de 1-4 kHz separadas 8-15 ms y una cola de reverberacion; sin cuerpo grave.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.44 (0.23-0.82) s | 4735.88 (3847.55-5205.84) Hz | 55 (11-84) ms | 18.0 (6.0-32.0) ms | 632.812 (527.344-679.688) Hz | 0.11 (0.05-0.15) | 1.4 (-1.3-4.4) dB | 18.7 (16.7-22.6) dB |

Acierto en prueba: **75.8824 %** (reglas antiguas: 48.062 %). Se confunde a veces con: Snare (8.3 %), Guiro (5.0 %), FX (2.2 %).

### Rimshot

Rimshot / side stick. Golpe muy corto y seco, con parciales de 400-1000 Hz y click agudo.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.33 (0.13-0.68) s | 3734.13 (2879.34-4407.76) Hz | 44 (23-85) ms | 3.0 (2.0-7.0) ms | 257.812 (210.938-457.031) Hz | 0.04 (0.01-0.07) | -4.7 (-10.1-1.1) dB | 19.9 (16.2-23.9) dB |

Acierto en prueba: **26.817 %** (reglas antiguas: 38.341 %). Se confunde a veces con: Snare (62.2 %), Closed Hat (5.9 %), Wood Block (5.7 %).

### Tom

Tom. Tono definido de 70-250 Hz con caida lenta y poco ruido; los electronicos (Simmons, 808) tienen barrido de tono marcado.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.57 (0.27-1.10) s | 2452.76 (1590.68-3338.83) Hz | 203 (120-370) ms | 9.0 (6.0-17.0) ms | 164.062 (117.188-246.094) Hz | 0.01 (0.00-0.03) | -15.8 (-24.0--11.0) dB | 19.3 (15.7-23.9) dB |

Acierto en prueba: **85.0419 %** (reglas antiguas: 29.5249 %). Se confunde a veces con: Kick (9.8 %), Snare (7.8 %), Closed Hat (3.4 %).

### Closed Hat

Hi-hat cerrado (o de pedal). Ruido metalico por encima de 5 kHz, muy corto (menos de 120 ms).

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.25 (0.16-0.61) s | 8100.58 (6673.01-9652.33) Hz | 71 (43-137) ms | 6.0 (3.0-15.0) ms | 339.844 (152.344-527.344) Hz | 0.19 (0.08-0.31) | 13.5 (8.3-24.8) dB | 18.8 (15.9-22.8) dB |

Acierto en prueba: **89.0325 %** (reglas antiguas: 36.3158 %). Se confunde a veces con: Snare (2.6 %), Kick (2.4 %), Open Hat (2.1 %).

### Open Hat

Hi-hat abierto. Como el cerrado pero con cola de 200-800 ms; se corta con el cerrado.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.62 (0.44-1.01) s | 8715.78 (7309.66-9754.66) Hz | 226 (151-368) ms | 12.0 (5.0-21.0) ms | 457.031 (164.062-562.5) Hz | 0.17 (0.07-0.29) | 16.1 (10.1-31.7) dB | 20.3 (16.9-25.1) dB |

Acierto en prueba: **36.3636 %** (reglas antiguas: 61.5385 %). Se confunde a veces con: Closed Hat (33.3 %), Crash (13.9 %), Snare (6.1 %).

### Ride

Ride. Parciales metalicos tonales de 2-6 kHz (pico claro sobre el ruido) y cola larga; la campana suena mas tonal.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.79 (0.25-1.86) s | 6283.37 (4938.66-8432.08) Hz | 418 (139-984) ms | 7.0 (3.0-22.0) ms | 550.781 (386.719-597.656) Hz | 0.09 (0.04-0.21) | 11.3 (7.0-15.5) dB | 24.8 (20.2-28.8) dB |

Acierto en prueba: **79.5165 %** (reglas antiguas: 42.5277 %). Se confunde a veces con: Closed Hat (19.9 %), Kick (5.5 %), Snare (4.6 %).

### Crash

Crash, china, splash y gong. Ruido ancho y brillante con cola muy larga; el china es mas sucio y el gong mas grave.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 1.00 (0.50-2.00) s | 5979.11 (5017.29-7783.06) Hz | 545 (207-939) ms | 20.0 (7.0-40.0) ms | 527.344 (398.438-597.656) Hz | 0.09 (0.04-0.17) | 12.0 (4.2-18.3) dB | 23.7 (20.2-27.4) dB |

Acierto en prueba: **60.567 %** (reglas antiguas: 15.9541 %). Se confunde a veces con: Closed Hat (36.0 %), Open Hat (8.5 %), Snare (6.3 %).

### Cowbell

Cencerro. Dos parciales fuertes (por ejemplo 540 y 800 Hz) y caida corta; muy tonal.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.36 (0.17-0.63) s | 3378.14 (2132.2-4886.06) Hz | 66 (41-95) ms | 6.0 (3.0-8.0) ms | 515.625 (445.312-574.219) Hz | 0.01 (0.00-0.03) | -11.4 (-18.3--4.4) dB | 30.1 (24.8-35.6) dB |

Acierto en prueba: **69.5652 %** (reglas antiguas: 60.4938 %). Se confunde a veces con: Agogo (16.3 %), Bongo (4.8 %), Closed Hat (3.4 %).

### Conga

Conga / tumbadora. Tono de 180-380 Hz con algo de slap; mas grave y largo que el bongo.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.38 (0.22-0.70) s | 1620.76 (882.302-2389) Hz | 85 (42-149) ms | 6.0 (3.0-9.0) ms | 292.969 (210.938-410.156) Hz | 0.00 (0.00-0.01) | -26.5 (-36.2--17.8) dB | 20.7 (16.4-25.1) dB |

Acierto en prueba: **57.0093 %** (reglas antiguas: 54.0839 %). Se confunde a veces con: Bongo (19.7 %), World Drum (7.3 %), Tom (4.7 %).

### Bongo

Bongo. Tono agudo de 380-700 Hz, caida rapida.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.29 (0.18-0.47) s | 2197.59 (1402.39-2879.23) Hz | 44 (29-76) ms | 6.0 (2.0-7.0) ms | 398.438 (304.688-527.344) Hz | 0.00 (0.00-0.01) | -19.4 (-25.4--11.3) dB | 24.3 (19.6-28.9) dB |

Acierto en prueba: **46.875 %** (reglas antiguas: 62.5 %). Se confunde a veces con: Conga (17.0 %), World Drum (12.5 %), Cowbell (3.4 %).

### Shaker

Shaker, maracas, cabasa. Ruido agudo con ataque suave (no instantaneo) y duracion corta.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.18 (0.12-0.36) s | 9141.22 (7976.86-10456.6) Hz | 30 (17-52) ms | 24.0 (16.0-36.0) ms | 70.3125 (46.875-433.594) Hz | 0.17 (0.11-0.22) | 34.3 (27.9-39.3) dB | 14.9 (13.2-17.0) dB |

Acierto en prueba: **80.1782 %** (reglas antiguas: 74.2821 %). Se confunde a veces con: Closed Hat (35.5 %), Open Hat (1.9 %), Perc (1.5 %).

### Perc

Otras percusiones: silbato, cuica, vibraslap, campanas y sonidos de percusion sin familia clara.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.63 (0.26-1.27) s | 3440.48 (1784.77-5856.9) Hz | 88 (36-202) ms | 9.0 (4.0-23.0) ms | 246.094 (82.0312-515.625) Hz | 0.01 (0.00-0.06) | -5.2 (-20.4-17.9) dB | 25.2 (18.7-34.4) dB |

Acierto en prueba: **20.4301 %** (reglas antiguas: 9.82712 %). Se confunde a veces con: Closed Hat (17.4 %), Wood Block (12.1 %), Kick (10.1 %).

### Tambourine

Pandereta, pandeiro, riq, cascabeles. Sonajas metalicas agudas que tintinean varias veces; a veces con parche.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.36 (0.24-0.63) s | 7763.53 (5508.45-9087.79) Hz | 80 (54-115) ms | 12.0 (6.0-20.0) ms | 269.531 (58.5938-515.625) Hz | 0.06 (0.03-0.10) | 30.9 (1.8-38.3) dB | 25.1 (21.2-28.1) dB |

Acierto en prueba: **61.7647 %** (reglas antiguas: 7.72443 %). Se confunde a veces con: Closed Hat (23.5 %), Bongo (8.0 %), Ride (2.9 %).

### Wood Block

Claves, bloque de madera, castanuelas, baquetas. Click de madera muy corto y tonal (1-3 kHz) sin cola.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.17 (0.08-0.36) s | 3656.65 (2998.19-4581.81) Hz | 17 (12-26) ms | 2.0 (2.0-4.0) ms | 199.219 (46.875-656.25) Hz | 0.01 (0.00-0.02) | 19.0 (1.1-26.7) dB | 33.0 (22.5-44.4) dB |

Acierto en prueba: **66.2338 %** (reglas antiguas: 8.88889 %). Se confunde a veces con: Perc (7.5 %), Kick (6.2 %), Guiro (4.3 %).

### Timbale

Timbal (paila). Parche metalico agudo y brillante con mucho armonico; mas agudo que un tom.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.67 (0.45-1.12) s | 3133.23 (2320.06-4090.99) Hz | 135 (41-214) ms | 5.0 (2.0-7.0) ms | 339.844 (175.781-480.469) Hz | 0.02 (0.01-0.06) | -7.9 (-13.5--2.1) dB | 22.5 (18.7-27.6) dB |

Acierto en prueba: **82 %** (reglas antiguas: 9.34579 %). Se confunde a veces con: World Drum (4.5 %), Tom (4.5 %), Conga (2.3 %).

### Agogo

Agogo. Campana doble afinada (alta / baja), tonal y con algo de cola.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.40 (0.25-0.70) s | 6175.83 (4459.22-7342.82) Hz | 56 (38-92) ms | 3.0 (2.0-5.0) ms | 457.031 (82.0312-679.688) Hz | 0.02 (0.01-0.05) | 10.6 (-0.4-24.5) dB | 32.1 (29.4-36.3) dB |

Acierto en prueba: **89.2857 %** (reglas antiguas: 12 %). Se confunde a veces con: Cowbell (5.1 %).

### Triangle

Triangulo. Tono muy agudo y puro con cola larga (abierto) o corta (apagado).

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.55 (0.20-1.16) s | 9502.93 (7831.18-10812.5) Hz | 131 (46-216) ms | 3.0 (2.0-5.0) ms | 93.75 (46.875-269.531) Hz | 0.02 (0.01-0.03) | 36.9 (29.9-40.4) dB | 40.1 (35.8-43.9) dB |

Acierto en prueba: **100 %** (reglas antiguas: 4.16667 %). Se confunde a veces con: Perc (8.3 %), Cowbell (5.6 %), Wood Block (2.8 %).

### Snap

Chasquido de dedos. Click corto de 1-3 kHz, un solo golpe (las palmas tienen varias rafagas).

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.25 (0.12-0.83) s | 4641.11 (3235.03-6412.88) Hz | 5 (3-34) ms | 10.0 (2.0-16.0) ms | 93.75 (58.5938-328.125) Hz | 0.05 (0.01-0.20) | 14.5 (2.4-20.2) dB | 20.0 (13.9-26.3) dB |

Acierto en prueba: **56.25 %** (reglas antiguas: 16.3551 %). Se confunde a veces con: Tom (18.1 %), Kick (16.8 %), Snare (7.4 %).

### Guiro

Guiro / guira. Serie rapida de pequenos golpes de ruido (raspado), larga o corta.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.37 (0.22-0.54) s | 6494.28 (5399.28-7478.53) Hz | 16 (7-37) ms | 15.0 (2.0-34.0) ms | 363.281 (93.75-597.656) Hz | 0.14 (0.04-0.23) | 23.0 (17.9-28.8) dB | 18.2 (14.5-25.6) dB |

Acierto en prueba: **92.3077 %** (reglas antiguas: 11.4286 %). Se confunde a veces con: Agogo (4.0 %), Snare (4.0 %), Kick (4.0 %).

### World Drum

Tambores del mundo: tabla (baya con glissando), djembe, surdo, taiko, timpani, udu, darbuka, cajon...

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.69 (0.32-1.10) s | 1859.07 (1209.22-2465.71) Hz | 126 (50-274) ms | 8.0 (4.0-13.0) ms | 152.344 (105.469-363.281) Hz | 0.00 (0.00-0.01) | -19.3 (-26.1--13.5) dB | 24.7 (20.4-30.8) dB |

Acierto en prueba: **66.2651 %** (reglas antiguas: 7.86026 %). Se confunde a veces con: Cowbell (13.5 %), Conga (4.3 %), Kick (4.3 %).

### FX

Efectos percusivos: zap / laser (barrido de tono rapido), ruido, click de metronomo, scratch y golpes procesados.

| Duracion del sample | Brillo (centroide) | Caida a -20 dB | Ataque | Tono grave | Planitud (0 tonal, 1 ruido) | Ruido 2,5-10 kHz frente a cuerpo | Tonalidad aguda |
|---|---|---|---|---|---|---|---|
| 0.70 (0.34-1.42) s | 3616.04 (2210.9-5465.86) Hz | 134 (51-376) ms | 12.0 (5.0-32.0) ms | 222.656 (58.5938-503.906) Hz | 0.03 (0.00-0.11) | -4.3 (-15.3-6.4) dB | 22.3 (15.6-30.8) dB |

Acierto en prueba: **22.1034 %** (reglas antiguas: 9.11414 %). Se confunde a veces con: Snare (22.7 %), Closed Hat (12.6 %), Kick (9.1 %).

## Variantes

| Variante | Familia | Muestras de prueba | Acierto |
|---|---|---|---|
| 808 / sub largo | Kick | 6 | 33.3333 % |
| con escobillas | Snare | 16 | 18.75 % |
| piccolo | Snare | 26 | 3.84615 % |
| de pedal | Closed Hat | 26 | 23.0769 % |
| campana del ride | Ride | 4 | 50 % |
| china | Crash | 18 | 77.7778 % |
| splash | Crash | 8 | 50 % |
| gong | Crash | 6 | 100 % |
| cabasa | Shaker | 26 | 73.0769 % |
| silbato | Perc | 8 | 100 % |
| cuica | Perc | 14 | 92.8571 % |
| vibraslap | Perc | 2 | 100 % |
| campanas | Perc | 18 | 55.5556 % |
| tabla | World Drum | 58 | 87.931 % |
| djembe | World Drum | 0 | - |
| surdo | World Drum | 4 | 100 % |
| taiko / timpani | World Drum | 4 | 50 % |
| zap / laser | FX | 12 | 83.3333 % |
| ruido | FX | 6 | 0 % |
| click | FX | 16 | 43.75 % |
| scratch | FX | 18 | 55.5556 % |

## Validacion

```
Red 110-192-96-46 (23 familias, 21 variantes, golpe falso y origen); peso de las reglas 0.0, de las referencias 0.2
2193 samples sin nombre util autoetiquetados (confianza >= 95 %) mejoraron la validacion: 70.31 % -> 70.84 %
Prueba (samples y maquinas no vistos al entrenar): acierto reglas / red
  Bateria acustica real, sueltos (3042): 43.5% / 98.4%
  Bateria acustica real, en loops (8125): 47.5% / 92.2%
  Cajas de ritmos y sintes, sueltos (5630): 37.9% / 65.1%
  Cajas de ritmos y sintes, en loops (21891): 49.2% / 72.1%
  Sinteticos, sueltos (1248): 97.1% / 99.8%
  Sinteticos, en loops (2068): 72.4% / 92.6%
  Total: 49.5% / 81.8%
  Golpes falsos del detector reconocidos: 8895 de 11038 (80.6%); golpes reales descartados por error: 7.05%
  Variantes: 93.3% de 4712 golpes sueltos; origen acustico/electronico: 95.4% de 4158
```

## Validacion de extremo a extremo

`BeatShufflerValidate` crea 200 loops de 2 compases solo con samples de **maquinas que la red no vio** (y golpes acusticos de prueba), los pasa por el analizador completo del plugin y compara con lo que de verdad suena (un golpe cuenta como encontrado si hay un trozo a menos de 15 ms; un trozo es falso si no hay ningun golpe a menos de 25 ms).

| Configuracion | Golpes encontrados | Trozos falsos | Familia correcta | Papel ritmico correcto |
|---|---|---|---|---|
| Reglas (version anterior) | 89.8 % | 16.5 % | 65.1 % | 71.8 % |
| Red, sin descartar golpes falsos | 89.8 % | 16.5 % | 88.0 % | 90.7 % |
| Red, descarte con umbral 0.50 | 85.1 % | 5.5 % | 89.3 % | 91.9 % |
| Red, descarte con umbral 0.70 | 87.6 % | 8.5 % | 88.9 % | 91.5 % |
| Red, descarte con umbral 0.80 | 88.5 % | 11.1 % | 88.6 % | 91.1 % |
| Red, descarte con umbral 0.90 | 89.5 % | 13.6 % | 88.2 % | 90.9 % |
| Red, descarte con umbral 0.95 | 89.6 % | 14.9 % | 88.2 % | 90.8 % |
| Sensibilidad 0.6, umbral - | 90.9 % | 18.4 % | 88.0 % | 90.6 % |
| Sensibilidad 0.6, umbral 0.50 | 85.9 % | 5.7 % | 89.2 % | 91.7 % |
| Sensibilidad 0.6, umbral 0.70 | 88.7 % | 9.2 % | 88.7 % | 91.3 % |
| Sensibilidad 0.6, umbral 0.90 | 90.5 % | 14.8 % | 88.1 % | 90.7 % |
| Sensibilidad 0.7, umbral - | 92.0 % | 21.6 % | 88.1 % | 90.6 % |
| Sensibilidad 0.7, umbral 0.50 | 86.6 % | 5.7 % | 89.1 % | 91.6 % |
| Sensibilidad 0.7, umbral 0.70 | 89.5 % | 9.8 % | 88.7 % | 91.2 % |
| Sensibilidad 0.7, umbral 0.90 | 91.6 % | 16.5 % | 88.2 % | 90.7 % |
| **Plugin (por defecto: detector +0,2, descarte 0,7)** | 89.5 % | 9.8 % | 88.7 % | 91.2 % |

Acierto por familia (umbral 0.70):

| Familia | Golpes | Acierto | Confusion mas frecuente |
|---|---|---|---|
| Kick | 813 | 95.818 % | Tom (12) |
| Snare | 1054 | 94.1176 % | Tom (14) |
| Clap | 5 | 80 % | Snare (1) |
| Rimshot | 30 | 36.6667 % | Snare (15) |
| Tom | 200 | 78.5 % | Kick (10) |
| Closed Hat | 514 | 96.1089 % | Crash (5) |
| Open Hat | 8 | 37.5 % | Closed Hat (3) |
| Ride | 34 | 61.7647 % | Closed Hat (7) |
| Crash | 78 | 60.2564 % | Closed Hat (16) |
| Cowbell | 9 | 100 % | - |
| Conga | 11 | 81.8182 % | Bongo (2) |
| Shaker | 36 | 91.6667 % | Closed Hat (3) |
| Perc | 112 | 34.8214 % | Closed Hat (10) |
| Tambourine | 102 | 93.1373 % | Closed Hat (7) |
| Wood Block | 15 | 80 % | Kick (2) |
| Timbale | 6 | 100 % | - |
| Agogo | 3 | 100 % | - |
| Triangle | 6 | 50 % | Cowbell (3) |
| Snap | 6 | 83.3333 % | Tom (1) |
| World Drum | 10 | 60 % | Bongo (2) |
| FX | 41 | 36.5854 % | Closed Hat (6) |

**Como lo usa el plugin.** Con la red disponible, el detector trabaja algo mas sensible (+0,2) y cada golpe detectado pasa por la red: si la probabilidad de "no es un golpe" pasa de 0,7 y gana a la de cualquier familia, el trozo se une al golpe anterior. Asi se encuentran los mismos golpes reales que antes con un 40 % menos de golpes falsos (ver la validacion de extremo a extremo). La familia se decide por grupos de golpes iguales y su posicion ritmica, la variante y el origen se guardan con cada golpe y la biblioteca de referencias indica el sample de la coleccion mas parecido.

**Reentrenar.** `python -I tools/catalog_samples.py <coleccion> catalog.csv` y despues `BeatShufflerTrain --zenodo <29kSamplesDrumsDataset> --catalog catalog.csv --out Source/dsp/ClassifierModel.inc --refs models/references.bsref --docs docs --root <coleccion>`.
