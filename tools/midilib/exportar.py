"""Del corpus de la biblioteca MIDI a los datos del plugin y a las pruebas.

  python -I exportar.py <corpus.jsonl.gz> <raiz del repositorio> <carpeta de evaluacion>

Escribe:
  Source/gen/LibraryGrooves.inc   grooves de entrenamiento por estilo, como GrooveTemplate
                                  (semicorcheas, con su sensacion: swing y desfases reales)
  Source/gen/LibraryFills.inc     fills de entrenamiento, como FillMotifHit / FillMotif
  <evaluacion>/grooves_eval.tsv   grooves que el plugin no ve, para BeatShufflerAudit
  <evaluacion>/fills_eval.tsv     fills que el plugin no ve
  docs/MIDI_EXPORTACION.md        cuantos de cada estilo y por que se descartan los demas

Solo patrones unicos, con estilo del plugin y confianza alta o media. Particion por grupo
(biblioteca + carpeta: la misma cancion o seccion), 85 % entrenamiento / 15 % evaluacion,
para que las variaciones de una misma cancion no esten en los dos lados.
"""
import gzip
import hashlib
import json
import os
import statistics
import sys
from collections import Counter, defaultdict

MAX_GROOVES = 150      # por estilo, en el plugin
MAX_FILLS = 150
# Estilos donde un patron de solo percusion (congas, campana, guiro...) es un groove valido.
PERCUSION_VALE = {"salsa", "chachacha", "bolero", "merengue", "bachata", "cumbia", "samba", "bossanova"}
CRONO = set("HRZOW")    # lineas de pulso
NIVEL = {2: "X", 1: "x", 0: "g"}


def grupo_de(r):
    return r["biblioteca"] + "/" + r["ruta"].rsplit("/", 1)[0]


def evaluacion(grupo):
    return int(hashlib.sha1(grupo.encode()).hexdigest(), 16) % 100 < 15


def sensacion(golpes):
    """(swing8, swing16, lag por linea): donde caen de verdad los golpes."""
    x = [(h[2], h[1] + h[5] / 100.0) for h in golpes]
    off8 = [p % 24 for l, p in x if l in CRONO and 9 <= p % 24 <= 19]
    s8 = statistics.mean(off8) / 24.0 if len(off8) >= 4 else 0.5
    swung = s8 >= 0.58
    s16 = 1.0 / 12.0 if swung else 0.0   # con swing, la 'e' cae en el segundo tresillo
    if not swung:
        semi = [(p % 12) - 6 for l, p in x if l in CRONO | {"S"} and 3 <= p % 12 <= 9]
        s16 = statistics.mean(semi) / 24.0 if len(semi) >= 4 else 0.0
    lag = {}
    for l in "KSHRCI":
        on = [((p + 6) % 12) - 6 for ll, p in x if ll == l and ((p % 12) <= 2.5 or (p % 12) >= 9.5)]
        if len(on) >= 3:
            v = statistics.mean(on) / 24.0
            if abs(v) >= 0.004:
                lag[l] = v
    return s8, swung, s16, lag


def a_pasos(golpes, compases, swung):
    """Lineas de semicorcheas (16 por compas) en el formato de GrooveLibrary.h."""
    celdas = defaultdict(list)   # (linea, casilla) -> golpes
    for h in golpes:
        bar, pos, l, tono, nivel, micro = h[0], h[1], h[2], h[3], h[4], h[5]
        if bar >= compases:
            continue
        x = pos + micro / 100.0
        beat, f = int(x // 24), x % 24
        if swung:
            # Tresillo: el tercero (~16/24) es la corchea de swing ('s'); el segundo (~8/24)
            # va a la semicorchea 'e', que la sensacion retrasa hasta el tresillo.
            paso = 2 if 10.5 <= f < 21 else 1 if 4 <= f < 10.5 else 0
            if f >= 21:
                beat, paso = beat + 1, 0
            marca = "s" if paso == 2 else None
        else:
            paso = int(round(f / 6.0))
            if paso == 4:
                beat, paso = beat + 1, 0
            marca = None
        cell = bar * 16 + beat * 4 + paso
        if cell >= compases * 16:
            continue   # el ultimo golpe redondeado al 1 siguiente (fuera del groove)
        celdas[(l, cell)].append((nivel, tono, marca, f))
    lineas = {}
    for (l, cell), hs in celdas.items():
        nivel = max(h[0] for h in hs)
        tono = next((h[1] for h in hs if h[1]), "m")
        if l in "TPB":
            c = tono.upper() if nivel == 2 else tono
        elif len(hs) >= 2 and not swung and l in "SHK":
            c = "r"          # dos golpes en una semicorchea: fusas
        elif hs[0][2] == "s":
            c = "s"
        else:
            c = NIVEL[nivel]
        lineas.setdefault(l, ["."] * (compases * 16))[cell] = c
    return {l: "".join(v) for l, v in lineas.items()}


def mascara(lineas):
    """48 bits: en que semicorcheas suenan kick, backbeat y hat en al menos la mitad de los compases."""
    grupos = {"K": 0, "S": 1, "C": 1, "I": 1, "H": 2, "Z": 2}
    m = 0
    for l, s in lineas.items():
        g = grupos.get(l)
        if g is None:
            continue
        compases = max(1, len(s) // 16)
        for c in range(16):
            n = sum(1 for b in range(compases) if s[b * 16 + c] not in ".-")
            if n * 2 >= compases:
                m |= 1 << (g * 16 + c)
    return m


def tipicidad(por_estilo, k=10, maximo=400, por_carpeta=15):
    """Parte de los k vecinos mas cercanos (de otras canciones, entre los grooves de todos
    los estilos) que son de su mismo estilo. Por estilo, como mucho 'maximo' candidatos y
    'por_carpeta' de la misma carpeta (Groove Monkee pone cientos de grooves distintos en una)."""
    todos = []
    for est, items in por_estilo.items():
        vistos = defaultdict(int)
        for it in sorted(items, key=lambda it: hashlib.sha1(it["ruta"].encode()).hexdigest()):
            if vistos[it["grupo"]] >= por_carpeta or sum(vistos.values()) >= maximo:
                continue
            vistos[it["grupo"]] += 1
            it["mascara"] = mascara(it["lineas"])
            todos.append(it)
    for it in todos:
        d = sorted(((it["mascara"] ^ o["mascara"]).bit_count(), o["estilo"]) for o in todos if o["grupo"] != it["grupo"])[:k]
        it["tipico"] = sum(1 for _, e in d if e == it["estilo"]) / float(len(d)) if d else 0.0
    return {id(it): it["tipico"] for it in todos}


def es_groove_completo(estilo, lineas):
    tiene = set(lineas)
    if estilo in PERCUSION_VALE and len(tiene) >= 2:
        return True
    pulso = tiene & (CRONO | {"Y"})          # el metal marca a menudo el pulso en el crash o la china
    if estilo == "jazz":                      # en jazz el kick puede no estar (feathering)
        return bool(tiene & set("RH")) and bool(tiene & set("SKI"))
    return "K" in tiene and bool(tiene & set("SCI")) and bool(pulso)


def de_12_8 (golpes):
    """Un 12/8 (cuatro negras con puntillo) como 4/4 de tresillos: cada negra con puntillo pasa
    a ser una negra y sus tres corcheas, un tresillo. Posiciones en 1/24 de la negra nueva."""
    out = []
    for h in golpes:
        x = h[1] + h[5] / 100.0               # en 1/24 de negra MIDI; el compas de 12/8 mide 144
        beat, resto = int(x // 36), x % 36
        y = beat * 24 + resto * (24.0 / 36.0)
        pos = int(round(y))
        out.append([h[0], pos % 96, h[2], h[3], h[4], int(round((y - pos) * 100)), h[6]])
    return out


# Generos que el plugin escribe como Pocket Operations: un compas de 16 casillas = dos compases
# de corcheas (la clave entera cabe en un compas). Ver README ("Salsa, son y bossa nova...").
CONVENCION_PO = {"salsa", "bossanova"}


def a_po(golpes, compases):
    """Dos compases reales (semicorcheas) -> un compas del plugin (corcheas). Solo grooves de
    2 o 4 compases: en uno no cabe la clave entera."""
    if compases not in (2, 4):
        return None, 0
    out = []
    for h in golpes:
        y = (h[0] % 2) * 48 + (h[1] + h[5] / 100.0) / 2.0
        p = int(round(y))
        out.append([h[0] // 2 + p // 96, p % 96, h[2], h[3], h[4], int(round((y - p) * 100)), h[6]])
    return out, compases // 2


def trozos(golpes, compases):
    """Grooves de 1, 2 o 4 compases; los de 8 o mas, en bloques de 4 (como mucho dos)."""
    if compases in (1, 2, 4):
        return [(golpes, compases)]
    if compases >= 8 and compases % 4 == 0:
        out = []
        for k in range(min(2, compases // 4)):
            parte = [[h[0] - 4 * k] + h[1:] for h in golpes if 4 * k <= h[0] < 4 * k + 4]
            if parte:
                out.append((parte, 4))
        return out
    return []


def principal(corpus, repo, eval_dir):
    grooves = defaultdict(list)
    fills = defaultdict(list)
    descarte = Counter()
    eval_g, eval_f = [], []
    for linea in gzip.open(corpus, "rt", encoding="utf-8"):
        r = json.loads(linea)
        if "error" in r or r["dup_of"] or not r["golpes"]:
            continue
        est, conf = r["estilo"], r["confianza"]
        if not est or conf not in ("alta", "media"):
            continue
        if r["compas"] == "12/8":
            r["golpes"] = de_12_8(r["golpes"])
            if r["bpm"]:
                r["bpm"] = r["bpm"] * 2.0 / 3.0   # pulso de negra con puntillo (aprox.: el tempo del archivo es de negra)
        elif r["compas"] != "4/4":
            descarte[(est, "no es 4/4 ni 12/8")] += 1
            continue
        if r["mapeadas"] < 0.9 * r["notas"]:
            descarte[(est, "menos del 90 % de notas con linea")] += 1
            continue
        g = grupo_de(r)
        ev = evaluacion(g)
        bpm = r["bpm"] or 0.0
        if r["funcion"] == "beat":
            partes = trozos(r["golpes"], r["compases"])
            if not partes:
                descarte[(est, "groove de %d compases" % r["compases"])] += 1
                continue
            for k, (golpes, compases) in enumerate(partes):
                s8, swung, s16, lag = sensacion(golpes)
                if est in CONVENCION_PO:
                    # La sensacion se mide en el original; en la escala del plugin (corcheas) el
                    # groove va recto y el desfase de cada linea vale la mitad.
                    golpes, compases = a_po(golpes, compases)
                    if not golpes:
                        descarte[(est, "groove de 1 compas (no cabe la clave)")] += 1
                        continue
                    s8, swung, s16 = 0.0, False, 0.0
                    lag = {l: v / 2.0 for l, v in lag.items()}
                lineas = a_pasos(golpes, compases, swung)
                if est == "salsa" and "V" not in lineas and "I" in lineas:
                    lineas["V"] = lineas.pop("I")   # la clave tocada con el aro (cross-stick)
                    golpes = [[h[0], h[1], "V" if h[2] == "I" else h[2]] + h[3:] for h in golpes]
                if not es_groove_completo(est, lineas):
                    descarte[(est, "groove incompleto (sin kick, backbeat o pulso)")] += 1
                    continue
                item = {"estilo": est, "grupo": g, "ruta": r["ruta"] + ("#%d" % (k + 1) if len(partes) > 1 else ""), "bpm": bpm,
                        "lineas": lineas, "s8": s8 if (swung or 0.52 <= s8 < 0.58) else 0.0,
                        "s16": s16, "lag": lag, "conf": conf, "golpes": golpes, "compases": compases}
                (eval_g if ev else grooves[est]).append(item)
        elif r["funcion"] == "fill":
            n = r["compases"]
            ultimo = [h for h in r["golpes"] if h[0] == n - 1]
            if len(ultimo) < 3 or n < 1:
                descarte[(est, "fill vacio")] += 1
                continue
            item = {"estilo": est, "grupo": g, "ruta": r["ruta"], "bpm": bpm, "golpes": ultimo, "llegada": r["llegada"], "conf": conf}
            (eval_f if ev else fills[est]).append(item)
        else:
            descarte[(est, "funcion %s" % r["funcion"])] += 1

    def elegir(items, maximo):
        """Variedad: los grupos por turnos (alta primero) y sin dos iguales en pasos."""
        por_grupo = defaultdict(list)
        for it in sorted(items, key=lambda it: (it["conf"] != "alta", hashlib.sha1(it["ruta"].encode()).hexdigest())):
            por_grupo[it["grupo"]].append(it)
        orden = sorted(por_grupo, key=lambda g: hashlib.sha1(g.encode()).hexdigest())
        elegidos, firmas = [], set()
        k = 0
        while len(elegidos) < maximo and any(por_grupo[g] for g in orden):
            g = orden[k % len(orden)]
            k += 1
            if not por_grupo[g]:
                continue
            it = por_grupo[g].pop(0)
            firma = json.dumps(it.get("lineas") or [(h[1], h[2]) for h in it["golpes"]], sort_keys=True)
            if firma in firmas:
                continue
            firmas.add(firma)
            elegidos.append(it)
        return elegidos

    aviso = ("// Generado por tools/midilib/exportar.py a partir de la biblioteca MIDI de EZdrummer del usuario\n"
             "// (Toontrack, Groove Monkee, Platinum Samples, Ugritone...). Contenido con licencia: SOLO USO\n"
             "// PRIVADO, NO DISTRIBUIR. Ver docs/MIDI_BIBLIOTECA.md.\n")
    # Grooves tipicos de su genero: los que mas vecinos tienen de su mismo estilo (asi los
    # generos no se vuelven intercambiables); al menos 0,1 de tipicidad, como mucho 6 por
    # carpeta. Un genero con menos de 8 asi no recibe ninguno: se queda con los escritos.
    print("tipicidad de los grooves...", flush=True)
    tip = tipicidad(grooves)

    def elegir_tipicos(items, maximo):
        cands = sorted((it for it in items if tip.get(id(it), 0.0) >= 0.1),
                       key=lambda it: (-tip[id(it)], hashlib.sha1(it["ruta"].encode()).hexdigest()))
        elegidos, firmas, por_grupo = [], set(), Counter()
        for it in cands:
            firma = json.dumps(it["lineas"], sort_keys=True)
            if len(elegidos) >= maximo or por_grupo[it["grupo"]] >= 6 or firma in firmas:
                continue
            firmas.add(firma)
            por_grupo[it["grupo"]] += 1
            elegidos.append(it)
        return elegidos if len(elegidos) >= 8 else []

    resumen = []
    with open(os.path.join(repo, "Source", "gen", "LibraryGrooves.inc"), "w", encoding="utf-8", newline="\n") as f:
        f.write(aviso)
        f.write("static const LibraryGroove libraryGrooves[] = {\n")
        for est in sorted(grooves):
            sel = elegir_tipicos(grooves[est], MAX_GROOVES)
            todos_t = [tip[id(it)] for it in grooves[est] if id(it) in tip]
            resumen.append((est, len(grooves[est]), len(sel), statistics.mean(todos_t) if todos_t else 0.0,
                            statistics.mean(tip[id(it)] for it in sel) if sel else 0.0))
            for i, it in enumerate(sel):
                lag = " ".join("%s%+d" % (l, round(v * 1000)) for l, v in sorted(it["lag"].items()))
                lines = ", ".join("{ '%s', \"%s\" }" % (l, s) for l, s in sorted(it["lineas"].items()))
                fam = "lib:" + hashlib.sha1(it["grupo"].encode()).hexdigest()[:10]
                f.write('    { "%s", { "%s %03d", { %s }, 1.0f, "%s", %.1ff, { %.3ff, %.4ff, "%s" } } },\n'
                        % (est, est, i + 1, lines, fam, it["bpm"], it["s8"], it["s16"], lag))
        f.write("};\n")

    resumen_f = []
    with open(os.path.join(repo, "Source", "gen", "LibraryFills.inc"), "w", encoding="utf-8", newline="\n") as f:
        f.write(aviso)
        hits, motivos = [], []
        for est in sorted(fills):
            sel = elegir(fills[est], MAX_FILLS)
            resumen_f.append((est, len(fills[est]), len(sel)))
            for it in sel:
                first = len(hits)
                vistos = set()
                for h in sorted(it["golpes"], key=lambda h: h[1]):
                    clave = (h[1], h[2], h[3])
                    if clave in vistos or h[1] >= 96:
                        continue
                    vistos.add(clave)
                    linea = h[2] if h[2] in "KSITHORY" else None
                    if h[2] in "CPBWZV":
                        linea = h[2]
                    if linea is None:
                        continue
                    hits.append("{ %d, '%s', %s, %d, %d }" % (h[1], linea, ("'%s'" % h[3]) if h[3] else "0", h[4], max(-50, min(50, h[5]))))
                motivos.append('{ "%s", "lib", %.1ff, %s, %d, %d }' % (est, it["bpm"], "true" if it["llegada"] else "false", first, len(hits) - first))
        f.write("static const FillMotifHit libraryFillHits[] = {\n")
        for i in range(0, len(hits), 6):
            f.write("    " + ", ".join(hits[i:i + 6]) + ",\n")
        f.write("};\n\nstatic const FillMotif libraryFills[] = {\n")
        for m in motivos:
            f.write("    " + m + ",\n")
        f.write("};\n")

    os.makedirs(eval_dir, exist_ok=True)
    with open(os.path.join(eval_dir, "grooves_eval.tsv"), "w", encoding="utf-8", newline="\n") as f:
        f.write("estilo\tbpm\tcompases\tgolpes (compas:posicion/96:linea:nivel)\truta\n")
        for it in eval_g:
            f.write("%s\t%.1f\t%d\t%s\t%s\n" % (it["estilo"], it["bpm"], it["compases"],
                    " ".join("%d:%d:%s:%d" % (h[0], h[1], h[2], h[4]) for h in it["golpes"] if h[0] < it["compases"]), it["ruta"]))
    with open(os.path.join(eval_dir, "fills_eval.tsv"), "w", encoding="utf-8", newline="\n") as f:
        f.write("estilo\tbpm\tgolpes (posicion/96:linea:tono:nivel)\truta\n")
        for it in eval_f:
            f.write("%s\t%.1f\t%s\t%s\n" % (it["estilo"], it["bpm"], " ".join("%d:%s:%s:%d" % (h[1], h[2], h[3] or "-", h[4]) for h in it["golpes"]), it["ruta"]))

    ev_g, ev_f = Counter(it["estilo"] for it in eval_g), Counter(it["estilo"] for it in eval_f)
    with open(os.path.join(repo, "docs", "MIDI_EXPORTACION.md"), "w", encoding="utf-8", newline="\n") as f:
        f.write("# Grooves y fills de la biblioteca MIDI que usa el plugin\n\n")
        f.write("Generado por `tools/midilib/exportar.py`. Patrones unicos, 4/4, confianza alta o media. Particion por cancion o seccion: 85 % para el plugin, 15 % para las pruebas.\n")
        f.write("Datos derivados de bibliotecas comerciales con licencia del usuario: **solo uso privado, no distribuir**.\n\n")
        f.write("Tipicidad: parte de los 10 grooves mas parecidos (de otras canciones, de todos los estilos) que son del mismo estilo. El plugin se queda con los mas tipicos de cada genero.\n\n")
        f.write("| Estilo | Grooves disponibles | En el plugin | Tipicidad media (todos / elegidos) | De evaluacion | Fills disponibles | En el plugin | De evaluacion |\n|---|---|---|---|---|---|---|---|\n")
        fl = {e: (a, b) for e, a, b in resumen_f}
        for e, a, b, t_all, t_sel in resumen:
            fa, fb = fl.get(e, (0, 0))
            f.write("| %s | %d | %d | %.2f / %.2f | %d | %d | %d | %d |\n" % (e, a, b, t_all, t_sel, ev_g[e], fa, fb, ev_f[e]))
        for e, (fa, fb) in fl.items():
            if e not in {x[0] for x in resumen}:
                f.write("| %s | 0 | 0 | - | %d | %d | %d | %d |\n" % (e, ev_g[e], fa, fb, ev_f[e]))
        f.write("\nDescartados:\n\n| Estilo | Motivo | Patrones |\n|---|---|---|\n")
        for (e, m), n in sorted(descarte.items(), key=lambda kv: -kv[1])[:40]:
            f.write("| %s | %s | %d |\n" % (e, m, n))
    print("grooves (estilo, disponibles, elegidos, tipicidad todos, elegidos):", [(e, a, b, round(t1, 2), round(t2, 2)) for e, a, b, t1, t2 in resumen])
    print("fills:", resumen_f)
    print("evaluacion:", sum(ev_g.values()), "grooves,", sum(ev_f.values()), "fills")


if __name__ == "__main__":
    principal(sys.argv[1], sys.argv[2], sys.argv[3])
