"""Crea los kits de percusion del plugin: un FLAC con un hueco de 1 s por instrumento, en el orden de PercKit.cpp.

Uso: python -I tools/make_perc_samples.py <kits.json> <carpeta de salida>

kits.json: { "perc_machine.flac": [ "<wav>", { "archivo": "<wav>", "recorte": true }, { "archivo": "<wav>", "desde": n, "hasta": n }, null, ... ] },
una entrada por hueco. Con "recorte" el wav es un loop y se saca de el un golpe limpio: fuerte, sin otro golpe en los 120 ms
siguientes; con "desde" y "hasta", ese trozo. null deja el hueco en silencio: el plugin lo rellena variando el sample del instrumento.

Los samples son del usuario: los FLAC no entran en el repositorio (ver .gitignore).
"""
import json, os, sys
import numpy as np
import soundfile as sf

RATE, SLOT = 44100, 1.0


def clean_hit(x, sr):
    """El golpe mas representativo de un loop: el de nivel mediano-alto entre los que suenan aislados."""
    m = np.abs(x).max(axis=1)
    w = max(1, int(0.002 * sr))
    env = np.convolve(m, np.ones(w) / w, "same")
    top = float(env.max())
    gap = int(0.12 * sr)
    hits, i = [], 0
    while i < len(env):
        if env[i] > 0.25 * top and (i == 0 or env[max(0, i - int(0.01 * sr)):i].max() < 0.5 * env[i:i + int(0.005 * sr)].max()):
            peak = float(env[i:i + int(0.01 * sr)].max())
            hits.append((i, peak))
            i += int(0.04 * sr)
        else:
            i += 1
    alone = [(a, p) for k, (a, p) in enumerate(hits) if k + 1 == len(hits) or hits[k + 1][0] - a >= gap]
    if not alone:
        alone = hits
    alone.sort(key=lambda h: h[1])
    start = alone[int(0.75 * (len(alone) - 1))][0]
    following = [a for a, _ in hits if a > start]
    end = min(following) - int(0.003 * sr) if following else len(x)
    return x[start:end]


def resample(x, sr):
    if sr == RATE:
        return x
    n = int(round(len(x) * RATE / sr))
    t = np.arange(n) * sr / RATE
    return np.stack([np.interp(t, np.arange(len(x)), x[:, c]) for c in range(x.shape[1])], axis=1).astype(np.float32)


def slot(entry):
    if entry is None:
        return np.zeros((int(SLOT * RATE), 2), np.float32)
    path = entry if isinstance(entry, str) else entry["archivo"]
    x, sr = sf.read(path, dtype="float32", always_2d=True)
    if not isinstance(entry, str) and "desde" in entry:
        x = x[entry["desde"]:entry["hasta"]]
    if x.shape[1] == 1:
        x = np.repeat(x, 2, axis=1)
    x = x[:, :2]
    if not isinstance(entry, str) and entry.get("recorte"):
        x = clean_hit(x, sr)
    x = resample(x, sr)

    peak = float(np.abs(x).max())
    start = max(0, int(np.argmax(np.abs(x).max(axis=1) > peak * 0.03)) - int(0.0005 * RATE))
    n = int(SLOT * RATE)
    y = np.zeros((n, 2), np.float32)
    part = x[start:start + n]
    y[:len(part)] = part
    used = len(part)
    fade = min(used, int(0.03 * RATE))
    y[used - fade:used] *= np.linspace(1, 0, fade, dtype=np.float32)[:, None]
    return y / max(peak, 1e-6) * 0.9


def main():
    kits = json.load(open(sys.argv[1], encoding="utf-8"))
    for name, entries in kits.items():
        print(name)
        audio = np.concatenate([slot(e) for e in entries])
        out = os.path.join(sys.argv[2], name)
        sf.write(out, audio, RATE, format="FLAC", subtype="PCM_24")
        print(" ", out, os.path.getsize(out) // 1024, "KB,", len(entries), "huecos")


if __name__ == "__main__":
    main()
