# Hace pulsos_44k.mp3 y pulsos_22k.mp3: un compas a 120 BPM con un pulso seco en cada negra (sonido propio).
# Uso: python pulsos.py <carpeta>      (numpy y soundfile)
import sys
import numpy as np, soundfile as sf

for rate in (44100, 22050):
    x = np.zeros(2 * rate)
    t = np.arange(int(0.12 * rate)) / rate
    for q in range(4):
        x[q * rate // 2:][:len(t)] += 0.8 * np.exp(-45 * t) * np.cos(2 * np.pi * (900 if q else 1400) * t)
    sf.write(f'{sys.argv[1]}/pulsos_{rate // 1000}k.mp3', x, rate, format='MP3', subtype='MPEG_LAYER_III', compression_level=0.5)
