"""Crea models/tom_samples.flac: los toms sampleados de los fills.

Tres baterias de StemGMD (golpes sueltos, CC BY 4.0) con su tom agudo, medio y grave: 9 huecos de 1,5 s en
el orden kit * 3 + tom. El plugin los lee en Source/dsp/TomKit.cpp.

Uso: python -I tools/make_tom_samples.py <carpeta StemGMD_single_hits> <salida.flac>
"""
import os, sys
import numpy as np
import soundfile as sf

KITS = ("brooklyn", "heavy", "motown_revisited")
TOMS = ("hi_tom", "mid_tom", "low_tom")
CAPA = 7          # de 0 a 9: un golpe fuerte; la fuerza de cada nota la da su ganancia
SLOT = 1.5


def main():
    root, salida = sys.argv[1], sys.argv[2]
    partes, sr = [], None
    for kit in KITS:
        for tom in TOMS:
            x, r = sf.read(os.path.join(root, kit, f"{tom}-{CAPA}.wav"), dtype="float32", always_2d=True)
            assert sr in (None, r)
            sr = r
            if x.shape[1] == 1:
                x = np.repeat(x, 2, axis=1)
            pico = float(np.abs(x).max())
            inicio = int(np.argmax(np.abs(x).max(axis=1) > pico * 0.01))
            inicio = max(0, inicio - int(0.001 * sr))
            n = int(SLOT * sr)
            y = np.zeros((n, 2), np.float32)
            trozo = x[inicio:inicio + n]
            y[:len(trozo)] = trozo
            fade = int(0.15 * sr)
            y[n - fade:] *= np.linspace(1, 0, fade, dtype=np.float32)[:, None]
            partes.append(y / max(pico, 1e-6) * 0.9)
            print(kit, tom, "pico", round(pico, 3), "dura", round(len(x) / sr, 2))
    sf.write(salida, np.concatenate(partes), sr, format="FLAC", subtype="PCM_24")
    print(salida, os.path.getsize(salida) // 1024, "KB a", sr, "Hz")


if __name__ == "__main__":
    main()
