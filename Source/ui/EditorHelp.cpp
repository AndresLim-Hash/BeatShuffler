// La ayuda integrada: el tour de bienvenida, la guia rapida, la guia de cada seccion y el menu del "?".
//
// Los papeles son los de toda la familia (Reanima/docs/manual/LEEME.md):
//   Tooltip      que hace un control y que cambia (MainView.cpp).
//   Bienvenida   donde esta cada cosa, y nada mas.
//   Guia rapida  el primer resultado haciendolo: cada paso con Pruebalo y Resultado.
//   Guia de seccion  para que sirve cada panel y como sacarle partido, sin repetir los tooltips.
//   Manuales en PDF  docs/manual, que salen de estos mismos textos y capturas.

#include "ui/MainView.h"
#include "ui/UserSettings.h"
#include "dsp/PluginResources.h"

using bs::u8;
namespace Palette = bs::Palette;

namespace
{
    using Rect = juce::Rectangle<int>;
    using Controls = std::vector<juce::Component*>;

    /** Lo que ocupan varios controles juntos (los que se ven). */
    std::function<Rect()> around (Controls list, int margin = 4)
    {
        return [list, margin]
        {
            Rect all;
            for (auto* c : list)
                if (c->isVisible())
                    all = all.isEmpty() ? c->getBounds() : all.getUnion (c->getBounds());
            return all.isEmpty() ? all : all.expanded (margin);
        };
    }

    std::function<std::vector<Rect>()> each (Controls list)
    {
        return [list]
        {
            std::vector<Rect> areas;
            for (auto* c : list)
                if (c->isVisible())
                    areas.push_back (c->getBounds());
            return areas;
        };
    }

    juce::File manualFile (bool complete)
    {
        return bs::findPluginResource (complete ? "BeatShuffler-Guia-completa.pdf" : "BeatShuffler-Guia-rapida.pdf");
    }
}

//==============================================================================
juce::String BeatShufflerMainView::sectionTitle (Section s)
{
    switch (s)
    {
        case Section::Record:    return "GRABAR";
        case Section::Separate:  return "SEPARAR CAPAS";
        case Section::Listen:    return "ESCUCHAR";
        case Section::Dice:      return "DADO";
        case Section::Live:      return "EN DIRECTO";
        case Section::Pattern:   return u8 ("PATRÓN");
        case Section::Export:    return "LLEVAR AL DAW";
        case Section::Count:     break;
    }
    return {};
}

juce::String BeatShufflerMainView::sectionName (Section s)
{
    switch (s)
    {
        case Section::Record:    return "Grabar";
        case Section::Separate:  return "Separar capas";
        case Section::Listen:    return "Escuchar";
        case Section::Dice:      return "Dado";
        case Section::Live:      return "En directo";
        case Section::Pattern:   return u8 ("Patrón");
        case Section::Export:    return "Llevar al DAW";
        case Section::Count:     break;
    }
    return {};
}

juce::Colour BeatShufflerMainView::sectionColour (Section s)
{
    switch (s)
    {
        case Section::Record:    return Palette::accent2;
        case Section::Separate:  return Palette::teal;
        case Section::Listen:    return Palette::good;
        case Section::Dice:      return Palette::violet;
        case Section::Live:      return Palette::pink;
        case Section::Pattern:   return Palette::accent;
        case Section::Export:    return Palette::silver;
        case Section::Count:     break;
    }
    return Palette::accent;
}

//==============================================================================
void BeatShufflerMainView::showHelpMenu()
{
    guide.stop();

    juce::PopupMenu menu;
    menu.addItem (1, "Tour de bienvenida");
    menu.addItem (2, u8 ("Guía rápida: tu primer patrón"));
    menu.addSectionHeader (u8 ("Guía de cada sección"));
    for (int i = 0; i < numSections; ++i)
        menu.addItem (100 + i, sectionName ((Section) i));
    menu.addSeparator();
    menu.addItem (3, u8 ("Modo día"), true, Palette::isDayMode());
    menu.addSeparator();

    const auto quick = manualFile (false), full = manualFile (true);
    const auto missing = u8 (": no está en esta copia");
    menu.addItem (4, u8 ("Guía rápida (PDF)") + (quick.existsAsFile() ? juce::String() : missing), quick.existsAsFile());
    menu.addItem (5, u8 ("Guía completa (PDF)") + (full.existsAsFile() ? juce::String() : missing), full.existsAsFile());

    juce::Component::SafePointer<BeatShufflerMainView> safe (this);
    menu.setLookAndFeel (&lookAndFeel);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&helpButton), [safe, quick, full] (int result)
    {
        if (safe == nullptr || result == 0)
            return;

        if (result == 1)          safe->startTour (false);
        else if (result == 2)     safe->startQuickGuide();
        else if (result == 3)     safe->setDayMode (! Palette::isDayMode());
        else if (result == 4)     quick.startAsProcess();
        else if (result == 5)     full.startAsProcess();
        else                      safe->startSectionGuide ((Section) (result - 100));
    });
}

//==============================================================================
void BeatShufflerMainView::startTour (bool automatic)
{
    using Step = bs::Guide::Step;
    const auto panel = [this] (Section s) { return [this, s] { return sectionArea (s); }; };

    std::vector<Step> steps;
    steps.push_back ({ "Bienvenido a BeatShuffler",
                       u8 ("BeatShuffler graba la batería de una pista, reconoce cada golpe y te deja reordenarla: a mano o tirando un dado que conoce "
                           "decenas de géneros. Después te la llevas al DAW como audio, MIDI o un WAV por instrumento.\n\n"
                           "Este tour enseña dónde está cada cosa. No cambia ningún ajuste: pasa con Siguiente o con las flechas, y ciérralo cuando quieras con Esc.") });
    steps.push_back ({ "El camino, de arriba abajo",
                       u8 ("La ventana se lee en orden: arriba grabas y separas, en medio el dado crea ideas, abajo está tu patrón y al final lo arrastras al DAW. "
                           "Cada sección tiene su color y su ?, que abre su propia guía.") });
    steps.back().target = [this] { return sectionArea (Section::Record).getUnion (sectionArea (Section::Listen)).getUnion (sectionArea (Section::Dice)); };
    steps.back().focus = [this]
    {
        std::vector<Rect> dots;
        for (auto section : { Section::Record, Section::Separate, Section::Listen, Section::Dice, Section::Live })
            dots.push_back (helpDots[(size_t) section].getBounds());
        return dots;
    };
    steps.push_back ({ u8 ("En qué está"), u8 ("Una palabra dice qué hace el plugin ahora mismo: listo, armado, grabando, analizando… A su lado, el detalle: compases, tempo y cuántos "
                                          "golpes ha encontrado."), around ({ &status }) });
    steps.push_back ({ "Entrada y salida", u8 ("Lo que llega de la pista y lo que sale del plugin. Si ENTRADA no se mueve mientras suena la batería, el plugin no está en la pista correcta."),
                       around ({ &meter }) });
    steps.push_back ({ "Grabar", u8 ("El botón rojo, cuántos compases y lo fino que oye el detector. También puedes soltar un clip de audio en cualquier parte de la ventana."),
                       panel (Section::Record) });
    steps.push_back ({ "Separar capas", u8 ("Qué hacer cuando dos instrumentos suenan a la vez. Debajo de los botones se lee lo que hace el modo elegido."),
                       panel (Section::Separate) });
    steps.push_back ({ "Escuchar", u8 ("Cambia entre tu patrón y la pista original, y ajusta el volumen de salida."), panel (Section::Listen) });
    steps.push_back ({ "El dado", u8 ("Crea patrones nuevos con tus sonidos. Aquí eliges el modo, el género y cuánto cambia; el resto afina los fills, los toms y la percusión."),
                       panel (Section::Dice) });
    steps.push_back ({ "En directo", u8 ("El dado tira solo cada pocos compases mientras el DAW suena."), panel (Section::Live) });
    steps.push_back ({ u8 ("Tu patrón"), u8 ("Cada bloque es un golpe de tu grabación. Aquí se mueven, se duplican y se borran. La barra de arriba tiene las dos vistas, la rejilla, el swing "
                                             "y deshacer; abajo, los instrumentos con su candado."),
                       panel (Section::Pattern) });
    steps.push_back ({ "Llevar al DAW", u8 ("Cuatro fichas que se arrastran directamente a una pista. Exportar todo las guarda de una vez en la carpeta que elijas."),
                       panel (Section::Export) });
    steps.push_back ({ "Con Ableton Live", u8 ("Si pones MASTER LINK en una pista MIDI de tu proyecto, aquí salen cuatro botones más: «Clip de Live», en Grabar, carga el clip de audio seleccionado; "
                                               "«Fill de sección», en En directo, pone un fill antes de cada localizador; «Patrón por escena», debajo, da a cada escena el suyo; «MIDI a Live», abajo, crea el clip de tu patrón. Se instala con BeatShuffler: búscalo en el navegador de Live. Necesita Max for Live."),
                       [this] { return liveClipButton.isVisible() ? liveClipButton.getBounds().expanded (4) : sectionArea (Section::Record); } });
    steps.push_back ({ u8 ("Cómo seguir"), u8 ("El botón ? abre este tour, la guía rápida, la guía de cada sección, el modo día y los manuales en PDF. En la rueda dentada está el tamaño de la "
                                               "ventana.\n\nDeja el ratón quieto sobre cualquier control para saber qué hace. Para empezar a hacer música, abre «Guía rápida: tu primer patrón»."),
                       around ({ &settingsButton, &helpButton }) });

    guide.start (std::move (steps), "Tour de BeatShuffler", Palette::accent, automatic);
    processor.setTourShown();

    if (automatic)
        guide.onFinished = [] (bool never)
        {
            if (never)
                bs::UserSettings::get().setTourDisabled (true);
        };
}

//==============================================================================
void BeatShufflerMainView::startQuickGuide()
{
    using Step = bs::Guide::Step;
    std::vector<Step> steps;

    Step s;
    s.title = u8 ("Tu primer patrón");
    s.text = u8 ("En siete pasos vas a grabar una batería, darle la vuelta con el dado, retocarla a mano y llevártela al DAW. Lo iluminado funciona de verdad: "
                 "haz cada paso y pulsa Siguiente.");
    s.tip = u8 ("pon BeatShuffler en una pista con un loop de batería de cuatro compases.");
    steps.push_back (s);

    s = {};
    s.title = u8 ("1 · Graba");
    s.text = u8 ("BeatShuffler escucha la pista donde está puesto. Se queda esperando y empieza justo al principio de un compás, así el loop cierra solo.");
    s.action = u8 ("elige 4 compases, pulsa el botón rojo y dale a Play en el DAW. O suelta un clip de audio en la ventana.");
    s.expect = u8 ("arriba verás ARMADO, luego GRABANDO y al terminar el número de golpes encontrados.");
    s.target = around ({ &recordButton, &barsLabel, &barButtons.back() });
    steps.push_back (s);

    s = {};
    s.title = u8 ("2 · Separa lo que suena a la vez");
    s.text = u8 ("Un kick con un hat encima es un solo sonido hasta que se separa. FAST es inmediato; HQ tarda unos segundos y es el que mejor suena.");
    s.action = "pulsa HQ y espera a que arriba deje de poner ANALIZANDO.";
    s.expect = u8 ("el kick y el hat que sonaban juntos pasan a ser dos golpes, que puedes mover por separado.");
    s.target = [this] { return sectionArea (Section::Separate); };
    steps.push_back (s);

    s = {};
    s.title = u8 ("3 · Compara");
    s.text = u8 ("Con el DAW sonando, «Tu patrón» reproduce lo que has grabado y «La entrada» deja pasar la pista original.");
    s.action = "cambia entre los dos mientras suena.";
    s.expect = u8 ("de momento suenan igual: todavía no has cambiado nada.");
    s.target = [this] { return sectionArea (Section::Listen); };
    s.focus = each ({ &listenPattern, &listenInput });
    steps.push_back (s);

    s = {};
    s.title = u8 ("4 · Tira el dado");
    s.text = u8 ("El dado reordena tus propios sonidos. Con un género elegido sigue sus ritmos; con «Sin género», varía lo que grabaste.");
    s.action = u8 ("deja Variación, elige un género cercano al tuyo y pulsa el dado. Pulsa otra vez si no te convence.");
    s.expect = u8 ("el patrón de abajo se recoloca y suena distinto con los mismos golpes.");
    s.tip = u8 ("intensidad al 50 %. Con Mayús + clic salen cuatro propuestas para elegir.");
    s.target = [this] { return sectionArea (Section::Dice); };
    s.focus = each ({ &dice, &modeButtons[0], &styleBox });
    steps.push_back (s);

    s = {};
    s.title = u8 ("5 · Retoca a mano");
    s.text = u8 ("Cada bloque es un golpe. Arrástralo para cambiarlo de sitio; si lo sueltas sobre otro, se intercambian.");
    s.action = u8 ("mueve una caja, duplica un hat arrastrándolo con Alt y borra un golpe con doble clic.");
    s.expect = u8 ("lo oyes en la siguiente vuelta del loop. Ctrl+Z deshace cualquier cosa.");
    s.target = [this] { return patternView.isVisible() ? patternView.getBounds() : waveform.getBounds(); };
    steps.push_back (s);

    s = {};
    s.title = u8 ("6 · Guarda lo que te gusta y sigue tirando");
    s.text = u8 ("Un candado protege un instrumento: el dado ya no lo toca. Así te quedas con un buen kick y buscas hats nuevos.");
    s.action = u8 ("pulsa Kick en la fila de instrumentos y vuelve a tirar el dado.");
    s.expect = "cambia todo menos el kick.";
    s.target = around ({ &legend });
    steps.push_back (s);

    s = {};
    s.title = u8 ("7 · Llévatelo");
    s.text = u8 ("Las fichas se arrastran como si fueran archivos del explorador.");
    s.action = "arrastra Audio a una pista de audio, o MIDI a un Drum Rack.";
    s.expect = u8 ("un clip que dura el loop exacto, listo para seguir trabajando.");
    s.target = [this] { return sectionArea (Section::Export); };
    s.focus = each ({ &dragAudio, &dragMidi });
    steps.push_back (s);

    s = {};
    s.title = "Ya lo tienes";
    s.text = u8 ("Has grabado, separado, reordenado y exportado. Para ir más lejos, el ? de cada sección cuenta para qué sirve cada control y cuándo usarlo; "
                 "la Guía completa en PDF lo reúne todo.");
    s.target = around ({ &helpButton });
    steps.push_back (s);

    guide.start (std::move (steps), u8 ("Guía rápida"), Palette::accent);
}

//==============================================================================
void BeatShufflerMainView::startSectionGuide (Section section)
{
    guide.start (sectionSteps (section), u8 ("Guía: ") + sectionName (section), sectionColour (section));
}

std::vector<bs::Guide::Step> BeatShufflerMainView::sectionSteps (Section section)
{
    std::vector<bs::Guide::Step> steps;
    const auto whole = [this, section] { return sectionArea (section); };
    const auto view = [this] { return patternView.isVisible() ? patternView.getBounds() : waveform.getBounds(); };

    const auto add = [&steps] (const juce::String& title, const juce::String& text, std::function<Rect()> target,
                               const juce::String& action = {}, const juce::String& expect = {}, const juce::String& tip = {},
                               std::function<std::vector<Rect>()> focus = {})
    {
        bs::Guide::Step s;
        s.title = title;
        s.text = text;
        s.target = std::move (target);
        s.action = action;
        s.expect = expect;
        s.tip = tip;
        s.focus = std::move (focus);
        steps.push_back (std::move (s));
    };

    switch (section)
    {
        case Section::Record:
            add ("Grabar", u8 ("De aquí sale todo lo demás: el patrón, el dado y lo que exportas usan los golpes de esta grabación. Cuanto más limpia y variada, "
                               "más material tendrás."), whole);
            add (u8 ("El botón rojo"), u8 ("Espera al siguiente compás del DAW, graba y para solo. Si te equivocas, otro clic lo cancela y se queda lo que hubiera antes. "
                                          "Necesita que el DAW esté en marcha."),
                 around ({ &recordButton }), u8 ("púlsalo con el DAW parado y dale a Play."), u8 ("ARMADO, GRABANDO y, al acabar, tus golpes en la vista de abajo."));
            add ("Compases", u8 ("Dos bastan para un ritmo que se repite. Con ocho o dieciséis entran los fills y las variaciones, y el dado tiene más sonidos distintos para elegir."),
                 around ({ &barsLabel, &barButtons.front(), &barButtons.back() }), {}, {}, "4 compases.");
            add ("Sensibilidad", u8 ("Si faltan hats flojos o notas fantasma, súbela. Si aparecen golpes donde solo hay cola o ruido, bájala. Al soltarla se analiza otra vez y el patrón "
                                     "vuelve al original, así que ajústala antes de editar."),
                 around ({ &sensitivityLabel, &sensitivity, &sensitivityValue }), {}, {}, "50 %.");
            add ("Un clip en lugar de grabar", u8 ("Suelta un WAV, AIFF, FLAC, MP3 u OGG en cualquier parte de la ventana. El tempo se lee del nombre («Loop_92.wav»), del propio archivo o del proyecto; "
                                                   "arriba verás cuál ha usado."), view);
            add ("Clip de Live", u8 ("Con MASTER LINK en una pista MIDI de tu proyecto de Ableton Live, aquí sale un botón que carga el clip de audio seleccionado: solo el trozo que usa y con el tempo de su warp."),
                 [this] { return liveClipButton.isVisible() ? liveClipButton.getBounds().expanded (4) : sectionArea (Section::Record); },
                 u8 ("selecciona un loop de batería en Live y pulsa «Clip de Live»."), {}, u8 ("MASTER LINK se instala con BeatShuffler: búscalo en el navegador de Live."));
            break;

        case Section::Separate:
            add ("Separar capas", u8 ("En una batería casi nada suena solo: el hat va encima del kick y el crash encima de la caja. Aquí decides si esos golpes se quedan pegados o se separan. "
                                      "Cambiar de modo vuelve a analizar, y al volver a uno ya usado recuperas tu patrón."), whole);
            add ("NO y FAST", u8 ("NO deja cada golpe entero: es lo más fiel si solo quieres cambiar el orden. FAST busca en tu grabación un kick limpio y un hat limpio y con ellos separa los que suenan juntos."),
                 around ({ &separationButtons[0], &separationButtons[1] }), {}, {}, u8 ("FAST para probar ideas."));
            add ("HQ", u8 ("Saca cada instrumento a su propia pista de principio a fin, con su cola y su ambiente. Es el modo para exportar stems y para cambiar kicks y hats de sitio sin que se note."),
                 around ({ &separationButtons[2] }), u8 ("púlsalo y mira el progreso arriba."), u8 ("al terminar, el solo de un carril (S) trae muchos menos restos de los demás que con FAST."));
            add ("STEM", u8 ("Para una pista que ya viene separada, por ejemplo solo la caja de una grabación multipista. No busca otros instrumentos, así que no inventa ninguno."),
                 around ({ &separationButtons[3] }));
            break;

        case Section::Listen:
            add ("Escuchar", u8 ("Lo que sale del plugin: tu patrón o la pista tal como llega. El cambio es inmediato y no toca el patrón."), whole);
            add (u8 ("Tu patrón o la entrada"), u8 ("«Tu patrón» va siempre a tempo con el DAW y empieza donde toca aunque arranques a mitad del loop. «La entrada» sirve de referencia y es la que necesitas oír "
                                                    "si vas a grabar otra cosa."),
                 around ({ &listenLabel, &listenPattern, &listenInput }), "alterna entre los dos mientras suena.", u8 ("oyes lo que ha cambiado respecto al original."));
            add ("Salida", u8 ("Iguala el volumen con el resto de la mezcla. También se aplica a lo que exportas: a 0 dB, los stems del patrón original suman tu grabación."),
                 around ({ &outputLabel, &outputKnob, &outputValue }), {}, {}, "0 dB, y el volumen en el mezclador del DAW.");
            break;

        case Section::Dice:
            add ("El dado", u8 ("Una fuente de ideas con tus propios sonidos. No repite lo que acaba de salir, respeta los candados y solo toca la zona marcada, si la hay."), whole);
            add ("Tirar", u8 ("Un clic, un patrón nuevo. Si prefieres comparar, pide cuatro propuestas: aparecen A, B, C y D sobre el patrón, y te quedas con la que quieras. "
                              "Con MASTER LINK en tu proyecto, «A Live» crea un clip MIDI con cada una."),
                 around ({ &dice }), u8 ("Mayús + clic, o mantenlo pulsado."), u8 ("una barra con cuatro propuestas; cada letra suena al pulsarla."));
            add ("Los tres modos", u8 ("Variación renueva el ritmo entero. Fill deja el ritmo y remata el final. Caos baraja sin reglas: de cada diez tiradas, alguna es la que no se te habría ocurrido."),
                 around ({ &modeLabel, &modeButtons[0], &modeButtons[2] }), {}, {}, u8 ("Variación hasta que el ritmo te guste; luego Fill para el final."));
            add (u8 ("Género"), u8 ("Cada género trae sus ritmos, sus fills y sus instrumentos fijos: el kick a negras del house, la clave de la salsa. No tiene que ser el de tu loop: un funk con ritmo de "
                                    "dembow sigue sonando a tu batería."),
                 around ({ &styleLabel, &styleBox }), u8 ("tira dos veces seguidas con géneros muy distintos."), u8 ("mismos sonidos, otra música."));
            add ("Intensidad", u8 ("Es la distancia a lo que tenías. Por debajo del 30 % son retoques; por encima del 70 %, otra cosa. En Fill decide lo cargado que está."),
                 around ({ &intensityLabel, &intensity, &intensityValue }), {}, {}, "50 %.");
            add (u8 ("Fills, toms y percusión"), u8 ("Lo que el dado puede añadir si tu loop no lo tiene. Los toms y la percusión sampleados se igualan a tu grabación para que parezcan de la misma sala. "
                                                    "Lo que no se puede usar con el modo elegido queda apagado."),
                 around ({ &fillLabel, &fillBox, &tomBox, &percBox }), {}, {}, u8 ("fill de un compás para el final de una estrofa, de un tiempo para algo discreto."));
            break;

        case Section::Live:
            add ("En directo", u8 ("El dado, en automático: mientras el DAW suena, el patrón va cambiando solo. Para tocar encima, para grabar una toma larga o para dejar que aparezca algo."), whole);
            add ("Evolucionar", u8 ("Usa el modo, el género y la intensidad del dado, y respeta los candados y la zona. El cambio llega siempre al empezar un compás. Al apagarlo te quedas con lo que suena."),
                 around ({ &evolveLabel, &evolveButton }), u8 ("enciéndelo con el DAW sonando."), u8 ("el dado rueda y el patrón cambia. Deshacer vuelve al que tenías antes de empezar."));
            add (u8 ("Cada cuánto"), u8 ("Pocos compases para que se mueva mucho; dieciséis para que respire."), around ({ &evolveBoxLabel, &evolveBox }), {}, {},
                 u8 ("8 compases con la intensidad al 30 %."));
            add (u8 ("Fill de sección"), u8 ("Con MASTER LINK en tu proyecto de Ableton Live, aquí sale un botón que pone un fill justo antes de cada localizador del Arrangement. Usa el género, la intensidad y la "
                                          "duración de fill del dado, y respeta los candados. Solo cambia lo que suena: tu patrón y lo que exportas desde aquí siguen igual."),
                 [this] { return sectionFillButton.isVisible() ? sectionFillButton.getBounds().expanded (4) : sectionArea (Section::Live); },
                 u8 ("pon localizadores donde cambia la canción, enciéndelo y dale a Play un compás antes."), u8 ("un fill que lleva a la sección nueva. Apágalo y enciéndelo para que salgan otros."));
            add (u8 ("Patrón por escena"), u8 ("También con MASTER LINK: la estrofa, el estribillo y el puente, cada uno con su patrón. Al lanzar una escena de Live entra el suyo, en su compás. Lo que cambies se queda en la "
                                            "escena que ves escrita en el botón; las que no toques comparten el patrón que había al empezar."),
                 [this] { return scenesButton.isVisible() ? scenesButton.getBounds().expanded (4) : sectionArea (Section::Live); },
                 u8 ("enciéndelo, lanza una escena y tira el dado. Lanza otra y vuelve a tirar."), u8 ("cada escena recupera su ritmo al lanzarla."), u8 ("ponles nombre: así su patrón las sigue aunque las muevas."));
            break;

        case Section::Pattern:
            add (u8 ("Tu patrón"), u8 ("Lo que suena, de izquierda a derecha. Cada bloque es un golpe con el color de su instrumento; el cursor marca por dónde va. Todo se puede deshacer."), whole);
            add ("ONDA y CARRILES", u8 ("ONDA enseña los golpes en una línea, uno detrás de otro. CARRILES da una fila a cada instrumento: ahí ves enseguida qué toca cada uno y puedes silenciarlo (M), "
                                        "dejarlo solo (S) o cerrar su candado."),
                 around ({ &viewWave, &viewLanes }), "pulsa CARRILES y luego la S de la caja.", u8 ("solo suena la caja. Con Ctrl + clic en otra S se suma otro instrumento."));
            add ("Mover los golpes", u8 ("Arrastra para mover; sobre otro golpe, se intercambian. Con Alt se duplica y con Mayús, arriba o abajo, cambia su volumen. Doble clic borra. "
                                         "Arrastra en un hueco para elegir varios."), view,
                 u8 ("arrastra una caja con Alt a una semicorchea antes."), u8 ("una nota fantasma: bájale el volumen con Mayús."));
            add (u8 ("Corregir un instrumento"), u8 ("Si un golpe está mal reconocido, haz clic derecho y dile qué es: a él solo o a todos los que suenan igual. El plugin lo recuerda para las próximas "
                                                     "grabaciones; en la rueda dentada puedes hacer que lo olvide."), view);
            add ("La zona", u8 ("Arrastra en la regla de los compases para marcar una parte. El dado y los fills solo actúan ahí. Doble clic en la regla: todo el loop. Esc la quita."), view,
                 u8 ("marca el último compás, elige Fill y tira el dado."), u8 ("un fill justo ahí; el resto no se mueve."));
            add ("Rejilla y swing", u8 ("La rejilla decide a qué pasos se ajustan los golpes que mueves. El swing retrasa los contratiempos de todo el patrón, sin cambiarlos de sitio: "
                                        "lo quitas y vuelven a estar rectos."),
                 around ({ &gridLabel, &gridBox, &swing, &swingLabel }), {}, {}, u8 ("rejilla de 1/16 y swing entre 20 y 35 % para que respire."));
            add (u8 ("Deshacer y volver al original"), u8 ("Las flechas recorren todos tus cambios, también las tiradas del dado. Original te devuelve la grabación tal cual."),
                 around ({ &undoButton, &originalButton }));
            add ("Los instrumentos y sus candados", u8 ("Un clic en un instrumento cierra su candado: el dado lo deja como está. Es la manera de ir fijando lo que ya funciona."),
                 around ({ &legend }), u8 ("cierra el kick y la caja, y tira el dado."), "solo cambian los hats y los adornos.");
            break;

        case Section::Export:
            add ("Llevar al DAW", u8 ("Todo lo que ves aquí se arrastra: al soltarlo, el DAW recibe archivos normales, a tempo y del largo exacto del loop. Suena igual que en el plugin, con sus silencios, "
                                      "sus solos y la salida."), whole);
            add ("Audio y Stems", u8 ("Audio es tu patrón en un solo WAV. Stems es un WAV por instrumento, para mezclarlos por separado; con HQ salen mucho más limpios."),
                 around ({ &dragAudio, &dragStems }), u8 ("en Ableton, arrastra Stems y mantén Ctrl al soltar."), "cada instrumento cae en su propia pista.", {}, each ({ &dragAudio, &dragStems }));
            add ("MIDI y MIDI original", u8 ("Las notas de tu patrón o las de lo que grabaste, con la fuerza de cada golpe. Ponlas en un Drum Rack para cambiar los sonidos o reforzarlos con otros."),
                 around ({ &dragMidi, &dragOrigMidi }));
            add ("MIDI a Live", u8 ("Con MASTER LINK en tu proyecto, este botón crea el clip MIDI de tu patrón sin arrastrar nada: en la pista MIDI seleccionada, o en una nueva, en la vista Session. "
                                    "Nunca pisa un clip que ya tengas."),
                 [this] { return sendLiveButton.isVisible() ? sendLiveButton.getBounds().expanded (4) : sectionArea (Section::Export); },
                 u8 ("selecciona en Live la pista de tu Drum Rack y pulsa «MIDI a Live»."), u8 ("el clip aparece en esa pista, del largo exacto del loop."));
            add ("Carpeta y Exportar todo", u8 ("Lo que arrastras se guarda en Documentos\\BeatShuffler\\Exports, para que el DAW lo encuentre siempre. En Ableton, «Recopilar todo y guardar» lo copia al proyecto. "
                                                "Exportar todo lo guarda donde tú digas. Con MASTER LINK, el nombre empieza por la canción y la sección: «Canción - Estribillo - …»."),
                 around ({ &exportButton, &folderButton }));
            break;

        case Section::Count:
            break;
    }
    return steps;
}
