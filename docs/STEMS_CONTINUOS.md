# Ronda 7: stems continuos (cada instrumento en todo el loop)

Solo Windows. Lo que dijiste al probar el paquete de la ronda 6 (stems exportados de tu loop de disco
a 118 BPM, `BeatShuffler 118 BPM 4 compases 11-43-13 - stems`):

- los kicks siguen interaccionando mal con las cajas;
- los hats están mejor separados, pero en cada hat se oye algo de grave de fondo;
- al llevar los stems al DAW y sonar juntos hacen flanging;
- no sirven para una producción seria.

Todo lo de abajo sale de mediciones ejecutadas. No hay pruebas de escucha: los stems de tus loops
para escuchar están en el paquete (ver 6).

## 1. Lo que se midió en tus stems

- **Suman el loop.** Los tres stems juntos frente al loop original (pasado a 48 kHz y alineado):
  en el grave (< 150 Hz) la diferencia es de −42 a −54 dB. En el agudo queda más, pero lo explica la
  conversión de 44,1 a 48 kHz que hizo Ableton al grabarlo: con un desfase de 0,35 muestras la
  diferencia baja a −27 dB, sin tocar los stems. Repitiendo el análisis aquí con el loop original,
  la suma de los carriles del plugin da −91 dB (ruido numérico). **El plugin no desplaza un stem
  respecto a otro.**
- **El flanging.** Un stem desplazado no lo causa (punto anterior). Según el manual de Ableton
  (capítulo 9, «Audio Clips, Tempo, and Warping»), el modo de warp por defecto es «Beats», que trocea
  y estira cada archivo según sus propios transitorios, y el warp automático de muestras largas está
  activado por defecto. Cada stem tiene transitorios distintos, así que cada uno se trocea a su
  manera, y eso suena a flanging al juntarlos. **No lo pude comprobar en tu Ableton.** Prueba: con
  el proyecto al tempo del loop, Warp desactivado en los tres clips (o el mismo modo Re-Pitch en los
  tres).
- **El grave de fondo en cada hat: es la cola del kick.** Entre golpes, todo el grave que queda en el
  loop (la cola del kick, de −20 a −23 dB respecto al golpe) iba al stem del hat, y el kick se cortaba
  al entrar el hat. En los golpes kick + caja, el stem de la caja llevaba grave del kick a −8 dB.

## 2. La causa: la arquitectura de recortes

Hasta ahora cada golpe era un trozo de la mezcla desde su ataque hasta el golpe siguiente, de
cualquier instrumento. Solo se separaba cuando dos sonaban a la vez (las «capas»). Todo lo que sonaba
entre un golpe y el siguiente (la cola del kick bajo el hat, la resonancia de la caja) se quedaba en
el trozo del golpe siguiente, es decir, en otro stem. Ninguna prueba de las rondas anteriores podía
arreglarlo, porque el problema no era decidir qué suena en cada golpe, sino de dónde sale el audio de
cada carril.

## 3. El cambio: separación continua

`Source/dsp/ContinuousSeparator.cpp` separa cada tipo de sonido en **todo** el loop:

- **Modelo**: NMF convolutiva guiada por los golpes detectados (la idea de Dittmar y Müller, 2016,
  para separar baterías conociendo la partitura). Cada tipo es un espectrograma plantilla de 0,5 s que
  suena donde hay un golpe suyo, con un volumen por golpe. Así la cola del kick se queda en el kick.
- **Plantillas**: de los golpes limpios de la propia grabación, cortadas antes del golpe siguiente y
  alargadas con la caída medida de cada frecuencia, nunca más lenta que la de su tipo. Hats y platos
  empiezan sin nada por debajo de 200 Hz, y las cajas sin nada por debajo de 90 Hz; esa banda no
  vuelve a crecer al ajustar. Así ni la cola de un kick ni un kick debajo de cada caja acaban en la
  plantilla equivocada.
- **Golpes**: los del analizador, con ±6 ms de margen (±23 ms si suenan a la vez que otro: un kick bajo
  una caja llega hasta ~20 ms tarde), más los que ve el detector por instrumento y el analizador no
  (ayudan a separar, no se convierten en golpes nuevos).
- **Máscaras de Wiener**: los stems suman exactamente la grabación. El loop es circular: la cola del
  final suena al principio.

**En el plugin** (FAST y HQ, al final del análisis): cada golpe suena desde el stem de su tipo hasta el
golpe siguiente de su mismo tipo. En el orden original, los carriles suman la grabación; al barajar,
cada golpe lleva su cola entera. Otros detalles:

- La cola que da la vuelta va colocada con el periodo del loop al exportar (compases por muestras por
  negra, redondeado). Con la longitud del archivo iba una muestra desplazada.
- Con stems, un golpe solo corta a otro de su mismo tipo. El corte del hat cerrado al abierto le
  quitaba audio a los stems, y el stem ya lleva cómo se cerró el hat en la grabación.
- La vista dibuja cada golpe hasta el siguiente golpe de la grabación, como antes, aunque su audio
  siga más.

## 4. Antes / después

Antes = recortes (ronda 6); ahora = stems continuos. Mismas entradas.

### 4.1 Tus loops (8)

| | Antes | Ahora |
|---|---|---|
| Grave de la mezcla (< 150 Hz) que acaba en el stem del hat | −26 a −38 dB | **−47 a −60 dB** |
| Los stems juntos frente al loop | −51 a −90 dB | −79 a −87 dB |
| Disco 118, golpes kick + caja: grave del kick en su carril | 1 de 8 golpes (el resto, en la caja) | **8 de 8** (−0,1 a −1,0 dB; en la caja, −10 a −19 dB) |

HQ da exactamente lo mismo que FAST.

### 4.2 Auditoría con las pistas reales de cada instrumento (SDR del stem, dB, más es mejor; 30 loops)

| Escenario | Kick antes → ahora | Caja | Hat | Grave en el hat | Con los golpes reales (kick / caja / hat) |
|---|---|---|---|---|---|
| mezcla | 2,2 → 3,8 | 0,2 → 1,1 | 2,4 → 4,1 | −8 → −26 dB | 12,0 / 6,8 / 9,7 |
| kick+hat | 4,7 → 5,8 | 1,4 → 2,1 | 2,1 → 5,1 | −6 → −18 dB | 12,7 / 5,4 / 8,2 |
| fantasmas | 6,5 → 8,1 | 1,8 → 1,9 | −5,9 → −4,1 | 0 → −15 dB | 7,3 / 2,9 / 0,4 |
| denso | 3,7 → 7,1 | 1,1 → 3,0 | −1,6 → 1,0 | −4 → −19 dB | 12,8 / 8,6 / 6,2 |
| caja grave | 7,4 → 12,0 | 1,8 → 2,8 | −3,2 → 2,5 | +1 → −16 dB | 12,9 / 8,6 / 5,8 |

Los stems del plugin suman la mezcla a −72/−81 dB en todos los escenarios. Toms y platos, igual o
algo mejor.

### 4.3 Resto de la validación

- Detección (auditoría y GMD): **idéntica** a la ronda 6.
- Separación kick + hat con verdad exacta, capa de kick: 9,9 → 12,8 dB (semilla 0), 10,4 → 12,3 (300),
  12,2 → 14,4 (600); capa de hat: 0,6 → 4,5, 1,6 → 4,0, 4,1 → 4,2.
- Pruebas, comprobación de la interfaz (22 golpes) y carga del VST3: todo correcto.

## 5. Lo que queda

- **La detección es ahora el cuello de botella.** Con los golpes reales en vez de los detectados,
  la misma separación llega a kick 12-13 dB, caja 7-9 dB y hat 6-10 dB de SDR (ver 4.2). Cada golpe que
  no se detecta reparte su sonido entre los instrumentos que suenan en ese momento.
- **Más caja en el stem del kick en las cajas solas**: «cajas contaminadas» de 0,7-18 % a 1,8-26 % según
  escenario y semilla; sobre todo cajas fantasma que no se detectan. Antes ese sonido iba entero al
  carril del hat.
- **Análisis más lento**: 636 s frente a 157 s para los 36 minutos del GMD (unos 3 s más en un loop de
  8 s). HQ hace lo mismo que FAST en el audio (LarsNet solo interviene en las decisiones), así que en
  HQ se paga LarsNet sin ganar nada.
- Los golpes que solo ve el detector no se pueden mover sueltos: van con el golpe anterior de su tipo.
- Si cambias el tipo de un golpe a mano, su audio sigue saliendo del stem del tipo original.
- No hay pruebas de escucha.

## 6. Escuchas

En `Descargas\BeatShuffler-escuchas-ronda7` (fuera del repositorio): de cada uno de tus 8 loops, los stems de antes (recortes) y los de
ahora (continuos), por grupos (kick, caja, hat y lo que haya), en WAV estéreo a la frecuencia del loop.
Entre todos suman el loop original. Para compararlos, en Ableton con Warp desactivado.

## 7. Cómo repetirlo

```
BeatShufflerLoopTrace "<LOOPS ACUSTICOS>\<loop>.wav" <salida>      (stems "antes" y "ahora", grave por stem, suma)
BeatShufflerAudit catalog.csv <29kSamplesDrumsDataset> --secciones continua --loops 30   (BS_CONT_DET=1: variantes con el detector)
BeatShufflerAudit catalog.csv <29kSamplesDrumsDataset> --secciones cajakick,separacion --modos fast,hq --loops 30 --semilla 0|300|600
BeatShufflerGmdEval <groove> salida.md --particion test
```

Salidas: `BeatShufflerTraining\audit\continua` (todas las pruebas) y `audit\continua\final` (las de este
documento).
