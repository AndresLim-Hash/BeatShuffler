#include "dsp/UserLearning.h"
#include "dsp/UserData.h"

namespace bs
{

namespace
{
    constexpr juce::uint32 magic = 0x4e4c5342;   // "BSLN"
    constexpr juce::uint32 version = 1;
}

UserLearning& UserLearning::getDefault()
{
    static UserLearning instance ((userDataOverride() != juce::File()
                                       ? userDataOverride()
                                       : juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("BeatShuffler"))
                                      .getChildFile ("learned.bin"));
    return instance;
}

UserLearning::UserLearning (juce::File storage) : file (std::move (storage))
{
    load();
}

UserLearning::Input UserLearning::normalise (const HitFeatures& f) const
{
    Input x {};
    NeuralClassifier::makeInput (f, x.data());

    // Misma escala que la red (cada rasgo con desviacion 1): asi ninguno domina la distancia.
    const auto& m = NeuralClassifier::builtIn();
    if (m.isValid())
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = (x[i] - m.mean[i]) * m.scale[i];

    return x;
}

void UserLearning::add (const HitFeatures& f, DrumClass cls)
{
    const juce::ScopedLock sl (lock);
    const auto x = normalise (f);

    // Un golpe casi identico ya guardado se sustituye (la ultima palabra es la que vale).
    examples.erase (std::remove_if (examples.begin(), examples.end(), [&] (const Example& e)
    {
        double d = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
            d += (double) (e.x[i] - x[i]) * (e.x[i] - x[i]);
        return std::sqrt (d / (double) x.size()) < sameSoundDistance * 0.3f;
    }), examples.end());

    examples.push_back ({ x, cls });

    if ((int) examples.size() > maxExamples)
        examples.erase (examples.begin(), examples.begin() + ((int) examples.size() - maxExamples));

    save();
}

void UserLearning::clear()
{
    const juce::ScopedLock sl (lock);
    examples.clear();
    save();
}

int UserLearning::size() const
{
    const juce::ScopedLock sl (lock);
    return (int) examples.size();
}

float UserLearning::adjust (const HitFeatures& f, NeuralClassifier::Scores& scores) const
{
    const juce::ScopedLock sl (lock);
    if (examples.empty())
        return 0.0f;

    const auto x = normalise (f);

    // Los 5 ejemplos mas cercanos dentro del radio de "mismo sonido".
    std::vector<std::pair<float, DrumClass>> near;
    for (const auto& e : examples)
    {
        double d = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
            d += (double) (e.x[i] - x[i]) * (e.x[i] - x[i]);
        const auto dist = (float) std::sqrt (d / (double) x.size());
        if (dist < sameSoundDistance)
            near.push_back ({ dist, e.cls });
    }

    if (near.empty())
        return 0.0f;

    std::sort (near.begin(), near.end(), [] (auto& a, auto& b) { return a.first < b.first; });
    near.resize (juce::jmin ((size_t) 5, near.size()));

    NeuralClassifier::Scores vote {};
    float total = 0.0f;
    for (const auto& [dist, cls] : near)
    {
        const float w = std::exp (-2.0f * (dist / sameSoundDistance) * (dist / sameSoundDistance));
        vote[(size_t) cls] += w;
        total += w;
    }

    const float beta = juce::jmin (0.9f, total);
    float maxScore = 0.0f;
    for (auto s : scores)
        maxScore = juce::jmax (maxScore, s);

    for (size_t c = 0; c < scores.size(); ++c)
        scores[c] = (1.0f - beta) * scores[c] + beta * juce::jmax (maxScore, 1.0f) * vote[c] / total;

    return beta;
}

void UserLearning::load()
{
    examples.clear();
    if (! file.existsAsFile())
        return;

    juce::FileInputStream in (file);
    if (! in.openedOk() || (juce::uint32) in.readInt() != magic || (juce::uint32) in.readInt() != version)
        return;

    const int dims = in.readInt();
    const int count = in.readInt();
    if (dims != NeuralClassifier::numInputs || count < 0 || count > maxExamples)
        return;   // otra version de la red: se empieza de cero

    for (int i = 0; i < count && ! in.isExhausted(); ++i)
    {
        Example e;
        e.cls = (DrumClass) juce::jlimit (0, numDrumClasses - 1, (int) in.readByte());
        for (auto& v : e.x)
            v = in.readFloat();
        examples.push_back (e);
    }
}

void UserLearning::save() const
{
    if (file == juce::File())
        return;

    file.getParentDirectory().createDirectory();
    juce::TemporaryFile temp (file);

    {
        juce::FileOutputStream out (temp.getFile());
        if (! out.openedOk())
            return;

        out.writeInt ((int) magic);
        out.writeInt ((int) version);
        out.writeInt (NeuralClassifier::numInputs);
        out.writeInt ((int) examples.size());
        for (const auto& e : examples)
        {
            out.writeByte ((char) e.cls);
            for (auto v : e.x)
                out.writeFloat (v);
        }
    }

    temp.overwriteTargetFileWithTemporary();
}

} // namespace bs
