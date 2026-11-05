"""Elige para cada instrumento del kit acustico sus golpes: todos del mismo loop, para que sea el mismo tambor.

Uso: python -I tools/pick_perc_variants.py <golpes.json> <carpeta de loops> <kits.json>

Escribe en kits.json el kit acustico con 6 golpes por hueco: los 16 primeros huecos son los de siempre y detras van
las variaciones (ver percSlots en Source/dsp/AddedKit.cpp). Los huecos sin golpes de loops conservan su sample.
"""
import json, os, sys, collections

V = 6
SLOTS = [("conga", lambda h: 270 <= h["f0"] < 450 and h["cen"] < 1800), ("conga", lambda h: 110 <= h["f0"] < 270 and h["cen"] < 1500),
         ("conga", lambda h: h["cen"] >= 1800), ("bongo", lambda h: h["f0"] >= 420), ("bongo", lambda h: h["f0"] < 420),
         ("timbale", lambda h: h["f0"] >= 500), ("timbale", lambda h: h["f0"] < 500), ("cowbell", lambda h: True), None,
         ("clave", lambda h: True), ("shaker", lambda h: h["dur"] >= 0.05), ("guiro", lambda h: True), ("tambourine", lambda h: True), None,
         ("djembe", lambda h: h["f0"] > 200), ("djembe", lambda h: h["f0"] <= 200)]


def main():
    hits = json.load(open(sys.argv[1]))
    folder = sys.argv[2]
    kits = json.load(open(sys.argv[3], encoding="utf-8"))
    base = kits["perc_acoustic.flac"][:16]
    extras = [None] * (16 * (V - 1))
    for s, spec in enumerate(SLOTS):
        if spec is None:
            continue
        kind, test = spec
        by_loop = collections.defaultdict(list)
        for h in hits.get(kind, []):
            if test(h):
                by_loop[h["loop"]].append(h)
        by_loop = {k: v for k, v in by_loop.items() if len(v) >= V}
        if not by_loop:
            print(f"hueco {s} ({kind}): sin loop con {V} golpes, se queda el sample y variacion por codigo")
            continue
        loop = max(by_loop, key=lambda k: len(by_loop[k]))
        chosen = sorted(by_loop[loop], key=lambda h: h["rel"])
        chosen = chosen[len(chosen) // 4:]                       # los mas flojos suelen ser restos
        picks = [chosen[int(i * (len(chosen) - 1) / (V - 1))] for i in range(V)]
        entry = lambda h: {"archivo": os.path.join(folder, h["loop"]).replace("\\", "/"), "desde": h["at"], "hasta": h["end"]}
        base[s] = entry(picks[V // 2])
        rest = [p for i, p in enumerate(picks) if i != V // 2]
        for v, p in enumerate(rest):
            extras[s * (V - 1) + v] = entry(p)
        print(f"hueco {s:2} {kind:11} {loop[:44]:44} {len(by_loop[loop]):3} golpes, f0 {picks[0]['f0']:.0f}-{picks[-1]['f0']:.0f}, fuerza {picks[0]['rel']:.2f}-{picks[-1]['rel']:.2f}")
    kits["perc_acoustic.flac"] = base + extras
    json.dump(kits, open(sys.argv[3], "w", encoding="utf-8"), indent=1, ensure_ascii=False)


if __name__ == "__main__":
    main()
