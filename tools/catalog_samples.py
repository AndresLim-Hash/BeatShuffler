"""
Cataloga una coleccion de samples de cajas de ritmos y sintetizadores con la
taxonomia de percusion de BeatShuffler: familia, variante y origen (acustico o
electronico), a partir del nombre del archivo, sus carpetas y los names.txt de
algunas maquinas. Solo lee nombres: el audio lo analiza despues el entrenador.

Uso:  python -I catalog_samples.py <carpeta coleccion> <salida catalog.csv>

CSV (separado por ';'):
  ruta;familia;variante;origen;fuente;maquina;pista
    familia  - nombre de DrumClass (Kick, Snare... Fx) o vacio si no se sabe
    variante - subtipo (ver VARIANTS) o vacio
    origen   - Acoustic, Electronic o vacio
    fuente   - nombre | carpeta | names.txt | rechazado | ambiguo | sin-pistas
    pista    - la palabra que decidio la etiqueta (o el motivo del descarte)
"""
import os
import re
import sys
from collections import Counter, defaultdict

AUDIO = (".wav", ".aif", ".aiff")
CAMEL = re.compile(r"(?<=[a-z])(?=[A-Z])|(?<=[A-Za-z])(?=[0-9])|(?<=[0-9])(?=[A-Za-z])")


def tokens(text):
    text = CAMEL.sub(" ", text)
    return [t for t in re.split(r"[^A-Za-z0-9]+", text.lower()) if t]


# Lo que no es un golpe de percusion: bucles, frases, notas de instrumentos, voces...
REJECT = {
    "loop", "loops", "phrase", "phrases", "groove", "pattern", "seq", "arp", "bpm", "beat", "break",
    "bass", "ebass", "synth", "chord", "stab", "stabs", "pad", "lead", "piano", "organ", "string", "strings",
    "brass", "vox", "voice", "vocal", "vocals", "choir", "guitar", "gtr", "kalimba", "marimba", "xylophone",
    "vibes", "vibraphone", "glock", "glockenspiel", "celesta", "harp", "flute", "sax", "horn", "orch",
    "orchestra", "reverse", "rev", "rvs", "sweep", "riser", "uplifter", "downlifter", "whoosh", "roll",
    "fill", "talk", "speech", "word", "rap", "yeah", "hey", "sine", "saw", "square", "waveforms", "wave",
}
# "bass drum" no es un bajo
BASS_DRUM = ("bassdrum", "bdrum", "bassd")

# Palabras de cada familia. Los prefijos valen para nombres pegados ("snare02", "tomhi").
FAMILIES = {
    "Kick":       ({"kick", "kik", "kck", "bd", "bassdrum", "bdrum", "kicks", "bassd", "kd", "bdr", "kik", "ebd", "acbd", "xvkick", "bombo"}, ("kick", "bassdrum")),
    "Snare":      ({"snare", "snr", "sd", "sn", "snar", "snares", "snre", "snaredrum", "esnare", "xvsnare", "esn", "acsn", "jnglsn", "snrdrm"}, ("snare", "snr")),
    "Clap":       ({"clap", "claps", "clp", "cp", "hc", "handclap", "handclp", "hclap", "clapp"}, ("clap", "handclap")),
    "Rim":        ({"rim", "rimshot", "rs", "rmsht", "sidestick", "sstick", "xstick", "crossstick", "rimsh", "rshot"}, ("rim", "sidestick")),
    "Tom":        ({"tom", "toms", "tm", "lt", "mt", "ht", "ft", "dtom", "gtom", "lotom", "hitom", "midtom", "floortom", "tomh", "toml", "tomm", "lowtom", "hightom"}, ("tom",)),
    "OpenHat":    ({"ohh", "oh", "ophh", "openhat", "openhh", "hho", "hhop", "hhopen", "hhopn"}, ("openhat",)),
    "ClosedHat":  ({"chh", "ch", "clhh", "closedhat", "closedhh", "hhc", "hhcl", "hhclosed", "hhcls", "hh", "hat", "hats", "hihat", "hihats", "hhat", "hht", "pedal", "phh", "hhp", "hhpedal", "xvhat"}, ("hihat", "hhat")),
    "Ride":       ({"ride", "rd", "rde", "rid", "ridebell", "bellride"}, ("ride",)),
    "Crash":      ({"crash", "crsh", "crs", "cr", "cym", "cymb", "cymbal", "cymbals", "cy", "china", "splash", "chn", "spl", "gong"}, ("crash", "cymb", "cymbal")),
    "Cowbell":    ({"cowbell", "cowb", "cb", "cow", "cwbl", "cowbel"}, ("cowbell",)),
    "Conga":      ({"conga", "congas", "cga", "cng", "cg", "tumba", "quinto", "lconga", "hconga", "mconga"}, ("conga",)),
    "Bongo":      ({"bongo", "bongos", "bgo", "bng"}, ("bongo",)),
    "Shaker":     ({"shaker", "shk", "shak", "shake", "maraca", "maracas", "mrcs", "cabasa", "cabassa", "egg", "shekere"}, ("shaker", "maraca", "cabas")),
    "Tambourine": ({"tamb", "tambourine", "tambo", "tamborine", "tambrn", "pandeiro", "jingle", "sleigh", "rek", "riq"}, ("tambour", "tambor", "pandeir")),
    "Wood":       ({"clave", "claves", "clv", "block", "woodblock", "blk", "castanet", "castanets", "sticks", "wb"}, ("clave", "woodblock", "castan")),
    "Timbale":    ({"timbale", "timbales", "timbal", "timb", "paila"}, ("timbal",)),
    "Agogo":      ({"agogo", "agg"}, ("agogo",)),
    "Triangle":   ({"triangle", "tri", "trgl", "trngl"}, ("triang",)),
    "Snap":       ({"snap", "snaps", "fingersnap", "fsnap"}, ("fingersnap",)),
    "Scraper":    ({"guiro", "guira", "scrape", "rasp"}, ("guiro", "guira")),
    "WorldDrum":  ({"tabla", "baya", "bayan", "djembe", "surdo", "taiko", "odaiko", "timpani", "udu", "dholak", "doholla", "dhol", "cajon",
                    "darbuka", "darabuka", "dumbek", "doumbek", "bodhran", "mridangam", "kanjira", "talking", "logdrum", "repinique", "dhalak"}, ("djemb", "darbu", "timpan", "taiko")),
    "Fx":         ({"fx", "efx", "sfx", "efex", "zap", "laser", "blip", "bleep", "noise", "noiz", "glitch", "click", "metronome", "metro",
                    "ping", "pew", "scratch", "scr", "gun", "gunshot", "explosion", "bubble", "drip", "zip", "fxset", "tick"}, ("laser", "glitch")),
    "Perc":       ({"perc", "percussion", "prc", "percs", "whistle", "cuica", "vibraslap", "bells", "bell", "chimes", "percvoice", "xvperc"}, ("perc",)),
}

# Instrumentos concretos: si aparecen con otra palabra generica (aro, perc, fx), mandan ellos.
SPECIFIC = ["WorldDrum", "Timbale", "Conga", "Bongo", "Agogo", "Triangle", "Tambourine", "Wood", "Scraper", "Cowbell", "Snap"]

ACOUSTIC = {"acoustic", "ac", "acou", "real", "room", "amb", "ambi", "ambient", "ambience", "jazz", "rock", "brush", "brsh", "maple",
            "ludwig", "studio", "concert", "folk", "orchestral", "natural", "live", "wood", "birch", "vintage", "dw", "gretsch", "pearl"}
ELECTRONIC = {"electric", "elec", "electronic", "el", "analog", "ana", "synth", "syn", "techno", "house", "dance", "acid", "808", "909",
              "707", "606", "727", "626", "505", "simmons", "ebd", "esn", "eperc", "lofi", "digital", "fm", "electro", "trance", "edm",
              "dnb", "jungle", "industrial", "8bit", "chip", "bit", "modular", "noise", "zap"}
# Maquinas cuyo sonido es siempre sintetico (analogico o digital, sin muestras de bateria real)
ELECTRONIC_MACHINES = re.compile(
    r"TR ?-?(808|909|606|707|727|505|626|66|77|55|33)|TR808|CR ?-?(78|68|80|8000|1000)|CR78|CR68|KR ?-?55|KR55|KPR77|Minipops|DR-55|DR-110|"
    r"Simmons|Jomox|Vermona|Analog-Solutions|Moog|MultiMoog|MS-10|Monopoly|ARP|Access Virus|Nord|Elektron|Sonic-Potions|Mutable|"
    r"Noise-Engineering|Doepfer|Serge|Wiard|Cwejman|Fricke|Syncussion|Syndrum|Synare|Polivoks|Electro-Harmonix|Sidstation|Game-?Boy|"
    r"Casio VL|Casio PT|Stylophone|Acetone|Seeburg|Wurlitzer|Hammond|Farfisa|Maestro|EKO|Conn|Univox|Korg KR|Klone|Concussor|"
    r"Rattlesnake|Pearl SY|Pearl DRX|Coron|Daytone|Electro|Keio|Kent|Kay|Luxor|Melosonic|Elgam|Bontempi|Solton|Sound Auto|Jen |"
    r"Yamaha CS|Yamaha AN|Roland System|Roland SH|Roland MC-202|Roland Jupiter|Bass-Station|Novation Nova|Rhodes Polaris|"
    r"Oberheim Matrix|Dave Smith|Basimilus|AJK|Quasimidi|FutureRetro|Electronica|Formanta|Polyvox|Visco|Watford|Wiard|Estradin|"
    r"Mattel|Nasta|Quintronics|Video-Tech|Gulbransen|Kinsman|Rhythm-Prince|Select-A-Rhythm|Rhythm-Jester|Ritmo|Rhythm-Maker",
    re.IGNORECASE)


def variant_for(family, toks, joined):
    has = lambda *w: any(t in w for t in toks)
    if family == "Kick" and (has("808", "sub", "boom", "long", "lng", "subkick") or "808" in joined):
        return "Kick808"
    if family == "Snare":
        if has("brush", "brsh", "brushes", "bsh"):
            return "SnareBrush"
        if has("piccolo", "picc", "pic", "picolo"):
            return "SnarePiccolo"
    if family == "ClosedHat" and has("pedal", "foot", "phh", "pdl", "hhp", "hhpedal", "ft"):
        return "HatPedal"
    if family == "OpenHat" and has("half", "semi", "hlf", "halfopen"):
        return "HatHalf"
    if family == "Ride":
        return "RideBell" if has("bell", "cup", "ridebell", "bellride") else "RideBow"
    if family == "Crash":
        if has("china", "chn", "chinese"):
            return "China"
        if has("splash", "spl", "splsh"):
            return "Splash"
        if has("gong", "tamtam"):
            return "Gong"
        return "CrashCym"
    if family == "Shaker":
        return "Cabasa" if has("cabasa", "cabassa") else "ShakerMaraca"
    if family == "Perc":
        if has("whistle"): return "Whistle"
        if has("cuica"): return "Cuica"
        if has("vibraslap"): return "Vibraslap"
        if has("bell", "bells", "chimes"): return "Bells"
        return ""
    if family == "WorldDrum":
        if has("tabla", "baya", "bayan"): return "Tabla"
        if has("djembe") or "djemb" in joined: return "Djembe"
        if has("surdo"): return "Surdo"
        if has("taiko", "odaiko", "timpani") or "timpan" in joined: return "Taiko"
        return ""
    if family == "Fx":
        if has("zap", "laser", "blip", "bleep", "ping", "pew"): return "FxZap"
        if has("noise", "noiz"): return "FxNoise"
        if has("click", "metronome", "metro", "tick"): return "FxClick"
        if has("scratch", "scr"): return "FxScratch"
        return ""
    return ""


def origin_for(machine, all_toks, source_rel):
    acoustic = any(t in ACOUSTIC for t in all_toks) or re.search(r"(^|[\\/ _-])Ac[A-Z]", source_rel) is not None
    electronic = any(t in ELECTRONIC for t in all_toks) or re.search(r"(^|[\\/ _-])E(BD|Sn|Perc|Tom)", source_rel) is not None
    if acoustic and not electronic:
        return "Acoustic"
    if electronic and not acoustic:
        return "Electronic"
    if ELECTRONIC_MACHINES.search(machine):
        return "Electronic"
    return ""


def matches(toks, min_len):
    joined = "".join(toks)
    found = []
    for fam, (words, prefixes) in FAMILIES.items():
        if any(len(t) >= min_len and t in words for t in toks) or any(joined.startswith(p) or any(t.startswith(p) for t in toks) for p in prefixes):
            found.append(fam)
    return found


def resolve(found, toks):
    s = set(found)
    if len(s) == 1:
        fam = found[0]
        if fam == "ClosedHat" and any(t in ("op", "open", "opn", "o") for t in toks):
            return "OpenHat"
        return fam
    for spec in SPECIFIC:
        rest = s - {spec, "Rim", "Perc", "Fx", "Tom", "Crash", "ClosedHat"}
        if spec in s and not rest:
            return spec
    pairs = {
        frozenset({"ClosedHat", "OpenHat"}): "OpenHat",
        frozenset({"Snare", "Rim"}): "Rim",
        frozenset({"Snare", "Clap"}): "Clap",
        frozenset({"Clap", "Snap"}): "Snap",
        frozenset({"Ride", "Cowbell"}): "Ride",
        frozenset({"Ride", "Crash"}): "Ride",
        frozenset({"Ride", "Perc"}): "Ride",
        frozenset({"Tambourine", "Shaker"}): "Tambourine",
        frozenset({"Wood", "Rim"}): "Wood",
    }
    if frozenset(s) in pairs:
        return pairs[frozenset(s)]
    if s == {"Kick", "Tom"} and "floor" in toks:
        return "Tom"
    # Un efecto o "perc" junto a un instrumento: es ese instrumento (procesado)
    drums = s - {"Fx", "Perc"}
    if len(drums) == 1:
        return next(iter(drums))
    return None


def classify(name, folders, machine):
    machine_toks = set(tokens(machine))
    sources = [(name, 1, "nombre")] + [(f, 3, "carpeta") for f in folders[::-1] if set(tokens(f)) != machine_toks]
    for source, min_len, kind in sources:
        toks = [t for t in tokens(source) if kind == "nombre" or t not in machine_toks]
        if not toks:
            continue
        has_bass_drum = any(b in "".join(toks) for b in BASS_DRUM)
        rejected = [t for t in toks if t in REJECT and not (t == "bass" and has_bass_drum)]
        found = matches(toks, min_len)
        if rejected and not (found and set(found) - {"Fx", "Perc"} and not {"loop", "loops", "phrase", "bpm", "roll", "fill", "reverse", "rev"} & set(rejected)):
            return None, "rechazado", rejected[0], toks
        if found:
            fam = resolve(found, toks)
            if fam is None:
                return None, "ambiguo", "+".join(sorted(set(found))), toks
            return fam, kind, source, toks
    return None, "sin-pistas", "", []


def read_names_txt(folder):
    """names.txt de algunas maquinas (00.wav=mt100_bd)."""
    names = {}
    path = os.path.join(folder, "names.txt")
    if os.path.isfile(path):
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                if "=" in line:
                    k, v = line.strip().split("=", 1)
                    names[k.strip().lower()] = v.strip()
    return names


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 1
    root, out = sys.argv[1], sys.argv[2]
    rows = []
    stats = Counter()
    fams = Counter()
    variants = defaultdict(Counter)
    origins = defaultdict(Counter)
    machines = defaultdict(set)

    for dirpath, _, files in os.walk(root):
        rel = os.path.relpath(dirpath, root)
        parts = [] if rel == "." else rel.split(os.sep)
        machine = parts[0] if parts else ""
        named = read_names_txt(dirpath)
        for fn in sorted(files):
            if not fn.lower().endswith(AUDIO):
                continue
            stem = os.path.splitext(fn)[0]
            label_name = stem
            via_names = False
            if fn.lower() in named:
                label_name = named[fn.lower()]
                via_names = True
            fam, kind, hint, toks = classify(label_name, parts[1:], machine)
            if via_names and fam:
                kind = "names.txt"
            all_toks = toks + tokens(rel)
            var = variant_for(fam, toks, "".join(toks)) if fam else ""
            org = origin_for(machine, all_toks, rel) if fam else ""
            if fam in ("Kick", "Snare", "Tom") and not var and org:
                var = fam + org   # KickAcoustic, SnareElectronic...
            rows.append((os.path.join(dirpath, fn), fam or "", var, org, kind, machine, hint))
            stats[kind] += 1
            if fam:
                fams[fam] += 1
                machines[fam].add(machine)
                if var: variants[fam][var] += 1
                origins[fam][org or "?"] += 1

    with open(out, "w", encoding="utf-8") as f:
        f.write("ruta;familia;variante;origen;fuente;maquina;pista\n")
        for r in rows:
            f.write(";".join(x.replace(";", ",") for x in r) + "\n")

    labeled = sum(fams.values())
    print(f"archivos: {len(rows)}  etiquetados: {labeled}  fuentes: {dict(stats)}")
    for fam, n in fams.most_common():
        v = ", ".join(f"{k} {c}" for k, c in variants[fam].most_common())
        o = ", ".join(f"{k} {c}" for k, c in origins[fam].most_common())
        print(f"  {fam:11s} {n:6d}  maquinas {len(machines[fam]):3d}  | {o} | {v}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
