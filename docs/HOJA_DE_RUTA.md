# Hoja de ruta

Noviembre de 2026, tras la auditoría de código. El orden importa: cada fase da lo que necesita la siguiente.

## Dónde estamos

| Medida | Ahora | Techo o meta |
|---|---|---|
| Stems HQ en IDMT (kick / caja / hat, SDR dB) | 21,2 / 8,5 / 8,7 | Techo de máscara ideal: 24,0 / 12,5 / 13,0 |
| Stems HQ en StemGMD (kick / caja / hat / tom) | 27,2 / 23,7 / 5,2 / 15,7 | Techo: 27,8 / 24,5 / 6,6 / 15,7 |
| Hat encontrado bajo la caja, batería tocada | 66 % | Meta: 85 % |
| Hat que se queda en la pista de la caja, batería tocada | 63 % | Meta: menos de 35 % |
| Detección GMD (F1 kick / caja / hat / tom / platos) | 88,7 / 83,5 / 86,9 / 84,7 / 50,9 | Meta en platos: 65 |
| Fills que "parecen reales" (auditoría automática, K+S+H) | 59 % | Meta: 75 %, y tu nota al escuchar |

El mayor hueco está en **caja y hat con batería real**. StemGMD casi toca su techo, pero son kits sampleados: no enseñan lo que pasa con micros reales y sangrado. Por eso lo más valioso ahora no es más código, sino material real.

## Diciembre: segundo oído, sin entrenar

El análisis une ahora sus golpes con los que oye la red ADTOF en la mezcla entera. Medido con material que no se usó para elegir las reglas ([SEGUNDO_OIDO.md](SEGUNDO_OIDO.md)):

| F1, antes → después | Kick | Caja | Hat |
|---|---|---|---|
| 7 mezclas tuyas | 90,4 → 94,5 | 85,5 → 93,9 | 81,8 → 92,8 |
| Batería tocada (Groove) | 89,5 → 94,1 | 80,7 → 82,0 | 85,4 → 91,1 |
| 48 cajas de ritmos | 76,0 → 78,9 | 80,1 → 84,5 | 91,5 → 92,3 |

En el Groove los platos pasan de 0,5 a 93,5 y los toms de 88,8 a 92,7. Empeoran los hats de pedal bajo un ride, las cajas muy flojas y los hats de algunas máquinas.

Esto encuentra más golpes, pero no los separa mejor: una caja recuperada bajo un kick puede sonar floja. Lo que sigue, por orden y cuando des tu sí:

1. **JUCE 9: hecho** (27 de diciembre). El sonido no cambia ([comparación](AUDITORIA_CODIGO.md#paso-a-juce-9-27-de-diciembre)). No mejora el reconocimiento.
2. **Beat This!** para el tempo, **Bungee** para los huecos al bajar el tempo y **CLAP**.
3. **Separador nuevo** guiado por los golpes detectados. Es lo que arreglaría las cajas flojas, y necesita tu material (fase 3).

## Diciembre: la interfaz de la familia

BeatShuffler lleva ya el estilo de Reanima y apeSCape: los mismos colores y letra, modo noche y modo día (sustituyen a los cuatro temas), tour de bienvenida, guía rápida sobre la ventana, guía de cada sección y dos manuales en PDF que se abren desde el botón **?**. Falta que lo uses tú: ninguna prueba dice si se entiende a la primera.

## Fase 1: escuchar lo que hay (tú, una o dos sesiones)

Sin esto todo lo demás va a ciegas: hasta hoy nada se ha escuchado.

1. Instala la versión limpia y prueba en Ableton con loops que conoces. Comprueba también arrastrar un clip desde Ableton, que aún no se ha probado allí.
2. **Fills:** con un loop de kick, caja y hat, tira 10 fills por género en 5 géneros que uses, con cada opción de TOMS. Apunta para cada género una nota de 1 a 5 y qué falla.
3. **Golpes a la vez:** elige 3 loops con kick + caja + hat juntos. Apunta si el kick se oye limpio, si el hat se distingue y si al mover un golpe reconstruido suena natural.
4. Mándame qué sonó peor. Tus notas deciden el orden de la fase 4.

## Fase 2: material real (tú, a tu ritmo)

Va en `H:\Proyectos de IA\_datos\BeatShuffler\BeatShufflerData_D\nuevo`, que hoy está vacío. Por orden de valor:

1. **`9_PRUEBA_no_entrenar`: de 10 a 20 loops multipista.** Es lo primero, aunque no haya nada más. Son la primera vara de medir real que tendremos, y nunca entran en el entrenamiento.
2. **`1_acustico_multipista`:** batería grabada con una pista por micro, cuanto más variada mejor. Una hora ya cambiaría el resultado; lo ideal son 3 horas o más, en varias salas, baterías y baterías tocando distinto.
3. **`2_maquina_multipista`:** patrones con cada instrumento en su pista, sobre todo con golpes coincidentes.
4. **`4_midi_electronico`:** MIDI de trap, house, techno, drum & bass y reggaeton.
5. **`3_oneshots`:** solo de lo que falte; ya hay mucho.

Lo que más ayuda es que **hat y caja suenen juntos a menudo**, porque es justo lo que falla. Sigue el `LEEME.txt` de esa carpeta: mismas duraciones, sin normalizar pista a pista y sin fundidos.

## Primera medida con material real

Los 22 grupos de `sample library/STEMS BAT` (6,6 minutos, unos 16 kits) son la primera prueba con material propio. La mezcla se rehace sumando las pistas con un balance típico, porque BATERIA lleva platos, sala, efectos y otros instrumentos, y cada pista viene normalizada por separado.

| Suenan a la vez | Instrumento | Queda en su pista | Se va a | Golpe encontrado |
|---|---|---|---|---|
| Kick + caja | Caja | 63 % | Kick, 28 % | 78 % |
| Caja + hat | Hat | 47 % | Caja, 48 % | 65 % |
| Kick + hat | Hat | 70 % | Kick, 26 % | 93 % |
| Kick + caja + hat | Caja | 13 % | Kick, 70 % | 21 % |
| Kick + caja + hat | Hat | 34 % | Caja, 24 % | 69 % |

Kick + caja + hat son solo 29 golpes, casi todos de 2 grupos. Es peor que en las pruebas sintéticas, donde la caja se quedaba en su pista el 99 %.

Se probó a corregirlo sin entrenar, y no compensa. Queda escrito para no repetirlo:

- **Mover a la caja lo que sobra sobre un kick limpio:** como mucho +0,4 dB en la caja y de −3 a −8 dB en kicks limpios. El cuerpo de la caja se solapa con el del kick.
- **Marcar cajas bajo el kick por su energía en 1,2-5 kHz:** de 2 a 7 aciertos más a cambio de 16 a 27 golpes falsos.
- **Exigir que un hat coincida con su sample en máquinas:** los hats falsos casi no bajan y se pierden hats reales.

La conclusión es que esto se arregla entrenando. Además, el detector y el clasificador se entrenan en CPU, sin GPU, y estas pistas les dan golpes reales etiquetados.

## Medida con las mezclas limpias

Llegaron 21 mezclas para 22 grupos: falta la de 010058. Los golpes coinciden en todas, pero solo 4 son la suma exacta de sus pistas.

- **Exactas (004917, 005229, 012141, 012643):** nulan de −40 a −50 dB en audio que el ajuste no vio. Son la primera prueba con verdad exacta y mezcla real.
- **Las otras 17:** un filtro de 170 ms por pista solo llega de −11 a −23 dB, y por encima de 2 kHz casi nada se explica. Lo que sobra sale de los golpes de las pistas, sobre todo de la caja, y cae en 100-200 ms. No hay golpes propios (0 o 1 por grupo), ni limitador. Esas mezclas llevan saturación o distorsión y reverb o sala que las pistas no tienen. Sirven para medir golpes, no como verdad de onda en agudos.
- **Hat:** en esas 17 suena unos 26 dB por debajo de su pista, frente a 10-13 dB en las exactas. No es sangrado de la pista de caja, que no lleva hat. Tampoco es tu balance: el hat debería oírse más, así que las cifras de hat de las 17 no marcan un objetivo.

Porcentaje que queda en su pista y golpes encontrados. "Supuesto" es el balance anterior, y todas las columnas usan el mismo remuestreo:

| Suenan a la vez | Instrumento | 4 exactas, supuesto | 4 exactas, mezcla real | 17, supuesto | 17, balance real | 17, mezcla real |
|---|---|---|---|---|---|---|
| Solo | Kick | 99,5 / 100 | 99,8 / 98 | 98 / 96 | 99,7 / 100 | 103 / 100 |
| Solo | Caja | 99,5 / 100 | 99,5 / 100 | 86 / 89 | 88 / 92 | 89 / 92 |
| Solo | Hat | 99 / 97 | 99 / 97 | 93 / 97 | 76 / 86 | 75 / 89 |
| Kick + hat | Hat | 91 / 91 | 90 / 91 | 72 / 92 | 35 / 88 | 30 / 90 |
| Caja + hat | Hat | 57 / 50 | 64 / 50 | 52 / 75 | 5 / 44 | 5 / 62 |
| Kick + caja | Caja | 55 / 87 | 40 / 6 | 59 / 76 | 68 / 94 | 64 / 96 |
| Kick + caja + hat | Caja | 2 golpes | 2 golpes | 7 / 15 | 8 / 15 | 7 / 30 |

Lo que pesa es el balance, no los agudos de más: las columnas de balance real y mezcla real casi coinciden. Los porcentajes de las 17 son aproximados porque su verdad no es exacta; por eso alguno pasa de 100.

- **Caja bajo el kick:** depende de cuánto más suena el kick. Con la caja a la par, se encuentra el 96 %. Con la caja de 5 a 9 dB por debajo, el 6 % (2 de 31). En 012643 las 16 cajas caen sobre kicks y el carril queda vacío.
- **Hat bajo:** el entrenamiento multipista baja el hat hasta unos −18 dB respecto al kick. Las exactas están en −12 dB, dentro de ese rango. Las 17 están en −28 dB, pero no es tu balance, así que el rango no se amplía por ellas.

Estas pistas no se reexportan, y se usan así:

- **Prueba:** las 4 exactas más los otros 3 grupos del kit de 004917 y 005229 (005419, 005544 y 005651), para no mezclar un kit entre entrenamiento y prueba.
- **Entrenamiento:** las pistas de los 15 grupos restantes, sumadas con balances variados. Sus 6,6 minutos totales no bastan por sí solos.
- **Material nuevo:** baterías grabadas y cajas de ritmos, multipista y con la mezcla que sume exacto.

## Fase 3: entrenar con lo real (yo, con tu sí para usar la GPU)

1. Auditar lo que entregues con `ingerir.py --informe` y decirte qué falta.
2. Medir la red actual sobre `9_PRUEBA_no_entrenar`: la línea base real antes de tocar nada.
3. Reentrenar con mezcla de datos reales y sintéticos, sin copiar kits ni canciones entre entrenamiento y prueba.
4. Reparar la coincidencia hat-kick: con la red actual, en acústico baja de 61 a 55 % el hat que se queda en su pista. Hay que recuperarlo.
5. Auditar los kicks sueltos de máquina, que siguen sin revisar en la red nueva (última medida: 11,4 dB frente a los 22,4 dB de LarsNet).
6. Cerrar el entrenamiento solo si mejora en la prueba real y no empeora en IDMT ni en StemGMD. Te paso antes y después por instrumento.

Si el hat bajo la caja sigue sin moverse, el siguiente paso es probar una red más grande o una etapa específica para hat. Antes no compensa: con 12 GB de GPU y datos sintéticos el techo lo pone el material.

## Fase 4: resultados musicales (yo, guiado por tus notas)

1. **Fills:** corregir por género lo que hayas marcado. Empezar por cumbia, con un 51 % de redobles sin fill, y por el aumento de notas juntadas (de 0,6 a 5,1 %).
2. **Detección de platos:** bajar los falsos positivos (186) y subir el F1 de 50,9.
3. **Hats:** bajar los falsos positivos, que subieron de 586 a 760 con la red nueva.
4. **Percusión:** ya suena en los géneros que la llevan (ver [PERCUSION.md](PERCUSION.md)). Falta corregir de oído los fills escritos de cumbia, merengue, bachata y dancehall, y aprovechar los 608 loops de tu librería como patrones reales y para que el clasificador reconozca mejor la percusión.
5. **Pista propia de percusión en HQ:** palmas, shakers y percusión grabados siguen yendo a las pistas actuales. Una pista propia exigiría reentrenar.

## Fase 5: plugin (yo, en paralelo cuando la GPU trabaje)

1. **Mac:** cada subida a `main` hace el `.dmg` (VST3, AU y CLAP) y comprueba en un Mac de GitHub que se instala y pasa `auval`. Falta probarlo en un Mac con un DAW.
2. **Más parámetros automatizables:** el DAW ya ve la perilla SALIDA. Intensidad, mute por carril y tirar el dado podrían automatizarse o mapearse a MIDI.
3. **Salidas múltiples:** cada carril a su propia pista en el DAW, sin exportar stems.
4. **Deuda de código que queda:** `separateLayers` (unas 670 líneas), `HitClassifier::extract` (585) y `PatternGenerator.cpp` (2.900) siguen siendo grandes. Se parten con las huellas de `GoldenCheck` como red, cuando toque cambiarlas.
5. **Compilación:** cada herramienta recompila el motor entero. Una biblioteca común lo acortaría mucho y evitaría sobrecargar el equipo.

## Qué necesito de ti, en resumen

| Cuándo | Qué |
|---|---|
| Ahora | Probar la versión limpia y mandarme tus notas |
| A tu ritmo | De 10 a 20 multipistas de prueba y luego el resto del material |
| Cuando haya material | Tu sí para usar la GPU, con el equipo libre esas horas |
| Cuando quieras | Tu sí para hacer push y probar la compilación de Mac |
