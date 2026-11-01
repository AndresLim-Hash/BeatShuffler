/*
    Examina un loop real (sin pistas separadas ni MIDI) golpe a golpe: lo analiza como el
    plugin (con el registro por etapas), exporta los carriles de kick, caja y hat y los compara
    con las pistas de LarsNet, que sirven de referencia de que kick y que caja suenan en cada
    golpe (en bateria acustica separa bien el grave de la caja; no es una verdad exacta: en
    loops de cinta saturados falla en los golpes kick + caja).

    Por golpe (inicios del detector sobre la mezcla): que dice la referencia (kick, caja, hat),
    que salio en el plugin (tipos y capas, como se separo) y, en los primeros 60 ms, el carril
    del kick descompuesto por minimos cuadrados en kick de referencia + caja de referencia:
    kick conservado (dB), caja dentro del carril del kick (dB frente al kick conservado) y el
    pico (saturacion). Lo mismo para el carril de la caja.

    Uso: BeatShufflerLoopTrace <archivo.wav> <carpeta de salida> [--bpm N] [--modos fast,hq]
         (el tempo se lee del final del nombre, p. ej. ..._115.wav)
*/

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/DrumAnalyzer.h"
#include "dsp/OnsetDetector.h"
#include "dsp/OnsetNet.h"
#include "dsp/StemSeparator.h"
#include "export/Exporter.h"
#include "model/Pattern.h"
#include <array>
#include <iostream>
#include <map>
#include <set>

using namespace bs;

namespace
{
    juce::String num (double v, int d = 1) { return juce::String (v, d); }
    double db (double a, double b) { return 10.0 * std::log10 ((a + 1.0e-12) / (b + 1.0e-12)); }

    std::vector<float> mono (const juce::AudioBuffer<float>& b)
    {
        std::vector<float> m ((size_t) b.getNumSamples(), 0.0f);
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                m[(size_t) i] += b.getSample (ch, i) / (float) b.getNumChannels();
        return m;
    }

    double energy (const std::vector<float>& x, juce::int64 from, juce::int64 to)
    {
        double e = 0.0;
        for (auto i = juce::jmax ((juce::int64) 0, from); i < juce::jmin ((juce::int64) x.size(), to); ++i)
            e += (double) x[(size_t) i] * x[(size_t) i];
        return e;
    }

    /** lane ~ a * k + b * s en [from, to) (minimos cuadrados). */
    std::pair<double, double> project (const std::vector<float>& lane, const std::vector<float>& k, const std::vector<float>& s,
                                       juce::int64 from, juce::int64 to)
    {
        double kk = 0, ss = 0, ks = 0, lk = 0, ls = 0;
        for (auto i = juce::jmax ((juce::int64) 0, from); i < juce::jmin ((juce::int64) lane.size(), to); ++i)
        {
            const double l = lane[(size_t) i], a = k[(size_t) i], b = s[(size_t) i];
            kk += a * a; ss += b * b; ks += a * b; lk += l * a; ls += l * b;
        }
        const double det = kk * ss - ks * ks;
        if (std::abs (det) < 1.0e-18 * (kk * ss + 1.0e-30))
            return { kk > 0 ? lk / kk : 0.0, 0.0 };
        return { (lk * ss - ls * ks) / det, (ls * kk - lk * ks) / det };
    }

    std::vector<float> renderFamily (const Session& s, std::initializer_list<DrumClass> classes)
    {
        std::vector<float> sum;
        for (auto c : classes)
        {
            const auto b = Exporter::render (s, Groove {}, (int) c);
            const auto m = mono (b);
            if (sum.empty()) sum.assign (m.size(), 0.0f);
            for (size_t i = 0; i < m.size() && i < sum.size(); ++i) sum[i] += m[i];
        }
        return sum;
    }

    void writeMono (const std::vector<float>& x, double sr, const juce::File& f)
    {
        juce::AudioBuffer<float> b (1, (int) x.size());
        for (size_t i = 0; i < x.size(); ++i) b.setSample (0, (int) i, x[i]);
        Exporter::writeWav (b, sr, f);
    }
}

int main (int argc, char* argv[])
{
    if (argc < 3)
    {
        std::cout << "Uso: BeatShufflerLoopTrace <archivo.wav> <carpeta de salida> [--bpm N] [--modos fast,hq]\n";
        return 1;
    }
    const juce::File file { juce::String (argv[1]) };
    const juce::File outDir { juce::String (argv[2]) };
    outDir.createDirectory();
    double bpm = 0.0;
    juce::StringArray modes { "fast", "hq" };
    for (int i = 3; i + 1 < argc; i += 2)
    {
        const juce::String k (argv[i]), v (argv[i + 1]);
        if (k == "--bpm") bpm = v.getDoubleValue();
        else if (k == "--modos") modes = juce::StringArray::fromTokens (v, ",", "");
    }
    if (bpm <= 0.0)
        bpm = file.getFileNameWithoutExtension().fromLastOccurrenceOf ("_", false, false).getDoubleValue();

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
    if (reader == nullptr || bpm <= 0.0)
    {
        std::cout << "No puedo leer " << file.getFullPathName() << " (o falta el tempo)\n";
        return 1;
    }
    const double sr = reader->sampleRate;
    const int n = (int) reader->lengthInSamples;
    auto audio = std::make_shared<juce::AudioBuffer<float>> ((int) reader->numChannels, n);
    reader->read (audio.get(), 0, n, 0, true, true);

    Recording rec;
    rec.audio = audio;
    rec.sampleRate = sr;
    rec.bpm = bpm;
    rec.bars = juce::jmax (1, (int) std::lround ((double) n / sr / (4.0 * 60.0 / bpm)));
    const auto name = file.getFileNameWithoutExtension();
    const double spq = rec.samplesPerQuarter();

    // Referencia: pistas de LarsNet
    StemSeparator::Stems ref;
    juce::String error;
    if (! StemSeparator::separate (*audio, sr, ref, {}, &error))
    {
        std::cout << "LarsNet no disponible: " << error << "\n";
        return 1;
    }
    const auto refK = mono (*ref[StemSeparator::Kick]), refS = mono (*ref[StemSeparator::Snare]), refH = mono (*ref[StemSeparator::HiHat]);
    writeMono (refK, sr, outDir.getChildFile (name + "_ref_kick.wav"));
    writeMono (refS, sr, outDir.getChildFile (name + "_ref_caja.wav"));

    // Golpes: inicios sobre la mezcla; que suena segun la referencia (sube su pista y llega a
    // -18 dB del golpe mas fuerte de esa pista)
    const auto mix = mono (*audio);
    const auto onsets = OnsetDetector::detect (mix, sr, 0.7f);
    const auto w = (juce::int64) (0.06 * sr), pre = (juce::int64) (0.002 * sr), back = (juce::int64) (0.04 * sr);
    struct Ev { juce::int64 at; bool k = false, s = false, h = false; double ek = 0, es = 0; };
    std::vector<Ev> events;
    double maxK = 0, maxS = 0, maxH = 0;
    for (size_t i = 0; i < onsets.size(); ++i)
    {
        Ev e { onsets[i] };
        const auto end = juce::jmin (e.at + w, i + 1 < onsets.size() ? onsets[i + 1] - pre : (juce::int64) n);
        e.ek = energy (refK, e.at - pre, end);
        e.es = energy (refS, e.at - pre, end);
        const double eh = energy (refH, e.at - pre, end);
        maxK = juce::jmax (maxK, e.ek); maxS = juce::jmax (maxS, e.es); maxH = juce::jmax (maxH, eh);
        events.push_back (e);
    }
    for (size_t i = 0; i < events.size(); ++i)
    {
        auto& e = events[i];
        const auto end = juce::jmin (e.at + w, i + 1 < events.size() ? events[i + 1].at - pre : (juce::int64) n);
        auto rises = [&] (const std::vector<float>& x, double eNow, double mx)
        {
            const double before = energy (x, e.at - back, e.at - pre) * (double) (end - e.at + pre) / (double) (back - pre);
            return db (eNow, mx) > -18.0 && db (eNow, before) > 3.0;
        };
        e.k = rises (refK, e.ek, maxK);
        e.s = rises (refS, e.es, maxS);
        e.h = rises (refH, energy (refH, e.at - pre, end), maxH);
    }

    // Detector por instrumento: su probabilidad maxima de cada familia en +-30 ms de cada golpe
    const auto netFeatures = OnsetNet::analyse (mix.data(), n, sr);
    const auto netAct = OnsetNet::activations (OnsetNet::builtIn(), netFeatures);
    auto netAt = [&] (juce::int64 at)
    {
        juce::String t;
        const char* names[] = { "K", "S", "H", "T", "C" };
        const int f0 = (int) ((at - (juce::int64) (0.03 * sr)) / netFeatures.hop), f1 = (int) ((at + (juce::int64) (0.03 * sr)) / netFeatures.hop);
        for (int c = 0; c < OnsetNet::numFamilies; ++c)
        {
            float p = 0.0f;
            for (int f = juce::jmax (0, f0); f <= juce::jmin (netFeatures.frames - 1, f1); ++f)
                p = juce::jmax (p, netAct[(size_t) f * OnsetNet::numFamilies + (size_t) c]);
            if (p >= 0.1f) t << names[c] << " " << num (p, 2) << (p >= OnsetNet::builtIn().thresholds[(size_t) c] ? "!" : "") << " ";
        }
        return t.trim();
    };

    juce::String md;
    md << "## " << name << " (" << num (bpm, 0) << " BPM, " << rec.bars << " compases)\n\n";
    md << "Detector por instrumento: probabilidad maxima en +-30 ms (! = pasa su umbral).\n\n";
    for (const auto& mode : modes)
    {
        AnalysisOptions o;
        o.separation = mode == "hq" ? SeparationMode::HQ : SeparationMode::Fast;
        o.stemOptions.enforceSnare = juce::SystemStats::getEnvironmentVariable ("BS_CONT_ENFORCE_SNARE", "1").getIntValue() != 0;
        o.stemOptions.snareCut = juce::SystemStats::getEnvironmentVariable ("BS_CONT_SNARECUT", "90").getDoubleValue();
        o.stemOptions.tailT60 = juce::SystemStats::getEnvironmentVariable ("BS_CONT_T60", "0.75").getDoubleValue();
        AnalysisTrace trace;
        o.trace = &trace;
        const auto res = DrumAnalyzer::analyze (rec, o);

        Session s;
        s.recording = rec;
        s.recording.layers = res.layers;
        s.slices = res.slices;
        s.pattern = PatternOps::makeOriginal (s.recording, s.slices);
        const auto kick = renderFamily (s, { DrumClass::Kick });
        const auto snare = renderFamily (s, { DrumClass::Snare, DrumClass::Clap, DrumClass::Rim });
        const auto hat = renderFamily (s, { DrumClass::ClosedHat, DrumClass::OpenHat, DrumClass::Shaker });
        writeMono (kick, sr, outDir.getChildFile (name + "_" + mode + "_kick.wav"));
        writeMono (snare, sr, outDir.getChildFile (name + "_" + mode + "_caja.wav"));
        writeMono (hat, sr, outDir.getChildFile (name + "_" + mode + "_hat.wav"));

        // Suma de todos los carriles (patron original) frente a la grabacion: si no da lo mismo, los
        // stems juntos en un DAW no suenan como el loop (filtro peine si algo va desplazado).
        {
            const auto full = mono (Exporter::render (s, Groove {}, -1));
            const auto len = juce::jmin ((juce::int64) full.size(), (juce::int64) mix.size());
            double eo = 0.0, ed = 0.0;
            for (juce::int64 i = 0; i < len; ++i)
            {
                eo += (double) mix[(size_t) i] * mix[(size_t) i];
                ed += (double) (full[(size_t) i] - mix[(size_t) i]) * (full[(size_t) i] - mix[(size_t) i]);
            }
            md << "Suma de los carriles frente a la grabacion (" << mode.toUpperCase() << "): diferencia " << num (db (ed, eo)) << " dB";
            juce::StringArray worst;
            const auto block = (juce::int64) (0.02 * sr);
            for (juce::int64 b = 0; b + block <= len && worst.size() < 12; b += block)
            {
                double o = 0.0, d = 0.0;
                for (auto i = b; i < b + block; ++i)
                {
                    o += (double) mix[(size_t) i] * mix[(size_t) i];
                    d += (double) (full[(size_t) i] - mix[(size_t) i]) * (full[(size_t) i] - mix[(size_t) i]);
                }
                if (db (d, o) > -20.0 && db (o, eo / (double) (len / block)) > -30.0)
                    worst.add (num ((double) b / spq, 2) + " (" + num (db (d, o)) + " dB)");
            }
            md << (worst.isEmpty() ? juce::String() : "; tramos de 20 ms con diferencia > -20 dB: " + worst.joinIntoString (", ")) << "\n\n";
        }

        // Stems del plugin para escucharlos (en estereo, por grupos que entre todos suman la
        // grabacion): "ahora" con los stems continuos y "antes" con los recortes de la mezcla.
        // Y que parte del grave (< 150 Hz) de la mezcla va a cada stem.
        {
            auto lowOf = [&] (std::vector<float> x)
            {
                for (int pass = 0; pass < 2; ++pass)
                {
                    juce::IIRFilter lp;
                    lp.setCoefficients (juce::IIRCoefficients::makeLowPass (sr, 150.0, 0.7071));
                    lp.processSamples (x.data(), (int) x.size());
                }
                return energy (x, 0, (juce::int64) x.size());
            };
            auto groupOf = [] (DrumClass c)
            {
                switch (c)
                {
                    case DrumClass::Kick: return 0;
                    case DrumClass::Snare: case DrumClass::Clap: case DrumClass::Rim: return 1;
                    case DrumClass::ClosedHat: case DrumClass::OpenHat: case DrumClass::Shaker: return 2;
                    case DrumClass::Tom: return 3;
                    case DrumClass::Ride: case DrumClass::Crash: return 4;
                    default: return 5;
                }
            };
            const char* labels[] = { "kick", "caja", "hat", "tom", "platos", "otros" };
            const int channels = audio->getNumChannels();
            const double mixLow = lowOf (mix);
            auto stemsOf = [&] (const AnalysisResult& r, const juce::String& tag)
            {
                Session ss;
                ss.recording = rec;
                ss.recording.layers = r.layers;
                ss.slices = r.slices;
                ss.pattern = PatternOps::makeOriginal (ss.recording, ss.slices);
                std::array<juce::AudioBuffer<float>, 6> groups;
                for (auto& g : groups) { g.setSize (channels, n); g.clear(); }
                std::set<int> present;
                for (const auto& sl : r.slices) present.insert ((int) sl.cls);
                for (int c : present)
                {
                    const auto b = Exporter::render (ss, Groove {}, c);
                    for (int ch = 0; ch < channels; ++ch)
                        groups[(size_t) groupOf ((DrumClass) c)].addFrom (ch, 0, b, ch, 0, juce::jmin (n, b.getNumSamples()));
                }
                md << "Grave (< 150 Hz) de la mezcla en cada stem, " << tag << " (" << mode.toUpperCase() << "):";
                juce::AudioBuffer<float> sum (channels, n);
                sum.clear();
                for (int g = 0; g < 6; ++g)
                {
                    if (groups[(size_t) g].getMagnitude (0, n) <= 0.0f)
                        continue;
                    Exporter::writeWav (groups[(size_t) g], sr, outDir.getChildFile (name + " - " + tag + " - " + labels[g] + ".wav"));
                    md << " " << labels[g] << " " << num (db (lowOf (mono (groups[(size_t) g])), mixLow)) << " dB";
                    for (int ch = 0; ch < channels; ++ch)
                        sum.addFrom (ch, 0, groups[(size_t) g], ch, 0, n);
                }
                double ed = 0.0, eo = 0.0;
                for (int ch = 0; ch < channels; ++ch)
                    for (int i = 0; i < n; ++i)
                    {
                        const double x = audio->getSample (ch, i), d = sum.getSample (ch, i) - x;
                        eo += x * x; ed += d * d;
                    }
                md << "; los stems juntos frente a la grabacion " << num (db (ed, eo)) << " dB\n\n";
            };
            stemsOf (res, "ahora");
            auto before = o;
            before.continuousStems = false;
            before.trace = nullptr;
            stemsOf (DrumAnalyzer::analyze (rec, before), "antes");
        }

        md << "### " << mode.toUpperCase() << "\n\n| Tiempo | Referencia | Detector | Plugin (tipo y capas) | Como se separo | Por que | Kick conservado | Caja en el carril del kick | Pico kick | Caja conservada | Kick en el carril de la caja |\n|---|---|---|---|---|---|---|---|---|---|---|\n";
        struct Sum { int n = 0; double kept = 0, leak = 0, sKept = 0, kLeak = 0; int lost = 0; };
        std::map<juce::String, Sum> sums;
        for (size_t i = 0; i < events.size(); ++i)
        {
            const auto& e = events[i];
            if (! e.k && ! e.s) continue;
            const auto end = juce::jmin (e.at + w, i + 1 < events.size() ? events[i + 1].at - pre : (juce::int64) n);
            juce::String got, how, why;
            for (const auto& sl : res.slices)
                if (std::abs (sl.start + sl.attack - e.at) < (juce::int64) (0.02 * sr))
                    got << (got.isEmpty() ? "" : " + ") << getClassName (sl.cls) << (sl.isLayer() ? "*" : "");
            for (const auto& t : trace.slices)
                if (std::abs (t.start + t.attack - e.at) < (juce::int64) (0.02 * sr))
                {
                    how = t.separation;
                    why = t.why;
                    for (const auto& l : t.layers)
                        if (l.added) why << "; capa " << getClassName (l.cls) << ": " << l.why;
                        else if (l.why.startsWith ("kick bajo caja") || l.why.startsWith ("caja ")) why << "; " << l.why << " " << num (l.value, 2) << " / " << num (l.match, 2);
                }
            const auto [a, b] = project (kick, refK, refS, e.at - pre, end);
            const auto [c, d] = project (snare, refS, refK, e.at - pre, end);
            float peak = 0.0f;
            for (auto j = e.at; j < end; ++j) peak = juce::jmax (peak, std::abs (kick[(size_t) j]));
            const double keptDb = 20.0 * std::log10 (juce::jmax (1.0e-6, std::abs (a)));
            const double leakDb = db (b * b * e.es, a * a * e.ek);
            const double sKeptDb = 20.0 * std::log10 (juce::jmax (1.0e-6, std::abs (c)));
            const double kLeakDb = db (d * d * e.ek, c * c * e.es);
            const juce::String refs = juce::String (e.k ? "kick" : "") + (e.k && e.s ? " + " : "") + (e.s ? "caja" : "") + (e.h ? " + hat" : "");
            md << "| " << num ((double) e.at / spq, 2) << " | " << refs << " | " << netAt (e.at) << " | " << (got.isEmpty() ? juce::String ("(nada)") : got) << " | " << how << " | " << why
               << " | " << (e.k ? num (keptDb) : juce::String ("-")) << " | " << (e.k && e.s ? num (leakDb) : juce::String ("-"))
               << " | " << num (peak, 2) << " | " << (e.s ? num (sKeptDb) : juce::String ("-")) << " | " << (e.k && e.s ? num (kLeakDb) : juce::String ("-")) << " |\n";
            auto& su = sums[e.k && e.s ? "kick + caja" : e.k ? "kick (sin caja)" : "caja (sin kick)"];
            ++su.n;
            su.kept += e.k ? keptDb : 0; su.leak += e.k && e.s ? leakDb : 0; su.sKept += e.s ? sKeptDb : 0; su.kLeak += e.k && e.s ? kLeakDb : 0;
            su.lost += e.k && keptDb < -10.0 ? 1 : 0;
        }
        md << "\n| Golpes | Cuantos | Kick conservado (media) | Kicks perdidos (< -10 dB) | Caja en el carril del kick | Caja conservada | Kick en el carril de la caja |\n|---|---|---|---|---|---|---|\n";
        for (const auto& [k, su] : sums)
            md << "| " << k << " | " << su.n << " | " << (k != "caja (sin kick)" ? num (su.kept / su.n) : juce::String ("-")) << " | " << su.lost
               << " | " << (k == "kick + caja" ? num (su.leak / su.n) : juce::String ("-")) << " | " << (k != "kick (sin caja)" ? num (su.sKept / su.n) : juce::String ("-"))
               << " | " << (k == "kick + caja" ? num (su.kLeak / su.n) : juce::String ("-")) << " |\n";
        md << "\n";
    }
    outDir.getChildFile (name + ".md").replaceWithText (md);
    std::cout << md << std::endl;
    return 0;
}
