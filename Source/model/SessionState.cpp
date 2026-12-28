#include "model/SessionState.h"
#include <juce_audio_formats/juce_audio_formats.h>

namespace bs
{

const juce::AudioBuffer<float>* Recording::audioFor (const Slice& s) const
{
    return s.isLayer() ? layers.get() : audio.get();
}

} // namespace bs

namespace bs::SessionIO
{

namespace ids
{
    static const juce::Identifier session    { "Session" };
    static const juce::Identifier recording  { "Recording" };
    static const juce::Identifier slices     { "Slices" };
    static const juce::Identifier slice      { "Slice" };
    static const juce::Identifier sampleRate { "sampleRate" };
    static const juce::Identifier bpm        { "bpm" };
    static const juce::Identifier numerator  { "numerator" };
    static const juce::Identifier denominator{ "denominator" };
    static const juce::Identifier bars       { "bars" };
    static const juce::Identifier startPpq   { "startPpq" };
    static const juce::Identifier generated  { "generated" };
    static const juce::Identifier variantOf  { "variantOf" };
    static const juce::Identifier encoding   { "encoding" };
    static const juce::Identifier channels   { "channels" };
    static const juce::Identifier numSamples { "numSamples" };
    static const juce::Identifier audio      { "audio" };
    static const juce::Identifier start      { "start" };
    static const juce::Identifier length     { "length" };
    static const juce::Identifier cls        { "cls" };
    static const juce::Identifier confidence { "confidence" };
    static const juce::Identifier midiNote   { "midiNote" };
    static const juce::Identifier velocity   { "velocity" };
    static const juce::Identifier user       { "user" };
    static const juce::Identifier pitch      { "pitch" };
    static const juce::Identifier pattern    { "Pattern" };
    static const juce::Identifier hit        { "Hit" };
    static const juce::Identifier id         { "id" };
    static const juce::Identifier nextId     { "nextId" };
    static const juce::Identifier sliceIndex { "slice" };
    static const juce::Identifier ppq        { "ppq" };
    static const juce::Identifier gain       { "gain" };
    static const juce::Identifier selStart   { "selectionStart" };
    static const juce::Identifier selEnd     { "selectionEnd" };
    static const juce::Identifier layers     { "layers" };
    static const juce::Identifier group      { "group" };
    static const juce::Identifier layerStart { "layerStart" };
    static const juce::Identifier cleanStart { "cleanStart" };
    static const juce::Identifier cleanLength { "cleanLength" };
    static const juce::Identifier variant    { "variant" };
    static const juce::Identifier electronic { "electronic" };
    static const juce::Identifier reference  { "reference" };
    static const juce::Identifier attack     { "attack" };
}

static bool encodeFlac (const juce::AudioBuffer<float>& buffer, double sampleRate, juce::MemoryBlock& dest)
{
    juce::FlacAudioFormat flac;
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (dest, false);

    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate (sampleRate)
                             .withNumChannels (buffer.getNumChannels())
                             .withBitsPerSample (24);

    auto writer = flac.createWriterFor (stream, options);

    if (writer == nullptr)
        return false;

    return writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
}

static std::shared_ptr<juce::AudioBuffer<float>> decodeFlac (const juce::MemoryBlock& data)
{
    juce::FlacAudioFormat flac;
    std::unique_ptr<juce::AudioFormatReader> reader (flac.createReaderFor (new juce::MemoryInputStream (data, false), true));

    if (reader == nullptr || reader->lengthInSamples <= 0)
        return {};

    auto buffer = std::make_shared<juce::AudioBuffer<float>> ((int) reader->numChannels, (int) reader->lengthInSamples);
    reader->read (buffer.get(), 0, (int) reader->lengthInSamples, 0, true, true);
    return buffer;
}

juce::ValueTree toValueTree (const Pattern& pattern)
{
    juce::ValueTree p (ids::pattern);
    p.setProperty (ids::nextId, pattern.nextId, nullptr);

    for (const auto& h : pattern.hits)
    {
        juce::ValueTree t (ids::hit);
        t.setProperty (ids::id, h.id, nullptr)
         .setProperty (ids::sliceIndex, h.sliceIndex, nullptr)
         .setProperty (ids::ppq, h.ppq, nullptr)
         .setProperty (ids::gain, h.gain, nullptr);
        p.appendChild (t, nullptr);
    }

    return p;
}

Pattern patternFrom (const juce::ValueTree& p, const Session& session)
{
    Pattern pattern;
    const double loopLength = session.recording.lengthInQuarters();
    int maxId = 0;

    for (const auto& t : p)
    {
        PatternHit h;
        h.id         = t.getProperty (ids::id);
        h.sliceIndex = t.getProperty (ids::sliceIndex);
        h.ppq        = t.getProperty (ids::ppq);
        h.gain       = juce::jlimit (0.0f, 2.0f, (float) t.getProperty (ids::gain, 1.0f));

        if (juce::isPositiveAndBelow (h.sliceIndex, (int) session.slices.size()) && h.ppq >= 0.0 && h.ppq < loopLength)
        {
            pattern.hits.push_back (h);
            maxId = juce::jmax (maxId, h.id);
        }
    }

    pattern.nextId = juce::jmax (maxId + 1, (int) p.getProperty (ids::nextId, 1));
    return pattern;
}

juce::ValueTree toValueTree (const Session& session)
{
    juce::ValueTree tree (ids::session);
    const auto& rec = session.recording;

    if (! rec.isValid())
        return tree;

    juce::ValueTree r (ids::recording);
    r.setProperty (ids::sampleRate, rec.sampleRate, nullptr)
     .setProperty (ids::bpm, rec.bpm, nullptr)
     .setProperty (ids::numerator, rec.numerator, nullptr)
     .setProperty (ids::denominator, rec.denominator, nullptr)
     .setProperty (ids::bars, rec.bars, nullptr)
     .setProperty (ids::startPpq, rec.startPpq, nullptr)
     .setProperty (ids::channels, rec.audio->getNumChannels(), nullptr)
     .setProperty (ids::numSamples, rec.audio->getNumSamples(), nullptr);

    juce::MemoryBlock audioData;

    if (encodeFlac (*rec.audio, rec.sampleRate, audioData))
    {
        r.setProperty (ids::encoding, "flac", nullptr);
    }
    else
    {
        // Respaldo: float sin comprimir, canal tras canal.
        audioData.reset();
        for (int ch = 0; ch < rec.audio->getNumChannels(); ++ch)
            audioData.append (rec.audio->getReadPointer (ch), sizeof (float) * (size_t) rec.audio->getNumSamples());

        r.setProperty (ids::encoding, "f32", nullptr);
    }

    r.setProperty (ids::audio, audioData, nullptr);

    // Capas separadas (golpes que sonaban a la vez), tambien en FLAC.
    if (rec.layers != nullptr && rec.layers->getNumSamples() > 0)
    {
        juce::MemoryBlock layerData;
        if (encodeFlac (*rec.layers, rec.sampleRate, layerData))
            r.setProperty (ids::layers, layerData, nullptr);
    }

    tree.appendChild (r, nullptr);

    juce::ValueTree s (ids::slices);

    for (const auto& sl : session.slices)
    {
        juce::ValueTree t (ids::slice);
        t.setProperty (ids::start, sl.start, nullptr)
         .setProperty (ids::length, sl.length, nullptr)
         .setProperty (ids::cls, (int) sl.cls, nullptr)
         .setProperty (ids::confidence, sl.confidence, nullptr)
         .setProperty (ids::midiNote, sl.midiNote, nullptr)
         .setProperty (ids::velocity, sl.velocity, nullptr)
         .setProperty (ids::user, sl.userLabelled, nullptr)
         .setProperty (ids::pitch, sl.pitchHz, nullptr)
         .setProperty (ids::group, sl.group, nullptr)
         .setProperty (ids::variant, (int) sl.variant, nullptr)
         .setProperty (ids::generated, sl.generated, nullptr)
         .setProperty (ids::variantOf, sl.variantOf, nullptr)
         .setProperty (ids::electronic, sl.electronic, nullptr)
         .setProperty (ids::reference, sl.reference, nullptr)
         .setProperty (ids::attack, sl.attack, nullptr);
        if (sl.isLayer())
            t.setProperty (ids::layerStart, sl.layerStart, nullptr);
        if (sl.cleanStart >= 0)
            t.setProperty (ids::cleanStart, sl.cleanStart, nullptr)
             .setProperty (ids::cleanLength, sl.cleanLength, nullptr);
        s.appendChild (t, nullptr);
    }

    tree.appendChild (s, nullptr);

    tree.appendChild (toValueTree (session.pattern), nullptr);
    tree.setProperty (ids::selStart, session.selectionStart, nullptr)
        .setProperty (ids::selEnd, session.selectionEnd, nullptr);
    return tree;
}

bool fromValueTree (const juce::ValueTree& tree, Session& session)
{
    const auto r = tree.getChildWithName (ids::recording);

    if (! r.isValid())
        return false;

    const auto* data = r.getProperty (ids::audio).getBinaryData();

    if (data == nullptr || data->getSize() == 0)
        return false;

    std::shared_ptr<juce::AudioBuffer<float>> audio;

    if (r.getProperty (ids::encoding).toString() == "flac")
    {
        audio = decodeFlac (*data);
    }
    else
    {
        const int channels = r.getProperty (ids::channels);
        const int numSamples = r.getProperty (ids::numSamples);

        if (channels > 0 && numSamples > 0 && data->getSize() >= sizeof (float) * (size_t) channels * (size_t) numSamples)
        {
            audio = std::make_shared<juce::AudioBuffer<float>> (channels, numSamples);
            auto* src = static_cast<const float*> (data->getData());

            for (int ch = 0; ch < channels; ++ch)
                audio->copyFrom (ch, 0, src + (size_t) ch * (size_t) numSamples, numSamples);
        }
    }

    if (audio == nullptr)
        return false;

    Session result;
    auto& rec = result.recording;
    rec.audio = audio;
    rec.sampleRate  = r.getProperty (ids::sampleRate, 44100.0);
    rec.bpm         = r.getProperty (ids::bpm, 120.0);
    rec.numerator   = r.getProperty (ids::numerator, 4);
    rec.denominator = r.getProperty (ids::denominator, 4);
    rec.bars        = r.getProperty (ids::bars, 4);
    rec.startPpq    = r.getProperty (ids::startPpq, 0.0);

    if (const auto* layerData = r.getProperty (ids::layers).getBinaryData(); layerData != nullptr && layerData->getSize() > 0)
        rec.layers = decodeFlac (*layerData);

    const auto s = tree.getChildWithName (ids::slices);

    for (const auto& t : s)
    {
        Slice sl;
        sl.start        = (juce::int64) t.getProperty (ids::start);
        sl.length       = (juce::int64) t.getProperty (ids::length);
        sl.cls          = (DrumClass) juce::jlimit (0, numDrumClasses - 1, (int) t.getProperty (ids::cls));
        sl.confidence   = t.getProperty (ids::confidence, 0.0f);
        sl.midiNote     = t.getProperty (ids::midiNote, getInfo (sl.cls).defaultMidiNote);
        sl.velocity     = t.getProperty (ids::velocity, 100);
        sl.userLabelled = t.getProperty (ids::user, false);
        sl.pitchHz      = t.getProperty (ids::pitch, 0.0f);
        sl.group        = t.getProperty (ids::group, -1);
        sl.layerStart   = (juce::int64) t.getProperty (ids::layerStart, -1);
        sl.cleanStart   = (juce::int64) t.getProperty (ids::cleanStart, -1);
        sl.cleanLength  = (juce::int64) t.getProperty (ids::cleanLength, 0);
        sl.generated    = t.getProperty (ids::generated, false);
        sl.variantOf    = t.getProperty (ids::variantOf, -1);
        sl.variant      = (DrumVariant) juce::jlimit (0, (int) DrumVariant::Count - 1, (int) t.getProperty (ids::variant, 0));
        sl.electronic   = t.getProperty (ids::electronic, -1.0f);
        sl.reference    = t.getProperty (ids::reference, -1);
        sl.attack       = juce::jmax (0, (int) t.getProperty (ids::attack, 0));

        const auto* src = rec.audioFor (sl);
        if (src == nullptr || sl.cleanStart + sl.cleanLength > src->getNumSamples())
            sl.cleanStart = -1;
        if (src != nullptr && sl.start >= 0 && sl.start < audio->getNumSamples() && sl.length > 0
            && sl.audioStart() + sl.length <= src->getNumSamples())
            result.slices.push_back (sl);
    }

    result.pattern = patternFrom (tree.getChildWithName (ids::pattern), result);
    result.selectionStart = tree.getProperty (ids::selStart, 0.0);
    result.selectionEnd   = tree.getProperty (ids::selEnd, 0.0);

    session = std::move (result);
    return true;
}

} // namespace bs::SessionIO
