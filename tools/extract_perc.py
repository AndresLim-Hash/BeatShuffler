"""Saca de loops de percusion lo que hace falta para que lo inventado suene tocado:

  - golpes reales de cada instrumento (se escriben en <salida>/golpes/<instrumento>/ con sus medidas);
  - como se toca: por semicorchea, el acento medio, el adelanto o retraso y lo que varia (Source/gen/PercFeel.inc).

Uso: python -I tools/extract_perc.py <carpeta de loops> <salida> <PercFeel.inc>

El tempo sale del nombre del archivo. Los loops suelen empezar en el compas: los que no encajan en la rejilla se descartan.
"""
import json, os, re, sys, collections
import numpy as np
import soundfile as sf

KINDS = {
    "conga": r"conga|tumba", "bongo": r"bongo", "timbale": r"timbal", "cowbell": r"cowbell|cow_bell", "clave": r"clave",
    "shaker": r"shaker|shake|maraca|cabasa|caxixi", "guiro": r"guiro|guira", "tambourine": r"tambourine|tamburine|tamborine|tamb_|tambs",
    "djembe": r"djembe", "wood": r"woodblock|wood_block|sticks",
}
MAX_HITS_PER_LOOP = 64


def tempo_of(name):
    low = name.lower()
    m = re.search(r"(?<![0-9])(\d{2,3})\s*bpm", low) or re.search(r"[_\- ](\d{2,3})(?:[_\-. ]|$)", low) or re.match(r"(\d{2,3})[_\- ]", low)
    if m:
        v = int(m.group(1))
        if 60 <= v <= 200:
            return float(v)
    return 0.0


def onsets(x, sr):
    """Inicios de golpe: subidas de energia en agudos y medios, con su muestra exacta."""
    m = x.mean(axis=1)
    d = np.diff(m, prepend=0.0)                       # realza el ataque
    hop = max(1, int(0.002 * sr))
    n = len(d) // hop
    if n < 8:
        return []
    e = np.sqrt((d[:n * hop].reshape(n, hop) ** 2).mean(axis=1))
    base = np.maximum.accumulate(np.concatenate([[0], e[:-1]])) * 0 + 0
    flux = np.maximum(0.0, e - np.concatenate([[e[0]], e[:-1]]))
    limit = 0.08 * e.max()
    out, last = [], -1000
    for i in range(1, n - 1):
        if flux[i] > limit and e[i] >= e[i - 1] and i - last > 22:      # 44 ms entre golpes como minimo
            out.append(i * hop)
            last = i
    res = []
    for s in out:                                      # afina hacia atras hasta el arranque
        a = max(0, s - hop * 4)
        seg = np.abs(m[a:s + hop * 2])
        if len(seg) == 0:
            continue
        top = seg.max() + 1e-9
        res.append(a + int(np.argmax(seg > 0.15 * top)))
    return res


def features(h, sr):
    m = h.mean(axis=1)
    n = min(len(m), int(0.1 * sr))
    if n < 64:
        return None
    S = np.abs(np.fft.rfft(m[:n] * np.hanning(n), 1 << 14))
    f = np.fft.rfftfreq(1 << 14, 1 / sr)
    f0 = float(f[np.argmax(S * (f > 60) * (f < 2500))])
    cen = float((S * f).sum() / (S.sum() + 1e-9))
    return f0, cen


def main():
    folder, out, inc = sys.argv[1:4]
    names = sorted(f for f in os.listdir(folder) if f.lower().endswith(".wav"))
    feel = {k: [[] for _ in range(16)] for k in KINDS}      # por semicorchea: (nivel dB, retraso ms)
    hits = collections.defaultdict(list)
    used = collections.Counter()

    for name in names:
        low = name.lower()
        kind = next((k for k, w in KINDS.items() if re.search(w, low)), None)
        if kind is None or "one_shot" in low or "oneshot" in low:
            continue
        bpm = tempo_of(name)
        info = sf.info(os.path.join(folder, name))
        if bpm <= 0 or info.duration < 3.0:
            continue
        x, sr = sf.read(os.path.join(folder, name), dtype="float32", always_2d=True)
        at = onsets(x, sr)
        if len(at) < 8:
            continue

        # Rejilla: la que mejor explica los golpes, sin saber donde empieza exactamente el loop
        step = 60.0 / bpm / 4.0 * sr
        first = at[0]
        pos = (np.array(at) - first) / step
        err = np.abs(pos - np.round(pos)) * step / sr * 1000.0
        if np.median(err) > 18.0:
            continue
        used[kind] += 1

        m = x.mean(axis=1)
        w = int(0.012 * sr)
        lev = np.array([np.sqrt((m[a:a + w] ** 2).mean() + 1e-12) for a in at])
        ref = np.percentile(lev, 90)
        for a, p, l in zip(at, pos, lev):
            k = int(round(p)) % 16
            late = (p - round(p)) * step / sr * 1000.0
            if abs(late) < 30.0:
                feel[kind][k].append((20 * np.log10(l / ref + 1e-9), late))

        # Golpes: hasta el siguiente, o 0,6 s
        for i, a in enumerate(at[:MAX_HITS_PER_LOOP]):
            b = at[i + 1] if i + 1 < len(at) else len(x)
            end = min(b - int(0.002 * sr), a + int(0.6 * sr))
            if end - a < int(0.04 * sr):
                continue
            h = x[max(0, a - int(0.0005 * sr)):end]
            ft = features(h, sr)
            if ft is None:
                continue
            before = np.abs(m[max(0, a - int(0.01 * sr)):a]).max() if a > 0 else 0.0
            peak = float(np.abs(h).max())
            if before > 0.25 * peak:                     # sale de la cola de otro: no es limpio
                continue
            hits[kind].append(dict(loop=name, at=int(a), end=int(end), sr=sr, f0=ft[0], cen=ft[1], peak=peak, rel=float(peak / (np.abs(x).max() + 1e-9)), dur=(end - a) / sr))

    os.makedirs(out, exist_ok=True)
    json.dump(hits, open(os.path.join(out, "golpes.json"), "w"), indent=0)
    print("loops usados:", dict(used))
    print("golpes limpios:", {k: len(v) for k, v in hits.items()})

    # Tabla de toque: acento relativo y retraso por semicorchea; lo que no tiene datos, neutro
    lines = ["// Generado por tools/extract_perc.py a partir de loops de percusion tocados.",
             "// Por instrumento y semicorchea del compas: acento (dB frente a sus golpes fuertes), retraso (ms) y dispersion de ambos.",
             "static const PercFeel percFeels[] = {"]
    for kind in KINDS:
        acc, late, sa, sl, n = [], [], [], [], 0
        for k in range(16):
            v = feel[kind][k]
            if len(v) >= 6:
                a = np.array(v)
                acc.append(float(np.median(a[:, 0]))); late.append(float(np.median(a[:, 1])))
                sa.append(float(np.std(a[:, 0]))); sl.append(float(np.std(a[:, 1])))
                n += len(v)
            else:
                acc.append(np.nan); late.append(0.0); sa.append(2.0); sl.append(4.0)
        acc = np.array(acc)
        if np.isnan(acc).all():
            continue
        acc = np.where(np.isnan(acc), np.nanmedian(acc), acc)
        acc = acc - acc.max()
        late = np.array(late) - np.median(late)        # el retraso medio del loop no dice nada del toque
        f = lambda v: ", ".join(f"{x:.1f}f" for x in v)
        lines.append(f'    {{ "{kind}", {{ {f(acc)} }}, {{ {f(late)} }}, {float(np.median(sa)):.1f}f, {float(np.median(sl)):.1f}f }},   // {n} golpes')
        print(f"{kind:11} {n:5} golpes  acento {np.round(acc[:8], 1)}  retraso {np.round(late[:8], 1)}  dispersion {np.median(sa):.1f} dB {np.median(sl):.1f} ms")
    lines.append("};")
    open(inc, "w", encoding="utf-8", newline="\n").write("\n".join(lines) + "\n")


if __name__ == "__main__":
    main()
