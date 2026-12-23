#include "gen/Styles.h"

namespace bs
{

Role getRole (DrumClass c)
{
    switch (c)
    {
        case DrumClass::Kick:      return Role::Kick;
        case DrumClass::Snare:
        case DrumClass::Clap:
        case DrumClass::Rim:
        case DrumClass::Snap:      return Role::Back;
        case DrumClass::ClosedHat:
        case DrumClass::Shaker:
        case DrumClass::Scraper:   return Role::HatClosed;
        case DrumClass::OpenHat:   return Role::HatOpen;
        case DrumClass::Ride:
        case DrumClass::Crash:     return Role::Cymbal;
        case DrumClass::Tom:
        case DrumClass::Timbale:
        case DrumClass::WorldDrum: return Role::Tom;
        case DrumClass::Cowbell:
        case DrumClass::Conga:
        case DrumClass::Bongo:
        case DrumClass::Perc:
        case DrumClass::Count:     break;
    }

    return Role::Perc;
}

namespace
{
    constexpr const char* electronic = "Electrónica";
    constexpr const char* urban      = "Hip hop y urbano";
    constexpr const char* latin      = "Latino";
    constexpr const char* band       = "Rock, pop, funk y otros";

    constexpr const char* po        = "Pocket Operations (shittyrecording.studio)";
    constexpr const char* classic   = "Patrones de bateria estandar (metodos de bateria)";

    const Style styles[] = {
        // key            nombre                 categoria    aprox  fijas  nucleo  keep    fant.  rolls  flams  crash  bpm
        { "none",         "Sin género",          "",          false, "",    "",     "",     0.25f, 0.10f, 0.10f, true,  60, 180, "Lo grabado" },

        { "house",        "House",               electronic,  false, "K",   "SC",   "K",    0.10f, 0.05f, 0.05f, true,  118, 128, po },
        { "deephouse",    "Deep House",          electronic,  false, "K",   "C",    "K",    0.05f, 0.05f, 0.00f, false, 115, 124, po },
        { "techno",       "Techno",              electronic,  false, "K",   "",     "K",    0.05f, 0.10f, 0.00f, true,  125, 140, po },
        { "trance",       "Trance",              electronic,  false, "K",   "SC",   "K",    0.00f, 0.10f, 0.00f, true,  128, 140, classic },
        { "hardstyle",    "Hardstyle",           electronic,  false, "K",   "SC",   "K",    0.00f, 0.05f, 0.00f, true,  145, 160, classic },
        { "disco",        "Disco / Nu-Disco",    electronic,  false, "K",   "SC",   "K",    0.10f, 0.05f, 0.05f, true,  110, 125, classic },
        { "electro",      "Electro",             electronic,  false, "K",   "S",    "",     0.05f, 0.05f, 0.00f, false, 110, 130, po },
        { "miamibass",    "Miami Bass",          electronic,  false, "K",   "S",    "",     0.05f, 0.10f, 0.00f, false, 120, 140, po },
        { "ukgarage",     "UK Garage / 2-Step",  electronic,  false, "K",   "SC",   "",     0.30f, 0.20f, 0.05f, false, 128, 136, po },
        { "dubstep",      "Dubstep",             electronic,  false, "KS",  "",     "",     0.10f, 0.20f, 0.00f, false, 138, 142, po },
        { "dnb",          "Drum & Bass",         electronic,  false, "KS",  "",     "",     0.40f, 0.15f, 0.10f, false, 165, 178, po },
        { "jungle",       "Jungle",              electronic,  false, "KS",  "",     "",     0.30f, 0.10f, 0.10f, false, 160, 175, po },
        { "breakbeat",    "Breakbeat / Big Beat",electronic,  false, "K",   "S",    "",     0.35f, 0.10f, 0.15f, true,  110, 140, po },
        { "footwork",     "Footwork / Juke",     electronic,  false, "K",   "",     "K",    0.00f, 0.30f, 0.00f, false, 155, 165, po },
        { "jerseyclub",   "Jersey Club",         electronic,  false, "K",   "C",    "K",    0.00f, 0.10f, 0.00f, false, 130, 145, "Guias de produccion (patron de 5 kicks: 1, 5, 9, 12, 15)" },
        { "synthwave",    "Synthwave / 80s",     electronic,  false, "K",   "S",    "",     0.05f, 0.05f, 0.05f, true,  80, 118, po },
        { "amapiano",     "Amapiano",            electronic,  false, "K",   "I",    "K",    0.05f, 0.25f, 0.00f, false, 108, 115, "Roland Articles: amapiano drum programming" },
        { "afrohouse",    "Afro House",          electronic,  true,  "K",   "",     "K",    0.05f, 0.05f, 0.00f, false, 118, 124, "Construido: house + celulas afro documentadas" },
        { "gqom",         "Gqom",                electronic,  true,  "K",   "",     "",     0.00f, 0.05f, 0.00f, false, 120, 130, "Wikipedia (kick roto de 3 pasos) + guias" },

        { "hiphop",       "Hip Hop / Boom Bap",  urban,       false, "K",   "S",    "",     0.35f, 0.05f, 0.10f, false, 80, 98, po },
        { "trap",         "Trap",                urban,       false, "KS",  "",     "S",    0.05f, 0.60f, 0.00f, false, 130, 160, po },
        { "ukdrill",      "UK Drill",            urban,       false, "KS",  "H",    "S",    0.05f, 0.50f, 0.00f, false, 138, 145, "Wikipedia (UK drill) + guias de produccion" },
        { "phonk",        "Phonk",               urban,       true,  "K",   "SC",   "",     0.05f, 0.30f, 0.00f, false, 130, 160, "Guias de produccion (Memphis y drift)" },
        { "reggaeton",    "Reggaeton",           urban,       false, "KS",  "",     "K",    0.00f, 0.15f, 0.00f, false, 88, 100, po },
        { "dembow",       "Dembow dominicano",   urban,       false, "KS",  "",     "K",    0.00f, 0.25f, 0.00f, false, 115, 135, "Wikipedia (Dominican dembow): mismo ritmo, mas rapido" },
        { "funkbr",       "Funk brasileño",      urban,       false, "KS",  "",     "K",    0.10f, 0.10f, 0.05f, false, 125, 150, "Wikipedia (funk carioca, tamborzao)" },
        { "dancehall",    "Dancehall",           urban,       true,  "K",   "C",    "",     0.05f, 0.10f, 0.00f, false, 85, 105, "DancehallMag (patron con notacion)" },
        { "reggae",       "Reggae / Dub",        urban,       false, "KS",  "",     "",     0.10f, 0.10f, 0.05f, false, 60, 90, po },
        { "afrobeats",    "Afrobeats",           urban,       true,  "K",   "C",    "",     0.15f, 0.05f, 0.00f, false, 98, 115, "Guias de produccion (kick 3+3+2, shaker a semicorcheas)" },
        { "soca",         "Soca",                urban,       true,  "K",   "",     "K",    0.05f, 0.05f, 0.00f, false, 140, 160, "Guias de produccion (parciales)" },

        { "salsa",        "Salsa / Son",         latin,       false, "V",   "P",    "VWZ",  0.00f, 0.00f, 0.00f, false, 85, 105, "Pocket Operations (son clave) + clave, cascara, tumbao y martillo estandar" },
        { "chachacha",    "Cha-cha-cha",         latin,       false, "W",   "ZP",   "WZ",   0.00f, 0.00f, 0.00f, false, 110, 125, "Metodos de percusion afrocubana (guiro, campana, tumbao)" },
        { "bolero",       "Bolero",              latin,       false, "",    "P",    "Z",    0.00f, 0.00f, 0.00f, false, 70, 90, "Wikipedia (bolero, bolero-son)" },
        { "merengue",     "Merengue",            latin,       false, "K",   "ZP",   "KZ",   0.00f, 0.10f, 0.00f, false, 120, 160, "Wikipedia (merengue: guira, tambora)" },
        { "bachata",      "Bachata",             latin,       true,  "BZ",  "K",    "Z",    0.00f, 0.00f, 0.00f, false, 120, 140, "Descripciones de derecho y mambo (bongo martillo, guira)" },
        { "cumbia",       "Cumbia",              latin,       false, "I",   "Z",    "IZ",   0.00f, 0.00f, 0.00f, false, 85, 105, "Llamador a contratiempo y guacharaca (fuentes coinciden)" },
        { "bossanova",    "Bossa Nova",          latin,       false, "K",   "I",    "K",    0.00f, 0.00f, 0.00f, false, 120, 140, po },
        { "samba",        "Samba",               latin,       true,  "K",   "",     "K",    0.00f, 0.00f, 0.00f, false, 95, 110, "Surdo en el 2 + telecoteco (3+3+2); fuentes parciales" },
        { "neomambo",     "Neo Mambo",           latin,       true,  "K",   "",     "K",    0.10f, 0.15f, 0.05f, false, 125, 140, "Construido desde el mambo dominicano y el dembow" },

        { "pop",          "Pop",                 band,        false, "K",   "S",    "",     0.10f, 0.05f, 0.05f, true,  90, 125, po },
        { "rock",         "Rock",                band,        false, "K",   "S",    "",     0.10f, 0.00f, 0.10f, true,  90, 150, po },
        { "indie",        "Indie",               band,        false, "K",   "S",    "",     0.10f, 0.05f, 0.10f, true,  100, 140, classic },
        { "punk",         "Punk",                band,        false, "KS",  "",     "",     0.00f, 0.00f, 0.00f, true,  150, 200, classic },
        { "metal",        "Metal",               band,        false, "KS",  "",     "",     0.00f, 0.00f, 0.00f, true,  100, 220, classic },
        { "funk",         "Funk / Soul",         band,        false, "KS",  "",     "",     0.40f, 0.05f, 0.10f, true,  90, 115, po },
        { "afrobeat",     "Afrobeat (Fela)",     band,        false, "KS",  "",     "",     0.10f, 0.00f, 0.00f, false, 100, 125, "Tony Allen (transcripcion de Joe Ospalla) + Pocket Operations" },
        { "jazz",         "Jazz (swing)",        band,        false, "R",   "H",    "H",    0.20f, 0.00f, 0.00f, false, 100, 220, classic },
        { "blues",        "Blues shuffle",       band,        false, "K",   "S",    "",     0.10f, 0.00f, 0.00f, true,  80, 130, classic },
        { "afrotrad",     "Afro tradicional",    band,        false, "W",   "K",    "W",    0.00f, 0.00f, 0.00f, false, 100, 130, "Pocket Operations (Gahu, Shiko, Bouton, Soukous)" },
    };

    static_assert (sizeof (styles) / sizeof (styles[0]) == (size_t) StyleId::Count, "un estilo por StyleId");
}

const Style& getStyle (StyleId id)
{
    return styles[juce::jlimit (0, (int) StyleId::Count - 1, (int) id)];
}

juce::String getStyleName (StyleId id)
{
    const auto& s = getStyle (id);
    return juce::String::fromUTF8 (s.name) + (s.approx ? " (aprox.)" : "");
}

StyleId findStyle (const juce::String& key)
{
    for (int i = 0; i < (int) StyleId::Count; ++i)
        if (key == styles[i].key)
            return (StyleId) i;
    return StyleId::None;
}

const char* getPendingReason (StyleId id)
{
    switch (id)
    {
        case StyleId::AfroHouse: return "construido (house + celulas afro); sin grooves ni fills reales";
        case StyleId::Gqom:      return "fuentes parciales; sin grooves ni fills reales";
        case StyleId::Phonk:     return "fuentes parciales (guias de produccion); sin grooves ni fills reales";
        case StyleId::Afrobeats: return "fuentes parciales; la biblioteca solo tiene afrobeat de los 70 (otro genero)";
        case StyleId::NeoMambo:  return "construido a partir del mambo y el dembow; sin grooves ni fills reales";
        case StyleId::Bachata:   return "descripciones parciales; en la biblioteca, 5 patrones de percusion y 3 fills";
        default:                 return nullptr;
    }
}

StyleId styleFromLegacyIndex (int index)
{
    static const StyleId legacy[] = {
        StyleId::None, StyleId::House, StyleId::Techno, StyleId::HipHop, StyleId::Trap, StyleId::UKGarage,
        StyleId::Breakbeat, StyleId::DnB, StyleId::Reggaeton, StyleId::BrazilianFunk, StyleId::Pop,
        StyleId::Indie, StyleId::Rock, StyleId::Bolero, StyleId::NeoMambo, StyleId::Merengue
    };
    return juce::isPositiveAndBelow (index, (int) std::size (legacy)) ? legacy[index] : StyleId::None;
}

} // namespace bs
