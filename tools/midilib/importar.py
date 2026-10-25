"""Importa una biblioteca de MIDI de bateria (carpeta MIDI de EZdrummer) a un corpus.

Lee la biblioteca SIN modificarla (las bases midiDB se abren en solo lectura e
inmutables) y escribe, fuera del repositorio, un corpus en JSON Lines comprimido con un
patron por archivo:

  - procedencia: ruta, biblioteca, de donde salen el genero y el mapa de notas;
  - metadatos de Toontrack (midiDB) si los hay: genero, tipo (Beat, Fill...), toque
    (Straight, Swing, Half Time...), tempo, intensidad, compas, cabecera;
  - si no, lo que dicen las carpetas (seccion, compas, tempo), con menos confianza;
  - el estilo del plugin al que corresponde (o ninguno) con su confianza y el motivo;
  - los golpes en lineas del plugin (K S I C H O R Y T P B W Z V) con compas, posicion
    en 1/24 de negra, tono de tom, nivel (0 fantasma, 1 normal, 2 acento), desfase real
    y velocidad;
  - una huella del contenido para encontrar duplicados (dup_of = el primero visto).

Es reproducible e idempotente: los archivos se recorren en orden y la salida se
reescribe entera.

  python -I importar.py <carpeta MIDI> <corpus.jsonl.gz> [biblioteca1,biblioteca2...]
"""
import gzip
import hashlib
import json
import os
import re
import sqlite3
import struct
import sys
from collections import Counter, defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from generos import asignar_estilo  # noqa: E402

# --- Mapa de notas ----------------------------------------------------------------------

# Piezas de los kitpieces de Toontrack -> linea del plugin (None = no se usa).
PIEZA_LINEA = {
    "Kick": "K", "Bass Drum": "K",
    "Snare": "S", "Hi-Snare": "S", "Brushes": "S", "Brush": "S",
    "Sidestick": "I", "Rim": "I", "Rimshot": "I",
    "Claps": "C", "Clap": "C", "Snaps": "C", "Clapper": "C",
    "Hi-Hat": "H", "Hi-Hat Pedal": "H", "X-Hats": "H",
    "Ride": "R", "Ride Cymbal": "R", "Ride Cymbals": "R",
    "Crash": "Y", "Crash Cymbals": "Y", "China": "Y", "Splash": "Y", "Chinese Cymbals": "Y",
    "Stack": "Y", "Cymbals": "Y", "Splash Cymbals": "Y", "Crash/Splash Cymbals": "Y", "Choke": "Y",
    "Toms": "T", "High Toms": "T", "Octoban": "T", "Timbale": "T", "Timbales": "T",
    "Conga": "P", "Hand Drum": "P", "Djembe": "P", "Udu": "P", "Boobam": "P",
    "Bongo": "B",
    "Cowbell": "W", "Bell": "W", "Agogo": "W",
    "Shaker": "Z", "Maracas": "Z", "Cabasa": "Z", "Caxixi": "Z", "Shekere": "Z", "Guiro": "Z",
    "Rattle": "Z", "Afuche": "Z", "Tambourine": "Z", "Shaker Pad": "Z", "Tambourine Pad": "Z",
    "Claves": "V", "Woodblock": "V", "Woodblocks": "V", "Temple Blocks": "V",
}

# Mapa estandar de Toontrack (kitpieces de Superior Drummer 3): hat cerrado, abierto y pedal.
HAT_CERRADO = {11, 22, 42, 61, 62, 63, 64, 65, 119}
HAT_ABIERTO = {7, 8, 9, 12, 13, 14, 15, 16, 17, 18, 19, 20, 24, 25, 26, 46, 60, 120, 121, 122, 123, 124}
HAT_PEDAL = {10, 21, 23, 44}
# Tono de los toms en el mapa de Toontrack (los extra, 72-82, aproximados).
TOM_AGUDO = {48, 50, 71, 72, 73, 74, 75}
TOM_MEDIO = {45, 47, 76, 77, 78}
TOM_GRAVE = {41, 43, 58, 79, 80, 81, 82}

TOKEN = re.compile(r'"[^"]*"|\{|\}|[^\s{}"]+')


def leer_kitpieces(path):
    """nota -> (pieza, subpieza) de un archivo kitpieces."""
    with open(path, encoding="utf-8", errors="replace") as f:
        toks = TOKEN.findall(f.read())
    mapa, pila, pendiente, i = {}, [], None, 0
    while i < len(toks):
        t = toks[i]
        if t in ("name", "subname", "group") and i + 1 < len(toks):
            pendiente = (t, toks[i + 1].strip('"'))
            i += 2
            continue
        if t == "{":
            pila.append(pendiente or ("?", "?"))
            pendiente = None
        elif t == "}":
            if pila:
                pila.pop()
        elif t == "note" and i + 1 < len(toks):
            pieza = next((n for k, n in pila if k == "name"), "?")
            sub = next((n for k, n in reversed(pila) if k == "subname"), "")
            try:
                mapa[int(toks[i + 1])] = (pieza, sub)
            except ValueError:
                pass
            i += 2
            continue
        i += 1
    return mapa


def linea_de(nota, pieza):
    """(linea, tono) de una nota con su pieza; None si no es de bateria o percusion util."""
    linea = PIEZA_LINEA.get(pieza)
    if linea is None:
        return None
    if linea == "H":
        if nota in HAT_ABIERTO:
            return ("O", 0)
        if nota in HAT_PEDAL or pieza == "Hi-Hat Pedal":
            return ("h", 0)  # pedal: se decide despues si cuenta como hat
        return ("H", 0)
    if linea == "T":
        return ("T", "h" if nota in TOM_AGUDO else "l" if nota in TOM_GRAVE else "m")
    return (linea, 0)


# --- Lector de MIDI ---------------------------------------------------------------------

def varlen(d, p):
    v = 0
    while True:
        b = d[p]
        p += 1
        v = (v << 7) | (b & 0x7F)
        if not b & 0x80:
            return v, p


def leer_midi(path):
    """(tpq, notas [(tick, nota, vel)], tempos [(tick, bpm)], compases [(tick, num, den)])."""
    with open(path, "rb") as f:
        d = f.read()
    if d[:4] != b"MThd":
        raise ValueError("no es MIDI")
    hlen = struct.unpack(">I", d[4:8])[0]
    _, ntrk, div = struct.unpack(">HHH", d[8:14])
    if div & 0x8000:
        raise ValueError("division SMPTE")
    p = 8 + hlen
    notas, tempos, sigs = [], [], []
    for _ in range(ntrk):
        while p + 8 <= len(d) and d[p:p + 4] != b"MTrk":
            p += 1
        if p + 8 > len(d):
            break
        tlen = struct.unpack(">I", d[p + 4:p + 8])[0]
        q, fin, tick, status = p + 8, min(len(d), p + 8 + tlen), 0, 0
        while q < fin:
            delta, q = varlen(d, q)
            tick += delta
            if q >= fin:
                break
            b = d[q]
            if b & 0x80:
                status = b
                q += 1
            if status == 0xFF:
                tipo = d[q]
                n, q = varlen(d, q + 1)
                datos = d[q:q + n]
                q += n
                if tipo == 0x51 and n == 3:
                    us = (datos[0] << 16) | (datos[1] << 8) | datos[2]
                    if us > 0:
                        tempos.append((tick, 60000000.0 / us))
                elif tipo == 0x58 and n >= 2:
                    sigs.append((tick, datos[0], 2 ** datos[1]))
                elif tipo == 0x2F:
                    break
            elif status in (0xF0, 0xF7):
                n, q = varlen(d, q)
                q += n
            else:
                tipo = status & 0xF0
                if tipo in (0xC0, 0xD0):
                    q += 1
                else:
                    a, v = d[q], d[q + 1]
                    q += 2
                    if tipo == 0x90 and v > 0:
                        notas.append((tick, a, v))
        p = fin
    return div, notas, tempos, sigs


# --- Metadatos de Toontrack (midiDB) -----------------------------------------------------

def leer_db(path):
    """ruta relativa (minusculas) -> metadatos, de una midiDB (solo lectura, inmutable)."""
    out = {}
    uri = "file:" + path.replace("\\", "/") + "?mode=ro&immutable=1"
    con = sqlite3.connect(uri, uri=True)
    try:
        cur = con.cursor()
        tablas = {r[0] for r in cur.execute("select name from sqlite_master where type='table'")}
        if "MIDIENTITY" not in tablas:
            return out
        tabla = lambda t: {r[0]: r[1] for r in cur.execute("select ID, Name from " + t)} if t in tablas else {}
        paths = {r[0]: r[1] for r in cur.execute("select ID, Path from PATHS")}
        files, genre, sigs, header = tabla("FILENAMES"), tabla("GENRE"), tabla("TIMESIGS"), tabla("HEADER")
        groups = tabla("TAGGROUP")
        tags = {r[0]: (r[1], groups.get(r[2], "?")) for r in cur.execute("select ID, Name, GroupID from TAGS")} if "TAGS" in tablas else {}
        ent_tags = defaultdict(list)
        if "REL_ENT_TAGS" in tablas:
            for e, t, _ in cur.execute("select EntID, TagID, IsFactory from REL_ENT_TAGS"):
                ent_tags[e].append(tags.get(t, ("?", "?")))
        cols = [r[1] for r in cur.execute("pragma table_info('MIDIENTITY')")]
        for r in cur.execute("select * from MIDIENTITY"):
            e = dict(zip(cols, r))
            ruta = paths.get(e.get("PathID"), "")
            if ruta.startswith("_EZD2MIDI_"):
                ruta = ruta[len("_EZD2MIDI_"):]
            ruta += files.get(e.get("FilenameID"), "")
            t = ent_tags.get(e["ID"], [])
            out[ruta.lower()] = {
                "genero": genre.get(e.get("GenreID"), ""),
                "tipo": sorted({n for n, g in t if g == "Type"}),
                "toque": sorted({n for n, g in t if g != "Type"}),
                "nombre": e.get("Name") or "",
                "cabecera": header.get(e.get("HeaderID"), "") or "",
                "tempo": e.get("Tempo"),
                "intensidad": e.get("Intensity"),
                "compas": sigs.get(e.get("TimeSigID"), ""),
            }
    finally:
        con.close()
    return out


# --- Carpetas -----------------------------------------------------------------------------

SIN_PREFIJO = re.compile(r"^[^@]*@")
COMPAS_CARPETA = re.compile(r"(\d+)#(\d+)")
TEMPO_TEXTO = re.compile(r"(\d{2,3})\s*_?BPM", re.IGNORECASE)


def info_carpetas(rel):
    partes = rel.split("/")
    limpias = [SIN_PREFIJO.sub("", x) for x in partes[1:-1]]
    texto = " / ".join(limpias)
    compas = ""
    for x in limpias:
        m = COMPAS_CARPETA.search(x)
        if m:
            compas = m.group(1) + "/" + m.group(2)
    tempo = None
    for x in partes[1:]:
        m = TEMPO_TEXTO.search(x) or re.match(r"^(\d{2,3})-S", x)
        if m:
            tempo = float(m.group(1))
    return texto, compas, tempo


# --- Importacion --------------------------------------------------------------------------

def principal(root, salida, solo=None):
    root = os.path.abspath(root)
    bibliotecas = sorted(x for x in os.listdir(root) if os.path.isdir(os.path.join(root, x)) and (not solo or x in solo))
    mapa_global = leer_kitpieces(os.path.join(root, "000011@SUPERIOR_DRUMMER_3", "kitpieces"))

    vistos = {}           # huella -> id del primero
    cuenta = Counter()
    sin_mapa = Counter()
    n = 0
    with gzip.open(salida, "wt", encoding="utf-8") as out:
        for lib in bibliotecas:
            base = os.path.join(root, lib)
            kp = os.path.join(base, "kitpieces")
            mapa = leer_kitpieces(kp) if os.path.exists(kp) else mapa_global
            mapa_origen = "propio" if os.path.exists(kp) else "toontrack"
            meta = {}
            for dirpath, _, files in os.walk(base):
                if "midiDB" in files:
                    meta.update(leer_db(os.path.join(dirpath, "midiDB")))
            for dirpath, dirs, files in os.walk(base):
                dirs.sort()
                for fn in sorted(files):
                    if not fn.lower().endswith((".mid", ".midi")):
                        continue
                    full = os.path.join(dirpath, fn)
                    rel = os.path.relpath(full, root).replace("\\", "/")
                    n += 1
                    if n % 20000 == 0:
                        print("  %d archivos..." % n, flush=True)
                    try:
                        tpq, notas, tempos, sigs = leer_midi(full)
                    except Exception as ex:  # archivo roto: se anota y se sigue
                        cuenta["error"] += 1
                        out.write(json.dumps({"ruta": rel, "biblioteca": lib, "error": str(ex)}) + "\n")
                        continue
                    m = meta.get(rel.lower())
                    carpetas, compas_carpeta, tempo_carpeta = info_carpetas(rel)
                    compas = (m or {}).get("compas") or (("%d/%d" % sigs[0][1:]) if sigs else compas_carpeta) or "4/4"
                    try:
                        num, den = (int(x) for x in compas.split("/"))
                    except ValueError:
                        num, den = 4, 4
                    negras_compas = num * 4.0 / den
                    bpm = (m or {}).get("tempo") or (tempos[0][1] if tempos else None) or tempo_carpeta

                    golpes, usadas, total = [], Counter(), 0
                    for tick, nota, vel in notas:
                        total += 1
                        pieza = mapa.get(nota, ("?", ""))[0]
                        ld = linea_de(nota, pieza)
                        if ld is None:
                            sin_mapa[(mapa_origen, pieza, nota)] += 1
                            continue
                        golpes.append((tick / tpq, ld[0], ld[1], vel))
                        usadas[ld[0]] += 1
                    mapeadas = sum(usadas.values())

                    # Pedal del hat: cuenta como hat (suave) solo si no hay hat de mano en el compas.
                    con_hat = {int(q // negras_compas) for q, l, _, _ in golpes if l in ("H", "O")}
                    golpes = [(q, "H", 0, v) if l == "h" else (q, l, t, v) for q, l, t, v in golpes
                              if l != "h" or int(q // negras_compas) not in con_hat]

                    # Nivel por linea: acento cerca del maximo de la linea, fantasma muy por debajo.
                    vmax = defaultdict(int)
                    for _, l, _, v in golpes:
                        vmax[l] = max(vmax[l], v)
                    hits = []
                    for q, l, t, v in sorted(golpes):
                        x = q * 24.0
                        pos = int(round(x))
                        top = vmax[l]
                        nivel = 2 if (v >= 0.9 * top and v >= 90) else 0 if v < min(55, 0.5 * top) else 1
                        hits.append([pos // int(round(negras_compas * 24)), pos % int(round(negras_compas * 24)), l, t, nivel,
                                     int(round((x - pos) * 100)), v])
                    # Compases: el ultimo compas con golpes, salvo que solo tenga la llegada al 1
                    # (el crash o el kick que cierra un fill).
                    llegada = False
                    compases = 0
                    if hits:
                        ultimo = max(h[0] for h in hits)
                        llegada = ultimo > 0 and all(h[1] <= 2 for h in hits if h[0] == ultimo)
                        compases = ultimo if llegada else ultimo + 1

                    # Huella: compas, posicion y linea (sin velocidad), con el compas del archivo.
                    firma = compas + "|" + ";".join("%d.%d.%s" % (h[0], h[1], h[2]) for h in hits)
                    huella = hashlib.sha1(firma.encode()).hexdigest()[:16]
                    pid = hashlib.sha1(rel.encode()).hexdigest()[:12]
                    dup_of = vistos.get(huella) if hits else None
                    if hits and dup_of is None:
                        vistos[huella] = pid

                    est = asignar_estilo(lib, rel, carpetas, m, compas, bpm)
                    tipo = (m or {}).get("tipo") or []
                    rec = {
                        "id": pid, "ruta": rel, "biblioteca": lib, "mapa": mapa_origen,
                        "metadatos": "midiDB" if m else "carpetas",
                        "genero_tt": (m or {}).get("genero", ""), "cabecera": (m or {}).get("cabecera", ""),
                        "nombre": (m or {}).get("nombre", ""), "tipo": tipo, "toque": (m or {}).get("toque") or [],
                        "intensidad": (m or {}).get("intensidad"), "carpetas": carpetas,
                        "compas": compas, "bpm": round(float(bpm), 2) if bpm else None, "compases": compases, "llegada": llegada,
                        "notas": total, "mapeadas": mapeadas, "lineas": dict(usadas),
                        "estilo": est["estilo"], "confianza": est["confianza"], "motivo": est["motivo"],
                        "funcion": est["funcion"], "huella": huella, "dup_of": dup_of, "golpes": hits,
                    }
                    cuenta["ok"] += 1
                    cuenta["duplicado" if dup_of else "unico"] += 1
                    out.write(json.dumps(rec, ensure_ascii=False) + "\n")

    print("archivos:", n, dict(cuenta))
    print("notas sin linea (mas comunes):", sin_mapa.most_common(25))


if __name__ == "__main__":
    principal(sys.argv[1], sys.argv[2], set(sys.argv[3].split(",")) if len(sys.argv) > 3 else None)
