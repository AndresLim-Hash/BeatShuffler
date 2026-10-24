#include "dsp/ReferenceLibrary.h"
#include "dsp/PluginResources.h"

namespace bs
{

const ReferenceLibrary& ReferenceLibrary::get()
{
    static const ReferenceLibrary library = []
    {
        ReferenceLibrary l;
        l.load (findPluginResource ("references.bsref"));
        return l;
    }();
    return library;
}

bool ReferenceLibrary::load (const juce::File& file)
{
    entries.clear();
    data.clear();
    machines.clear();
    dims = 0;

    juce::FileInputStream in (file);
    if (! in.openedOk())
        return false;

    char magic[4] {};
    in.read (magic, 4);
    if (std::memcmp (magic, "BSRF", 4) != 0 || in.readInt() != 1)
        return false;

    const int d = in.readInt();
    const int numMachines = in.readInt();
    if (d <= 0 || d > 1024 || numMachines < 0 || numMachines > 100000)
        return false;

    for (int m = 0; m < numMachines; ++m)
        machines.add (in.readString());

    const int count = in.readInt();
    if (count < 0 || count > 1000000)
        return false;

    entries.reserve ((size_t) count);
    data.resize ((size_t) count * (size_t) d);

    for (int i = 0; i < count && ! in.isExhausted(); ++i)
    {
        Entry e;
        e.family = (DrumClass) juce::jlimit (0, numDrumClasses - 1, (int) (juce::uint8) in.readByte());
        e.variant = (DrumVariant) juce::jlimit (0, (int) DrumVariant::Count - 1, (int) (juce::uint8) in.readByte());
        e.electronic = (float) (juce::uint8) in.readByte() / 255.0f;
        e.machine = in.readShort();
        e.name = in.readString();
        in.read (data.data() + (size_t) i * (size_t) d, d);
        entries.push_back (e);
    }

    dims = d;
    return isLoaded();
}

std::vector<float> ReferenceLibrary::normalise (const std::vector<float>& embedding) const
{
    std::vector<float> q (embedding);
    if ((int) q.size() != dims)
        return {};
    float n = 0.0f;
    for (auto v : q) n += v * v;
    n = std::sqrt (juce::jmax (1.0e-12f, n));
    for (auto& v : q) v /= n;
    return q;
}

int ReferenceLibrary::nearest (const std::vector<float>& embedding, DrumClass family, float* similarity) const
{
    const auto q = normalise (embedding);
    if (q.empty())
        return -1;

    int best = -1;
    float bestS = -2.0f;
    for (size_t i = 0; i < entries.size(); ++i)
    {
        if (family != DrumClass::Count && entries[i].family != family)
            continue;
        const juce::int8* e = data.data() + i * (size_t) dims;
        float s = 0.0f;
        for (int k = 0; k < dims; ++k)
            s += q[(size_t) k] * (float) e[k];
        if (s > bestS)
        {
            bestS = s;
            best = (int) i;
        }
    }

    if (similarity != nullptr)
        *similarity = bestS / 127.0f;
    return best;
}

NeuralClassifier::Scores ReferenceLibrary::vote (const std::vector<float>& embedding) const
{
    NeuralClassifier::Scores v {};
    const auto q = normalise (embedding);
    if (q.empty())
        return v;

    std::array<std::pair<float, int>, 5> best;
    best.fill ({ -2.0f, -1 });
    for (size_t i = 0; i < entries.size(); ++i)
    {
        const juce::int8* e = data.data() + i * (size_t) dims;
        float s = 0.0f;
        for (int k = 0; k < dims; ++k)
            s += q[(size_t) k] * (float) e[k];
        s /= 127.0f;
        if (s > best.back().first)
        {
            best.back() = { s, (int) i };
            std::sort (best.begin(), best.end(), [] (auto& a, auto& b) { return a.first > b.first; });
        }
    }

    float total = 0.0f;
    for (const auto& [s, i] : best)
    {
        if (i < 0) continue;
        const float w = std::exp (8.0f * (s - 1.0f));
        v[(size_t) entries[(size_t) i].family] += w;
        total += w;
    }
    if (total > 0.0f)
        for (auto& x : v) x /= total;
    return v;
}

juce::String ReferenceLibrary::getMachine (int index) const
{
    const auto& e = entry (index);
    return juce::isPositiveAndBelow (e.machine, machines.size()) ? machines[e.machine] : juce::String();
}

juce::String ReferenceLibrary::describe (int index) const
{
    if (! juce::isPositiveAndBelow (index, size()))
        return {};
    return getMachine (index) + " - " + entry (index).name;
}

} // namespace bs
