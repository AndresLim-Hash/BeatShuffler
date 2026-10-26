# Platos (ride y crash) en batería tocada: diagnóstico y corrección medida

Solo Windows. Todo sale de pruebas ejecutadas; no hay pruebas de escucha. Material:

- **Groove MIDI Dataset con audio** (Magenta, CC BY 4.0; batería Roland TD-11 tocada por 10
  bateristas, con el MIDI exacto): 855 interpretaciones, 1.121 trozos de 8 compases, 216 min.
  La red nunca lo ha visto: todo es validación. `BeatShufflerGmdEval` (`tests/GmdEval.cpp`).
- **Auditoría** (`BeatShufflerAudit`): loops con samples de máquinas que la red no vio al entrenar
  y golpes acústicos de Zenodo. Nueva sección `platos` (abajo).

Punto de partida (ronda 5): platos encontrados en el 5,9 % de 9.121 golpes; donde suena un
plato no encontrado se detecta sobre todo un hat. Mismos números con la herramienta ampliada.

## 1. Cómo se ha diagnosticado

`BeatShufflerGmdEval` separa ahora ride (notas 51/59), campana del ride (53) y crash (49/55/57/52)
y sigue cada golpe por las etapas del analizador con `AnalysisOptions::trace` (`SliceTrace`):
¿hay trozo propio (detector)?, ¿qué dice la red sola?, ¿qué decide el golpe por sí mismo (red +
biblioteca + peso rítmico)?, ¿y su grupo?, ¿tipo final?, ¿se añadió el plato como capa? Además:

- `--csv`: una fila por plato y por hat real con esas etapas y los rasgos que vio la red
  (comprobado: los rasgos recalculados dan la misma salida de la red en el 90 % de los trozos;
  el resto son trozos que el analizador partió después para meter una nota fantasma).
- `--variantes 1`: lo que diría la red con los mismos trozos cambiando un rasgo (sin restar la
  cola del golpe anterior; con la caída medida sobre la envolvente suavizada).
- Golpes falsos de cada instrumento: qué suena realmente en su sitio.
- `--hilos N`: análisis en paralelo (2 min en vez de 10; mismo resultado con 1 y 16 hilos).

Auditoría, sección `platos` (30 loops por escenario, semillas 0 y 300): `ride-suelto` (control:
dos rides por loop, como en el entrenamiento), `ride-negras` (siempre encima de kick o caja),
`ride-corcheas` (sobre su propia cola, la mitad encima de kick o caja) y `crash` (con el kick al
empezar cada compás). `BS_AUDIT_DUMP=1` vuelca la sección `deteccion` golpe a golpe para
comparar dos versiones con los mismos loops.

## 2. Dónde se pierden (GMD, red actual)

| Etapa | Ride | Campana del ride | Crash |
|---|---|---|---|
| Golpes reales | 7.197 | 783 | 1.141 |
| Encontrados como plato | 5,1 % | 17,0 % | 3,6 % |
| Con trozo propio (el detector vio el golpe) | 91,0 % | 94,3 % | 81,4 % |
| De esos: la red sola da plato ≥ 0,5 | **1,4 %** | 8,0 % | 3,7 % |
| De esos: lo más probable para la red es un plato | 2,5 % | 9,9 % | 3,1 % |
| De esos: decisión del golpe (red + biblioteca + ritmo) = plato | 4,1 % | 15,0 % | 4,4 % |
| De esos: decisión de su grupo = plato | 1,7 % | 12,1 % | 4,0 % |
| De esos: plato añadido como capa | 3,4 % | 6,1 % | 0,4 % |

- **El detector no es el problema** (ve el 91 % de los rides). **La red sí**: para un ride, lo
  más probable es hat cerrado (46 %), kick (27 %) o caja (19 %); ride, el 2,4 %.
- **Ride que suena solo** (sin otro golpe a ±30 ms; 2.844): encontrado el 8,1 %; de los que tienen
  trozo propio (2.418), la red dice hat en el 91 %. De las 126 interpretaciones con algún ride
  suelto, solo 1 tiene la mediana de «plato» por encima de 0,5. Y no es por el recorte: con trozos
  de 400-700 ms la red da plato ≥ 0,5 en el 4,3 %.
- **Ride o crash encima de kick o caja**: la red da el kick o la caja (es lo que pesa más) y el
  plato nunca llega a 0,5 para entrar como capa (ride con kick: 1,1 % encontrado; crash con kick:
  3,0 %). Las capas por plantillas casi nunca se prueban: solo 59 de 528 trozos con platos tienen
  algún golpe de plato «limpio y seguro» para hacer la plantilla.
- **Hats falsos** (4.642): en el 45,8 % suena solo un ride; con kick + ride 13,6 %; caja + ride
  5,8 %; campana 2,9 %… En total, el 71 % de los hats falsos (unos 3.300) son platos.

## 3. Hipótesis, una a una

| # | Hipótesis | Prueba | Resultado | Veredicto |
|---|---|---|---|---|
| H1 | El detector no ve los platos | Trozo propio a ±30 ms | Ride 91 %, campana 94 %, crash 81 % | No es la causa principal (9-19 %) |
| H2 | El grupo o el ritmo convierten el plato en hat | Etapas | La red sola ya dice hat; el grupo no lo cambia | No |
| H3 | El extractor resta la cola del golpe anterior, que en un ride tocado es su propio lavado: solo queda el chasquido del palo | Mismos trozos sin restar la cola | Ride solo, plato ≥ 0,5: 2,9 → 4,8 %; hat lo más probable 85,7 → 68,7 % | Efecto pequeño |
| H4 | La caída está mal medida: se mide en bloques de 1 ms, donde manda el chasquido del palo | Envolvente de agudos en 20 ms de un ride del TD-11: cae 20 dB en ~240 ms y sigue a −17 dB a los 0,8 s; el analizador midió 49 ms. Misma red con la caída medida sobre la envolvente suavizada (ride 126 ms, hat 76 ms) | La red sigue diciendo hat en el 89 % de los rides solos | Real, pero no decide |
| H5 | Los rasgos no tienen la información | Clasificador lineal con los mismos rasgos, entrenado con unos bateristas y probado con otros | Ride 95,0 %, hat 97,9 %, hat abierto 97,3 %, pedal 91,0 %, campana 93,3 % | **La información está; falla lo aprendido** |
| H6 | La red no aprendió platos tocados: en el entrenamiento (`Builder::loop`) los platos solo suenan sueltos y al azar (probabilidad 0,08 por semicorchea), nunca a corcheas sobre su propia cola ni con el kick | Auditoría `platos` con samples del propio dominio de entrenamiento | Ride a corcheas solo: la red dice hat en el 66,5 %; ride a negras (encima de kick/caja): 1,2 % encontrado; crash con kick: 3,3 % | **Confirmada** (y por el reentrenamiento B0/B1, abajo) |
| H7 | Además, el ride del TD-11 es distinto de los del entrenamiento | La misma red reentrenada (B1) reconoce mejor los rides de la auditoría que los del GMD | Red sola, plato ≥ 0,5: 27 % en `ride-corcheas` frente a 7 % en GMD | Parte del problema que queda |

**Causa comprobada.** La red de clasificación nunca vio platos tocados como en una batería:
un ride a corcheas (sonando sobre su propio lavado, con el chasquido del palo delante) tiene los
rasgos que la red asoció al hat cerrado, y un plato sobre el kick queda por debajo de 0,5 frente al
kick. No es un umbral: la información para separarlos está en los rasgos (H5) y la red no la usa.

## 4. Corrección: entrenar con platos tocados

`tools/TrainClassifier.cpp`:

- **Platos tocados** (`--platos-tocados 1`, por defecto): para la mitad de los rides y crashes de
  cada trozo, un loop con ese plato, un kick, una caja y casi siempre un hat del mismo origen:
  ride a corcheas (70 %) o a negras, con el hat solo en 2 y 4 (pedal); crash al empezar el compás
  (con el kick). Así hay ride sobre su propia cola, ride + kick, ride + caja y crash + kick.
- **Entrenamiento determinista**: cada trozo de samples lleva su semilla y sus ejemplos se juntan
  en orden; antes el resultado dependía del orden de los hilos (y la cantidad de sintéticos, del
  número de hilos). Sin esto no se podía separar el efecto del cambio del azar.
- `--desde-integrada`: ajuste fino partiendo de la red del plugin (si no mejora la validación,
  se queda como estaba).

Mismas opciones que la red actual (192-96, semilla 1, 16 hilos). Redes medidas:

| Red | Qué es |
|---|---|
| M0 | La del plugin (sin cambios) |
| B0 | Entrenada desde cero, **sin** platos tocados (para medir qué cambia solo por reentrenar) |
| B1 | Entrenada desde cero, **con** platos tocados |
| F1 | Ajuste fino de M0 con platos tocados |
| C1 | M0 para todo, salvo ride y crash, que salen de B1 («red de platos») |

### 4.1 GMD (recall / precisión, %)

| | M0 | B0 | B1 | F1 | C1 |
|---|---|---|---|---|---|
| Platos | 5,9 / 86,3 | 10,3 / 89,9 | **25,8 / 92,1** | 23,3 / 88,0 | 14,0 / 90,3 |
| — ride / campana / crash (recall) | 5,1 / 17,0 / 3,6 | 9,7 / 26,1 / 3,4 | 26,8 / 47,9 / 4,3 | 23,1 / 46,1 / 9,4 | 13,3 / 35,5 / 4,0 |
| Kick | 87,2 / 87,5 | 87,3 / **84,6** | 88,7 / **85,3** | 85,6 / 87,7 | 87,2 / 87,5 |
| Caja | 58,6 / 96,6 | 58,2 / 96,9 | 58,2 / 96,8 | 58,3 / **96,1** | 58,6 / 96,6 |
| Hat | 65,7 / 83,4 | 69,5 / 84,9 | 69,1 / 86,6 | **61,4** / 85,0 | 65,6 / 84,0 |
| Tom | 76,2 / 83,4 | 72,5 / 84,4 | 72,3 / 86,0 | 74,9 / 83,0 | 76,2 / 83,4 |
| Hats falsos | 4.642 | 4.374 | 3.771 | 3.841 | 4.410 |
| Hat sobre kick encontrado | 53,6 % | 62,2 % | 61,3 % | **42,2 %** | 53,6 % |

Lo que dicen:

- **Los platos tocados funcionan** (B1 frente a B0, lo único distinto): platos 10,3 → 25,8 %,
  campana 26 → 48 %, precisión de platos 89,9 → 92,1 %, hats falsos 4.374 → 3.771, precisión de
  hat 84,9 → 86,6 %, de kick 84,6 → 85,3 %, de tom 84,4 → 86,0 %; caja igual.
- **Reentrenar desde cero cuesta precisión en el kick** con o sin platos (B0: 87,5 → 84,6 %; los
  kicks falsos de más caen sobre toms y en trozos sin golpe), y recall de tom (76,2 → 72,5 %).
  No tiene que ver con los platos. Con el peso de la biblioteca de M0 (0,2) en vez del elegido por
  el entrenador (0,1), B1 sigue en 85,7 %: es la red.
- **F1** conserva el kick, pero la caja baja 0,5 puntos y el hat sobre el kick cae de 53,6 a
  42,2 %. Causa medida: el entrenador eligió un peso de la biblioteca de referencias de 0,5 (antes
  0,2); las referencias son golpes sueltos, así que sobre un kick + hat votan kick y aplastan el
  hat (el criterio con el que se elige ese peso solo mira el tipo principal, no las capas). Con 0,2
  el hat sobre el kick vuelve (56,7 %), pero los platos bajan a 13,3 % y el kick pierde 0,3 puntos.
- **C1** (solo ride y crash de la red de platos): en GMD no mueve kick, caja ni tom (±7 golpes) y
  mejora la precisión del hat (83,4 → 84,0 %). Golpe a golpe: +759 rides y +4 crashes encontrados,
  24 platos perdidos; 41 hats reales pasan al carril de los platos y 12 a otros (−48 hats en neto
  de 35.394: −0,14 puntos de recall). Es menos que B1 porque la red principal sigue dando mucho hat
  a los rides, y la biblioteca de referencias (que vota con la huella de M0) también. Quitar ese
  voto solo a ride y crash (C2) sube los platos a 15,3 %, pero rompe la escala común de las
  puntuaciones: en la auditoría, un grupo de kick + hat dudoso (ninguna clase llega a 0,5) acabó
  como crash. Descartado.

### 4.2 Auditoría, detección (mismos loops; precisión / recall, %)

| | M0 | B0 | B1 | C1 |
|---|---|---|---|---|
| Kick | 88,1 / 80,2 | 87,1 / 83,0 | 87,6 / 84,9 | **87,8** / 80,4 |
| Caja | 75,0 / 58,3 | 75,3 / 56,5 | 76,6 / 57,4 | 75,0 / 58,4 |
| Hat cerrado | 92,2 / 71,8 | 91,7 / 73,7 | 91,9 / 73,3 | **92,1** / 71,7 |
| Ride | 29,4 / 9,8 | 58,3 / 13,7 | 31,6 / 11,8 | 30,8 / 7,8 |
| Crash | 0,0 / 0,0 | 6,2 / 5,3 | 4,5 / 5,3 | 11,8 / 10,5 |
| Palmas | 77,3 / 26,6 | 50,0 / 28,1 | 61,1 / 17,2 | 77,3 / 26,6 |
| `stem-hat`: F1 / instrumentos inventados | 93,6 / 3 | 91,5 / 8 | 86,4 / 37 | 92,8 / 7 |

C1 golpe a golpe frente a M0 (≈4.850 golpes): kick +3 aciertos y **+4 falsos** (todos en
`percusion`: hats raros que M0 ya llamaba ride; al bajar la red de platos la probabilidad de ride,
gana la siguiente opción de la red principal, kick, por debajo de 0,5); hat −6 aciertos (4 hats de
`stem-hat` pasan a crash, falso positivo de la red de platos; 3 en `reverb`); crash +3 aciertos y
+9 falsos; ride −5 falsos.

### 4.3 Auditoría, sección `platos` (semilla 0; encontrados / la red sola da plato ≥ 0,5 / hat inventado donde suena el plato)

| Escenario | M0 | B0 | B1 | C1 |
|---|---|---|---|---|
| ride-suelto (control) | 26,7 / 16,9 / 25,0 % | 21,7 / 18,6 / 30,0 % | 30,0 / 32,8 / 21,7 % | 35,0 / 33,9 / 20,0 % |
| ride-negras (encima de kick o caja) | 1,2 / 12,9 / 9,6 % | 0,8 / 11,7 / 2,9 % | 0,8 / 26,2 / 7,9 % | 2,9 / 24,2 / 9,2 % |
| ride-corcheas | 15,2 / 13,6 / 40,6 % | 20,6 / 15,8 / 33,3 % | 30,4 / 27,3 / 27,3 % | 29,2 / 26,7 / 32,9 % |
| crash (con kick) | 3,3 / 20,0 / 26,7 % | 3,3 / 23,7 / 38,3 % | 0,0 / 30,5 / 40,0 % | 3,3 / 30,0 / 26,7 % |

Con ride a negras o crash con kick, la red reentrenada sí da plato ≥ 0,5 muchas más veces (12,9 →
26,2 %; 20 → 30,5 %) pero casi nunca se añade: un tipo que no suena solo en ninguna parte de la
grabación necesita 0,8 para ser capa (`DrumAnalyzer`, paso 4: evita inventar un tom bajo kick +
caja + hat). Es el siguiente cuello de botella del crash, que casi siempre suena con el kick.

### 4.4 Resto de la auditoría de C1 (cajakick, separación, diagnóstico; semillas 0 y 300)

Mismos loops que M0, FAST y HQ (dan lo mismo también aquí):

- `kick+hat` (semilla 300, diagnóstico): **15 de 240 hats solos pasan a plato** (hat 96,2 →
  90,8 %) y 8 de 87 kick + hat salen como kick + plato (el hat sobre el kick, que M0 perdía, ahora
  va al carril del plato). La red de platos confunde los hats de algunas máquinas con platos.
- `stem-kick` (semilla 300, cajakick): SDR del stem de kick 12,0 → 9,2 dB (algún kick sale como
  plato).
- `kick+hat` (semilla 0, separación): golpes separados 68,7 → 66,3 % (2 de 83); SDR de la capa de
  kick 9,8 → 9,6 dB y de la de hat 0,6 → 0,3 dB.
- `fantasmas`, `mezcla`, `caja-grave`: ±0,2 dB (ruido de la medida).
- Sección `platos` con la semilla 300 (loops de validación): `ride-corcheas` 11,7 → 16,2 %,
  `ride-suelto` 26,7 → 31,7 %, `crash` 0 → 3,3 %.

## 5. Decisión

Criterio: subir el recall de platos **sin bajar la precisión del hat, del kick ni de la caja** en
GMD ni en la auditoría.

| Red | Platos (GMD) | ¿Cumple? |
|---|---|---|
| B1 | 5,9 → 25,8 % | No: kick 87,5 → 85,3 % en GMD (por reentrenar desde cero, B0) |
| F1 | 5,9 → 23,3 % | No: caja 96,6 → 96,1 %; hat sobre kick 53,6 → 42,2 % |
| C1 | 5,9 → 14,0 % | En GMD sí; en la auditoría no: kick 88,1 → 87,8 % (+4 falsos), hat 92,2 → 92,1 %, y con la semilla 300 15 hats al carril del plato y −2,8 dB en el stem de kick de `stem-kick` |

**Ninguna cumple el criterio, así que el plugin no cambia.** Lo que queda en esta rama:
diagnóstico (GMD y auditoría), entrenador determinista con platos tocados y este informe. La
candidata C1 (red de platos para ride y crash) queda archivada con todas sus medidas en
`BeatShufflerTraining\audit\platos\candidata_c1` (parche, red y volcados golpe a golpe), no en el
código: en batería tocada mejora los platos ×2,4 sin coste medible, pero con samples de algunas
máquinas pasa hats y algún kick al carril del plato.

## 6. Limitaciones y siguiente paso

- **Crash**: sin resolver (3,6 % en GMD con cualquier red). Suena casi siempre con el kick: la red
  da crash ~0,04 en GMD aun reentrenada, y si diera más, la regla de 0,8 para capas que no suenan
  solas lo frenaría.
- **El ride del TD-11 sigue pareciendo hat** incluso a la red reentrenada (red sola ≥ 0,5: 7 % en
  GMD frente a 27 % en la auditoría). La información está en los rasgos (H5), pero los rides del
  entrenamiento son de otras máquinas y grabaciones.
- **Siguiente paso recomendado**: reentrenar toda la red con platos tocados (B1 es el mejor
  resultado de platos: 25,8 %, y mejora hat y tom en precisión) y arreglar antes por qué un
  reentrenamiento desde cero pierde precisión de kick (kicks falsos sobre toms; B0 lo aísla), con
  la elección del peso de la biblioteca mirando también las capas. Es un experimento acotado con
  estas mismas herramientas (`--platos-tocados`, auditoría `platos`, GMD).
- Material: el GMD es un solo módulo (TD-11) y no trae pistas separadas; no hay pruebas con tus
  grabaciones ni pruebas de escucha.

## 7. Cómo repetirlo

```
BeatShufflerGmdEval <groove> salida.md --csv golpes.csv [--variantes 1] [--hilos 16]
BeatShufflerAudit <catalog.csv> <29kSamplesDrumsDataset> --secciones deteccion,platos --loops 30
BeatShufflerTrain --zenodo <29k> --catalog <catalog.csv> --root <colección> --out red.inc --refs refs.bsref --docs <carpeta> --hidden 192,96 --threads 16 --seed 1 [--platos-tocados 0|1] [--desde-integrada]
```

Salidas completas (GMD de cada red, auditorías, redes entrenadas con sus fichas):
`BeatShufflerTraining\audit\platos`.
