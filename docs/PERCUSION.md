# Percusión por género

Guía de qué percusión lleva cada género del dado. Sale del documento de instrumentos del usuario, de los fills reales de la biblioteca y de las fuentes de `GENEROS.md`. La tabla que usa el plugin es `percussionOf` en `Source/gen/PatternGenerator.cpp`.

Si tu loop ya tiene ese instrumento se usa el tuyo. Si no, suena el kit elegido en el selector PERCUSIÓN, en el groove y en los fills. Un instrumento que no es del género no suena aunque su línea lo pida. CAOS y *Sin género* no usan percusión añadida.

| Género | Percusión |
|---|---|
| Salsa, cha-cha-chá, neo mambo | Conga, bongó, timbal, cencerro, clave, güiro, maracas |
| Bolero | Conga, bongó, clave, güiro, maracas |
| Merengue | Conga (hace de tambora), güira, cencerro, maracas |
| Bachata | Bongó, güira, cencerro |
| Cumbia | Conga (llamador y alegre), guacharaca, maracas, timbal, clave |
| Bossa nova | Cabasa o shaker, pandeiro, agogó, triángulo |
| Samba | Pandeiro, agogó, reco-reco, ganzá, conga, triángulo |
| Reggaeton | Conga, timbal, shaker |
| Dembow | Conga, timbal, güira, cencerro |
| Soca | Cencerro, conga, pandereta, shaker |
| Afrobeat, afrobeats, afro house, amapiano, gqom, afro tradicional | Djembe, conga, campana, agogó, shekere, madera |
| Reggae | Clave o madera, cencerro, shaker, conga |
| Indie | Pandereta, shaker |
| Synthwave | Cencerro, shaker, pandereta |
| Rock, pop, funk, jazz, blues, punk, metal, hip hop, trap, electrónica | Ninguna añadida |

## Kits

Cada kit tiene 16 sonidos en el orden de `percSlots` (`Source/dsp/AddedKit.cpp`), y cada sonido 6 tomas. Sin tomas reales, el plugin las crea variando la principal.

- **Acústica:** `models/perc_acoustic.flac`, de la librería del usuario: 13 de sus 16 sonidos tienen 6 golpes reales de un mismo loop, para que sea el mismo tambor.
- **Máquina:** `models/perc_machine.flac`, de la colección del usuario (TR-727, TR-808, TR-626).
- **Creada:** sintetizada con los sonidos del loop. No necesita archivos.

Los dos FLAC son material del usuario y no entran en el repositorio. Sin ellos, el selector solo ofrece Creada y Apagada. Para rehacerlos:

1. `tools/extract_perc.py`: saca de los loops los golpes y el toque (`Source/gen/PercFeel.inc`).
2. `tools/pick_perc_variants.py`: elige las tomas y las escribe en `D:\BeatShufflerData\percusion\kits.json`.
3. `tools/make_perc_samples.py`: escribe los FLAC en `models/`.

## Sin datos reales

Cumbia, merengue, bachata y dancehall casi no tienen fills reales en la biblioteca. Sus fills son patrones escritos a partir de la función de cada instrumento en el género, y hay que corregirlos de oído: no vienen de transcripciones.

Las fuentes consultadas describen funciones, no patrones exactos:

- [Cumbia en batería y congas (Reverb)](https://reverb.com/en-lt/news/latin-beats-how-to-play-the-cumbia-style)
- [Partes de clave y timbal (MusicRadar)](https://www.musicradar.com/tuition/tech/how-to-program-realistic-sounding-clave-and-timbale-percussion-parts-635968)
- [Merengue típico (Wikipedia)](https://en.wikipedia.org/wiki/Merengue_t%C3%ADpico)
- [Percusión en bachata (Ubisoft)](https://www.ubisoft.com/en-us/game/rocksmith/plus/news-updates/3DgS3IltlNGQk5RL2CvHgZ/breaking-down-bachata-part-2-percussion)
- [Beat de reggaeton (MusicRadar)](https://www.musicradar.com/news/beat-building-how-to-produce-a-reggaeton-beat)
