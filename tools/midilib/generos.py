"""Reglas para asignar un MIDI de la biblioteca a un estilo del plugin (Source/gen/Styles.cpp).

Combina, por este orden:
  1. el subestilo que nombra la cabecera, las carpetas o el archivo (Bossa, Songo, One-Drop...);
  2. el genero que da Toontrack en su midiDB (Latin, Reggae, Metal...);
  3. el nombre de la biblioteca (SALSA_GROOVES, REAL_REGGAE...).

Confianza: "alta" si el subestilo y el genero (o la biblioteca) coinciden, "media" si solo
hay una de las dos cosas, "baja" si se deduce de un genero amplio. Sin estilo ("") cuando
el plugin no tiene ese genero (country, ska, R&B, fusion, progresivo...) o no hay datos para
saberlo: se registra el motivo en vez de inventar una clasificacion.
"""
import re

# (estilo, palabras): la primera que aparezca gana. Mas especificas primero.
SUBESTILOS = [
    ("bossanova", ["BOSSA"]),
    ("samba", ["SAMBA", "PARTIDO ALTO", "PARTIDO_ALTO", "BAIAO", "BATUCADA"]),
    ("chachacha", ["CHA CHA", "CHA-CHA", "CHACHA", "CHA_CHA"]),
    ("bolero", ["BOLERO"]),
    ("merengue", ["MERENGUE"]),
    ("cumbia", ["CUMBIA"]),
    ("bachata", ["BACHATA"]),
    ("reggaeton", ["REGGAETON"]),
    ("dembow", ["DEMBOW"]),
    ("soca", ["SOCA"]),
    ("salsa", ["SALSA", "MAMBO", "SONGO", "TUMBAO", "MARTILLO", "CASCARA", "TIMBA", "GUAGUANCO", "GUARACHA",
               "MOZAMBIQUE", "CORO", "SON 1", "SON 9", "SON 8", "SON_", " SON "]),
    ("afrobeat", ["AFROBEAT", "AFRO BEAT", "FELA", "TONY ALLEN"]),
    ("dancehall", ["DANCEHALL"]),
    ("reggae", ["ONE-DROP", "ONE DROP", "ONE_DROP", "STEPPERS", "ROCKERS", "REGGAE", "ROOTS SLOW",
                "ROOTS MID", "ROOTS FAST", "DUB "]),
    ("trap", ["TRAP"]),
    ("ukdrill", ["DRILL"]),
    ("hiphop", ["BOOM_BAP", "BOOM BAP", "OLD_SCHOOL_RAP", "OLD SCHOOL HIP", "CLASSIC_BREAKS", "HIP-HOP",
                "HIP HOP", "HIPHOP", "LO-FI", "DETROIT_OFFBEAT", "G_FUNK"]),
    ("techno", ["TECHNO"]),
    ("deephouse", ["DEEP HOUSE", "DEEP_HOUSE"]),
    ("house", ["HOUSE"]),
    ("trance", ["TRANCE"]),
    ("dnb", ["DRUM AND BASS", "DRUM & BASS", "DRUM_AND_BASS", "DNB", "D&B"]),
    ("jungle", ["JUNGLE"]),
    ("breakbeat", ["BREAKBEAT", "BIG BEAT", "BIG_BEAT"]),
    ("ukgarage", ["GARAGE", "2-STEP", "2 STEP", "2STEP"]),
    ("dubstep", ["DUBSTEP"]),
    ("synthwave", ["SYNTHWAVE"]),
    ("disco", ["DISCO"]),
    ("punk", ["POP_PUNK", "POP PUNK", "PUNK", "HARDCORE", "D BEAT", "D-BEAT", "EMOCORE", "YOUTH_CREW", "CRUST"]),
    ("metal", ["METAL", "THRASH", "TRASH_METAL", "DEATH", "DOOM", "DJENT", "GRIND", "BLASTBEAT", "BLAST BEAT"]),
    ("blues", ["BLUES"]),   # "shuffle" es un toque, no un genero ("Motown Shuffle" es soul)
    ("jazz", ["JAZZ", "BIG_BAND", "BIG BAND", "BEBOP", "BRUSHES", "MEDIUM SWING", "UPTEMPO SWING", "SLOW SWING"]),
    ("funk", ["FUNK", "SOUL", "MOTOWN", "NEW ORLEANS", "SECOND LINE", "JAMES BROWN", "CLASSIC JB"]),
    ("indie", ["INDIE"]),
    ("pop", ["POP", "HITMAKER", "NUMBER_1_HITS", "NO1 HITS"]),
    ("rock", ["ROCK", "ARENA", "AOR", "GRUNGE", "BRITISH_INVASION", "BACKBEATS"]),
]

# Generos del plugin que no tiene: se anotan y no se asignan.
NO_EN_PLUGIN = [
    ("country", ["COUNTRY", "NASHVILLE", "AMERICANA", "MUSIC_CITY", "BLUEGRASS", "TRAINBEAT", "TRAIN BEAT", "TWO BEAT"]),
    ("ska", ["SKA"]),
    ("rnb", ["R&B", "RNB", "NEW_JACK", "NEW JACK"]),
    ("fusion", ["FUSION"]),
    ("progresivo", ["PROGRESSIVE", "PROG_", "ODD_METER", "POLYMETR", "POLYRHYTHM"]),
    ("gospel", ["GOSPEL", "PRAISE"]),
    ("orquestal", ["ORCHESTRAL", "CINEMATIC", "TAIKO", "TIMPANI", "MILITARY", "MARCH"]),
]

# Genero de Toontrack -> estilo por defecto (con confianza baja) cuando no hay subestilo.
GENERO_TT = {
    "Metal": "metal", "Jazz": "jazz", "Funk": "funk", "Soul": "funk", "Blues": "blues",
    "Hip Hop": "hiphop", "Disco": "disco", "Reggae": "reggae", "Pop/Rock/Country": "rock",
}
# Generos de Toontrack que no se asignan sin subestilo.
GENERO_TT_VAGO = {"Latin", "Electronic", "Fusion", "Experimental", "Any", "Orchestral", "Modern R&B"}

# Familias que se confirman entre si (el subestilo y el genero de Toontrack).
FAMILIA = {
    "bossanova": "Latin", "samba": "Latin", "chachacha": "Latin", "bolero": "Latin", "merengue": "Latin",
    "cumbia": "Latin", "bachata": "Latin", "salsa": "Latin", "soca": "Latin", "reggaeton": "Reggae",
    "dembow": "Latin", "dancehall": "Reggae", "reggae": "Reggae", "trap": "Hip Hop", "ukdrill": "Hip Hop",
    "hiphop": "Hip Hop", "techno": "Electronic", "deephouse": "Electronic", "house": "Electronic",
    "trance": "Electronic", "dnb": "Electronic", "jungle": "Electronic", "breakbeat": "Electronic",
    "ukgarage": "Electronic", "dubstep": "Electronic", "synthwave": "Electronic", "disco": "Disco",
    "punk": "Pop/Rock/Country", "metal": "Metal", "blues": "Blues", "jazz": "Jazz", "funk": "Funk",
    "indie": "Pop/Rock/Country", "pop": "Pop/Rock/Country", "rock": "Pop/Rock/Country", "afrobeat": "Funk",
}


_norma = lambda s: re.sub(r"[\s_\-/#]+", " ", s.upper()).strip()
_patrones = {}


def _hay(palabra, texto):
    """La palabra (o frase) entera en el texto normalizado: "Stone House" si, "Houses" no."""
    if palabra not in _patrones:
        _patrones[palabra] = re.compile(r"(?<![A-Z0-9])" + re.escape(_norma(palabra)) + r"(?![A-Z0-9])")
    return _patrones[palabra].search(texto) is not None


def _buscar(texto, tabla):
    texto = _norma(texto)
    for estilo, palabras in tabla:
        for p in palabras:
            if _hay(p, texto):
                return estilo, p
    return None, None


def _todos(texto, tabla):
    """Todos los estilos que nombra un texto (para ver si un nombre de biblioteca mezcla generos)."""
    texto = _norma(texto)
    return {e for e, palabras in tabla if any(_hay(p, texto) for p in palabras)}


# Palabras de estilos electronicos que, en un pack o genero no electronico, suelen ser
# nombres de cancion ("Stone House") o de otra cosa ("Jungle" en un pack de jazz).
ELECTRONICOS = {"techno", "deephouse", "house", "trance", "dnb", "jungle", "breakbeat", "ukgarage", "dubstep", "synthwave"}


def funcion_de(meta, carpetas, ruta):
    """beat, fill, intro, final o seccion (breakdown, build-up, drop...)."""
    tipo = (meta or {}).get("tipo") or []
    if "Fill" in tipo:
        return "fill"
    if "Ending" in tipo:
        return "final"
    texto = (carpetas + " " + ruta.rsplit("/", 1)[-1]).upper()
    if "FILL" in texto:
        return "fill"
    if "ENDING" in texto or "OUTRO" in texto:
        return "final"
    if "INTRO" in texto or "PICKUP" in texto or "COUNT-IN" in texto:
        return "intro"
    if any(p in texto for p in ("BREAKDOWN", "BUILDUP", "BUILD-UP", "DROP", "BREAKS", "DRUM_BREAK")):
        return "seccion"
    return "beat"


def asignar_estilo(biblioteca, ruta, carpetas, meta, compas, bpm):
    nombre_bib = re.sub(r"^[^@]*@", "", biblioteca).upper()
    cabecera = ((meta or {}).get("cabecera") or "") + " " + ((meta or {}).get("nombre") or "")
    archivo = ruta.rsplit("/", 1)[-1]
    # El subestilo se busca en la cabecera, las carpetas y el archivo; la biblioteca, aparte.
    texto = cabecera + " " + carpetas + " " + archivo
    genero = (meta or {}).get("genero") or ""
    funcion = funcion_de(meta, carpetas, ruta)

    fuera, palabra_fuera = _buscar(texto, NO_EN_PLUGIN)
    estilo, palabra = _buscar(texto, SUBESTILOS)
    estilo_bib, palabra_bib = _buscar(nombre_bib, SUBESTILOS)
    fuera_bib, palabra_fuera_bib = _buscar(nombre_bib, NO_EN_PLUGIN)
    # Un nombre de biblioteca que mezcla generos (FUNK_HIP_HOP_RB) no decide nada.
    if len(_todos(nombre_bib, SUBESTILOS) | _todos(nombre_bib, NO_EN_PLUGIN)) > 1:
        estilo_bib = fuera_bib = None

    # Un genero que el plugin no tiene, nombrado en el propio patron, manda (country "Two Beat"...).
    if fuera and not estilo:
        return {"estilo": "", "confianza": "", "motivo": "no esta en el plugin: %s (%s)" % (fuera, palabra_fuera), "funcion": funcion}

    if estilo:
        confirma = (genero and FAMILIA.get(estilo) == genero) or (estilo_bib == estilo)
        motivo = "subestilo '%s'%s" % (palabra, (" + genero %s" % genero) if genero else "")
        familia_otra = (genero and genero != "Electronic") or (estilo_bib and estilo_bib not in ELECTRONICOS)
        if not confirma and estilo in ELECTRONICOS and familia_otra:
            return {"estilo": estilo, "confianza": "baja", "motivo": motivo + " en un pack o genero no electronico", "funcion": funcion}
        if not confirma and estilo == "trap" and genero == "Jazz":
            return {"estilo": "", "confianza": "", "motivo": "'traps' es la bateria en jazz", "funcion": funcion}
        if not confirma and fuera_bib:
            return {"estilo": estilo, "confianza": "baja", "motivo": motivo + " en una biblioteca de %s" % fuera_bib, "funcion": funcion}
        return {"estilo": estilo, "confianza": "alta" if confirma else "media", "motivo": motivo, "funcion": funcion}

    if genero in GENERO_TT:
        if fuera_bib:
            return {"estilo": "", "confianza": "", "motivo": "biblioteca de %s (%s)" % (fuera_bib, palabra_fuera_bib), "funcion": funcion}
        e = estilo_bib if estilo_bib and FAMILIA.get(estilo_bib) == genero else GENERO_TT[genero]
        conf = "media" if estilo_bib == e else "baja"
        return {"estilo": e, "confianza": conf, "motivo": "genero %s%s" % (genero, (" + biblioteca '%s'" % palabra_bib) if estilo_bib == e else ""),
                "funcion": funcion}

    if genero in GENERO_TT_VAGO:
        # Un genero amplio ("Latin") en una biblioteca de un solo genero (SALSA_GROOVES).
        if estilo_bib and FAMILIA.get(estilo_bib) == genero:
            return {"estilo": estilo_bib, "confianza": "media", "motivo": "genero %s + biblioteca '%s'" % (genero, palabra_bib), "funcion": funcion}
        return {"estilo": "", "confianza": "", "motivo": "genero %s sin subestilo" % genero, "funcion": funcion}

    if fuera_bib:
        return {"estilo": "", "confianza": "", "motivo": "biblioteca de %s (%s)" % (fuera_bib, palabra_fuera_bib), "funcion": funcion}
    if estilo_bib:
        # Biblioteca de un solo genero, sin metadatos: confianza media.
        return {"estilo": estilo_bib, "confianza": "media", "motivo": "biblioteca '%s'" % palabra_bib, "funcion": funcion}
    return {"estilo": "", "confianza": "", "motivo": "sin datos de genero", "funcion": funcion}
