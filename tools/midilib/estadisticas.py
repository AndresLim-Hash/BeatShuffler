"""Estadisticas del corpus por estilo del plugin -> docs/MIDI_BIBLIOTECA.md.

Solo patrones unicos (sin duplicados). Grooves: funcion "beat", compas 4/4, confianza alta
o media. Microtiming en milisegundos con el tempo de cada patron.

  python -I estadisticas.py <corpus.jsonl.gz> <salida.md>
"""
import gzip
import json
import statistics
import sys
from collections import Counter, defaultdict

corpus, salida = sys.argv[1], sys.argv[2]


def pct(a, b):
    return 100.0 * a / b if b else 0.0


def q(v, p):
    v = sorted(v)
    return v[int(p * (len(v) - 1))] if v else 0


total = Counter()
motivos = Counter()
estilos_todos = Counter()
por = defaultdict(lambda: defaultdict(list))   # estilo -> metrica -> valores
fills = defaultdict(lambda: defaultdict(list))
bibliotecas = defaultdict(Counter)
cabeceras = defaultdict(Counter)

for linea in gzip.open(corpus, "rt", encoding="utf-8"):
    r = json.loads(linea)
    total["archivos"] += 1
    if "error" in r:
        total["error"] += 1
        continue
    if r["dup_of"]:
        total["duplicados"] += 1
        continue
    total["unicos"] += 1
    if not r["bpm"]:
        total["sin tempo"] += 1
    if r["notas"] == 0:
        total["vacios"] += 1
        continue
    total["notas"] += r["notas"]
    total["mapeadas"] += r["mapeadas"]
    total["midiDB" if r["metadatos"] == "midiDB" else "solo carpetas"] += 1
    total["mapa propio" if r["mapa"] == "propio" else "mapa supuesto"] += 1
    est, conf = r["estilo"], r["confianza"]
    estilos_todos[(est, conf)] += 1
    if not est:
        motivos[r["motivo"].split(" (")[0].split(":")[0]] += 1
        continue
    if conf not in ("alta", "media"):
        continue
    bibliotecas[est][r["biblioteca"]] += 1
    if r["cabecera"]:
        cabeceras[est][r["cabecera"]] += 1
    if r["compas"] != "4/4" or not r["golpes"] or not r["compases"]:
        por[est]["no 4/4"].append(1)
        continue
    g = r["golpes"]
    n_bars = r["compases"]
    bpm = r["bpm"] or 120.0
    ms24 = 60000.0 / bpm / 24.0          # ms de 1/24 de negra
    if r["funcion"] == "fill":
        d = fills[est]
        d["n"].append(1)
        d["golpes/compas"].append(len(g) / n_bars)
        d["toms"].append(pct(sum(1 for h in g if h[2] == "T"), len(g)))
        d["caja"].append(pct(sum(1 for h in g if h[2] == "S"), len(g)))
        d["compases"].append(n_bars)
        continue
    if r["funcion"] != "beat":
        continue
    d = por[est]
    d["n"].append(1)
    d["bpm"].append(bpm)
    d["compases"].append(n_bars)
    for l in "KSHORYTPBWZVIC":
        d["dens " + l].append(sum(1 for h in g if h[2] == l) / n_bars)
    snare = [h for h in g if h[2] == "S"]
    if snare:
        d["fantasmas caja"].append(pct(sum(1 for h in snare if h[4] == 0), len(snare)))
    d["acentos"].append(pct(sum(1 for h in g if h[4] == 2), len(g)))
    # Swing de corcheas: posicion media de los golpes a contratiempo de corchea (pulso).
    pulso = [h for h in g if h[2] in "HRZO" and 10 <= h[1] % 24 <= 18]
    if len(pulso) >= 4:
        s8 = statistics.mean(((h[1] % 24) + h[5] / 100.0) / 24.0 for h in pulso)
        d["swing8"].append(s8)
    # Swing de semicorcheas (solo en patrones rectos): retraso de las semicorcheas impares.
    if not d["swing8"] or d["swing8"][-1] < 0.58:
        semi = [h for h in g if h[2] in "HRZOS" and h[1] % 12 in range(4, 9)]
        if len(semi) >= 4:
            d["swing16 ms"].append(statistics.mean(((h[1] % 12) - 6 + h[5] / 100.0) * ms24 for h in semi))
    # Adelanto o retraso de cada linea en los golpes a tiempo (sobre negra o corchea).
    for l in "KSHR":
        on = [h for h in g if h[2] == l and (h[1] % 12 <= 2 or h[1] % 12 >= 10)]
        if len(on) >= 3:
            dev = [(((h[1] + 6) % 12) - 6 + h[5] / 100.0) * ms24 for h in on]
            d["desfase " + l].append(statistics.mean(dev))
    cuant = all(abs(h[5]) <= 3 for h in g) and all(h[1] % 6 == 0 or h[1] % 8 == 0 for h in g)
    d["cuantizado"].append(100.0 if cuant else 0.0)

nombres = {
    "rock": "Rock", "pop": "Pop", "indie": "Indie", "punk": "Punk", "metal": "Metal", "funk": "Funk / Soul",
    "blues": "Blues", "jazz": "Jazz", "disco": "Disco", "reggae": "Reggae", "dancehall": "Dancehall",
    "reggaeton": "Reggaeton", "hiphop": "Hip hop", "trap": "Trap", "salsa": "Salsa / Son", "chachacha": "Cha-cha-cha",
    "bossanova": "Bossa nova", "samba": "Samba", "bolero": "Bolero", "merengue": "Merengue", "cumbia": "Cumbia",
    "soca": "Soca", "afrobeat": "Afrobeat", "house": "House", "techno": "Techno", "dnb": "Drum & Bass",
    "breakbeat": "Breakbeat", "ukgarage": "UK Garage", "trance": "Trance", "synthwave": "Synthwave",
}

with open(salida, "w", encoding="utf-8") as f:
    w = f.write
    w("# Biblioteca MIDI de EZdrummer: que hay y que dice de cada genero\n\n")
    w("Generado por `tools/midilib/estadisticas.py` a partir del corpus de `tools/midilib/importar.py`.\n")
    w("Datos derivados de bibliotecas MIDI comerciales con licencia del usuario (Toontrack, Groove Monkee, Platinum Samples, Ugritone...): **solo para uso privado, no distribuir**.\n\n")
    w("## Archivos procesados\n\n")
    w("| | Archivos |\n|---|---|\n")
    for k in ("archivos", "error", "duplicados", "unicos", "vacios", "sin tempo", "midiDB", "solo carpetas", "mapa propio", "mapa supuesto"):
        w("| %s | %d |\n" % (k, total[k]))
    w("| notas con linea del plugin | %.1f %% |\n\n" % pct(total["mapeadas"], total["notas"]))
    w("Sin estilo del plugin (unicos):\n\n| Motivo | Patrones |\n|---|---|\n")
    for m, n in motivos.most_common(15):
        w("| %s | %d |\n" % (m, n))
    w("\nPatrones unicos por estilo y confianza:\n\n| Estilo | Alta | Media | Baja |\n|---|---|---|---|\n")
    ests = sorted({e for e, _ in estilos_todos if e}, key=lambda e: -sum(n for (x, _), n in estilos_todos.items() if x == e))
    for e in ests:
        w("| %s | %d | %d | %d |\n" % (nombres.get(e, e), estilos_todos[(e, "alta")], estilos_todos[(e, "media")], estilos_todos[(e, "baja")]))

    w("\n## Grooves (4/4, confianza alta o media, unicos)\n\n")
    w("| Estilo | Grooves | BPM p10 / p50 / p90 | Golpes por compas K / S / H / O / R | Fantasmas de caja | Acentos | Swing de corcheas (mediana; 0,5 recto, 0,67 tresillo) | Con swing (> 0,58) | Swing de semicorcheas, ms | Caja frente al pulso, ms | Cuantizados |\n")
    w("|---|---|---|---|---|---|---|---|---|---|---|\n")
    for e in sorted(por, key=lambda e: -len(por[e]["n"])):
        d = por[e]
        if not d["n"]:
            continue
        dens = " / ".join("%.1f" % statistics.mean(d["dens " + l]) for l in "KSHOR")
        s8 = d["swing8"]
        w("| %s | %d | %.0f / %.0f / %.0f | %s | %.0f %% | %.0f %% | %.2f | %.0f %% | %.1f | %+.1f | %.0f %% |\n" % (
            nombres.get(e, e), len(d["n"]), q(d["bpm"], .1), q(d["bpm"], .5), q(d["bpm"], .9), dens,
            statistics.mean(d["fantasmas caja"]) if d["fantasmas caja"] else 0, statistics.mean(d["acentos"]),
            q(s8, .5) if s8 else 0, pct(sum(1 for x in s8 if x > 0.58), len(s8)),
            statistics.median(d["swing16 ms"]) if d["swing16 ms"] else 0,
            statistics.median(d["desfase S"]) - (statistics.median(d["desfase H"]) if d["desfase H"] else 0) if d["desfase S"] else 0,
            statistics.mean(d["cuantizado"])))
    w("\n## Fills (unicos)\n\n| Estilo | Fills | Golpes por compas | Toms | Caja | Compases (mediana) |\n|---|---|---|---|---|---|\n")
    for e in sorted(fills, key=lambda e: -len(fills[e]["n"])):
        d = fills[e]
        w("| %s | %d | %.1f | %.0f %% | %.0f %% | %.0f |\n" % (nombres.get(e, e), len(d["n"]), statistics.mean(d["golpes/compas"]),
          statistics.mean(d["toms"]), statistics.mean(d["caja"]), statistics.median(d["compases"])))
    w("\n## De donde salen\n\n")
    for e in sorted(bibliotecas, key=lambda e: -sum(bibliotecas[e].values())):
        top = ", ".join("%s (%d)" % (b.split("@", 1)[-1], n) for b, n in bibliotecas[e].most_common(6))
        cab = ", ".join("%s (%d)" % (c, n) for c, n in cabeceras[e].most_common(6))
        w("- **%s**: %s%s\n" % (nombres.get(e, e), top, ("; cabeceras: " + cab) if cab else ""))

print("hecho:", dict(total))
