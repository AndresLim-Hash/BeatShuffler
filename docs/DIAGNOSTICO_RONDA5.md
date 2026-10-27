# Ronda 5: diagnóstico de la separación y el reconocimiento (kick, caja, hi-hat)

Solo Windows. Todo lo de abajo sale de pruebas que se ejecutaron (`BeatShufflerAudit`,
secciones nuevas `diagnostico` y `oraculo`). No hay pruebas de escucha. El material de prueba
son loops sintéticos hechos con samples reales (máquinas que la red no vio al entrenar y golpes
acústicos de Zenodo), con la pista de cada instrumento por separado y la lista exacta de golpes:
así se puede medir cuánto de cada instrumento acaba en cada carril. Limitación: no es audio de
batería real tocada ni las grabaciones del usuario (ver «Material que necesito»).

## 1. Cómo se ha diagnosticado

- **Registro por etapas** (`AnalysisOptions::trace`): para cada golpe, lo que dijo la red sola,
  lo que diría el golpe por sí mismo, el grupo de golpes parecidos y su decisión, por qué tiene
  su tipo final, qué capas se buscaron (con su valor y por qué se aceptaron o no), cómo se separó,
  qué golpes sirvieron de plantilla y qué miró la búsqueda de notas fantasma.
- **Matriz de confusión por golpe real** y por nivel (cajas de 0 a −30 dB).
- **Contaminación del audio, banda a banda**: la capa del kick se descompone (mínimos cuadrados)
  en kick real + hat real + resto; «hat que queda en el kick» es la parte del hat real que acaba
  en el carril del kick (0 dB = todo, −20 dB = el 1 %).
- **Oráculo**: la separación se prueba sola, diciéndole que el golpe lleva kick y hat, con
  distintas plantillas del kick y con LarsNet. Y cada criterio de detección se mide en el golpe
  (con hat) y en el **mismo kick sin el hat** (negativos controlados), con su AUC.
- Escenarios (30 loops cada uno, uno de cada tres con golpes acústicos): `kick+hat`,
  `kick+hat-desfase` (hat de −15 a +15 ms del kick), `caja-suave` (cajas de −30 a −10 dB entre los
  hats), `fantasmas`, `mezcla`, `hats-suaves` y `stem-kick` (control de falsos positivos).
- FAST y HQ con los mismos loops.

## 2. Causas comprobadas

### A. El hi-hat dentro del ataque del kick: dos fallos distintos

**A1. Detección: en el 22–46 % de los golpes de kick + hat no se ve el hat.** El golpe se
queda entero (kick + hat) en el carril del kick. No es una separación mala: es que no se separa.

| Golpes kick + hat (FAST) | Separados | Hat no visto (queda en el kick) |
|---|---|---|
| kick+hat | 53 | 29 |
| kick+hat-desfase | 64 | 34 |
| caja-suave | 90 | 82 |
| fantasmas | 71 | 49 |
| mezcla | 49 | 20 |

**Por qué unos sí y otros no (patrón reproducible en los cinco escenarios).** Con el hat al mismo
nivel, decide **cuánto agudo propio tiene el kick** (5–16 kHz, primeros 25 ms, frente al del hat):

| | Agudo del kick frente al del hat | Parecido del agudo con el hat limpio |
|---|---|---|
| Se separan | de −22 a −6 dB (kick con poco agudo, tipo 808) | 0,82–0,99 |
| No se separan | de −9 a +8 dB (kick con clic o ruido agudo, acústico o tipo 909) | 0,61–0,72 |

El criterio que decide si hay un hat debajo de un kick compara el agudo del golpe con el de los
hats limpios de la grabación y exige un parecido de 0,8. El agudo propio del kick lo deforma y el
hat se descarta. Se probó (y se descartó con datos) mirar más tarde (15–45 ms: el agudo de esos
kicks sigue igual de fuerte) y bajar el parecido exigido (0,7 o 0,6: más hats vistos, pero los
hats inventados en kicks solos suben del 6 % al 15 %).

**A2. Separación: cuando el hat sí se ve, la mayor parte se queda en el kick.** En los golpes
separados queda entre −1,7 y −7 dB del hat en el kick (entre el 20 % y el 70 % de su energía).
Causa: la plantilla del kick (el modelo de cómo suena) se hace con los golpes de kick «limpios»…
que en realidad llevaban un hat que no se vio (A1): **del 56 % al 99 % de las plantillas de kick
llevaban un hat dentro**. Con esa plantilla, la separación cree que el hat es parte del kick.

Comprobado con el oráculo (sabiendo que hay kick y hat):

| Separación del kick | Hat que queda en el kick | Agudo del kick conservado |
|---|---|---|
| Plantilla de kick contaminada (lo que hacía el plugin) | de −0,1 a −3 dB (casi nada se quita) | intacto |
| Plantilla de kicks solos (limpia; solo loops con kicks solos) | de −13 a −16,5 dB (−2,7 dB con el hat desfasado) | −0,3 a −1,5 dB |
| Kick = todo lo que no es el hat (hat ajustado con sus golpes limpios) | de −12 a −22,5 dB | −2 a −4 dB |
| LarsNet, pista de kick | de −12 a −24 dB | **−19 a −26 dB** (se come el clic) |
| LarsNet, golpe menos pista de hat | de −2 a −3,6 dB | −1 a −11 dB |

**FAST y HQ dan exactamente lo mismo** en todos estos escenarios: comparten detección,
clasificación y separación con plantillas (desde la ronda 4, HQ solo usa LarsNet para kick +
caja). Es una causa común.

### B. Cajas suaves que suenan en el carril del hat

**B1. El detector no ve la mayoría de las cajas suaves, y su sonido se queda dentro del trozo
anterior, casi siempre un hat.** Un trozo va de su inicio al siguiente: si la caja no se detecta,
suena cada vez que suena ese hat. Eso es exactamente «golpes de caja en el carril del hat que no
aparecen en el de la caja».

| Cajas solas (caja-suave, FAST) | −6/−12 dB | −12/−18 dB | −18/−24 dB | −24/−30 dB |
|---|---|---|---|---|
| Las ve el detector | 55 % | 74 % | 53 % | 32 % |
| Salen como caja | 64 % | 56 % | 30 % | 16 % |
| Salen como hat | 0 % | 12 % | 15 % | 16 % |
| No vistas: su audio dentro de un trozo de hat | 2 de 5 | 7 de 11 | 9 de 25 | 14 de 25 |

En `fantasmas`, de las no vistas, 23 de 30 (−18/−24 dB) y 39 de 49 (−24/−30 dB) quedan dentro
de un hat.

**B2. Cuando se ven, la red las llama hat** en un 5–16 %: en el trozo de una caja suave suena,
sobre todo, la cola del hat anterior. La red mira el sonido entero del trozo (normalizado), no
lo que el golpe añade; y se entrenó con loops donde los golpes iban de −7 a 0 dB entre sí, casi
sin cajas fantasma. Además, la regla que recupera notas fantasma (paso 2b) excluye a propósito
los golpes ya etiquetados como hat, y la búsqueda de fantasmas que el detector no vio las
rechaza por «timbre lejos de la caja» (otra vez: el timbre del trozo lo domina la cola del hat).

## 3. Qué parte de la arquitectura lo provoca

1. **Un golpe = un trozo con un tipo principal y, como mucho, dos capas añadidas por reglas.** Lo
   simultáneo (kick + hat) se decide con una prueba aparte que falla con kicks de agudo propio.
2. **Las plantillas se hacen con golpes que «parecen» limpios**, sin comprobar que lo sean: los
   fallos de A1 contaminan las plantillas y producen A2.
3. **El análisis de cada golpe mira el sonido entero del trozo, no la energía nueva** que aporta
   el golpe: un golpe suave junto a otro fuerte se confunde con él (B1, B2).
4. **LarsNet** (red entrenada con 10 baterías acústicas) separa bien graves de caja, pero su pista
   de hat se queda el clic del kick y su pista de kick pierde 19–26 dB de agudo: no sirve para el
   problema A tal cual.

## 4. Por qué no se resolvió en las dos rondas anteriores

Se ajustaban umbrales y criterios mirando el resultado final (qué carril, cuánto SDR), sin ver en
qué etapa se torcía cada golpe. Dos causas quedaban escondidas: que **muchas veces el hat ni
siquiera se probaba** (en muchos loops el hat no tenía dos golpes «seguros» de referencia: la red
pedía 0,6) y que **las plantillas del kick ya llevaban el hat** (la separación «funcionaba»,
pero contra un kick que incluía el hat). Ninguna de las dos se ve sin el registro por etapas y
sin medir con las pistas por separado.

## 5. Cambios (cada uno con su prueba)

| Cambio | Hipótesis | Resultado medido (mismos loops) | Decisión |
|---|---|---|---|
| **Kick = todo lo que no es el hat** cuando sobre un kick (o tom) solo hay agudos: el hat se ajusta con sus golpes limpios en 5-16 kHz y el kick se queda el resto, en vez de usar la plantilla del kick (`LayerSeparator::separate`, `lowAsResidual`), con un tope al nivel del hat (1,5 veces el de sus golpes limpios) | A2: la plantilla contaminada del kick se queda el hat | Hat que queda en el kick, golpes separados: de −1,7/−7 dB a −11/−16 dB; energía aguda de la capa de kick a ±2 dB de la del kick real (por mínimos cuadrados, −1/−4 dB de su clic); grave: ver la fila del corte a 250 Hz; las detecciones no cambian (ni más ni menos falsos) | **Adoptado**, con la comprobación de abajo |
| …**solo si el resto suena como el kick** (parecido por debajo de 5 kHz con la plantilla del kick ≥ 0,4; si no, la separación de antes) | El cambio anterior subió la caja en el stem de kick en `fantasmas` de −43,7 a −14,8 dB. Registro golpe a golpe: 4 cajas fuertes con hat que **ya** se clasificaban como kick + hat (red: kick 0,54, caja 0,22); con «kick = resto», la caja entera al kick (antes, la plantilla del kick la mandaba al hat: tampoco bien) | Parecido del resto con el kick: kicks reales, mediana 0,91-0,99 (p5 0,36-0,95); esas cajas, 0,15-0,17. Con 0,4: caja en el stem de kick −14,8 → −43,7 dB, SIR caja 18,4 → 30,4 dB; kick + hat sin cambios. Con 0,5 se pierde algo en `mezcla` | **Adoptado** (0,4) |
| …y **el agudo no se queda nada por debajo de 250 Hz** cuando el kick es el resto | La tabla por bandas mostraba que el kick perdía grave (sub −1,1 dB) y la capa del hat se lo llevaba: la plantilla del hat tiene algo de energía ahí | `kick+hat` (semilla 300): grave del kick conservado −1,1 → 0,0 dB, SDR capa de kick 9,3 → 10,4 dB, capa de hat 0,1 → 1,6 dB; semilla 0 igual o mejor; `mezcla` −0,1 dB (ruido de la medida) | **Adoptado** |
| Solo en el ataque (primeros 70 ms + 30 ms de fundido) en vez de todo el golpe | La fuga venía de fantasmas no detectadas en la cola del kick | Sin efecto (−14,8 dB igual): la hipótesis era falsa; la causa real es la de la fila anterior | Descartado |
| Plantilla robusta de la caja para separar (palmas, aro): en cada frecuencia y momento, un valor bajo (percentil 30) de todos sus golpes, normalizados por su cuerpo (`buildBodyTemplate`) | A2 para la caja: la caja casi siempre suena con un hat y su plantilla «limpia» lo lleva dentro | Caja + hat bien separados: caja-suave 12 → 31 %, fantasmas 5 → 40 %, mezcla 19 → 26 %. **Pero** (registro golpe a golpe): kick inventado en cajas solas 2,1 → 3,1 % (semilla 300) y 2,2 → 4,7 % (semilla 0); cajas solas con un hat inventado 2,3 → 9,3 % (`caja-suave`, −12/−18 dB); en el loop sintético de la prueba de interfaz, hat inventado en las 4 cajas. Causas: el percentil también rebaja el ruido de los bordones (cambia de golpe a golpe) y las colas de otros golpes (un hat abierto anterior a −17 dB), y ese sobrante se mide como un hat nuevo | **Descartado**: pasa agudos de caja y colas al carril del hat (justo el problema B). Se probaron tres correcciones (plantilla normal para el kick bajo la caja; percentil con el espectro suavizado; solo por encima de 2 kHz): cada una arreglaba un caso, ninguna la causa (la prueba mide la energía del trozo, no la nueva). Se queda solo en la búsqueda de notas fantasma escondidas (separador propio) |
| **Notas fantasma escondidas** (`LayerSeparator::hiddenHits` + paso 2b-a2): dentro de cada golpe se quita su propio sonido (su plantilla) y, si lo que empieza a sonar después se parece a la caja más que a nada (parecido ≥ 0,75, volumen −30 a −6 dB de la caja), es una nota fantasma y el golpe se corta ahí | B1: la caja suave se queda dentro del trozo del hat | Cajas suaves como caja: de 4 a 6 puntos más según el nivel (caja-suave −24/−30 dB: 16 → 22 %; fantasmas −18/−24 dB: 43 → 49 %); notas fantasma encontradas 50,0 → 57,2 %, como caja 42,8 → 50,0 %. Coste: trozos falsos en `fantasmas` 7,3 → 8,7 % (F1 73,8 → 73,6) y hats tomados por caja en `fantasmas` 0 → 1,2 % (3 de 240) | **Adoptado** (mejora modesta, con su coste) |
| Bajar el parecido exigido al hat (0,7 / 0,6) | A1 | Hats algo más vistos, pero hats inventados en kicks solos del 6 al 15 % | Descartado |
| Mirar el hat más tarde (15-45 ms) | A1: el agudo del kick se apaga antes | El agudo de esos kicks sigue igual de fuerte; no cambia nada | Descartado |
| Plantilla robusta también para el kick (y medir el agudo «que sobra») | A1 + A2 | Peor detección del hat sobre el kick (de 53 a 31-47 golpes) | Descartado |
| Ajuste conjunto kick robusto + hat como segundo criterio | A1 | Apenas más hats vistos; falsos en kicks solos del 5,9 al 8,8 % | Descartado |
| Suelo espectral en vez de proyección para el nivel del hat | Menos agudo del kick perdido | Conserva 1-2 dB más de agudo del kick pero deja 4 dB más de hat | Descartado (prioridad: el hat fuera del kick) |
| Referencias de hat con menos seguridad de la red (0,4 en vez de 0,6), con o sin filtros | A1: muchas veces el hat no se prueba | Bastantes más hats vistos (caja-suave 90 → 121, fantasmas 71 → 89) con los mismos falsos, **pero** en kicks con mucho agudo propio el kick pierde ~6 dB de agudo (medido directamente en la capa) | Descartado por ahora; es el primer experimento con tus archivos |

Además, el analizador puede registrar ahora lo que pasa en cada etapa (`AnalysisOptions::trace`,
sin efecto en el plugin) y la auditoría tiene las secciones `diagnostico` (matriz de confusión,
etapa a etapa, por qué falla cada golpe) y `oraculo` (separación sabiendo qué suena, criterios de
detección con negativos controlados). Son la base para las próximas iteraciones.

## 6. Antes / después (ronda 4 frente a esta ronda, mismos loops)

«Antes» es el código de la ronda 4 (commit `5f2695a`); «después», el de esta ronda. Los ajustes se
hicieron con los loops de la semilla 0; la semilla 300 son loops que no se usaron para ajustar
nada (validación). **FAST y HQ dan lo mismo en todas estas tablas** salvo donde se indica.

### 6.1 El hi-hat dentro del ataque del kick (A)

Golpes de kick + hat **separados**: cuánto hat real queda en el carril del kick (0 dB = todo,
−10 dB = el 10 %, −20 dB = el 1 %). Diagnóstico por etapas, semilla 0:

| Escenario | Golpes separados | Hat que queda en el kick: antes → después | Agudo de la capa de kick frente al del kick real (después) | Graves del kick conservados (después) |
|---|---|---|---|---|
| kick+hat | 53 | −3,0 → **−14,2 dB** | −1,6 dB | 0,0 dB |
| kick+hat-desfase | 64 | −1,9 → **−11,1 dB** | +1,1 dB | 0,0 dB |
| caja-suave | 90 | −2,3 → **−15,4 dB** | −0,4 dB | 0,0 dB |
| fantasmas | 71 | −1,7 → **−11,0 dB** | −0,5 dB | 0,0 dB |
| mezcla | 49 | −7,0 → **−15,8 dB** | +2,3 dB | −0,1 dB |

La columna del agudo mide la energía de 5-16 kHz de la capa de kick frente a la del kick real:
cerca de 0 dB quiere decir que el kick conserva su clic y que lo que había de más (el hat) se ha
ido. Valores positivos: aún queda algo de hat. La descomposición por mínimos cuadrados da un agudo
del kick «conservado» de −1 a −4 dB, pero esa medida es inestable cuando el agudo del kick y el
del hat se parecen; la de energía es directa.

**Lo que no cambia (A1):** los golpes en los que el hat **no se detecta** siguen igual (29, 34,
82, 49 y 20 en esos escenarios): ahí el hat sigue entero en el kick. Ver «Limitaciones».

Separación medida con las pistas reales, **semilla 300 (validación)**:

| | Antes | Después |
|---|---|---|
| `kick+hat`: SDR de la capa de kick / ataque (10 ms) / capa de hat | 8,7 / 7,9 / −0,6 dB | **10,4 / 9,4 / 1,6 dB** |
| `kick+hat`: hat en el kick frente al propio kick, banda 2-6 kHz / 6-20 kHz | −2,2 / +6,6 dB | −5,6 / +1,5 dB |
| `kick+hat`: grave del kick conservado (sub / grave) | −0,5 / −0,4 dB | 0,0 / −0,3 dB |
| `mezcla`: SDR capa de kick / ataque / capa de hat | 4,7 / 5,0 / 1,2 dB | 5,5 / 5,7 / 2,0 dB |
| `caja-grave`: SDR capa de kick / ataque / capa de hat | 8,6 / 9,2 / −5,7 dB | 8,7 / 9,4 / −5,4 dB |
| Stem de kick, SIR del hat (`caja-grave` / `mezcla` / `fantasmas`) | 22,4 / 12,7 / 23,8 dB | 23,7 / 14,4 / 26,9 dB |
| Stem de kick, SIR de la caja (`caja-grave` / `mezcla` / `fantasmas`) | 16,3 / 14,5 / 30,4 dB | 16,3 / 14,2 / 30,4 dB |
| Caja en el stem de kick, cajas solas (`fantasmas`) | −43,7 dB | −43,7 dB |
| Kick inventado en cajas solas (`caja-grave` / `mezcla` / `fantasmas`) | 5,0 / 2,0 / 2,1 % | 5,0 / 2,0 / 2,1 % |

### 6.2 Cajas suaves en el carril del hat (B)

Cajas solas, diagnóstico por etapas (semilla 0, FAST):

| Escenario, nivel de la caja | Golpes | Salen como caja: antes → después | Salen como hat (antes = después) | Sin trozo propio: antes → después |
|---|---|---|---|---|
| caja-suave −12/−18 dB | 43 | 55,8 → 60,5 % | 11,6 % | 25,6 → 20,9 % |
| caja-suave −18/−24 dB | 53 | 30,2 → 34,0 % | 15,1 % | 49,1 → 45,3 % |
| caja-suave −24/−30 dB | 37 | 16,2 → 21,6 % | 16,2 % | 64,9 → 59,5 % |
| fantasmas −18/−24 dB | 80 | 42,5 → 48,8 % | 11,2 % | 38,8 → 32,5 % |
| fantasmas −24/−30 dB | 81 | 35,8 → 39,5 % | 4,9 % | 54,3 → 50,6 % |

Detección (sección `deteccion`, 30 loops por escenario):

| | Antes | Después |
|---|---|---|
| Notas fantasma encontradas / reconocidas como caja | 50,0 / 42,8 % | **57,2 / 50,0 %** |
| `fantasmas`: golpes encontrados / trozos falsos / F1 | 84,8 / 7,3 % / 73,8 | 86,6 / **8,7 %** / 73,6 |
| Caja: precisión / recall / F1 | 76,1 / 57,3 % / 65,4 | 75,0 / 58,3 % / 65,6 |
| Hat cerrado: precisión / recall / F1 | 92,2 / 72,0 % / 80,8 | 92,2 / 71,8 % / 80,7 |
| Kick + hat a la vez: hat reconocido / kicks solos con hat inventado | 66,3 / 0,0 % | 66,3 / 0,0 % |
| Resto de escenarios (`mezcla`, `kick+hat`, `reverb`, `denso`, `percusion`, stems) | | iguales (±0,2) |

Lo que significa: se recuperan cajas suaves que antes no tenían trozo (su sonido iba dentro del
hat anterior). El precio son algunos trozos falsos más en `fantasmas` (+1,4 puntos), así que el
F1 total no sube. **Las cajas suaves que sí se detectan y la red llama hat (B2) no cambian**: ese
es el siguiente problema a atacar (ver plan, E3).

### 6.3 Pruebas

- Pruebas del motor (`BeatShufflerTests`): 132 comprobaciones, TODO CORRECTO.
- Interfaz (`BeatShufflerUICheck`): 47 comprobaciones, TODO CORRECTO. El loop sintético de la
  prueba se analiza igual que en la ronda 4 (22 golpes, mismos tipos).
- Carga del VST3 (`BeatShufflerLoadCheck`): TODO CORRECTO.

## 7. ¿Cambiar de modelo de IA? Evaluación

Lo que hay ahora, por etapas:

| Etapa | Qué es | Problema medido |
|---|---|---|
| Detección de golpes | Detector de inicios propio (flujo espectral) | No ve la mitad de las cajas de −18 a −30 dB junto a hats (B1) |
| Clasificación | Red pequeña (perceptrón, 110 rasgos hechos a mano) por trozo, entrenada con golpes sueltos y loops de 3-7 sonidos a −7..0 dB entre sí | Mira el trozo entero: un golpe suave junto a otro fuerte se confunde con él (B2); pocas cajas fantasma en el entrenamiento |
| Capas (lo simultáneo) | Reglas sobre la red + pruebas con plantillas de la propia grabación | Falla con kicks de agudo propio y cuando faltan golpes limpios de referencia (A1) |
| Separación FAST | NMF con plantillas fijas de la propia grabación + máscaras de Wiener | Bien con plantillas limpias; con plantillas contaminadas el hat se queda (A2) |
| Separación HQ | LarsNet (U-Net por instrumento, STFT de 93 ms, entrenada con 10 baterías acústicas de StemGMD) | Separa bien kick de caja; con hats se come el clic del kick (−19 a −26 dB) |

Alternativas (lo que sé y lo que no):

| Opción | Qué resolvería | Coste / riesgo | Cómo se compararía |
|---|---|---|---|
| **Mantener la separación con plantillas de la grabación** (FAST), con plantillas comprobadas y «kick = todo lo que no es hat» | A2: medido, el hat que queda en el kick baja de −2 a −15 dB | Ninguno nuevo; ya implementado | Ya comparado (sección 5) |
| **Detector de golpes por instrumento aprendido** (red que, trama a trama, dice «aquí empieza un kick / una caja / un hat», varios a la vez), entrenado con nuestros datos: loops con golpes simultáneos, desfases y cajas fantasma de −35 a −10 dB, sobre la energía **nueva** de cada golpe | A1 y B a la vez: separa «qué suena» de «cómo se separa». Es lo que hacen los sistemas de transcripción de batería (ADT) actuales | Trabajo grande: generar datos, entrenar fuera del plugin, portar a C++ (como LarsNet). CPU: pequeña si es una red convolucional ligera | Mismas secciones `diagnostico` y `oraculo`: matriz de confusión por nivel, hats vistos con ≤ 5 % de falsos, cajas suaves encontradas |
| **ADTOF** (Zehren et al., CRNN entrenada con 359 h de música real, 5 clases; licencia CC BY-NC-SA, solo uso no comercial) | Referencia externa de detección para comparar | Python/TensorFlow; entrenado con mezclas de canciones, no con loops de samples; no separa audio | Correrlo fuera del plugin sobre los mismos loops y comparar F1 por instrumento y nivel (necesita descargarlo: te pediría permiso) |
| **Onsets & Frames Drums** (Magenta, E-GMD: 444 h, 43 kits, con velocidad) | Detección con velocidad (cajas suaves) | Sus autores dicen que generaliza mal a grabaciones reales; TensorFlow | Igual que ADTOF |
| **Separadores más grandes** (HT-Demucs, MDX23C, BS-RoFormer entrenados con StemGMD; «DrumSep» de la comunidad) | Separación de mezclas sin golpes limpios | Cientos de MB, lentos en CPU, entrenados con baterías acústicas; los pesos de DrumSep no tienen disponibilidad clara. Mismo riesgo que LarsNet con el clic del kick | Con la sección `oraculo` (hat que queda en el kick y agudo del kick conservado) antes de integrar nada |

**Recomendación.** No cambiar el separador por otro modelo grande: el oráculo muestra que,
cuando se sabe qué suena, **las plantillas de tu propia grabación separan mejor que LarsNet**
(quitan el hat igual o mejor y conservan el clic del kick), porque son exactamente tus sonidos.
El punto débil es **saber qué suena en cada golpe** (detección). Ahí sí recomiendo un modelo
nuevo: un detector por instrumento aprendido, entrenado con nuestros datos (con golpes
simultáneos y suaves) y que mire la energía nueva de cada golpe, separado de la separación.
Antes de entrenarlo, comparar ADTOF como referencia externa (offline, con tu permiso).

## 8. Material que necesito de ti

Todo en WAV de 24 bits, 44,1 o 48 kHz, sin efectos en el master. Para cada caso, **la mezcla y
las pistas por separado** (exportadas del mismo proyecto, misma duración, empezando en 0), y el
MIDI si lo hay. Las pistas separadas son las que permiten medir de verdad cuánto hat queda en el
kick con tus sonidos; la mezcla sola solo permite ver errores de detección.

| # | Qué preparar | Para qué hipótesis |
|---|---|---|
| 1 | **El caso real que te falla**: el audio exacto que grabaste en el plugin, y una captura de los carriles (o la lista: compás y tiempo) de 3-4 golpes donde el kick lleva hat y 3-4 donde está limpio | Confirmar que tu fallo es A1 (hat no detectado) o A2 (hat detectado pero no quitado) con el registro por etapas |
| 2 | **Patrón programado** en tu DAW con tus samples, 120 BPM, 4 compases: kick en cada negra + hat cerrado en cada corchea, **hat siempre a la misma velocidad**. Mezcla + pista de kick + pista de hat + MIDI | El caso más difícil (hat igual en todos los kicks); mide A1 y A2 con tus sonidos |
| 3 | El mismo patrón con **velocidad del hat variable** (±20) | Ver si con variación se detecta mejor (lo esperado por los datos) |
| 4 | El mismo patrón **sin hats sobre los kicks** (solo en contratiempos) | Control: kick limpio; da la plantilla limpia y mide falsos positivos |
| 5 | Repetir 2 con **tres kicks distintos**: uno tipo 808 (poco agudo), uno acústico con clic de maza y uno tipo 909 | Comprobar el patrón medido: falla con kicks de agudo propio |
| 6 | **Cajas fantasma**: caja en 2 y 4 + cajas en semicorcheas a velocidad 20, 40 y 60, entre hats a corcheas. Mezcla + pista de caja + pista de hat + MIDI. Si tu instrumento tiene capas de velocidad, que sean golpes suaves de verdad (no la misma muestra bajada de volumen) | B1 y B2 con golpes suaves reales (mi prueba usa la misma muestra más baja, que no es igual) |
| 7 | (Opcional) Una grabación de batería **tocada** (acústica o electrónica) de 8 compases con su MIDI | Validar con interpretación humana (desfases y dinámicas reales) |

El punto 7 ya está cubierto en parte: con tu permiso descargué el **Groove MIDI Dataset con
audio** y lo usé para validar la detección (sección 11). No tiene pistas separadas, así que los
puntos 1-6 siguen haciendo falta para medir la contaminación del audio con tus sonidos.

## 9. Plan de experimentos (con criterio de aceptación)

Mismos casos guardados como referencia (`BeatShufflerAudit --secciones diagnostico,oraculo`,
semillas fijas; tus archivos cuando lleguen). Cada experimento cambia una sola cosa.

| # | Hipótesis | Experimento | Se acepta si |
|---|---|---|---|
| E1 | Con tus sonidos, el fallo es A1/A2 como en las pruebas | Tus archivos 1-5 por `diagnostico` (con pistas: `oraculo`) | El registro explica ≥ 90 % de los golpes que fallan |
| E2 | Un detector aprendido por instrumento ve el hat bajo el kick | Entrenar y medir en `oraculo` (negativos controlados) | Hats vistos ≥ 90 % con ≤ 5 % de falsos en los cinco escenarios y en tus archivos. **Hecho (`docs/DETECTOR_E2.md`): no se cumple** (82 % en el GMD, 66 % en la auditoría, 0 % de falsos); sí mejora mucho las cajas suaves |
| E3 | La energía nueva distingue la caja suave del hat (y la cola de un golpe anterior de un golpe nuevo: es lo que hizo fallar la plantilla robusta de la caja) | Clasificar el sobrante (plantillas) o con el detector aprendido | Cajas de −18 a −30 dB como caja ≥ 70 %; hats convertidos en caja ≤ 2 %; cajas solas con un hat inventado ≤ 2 % |
| E4 | No hay regresiones | `deteccion`, `cajakick`, `separacion`, `hats`, `sensibilidad`, pruebas del motor e interfaz | Ninguna medida peor que ahora fuera de su margen de ruido |
| E5 | FAST y HQ coherentes | Todo lo anterior en los dos modos | Mismas detecciones; HQ solo cambia kick + caja |

No se acepta una mejora que reduzca detecciones, quite golpes o pase el problema a otro carril
(por eso cada tabla mide también los falsos y los golpes perdidos).

## 10. Limitaciones (lo que no está resuelto)

- **A1 sigue igual**: en el 22-46 % de los golpes de kick + hat el hat no se detecta y se queda
  entero en el kick (kicks con clic o ruido agudo propio). Ninguna variante probada lo mejoró sin
  inventar hats en kicks solos. En batería tocada (sección 11) es aún más claro: hat encontrado
  en el 53,6 % de los casos sobre un kick y en el 41,8 % sobre una caja. Necesita el detector
  aprendido (E2) y tus archivos (E1).
- **B1 apenas mejora en batería real**: el 92 % de las cajas fantasma (velocidad 1-31) sigue sin
  encontrarse y el 27,5 % suena en el carril del hat (antes, 30,9 %).
- **B2 sigue igual** en los loops sintéticos: las cajas suaves que sí se detectan y la red llama
  hat (5-16 % según el nivel) no cambian. En batería real casi no pasa (1,8 %). La causa está
  medida (la red mira el trozo entero, no lo que añade el golpe); la solución es E3.
- **Platos**: en batería real casi no se reconocen (5,9 %) y acaban sobre todo en el carril del
  hat (sección 11).
- **Las notas fantasma recuperadas son una mejora modesta** (+4 a +6 puntos de cajas suaves como
  caja) y traen 1,4 puntos más de trozos falsos en `fantasmas`.
- **Agudo del kick:** la capa de kick conserva la energía aguda del kick real (de −1,6 a +2,3 dB
  según el escenario), pero la descomposición por mínimos cuadrados le da de −1 a −4 dB menos de
  su propio clic. Es lo que cuesta quitar el hat; no lo he podido comprobar de oído.
- **Pequeños empeoramientos medidos:** SIR de la caja en el stem de kick en `mezcla`, −0,2/−0,3 dB;
  en `stem-caja` (semilla 0) la caja que acaba en el stem de kick pasa de −80,7 a −59,5 dB
  (prácticamente nada en los dos casos).
- **Material:** la separación se midió con loops sintéticos hechos con samples reales (las
  cajas suaves son la misma muestra más baja). La detección se validó además con batería tocada
  de verdad (sección 11), pero sin pistas separadas. No hay pruebas con tus grabaciones ni
  pruebas de escucha.

## 11. Validación con batería tocada de verdad (Groove MIDI Dataset con audio)

**Material.** Groove MIDI Dataset v1.0.0 (Magenta; Gillick, Roberts, Engel, Eck y Bamman,
*Learning to Groove with Inverse Sequence Transformations*, ICML 2019; licencia CC BY 4.0):
interpretaciones de 10 bateristas tocadas en un Roland TD-11, con el audio del módulo y el MIDI
exacto de cada golpe (con su velocidad). Descargado de la web de Magenta (5.111.599.714 bytes,
MD5 comprobado), en carpetas propias fuera del repositorio. **La red nunca ha visto este audio**
(se entrenó con otros samples), así que todo el dataset sirve de validación.

**Método** (`BeatShufflerGmdEval`, herramienta nueva en `tests/GmdEval.cpp`). Todas las
interpretaciones en 4/4 con audio: 855 con al menos un compás entero, 1.121 trozos de 8 compases
(como los que graba el plugin; dos por interpretación como mucho), 216 minutos de audio. Cada
trozo se analiza igual que en el plugin y cada golpe detectado se compara con las notas del MIDI
(±50 ms, uno a uno por instrumento). La misma herramienta se compiló con el analizador de la
ronda 4 (commit `5f2695a`) y con el de esta ronda. Audio y MIDI están bien alineados: error
mediano de posición de 0,1 a 2 ms. **FAST y HQ dan exactamente la misma detección** (medido en
la partición de test, 142 trozos).

| Instrumento | Golpes reales | Recall ronda 4 → 5 | Precisión ronda 4 → 5 | F1 ronda 4 → 5 |
|---|---|---|---|---|
| Kick | 19.409 | 87,2 → 87,2 % | 87,5 → 87,5 % | 87,3 → 87,3 |
| Caja | 30.344 | 57,0 → **58,6 %** | 96,9 → 96,6 % | 71,8 → **73,0** |
| Hat | 35.394 | 65,7 → 65,7 % | 83,4 → 83,4 % | 73,5 → 73,5 |
| Tom | 7.729 | 76,1 → 76,2 % | 83,6 → 83,4 % | 79,7 → 79,6 |
| Platos | 9.121 | 5,9 → 5,9 % | 86,3 → 86,3 % | 11,1 → 11,1 |

**Problema A en batería real: confirmado, y es el más grande que queda.** El hat se encuentra
en el 80,7 % de los casos cuando suena solo, pero solo en el **53,6 %** cuando suena con un kick
(9.219 golpes) y en el **41,8 %** cuando suena con una caja (7.205). De los hats no encontrados,
en el 29,5 % lo único detectado en su sitio (±30 ms) es el kick y en el 30,3 % la caja: el hat
va dentro de ese golpe, así que **su sonido va al carril del kick o de la caja**. Es A1 (detección), igual que en los loops sintéticos, y esta
ronda no lo cambia (mismo 53,6 %). El kick sí se encuentra cuando lleva hat (95,8 %).

**Problema B en batería real: es sobre todo B1 (detección), no B2.** Cajas por velocidad del MIDI:

| Velocidad | Cajas | Encontradas como caja, ronda 4 → 5 | Suenan en el carril del hat (no encontradas, dentro de un trozo de hat), ronda 4 → 5 | En el carril del kick, ronda 5 | Tomadas por un hat que no existe |
|---|---|---|---|---|---|
| 1-31 (fantasmas) | 6.745 | 5,1 → **8,5 %** | 30,9 → **27,5 %** | 18,3 % | 1,8 % |
| 32-63 | 8.918 | 38,0 → **41,0 %** | 11,1 → **9,4 %** | 8,7 % | 0,6 % |
| 64-95 | 4.685 | 87,7 → 87,8 % | 0,6 → 0,6 % | 2,6 % | 0,2 % |
| 96-127 | 9.996 | 94,5 → 94,5 % | 0,3 → 0,3 % | 1,3 % | 0,1 % |

(El resto de las cajas no encontradas queda dentro de otro trozo de caja, que sería su carril,
o en ningún trozo, entre dos golpes recortados.)

Lo que significa:

- **Es exactamente tu síntoma B**: casi un tercio de las cajas fantasma suena en el carril del
  hat, y casi una de cada cinco en el del kick, porque **el detector no ve el golpe** y su
  sonido se queda en el trozo anterior. Que la red llame hat a una caja suave detectada (B2)
  casi no pasa con esta batería (1,8 %).
- **Esta ronda mejora algo B1** (+3,4 puntos de fantasmas encontradas y −3,4 puntos en el carril
  del hat), con 89 cajas falsas más en 216 minutos (precisión 96,9 → 96,6 %). Pero es poco: el
  92 % de las fantasmas sigue sin encontrarse.
- **Prioridades del plan:** en batería real, lo que más pesa es **ver los golpes que suenan
  encima o justo después de otro** (hat sobre kick o caja, fantasmas tras un hat). Es E2 (el
  detector aprendido por instrumento, mirando la energía nueva), y pasa por delante de E3.

**Hallazgo nuevo, fuera de lo que pediste: los platos.** Ride y crash se encuentran en el 5,9 %
de los casos. Donde suena un plato no encontrado se detectó un hat (35,5 %), un kick + hat
(11,9 %), un kick (19,0 %) o una caja (11,5 %): **los platos acaban sobre todo en el carril del
hat**. De ahí salen, según esa cuenta, unos 3.000 de los 4.642 hats falsos.

**Lo que este material no puede medir:** no trae pistas separadas (no sirve para medir cuánto
hat queda en el kick, problema A2), es una sola marca de batería electrónica y la herramienta
analiza trozos de 8 compases, no grabaciones enteras.

Las salidas completas están en `BeatShufflerTraining\audit\r5gmd` (`fast2_r4.md`, `fast2_r5.md`,
`fast_test_*.md`, `hq_test_*.md`). Para repetirlo:
`BeatShufflerGmdEval <carpeta groove> salida.md --particion todas --compases 8 --trozos 2`.

