// Carga el BeatShuffler.clap compilado como lo haria un DAW y lo usa de verdad: pulsa grabar en su
// ventana, le pasa un loop con el transporte en marcha, espera al analisis, escucha el patron, repite
// en HQ y guarda y recupera el proyecto. Tambien mide si lee sus redes: en Windows un .clap es un
// archivo suelto y las busca en BeatShuffler.resources.
// Uso: BeatShufflerClapCheck <ruta a BeatShuffler.clap> [captura.png]   (solo Windows)

#include <juce_audio_formats/juce_audio_formats.h>
#include "OwnUserData.h"
#include <juce_data_structures/juce_data_structures.h>
#include <juce_graphics/juce_graphics.h>
#include <clap/clap.h>
#include <iostream>
#include <windows.h>

namespace
{
    int failures = 0;

    void check (bool ok, const juce::String& what)
    {
        std::cout << (ok ? "  [OK]   " : "  [FALLO] ") << what << std::endl;
        if (! ok) ++failures;
    }

    void pump (int ms)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
        do
        {
            MSG m;
            while (PeekMessage (&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage (&m); DispatchMessage (&m); }
            Sleep (5);
        }
        while (juce::Time::getMillisecondCounter() < end);
    }

    double megabytesRead()
    {
        IO_COUNTERS c {};
        GetProcessIoCounters (GetCurrentProcess(), &c);
        return (double) c.ReadTransferCount / 1.0e6;
    }

    constexpr double sampleRate = 48000.0, bpm = 120.0;
    constexpr int blockSize = 512;

    /** Dos compases: kick en 1 y 3, caja en 2 y 4, hat en corcheas. */
    juce::AudioBuffer<float> makeLoop()
    {
        const int beat = (int) (sampleRate * 60.0 / bpm);
        juce::AudioBuffer<float> loop (2, beat * 8);
        loop.clear();
        juce::Random r (7);

        for (int step = 0; step < 16; ++step)
        {
            const int start = step * beat / 2;
            float last = 0.0f;

            for (int i = 0; i < beat / 2; ++i)
            {
                const float t = (float) i / (float) sampleRate, noise = r.nextFloat() * 2.0f - 1.0f;
                float v = 0.18f * (noise - last) * std::exp (-t * 60.0f);
                last = noise;

                if (step % 4 == 0)
                    v += 0.8f * std::sin (juce::MathConstants<float>::twoPi * (50.0f * t + 4.0f * (1.0f - std::exp (-t * 40.0f)))) * std::exp (-t * 12.0f);
                else if (step % 4 == 2)
                    v += (0.45f * noise + 0.3f * std::sin (juce::MathConstants<float>::twoPi * 190.0f * t)) * std::exp (-t * 18.0f);

                for (int ch = 0; ch < 2; ++ch)
                    loop.setSample (ch, start + i, v);
            }
        }

        return loop;
    }

    /** Un plugin CLAP con lo minimo de un host alrededor. */
    struct Instance
    {
        Instance (const clap_plugin_factory* factory, const clap_plugin_descriptor* desc)
        {
            host.clap_version = CLAP_VERSION;
            host.name = "BeatShufflerClapCheck"; host.vendor = "Blackpanda"; host.url = ""; host.version = "1";
            host.get_extension = [] (const clap_host*, const char*) -> const void* { return nullptr; };
            host.request_restart = host.request_process = host.request_callback = [] (const clap_host*) {};
            plugin = factory->create_plugin (factory, &host, desc->id);
            ready = plugin != nullptr && plugin->init (plugin);

            if (ready)
            {
                gui   = (const clap_plugin_gui*)   plugin->get_extension (plugin, CLAP_EXT_GUI);
                state = (const clap_plugin_state*) plugin->get_extension (plugin, CLAP_EXT_STATE);
                ready = plugin->activate (plugin, sampleRate, 1, blockSize) && plugin->start_processing (plugin);
            }
        }

        ~Instance()
        {
            if (plugin == nullptr) return;
            closeWindow();
            if (ready) { plugin->stop_processing (plugin); plugin->deactivate (plugin); }
            plugin->destroy (plugin);
        }

        /** Pasa `source` en bucle durante `seconds`; devuelve lo que sale. */
        juce::AudioBuffer<float> run (const juce::AudioBuffer<float>& source, double seconds, bool playing)
        {
            const int blocks = (int) (seconds * sampleRate) / blockSize;
            juce::AudioBuffer<float> result (2, blocks * blockSize), in (2, blockSize), out (2, blockSize);

            for (int b = 0; b < blocks; ++b)
            {
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < blockSize; ++i)
                        in.setSample (ch, i, source.getSample (ch, (int) ((b * (juce::int64) blockSize + i) % source.getNumSamples())));
                out.clear();

                const double beats = b * (double) blockSize / sampleRate * bpm / 60.0;
                clap_event_transport transport {};
                transport.header = { sizeof (transport), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0 };
                transport.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_SECONDS_TIMELINE
                                | CLAP_TRANSPORT_HAS_TIME_SIGNATURE | (playing ? CLAP_TRANSPORT_IS_PLAYING : 0);
                transport.song_pos_beats = (clap_beattime) std::llround (beats * (double) CLAP_BEATTIME_FACTOR);
                transport.song_pos_seconds = (clap_sectime) std::llround (beats * 60.0 / bpm * (double) CLAP_SECTIME_FACTOR);
                transport.tempo = bpm;
                transport.bar_number = (int) (beats / 4.0);
                transport.bar_start = (clap_beattime) transport.bar_number * 4 * CLAP_BEATTIME_FACTOR;
                transport.tsig_num = transport.tsig_denom = 4;

                clap_audio_buffer inBuffer {}, outBuffer {};
                inBuffer.channel_count = outBuffer.channel_count = 2;
                inBuffer.data32 = const_cast<float**> (in.getArrayOfWritePointers());
                outBuffer.data32 = const_cast<float**> (out.getArrayOfWritePointers());

                const clap_input_events noEvents { nullptr, [] (const clap_input_events*) -> uint32_t { return 0; },
                                                   [] (const clap_input_events*, uint32_t) -> const clap_event_header* { return nullptr; } };
                const clap_output_events drop { nullptr, [] (const clap_output_events*, const clap_event_header*) { return true; } };

                clap_process p {};
                p.steady_time = b * (juce::int64) blockSize;
                p.frames_count = blockSize;
                p.transport = &transport;
                p.audio_inputs = &inBuffer;   p.audio_inputs_count = 1;
                p.audio_outputs = &outBuffer; p.audio_outputs_count = 1;
                p.in_events = &noEvents;      p.out_events = &drop;

                if (plugin->process (plugin, &p) == CLAP_PROCESS_ERROR)
                    ++processErrors;

                for (int ch = 0; ch < 2; ++ch)
                    result.copyFrom (ch, b * blockSize, out, ch, 0, blockSize);

                if (b % 100 == 0)
                    pump (1);
            }

            return result;
        }

        bool openWindow()
        {
            if (gui == nullptr || ! gui->is_api_supported (plugin, CLAP_WINDOW_API_WIN32, false) || ! gui->create (plugin, CLAP_WINDOW_API_WIN32, false))
                return false;

            gui->set_scale (plugin, GetDpiForSystem() / 96.0);
            gui->get_size (plugin, &width, &height);
            // Fuera de la pantalla y sin activarse: no molesta a quien este usando el ordenador
            window = CreateWindowExW (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"ClapCheck", WS_POPUP | WS_CLIPCHILDREN,
                                      -8000, 0, (int) width, (int) height, nullptr, nullptr, GetModuleHandle (nullptr), nullptr);
            clap_window w {}; w.api = CLAP_WINDOW_API_WIN32; w.win32 = window;
            const bool attached = gui->set_parent (plugin, &w);
            ShowWindow (window, SW_SHOWNOACTIVATE);
            gui->show (plugin);
            pump (800);
            return attached && GetWindow (window, GW_CHILD) != nullptr;
        }

        void closeWindow()
        {
            if (window == nullptr) return;
            gui->destroy (plugin);
            DestroyWindow (window);
            window = nullptr;
        }

        /** Un clic, en las coordenadas de la ventana a tamano 100 % (docs/manual/capturas/controles.json). */
        void click (double x, double y)
        {
            const HWND child = GetWindow (window, GW_CHILD);
            RECT area; GetClientRect (child, &area);
            const auto at = MAKELPARAM ((int) (x * area.right / 1150.0), (int) (y * area.bottom / 816.0));
            // Todo seguido: si da tiempo, JUCE mira donde esta el raton de verdad y anula el clic
            SendMessage (child, WM_MOUSEMOVE, 0, at);
            SendMessage (child, WM_LBUTTONDOWN, MK_LBUTTON, at);
            SendMessage (child, WM_LBUTTONUP, 0, at);
            pump (150);
        }

        void savePicture (const juce::File& file)
        {
            pump (500);
            const int w = (int) width, h = (int) height;
            const HDC screen = GetDC (nullptr), memory = CreateCompatibleDC (screen);
            const HBITMAP bitmap = CreateCompatibleBitmap (screen, w, h);
            SelectObject (memory, bitmap);
            PrintWindow (window, memory, 2 /* PW_RENDERFULLCONTENT */);
            BITMAPINFO info {};
            info.bmiHeader = { sizeof (BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
            std::vector<juce::uint32> pixels ((size_t) (w * h));
            GetDIBits (memory, bitmap, 0, (UINT) h, pixels.data(), &info, DIB_RGB_COLORS);
            juce::Image image (juce::Image::RGB, w, h, true);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    image.setPixelAt (x, y, juce::Colour (0xff000000u | pixels[(size_t) (y * w + x)]));
            file.deleteFile();
            juce::FileOutputStream out (file);
            juce::PNGImageFormat().writeImageToStream (image, out);
            DeleteObject (bitmap); DeleteDC (memory); ReleaseDC (nullptr, screen);
        }

        juce::MemoryBlock save()
        {
            juce::MemoryBlock data;
            const clap_ostream stream { &data, [] (const clap_ostream* s, const void* from, uint64_t size) -> int64_t
            { ((juce::MemoryBlock*) s->ctx)->append (from, (size_t) size); return (int64_t) size; } };
            state->save (plugin, &stream);
            return data;
        }

        bool load (const juce::MemoryBlock& data)
        {
            juce::MemoryInputStream in (data, false);
            const clap_istream stream { &in, [] (const clap_istream* s, void* to, uint64_t size) -> int64_t
            { return ((juce::MemoryInputStream*) s->ctx)->read (to, (int) size); } };
            return state->load (plugin, &stream);
        }

        /** Lo que tiene hecho el plugin, leido de su proyecto. */
        struct Done
        {
            int mode = -1, hits = 0;
            juce::int64 layers = 0;     // huella del audio separado
        };

        Done done()
        {
            Done d;
            const auto data = save();
            const auto tree = juce::ValueTree::readFromData (data.getData(), data.getSize());
            d.mode = tree.getProperty ("separation", -1);
            const auto session = tree.getChildWithName ("Session");
            d.hits = session.getChildWithName ("Slices").getNumChildren();
            if (const auto* layers = session.getChildWithName ("Recording").getProperty ("layers").getBinaryData())
                for (size_t i = 0; i < layers->getSize(); ++i)
                    d.layers = d.layers * 31 + (*layers)[i];
            return d;
        }

        /** Espera a que acabe el analisis en ese modo, con un audio separado distinto del de antes. Los segundos, o -1. */
        double waitForAnalysis (int mode, juce::int64 layersBefore, double limit)
        {
            const auto start = juce::Time::getMillisecondCounterHiRes();
            while (juce::Time::getMillisecondCounterHiRes() - start < limit * 1000.0)
            {
                if (const auto d = done(); d.mode == mode && d.hits > 8 && d.layers != layersBefore)
                    return (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0;
                pump (500);
            }
            return -1.0;
        }

        bool sounds (const juce::AudioBuffer<float>& silence)
        {
            return run (silence, 2.0, true).getMagnitude (0, (int) (1.9 * sampleRate)) > 0.05f;
        }

        clap_host host {};
        const clap_plugin* plugin = nullptr;
        const clap_plugin_gui* gui = nullptr;
        const clap_plugin_state* state = nullptr;
        HWND window = nullptr;
        uint32_t width = 0, height = 0;
        int processErrors = 0;
        bool ready = false;
    };
}

int main (int argc, char** argv)
{
    if (argc < 2) { std::cout << "Uso: BeatShufflerClapCheck <BeatShuffler.clap> [captura.png]" << std::endl; return 2; }

    OwnUserData ownData;
    ownData.folder.getChildFile ("BeatShuffler.settings").replaceWithText (
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<PROPERTIES><VALUE name=\"tourNever\" val=\"1\"/></PROPERTIES>\n");
    OleInitialize (nullptr);
    SetProcessDpiAwarenessContext (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);   // como un DAW: con la pantalla al 150 % los clics caian fuera

    const juce::File file (juce::String::fromUTF8 (argv[1]).unquoted());
    const HMODULE module = LoadLibraryW (file.getFullPathName().toWideCharPointer());
    check (module != nullptr, "el archivo se carga: " + file.getFullPathName());
    if (module == nullptr) return 1;

    const auto* entry = (const clap_plugin_entry*) GetProcAddress (module, "clap_entry");
    check (entry != nullptr && entry->init (file.getFullPathName().toRawUTF8()), "punto de entrada CLAP");
    if (entry == nullptr) return 1;

    const auto* factory = (const clap_plugin_factory*) entry->get_factory (CLAP_PLUGIN_FACTORY_ID);
    check (factory != nullptr && factory->get_plugin_count (factory) == 1, "un plugin en el archivo");
    if (factory == nullptr) return 1;

    const auto* desc = factory->get_plugin_descriptor (factory, 0);
    juce::StringArray features;
    for (auto* f = desc->features; *f != nullptr; ++f) features.add (*f);
    check (juce::String (desc->id) == "com.blackpanda.beatshuffler" && juce::String (desc->name) == "BeatShuffler" && juce::String (desc->vendor) == "Blackpanda"
               && features.contains ("audio-effect"),
           juce::String (desc->name) + " " + desc->version + ", de " + desc->vendor + ": " + features.joinIntoString (", "));

    const auto loop = makeLoop();
    juce::AudioBuffer<float> silence (2, loop.getNumSamples());
    silence.clear();
    juce::MemoryBlock project;

    {
        Instance a (factory, desc);
        check (a.ready, "se crea, se activa y procesa");
        if (! a.ready) return 1;

        const auto* params = (const clap_plugin_params*) a.plugin->get_extension (a.plugin, CLAP_EXT_PARAMS);
        const auto* latency = (const clap_plugin_latency*) a.plugin->get_extension (a.plugin, CLAP_EXT_LATENCY);
        check (params != nullptr && params->count (a.plugin) >= 1, "parametros: " + juce::String (params != nullptr ? (int) params->count (a.plugin) : 0));
        check (latency == nullptr || latency->get (a.plugin) == 0, "sin latencia");

        const auto through = a.run (loop, 2.0, false);
        float difference = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < through.getNumSamples(); ++i)
                difference = juce::jmax (difference, std::abs (through.getSample (ch, i) - loop.getSample (ch, i % loop.getNumSamples())));
        check (difference < 1.0e-6f, "sin grabacion el audio pasa intacto");

        const float nothing = a.run (silence, 2.0, true).getMagnitude (0, (int) (1.9 * sampleRate));
        check (nothing < 1.0e-6f, "con silencio y sin grabar no suena nada: " + juce::String (nothing, 6));

        const bool opened = a.openWindow();
        RECT inside {}; GetClientRect (GetWindow (a.window, GW_CHILD), &inside);
        check (opened && inside.right == (LONG) a.width && inside.bottom == (LONG) a.height,
               "abre su ventana: " + juce::String ((int) a.width) + " x " + juce::String ((int) a.height) + ", dentro " + juce::String ((int) inside.right) + " x " + juce::String ((int) inside.bottom));

        const double before = megabytesRead();
        a.click (57, 125);                                     // grabar (4 compases)
        a.run (loop, 11.0, true);                              // empieza en un compas y para solo
        const double fast = a.waitForAnalysis (1, 0, 60.0);
        const double readFast = megabytesRead() - before;
        const auto inFast = a.done();
        check (fast >= 0.0, "graba con el transporte y analiza en FAST: " + juce::String (inFast.hits) + " golpes, " + juce::String (fast, 1) + " s");
        check (readFast > 4.6, "lee el segundo oido y las referencias: " + juce::String (readFast, 1) + " MB");
        check (a.sounds (silence), "el patron suena");

        const auto played = a.run (loop, 8.0, true);
        check (played.getMagnitude (0, played.getNumSamples()) < 2.0f && ! std::isnan (played.getRMSLevel (0, 0, played.getNumSamples())), "sale limpio, sin valores raros");

        const double beforeHq = megabytesRead();
        a.click (434 + 76 * 2.5, 105);                         // HQ
        const double hq = a.waitForAnalysis (2, inFast.layers, 100.0);
        const auto inHq = a.done();
        check (hq >= 0.0, "analiza en HQ: " + juce::String (inHq.hits) + " golpes, " + juce::String (hq, 1) + " s (modo " + juce::String (inHq.mode) + ")");
        check (megabytesRead() - beforeHq > 53.0, "HQ lee su red: " + juce::String (megabytesRead() - beforeHq, 1) + " MB");
        check (a.sounds (silence), "el patron en HQ suena");

        if (argc > 2)
            a.savePicture (juce::File (juce::String::fromUTF8 (argv[2]).unquoted()));

        a.closeWindow();
        project = a.save();
        check (project.getSize() > 500000, "guarda el proyecto: " + juce::String ((double) project.getSize() / 1.0e6, 1) + " MB");
        check (a.processErrors == 0, "ningun bloque da error");
    }

    {
        Instance b (factory, desc);
        check (b.ready && b.load (project), "otra copia abre el proyecto guardado");
        check (b.done().hits > 8 && b.sounds (silence), "con sus golpes, y suena");
        check (b.openWindow(), "y abre su ventana");
    }

    pump (300);
    entry->deinit();
    std::cout << "\n" << (failures == 0 ? "TODO CORRECTO" : juce::String (failures) + " FALLO(S)") << std::endl;
    return failures == 0 ? 0 : 1;
}
