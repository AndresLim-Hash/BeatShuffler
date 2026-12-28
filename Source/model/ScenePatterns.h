#pragma once

#include "SessionState.h"
#include <algorithm>
#include <vector>

namespace bs
{

/** Una escena de Live: por su nombre y, si no tiene, por su sitio en la lista. Dos escenas con el mismo nombre son la misma. */
struct SceneId
{
    juce::String name;
    int index = -1;

    bool matches (const SceneId& o) const   { return name.isNotEmpty() || o.name.isNotEmpty() ? name == o.name : index == o.index; }
    juce::String label() const              { return name.isNotEmpty() ? name : juce::String (index + 1); }
};

/** Los patrones de cada escena. Una escena sin patron propio usa el comun, el que habia al empezar. Cada una tiene un
    numero que no cambia aunque se le cambie el nombre; el 0 es el patron comun. */
class ScenePatterns
{
public:
    struct Entry
    {
        int key = 0;
        SceneId scene;
        bool own = false;
        Pattern pattern;
    };

    static bool same (const Pattern& a, const Pattern& b)
    {
        return a.hits.size() == b.hits.size()
            && std::equal (a.hits.begin(), a.hits.end(), b.hits.begin(), [] (const PatternHit& x, const PatternHit& y)
                           { return x.id == y.id && x.sliceIndex == y.sliceIndex && std::abs (x.ppq - y.ppq) < 1.0e-9 && std::abs (x.gain - y.gain) < 1.0e-6f; });
    }

    /** El numero de la escena. La apunta si es nueva. */
    int keyOf (const SceneId& scene)
    {
        for (const auto& e : entries)
            if (e.scene.matches (scene))
                return e.key;
        entries.push_back ({ nextKey, scene, false, {} });
        return nextKey++;
    }

    const Entry* find (int key) const
    {
        const auto it = std::find_if (entries.begin(), entries.end(), [key] (const Entry& e) { return e.key == key; });
        return it != entries.end() ? &*it : nullptr;
    }

    const Pattern& get (int key) const
    {
        const auto* e = find (key);
        return e != nullptr && e->own ? e->pattern : common;
    }

    /** Guardar el comun sin haberlo tocado no lo convierte en propio. */
    void store (int key, const Pattern& p)
    {
        if (key == 0)
            common = p;
        else if (auto* e = const_cast<Entry*> (find (key)); e != nullptr && (e->own || ! same (p, common)))
        {
            e->own = true;
            e->pattern = p;
        }
    }

    /** Grabacion o analisis nuevos: los golpes de antes ya no existen. */
    void reset (const Pattern& original)
    {
        common = original;
        for (auto& e : entries)
        {
            e.own = false;
            e.pattern = {};
        }
    }

    /** Al volver a un modo de separacion anterior: los nombres de ahora y las escenas que entonces no estaban, sin patron. */
    void adoptScenes (const ScenePatterns& other)
    {
        for (const auto& e : other.entries)
        {
            if (auto* mine = const_cast<Entry*> (find (e.key)))
                mine->scene = e.scene;
            else
                entries.push_back ({ e.key, e.scene, false, {} });
        }
        nextKey = juce::jmax (nextKey, other.nextKey);
    }

    /** La lista de escenas ha cambiado: el patron sigue a la escena renombrada. Duplicarla y cambiarle el nombre copia su patron. */
    void follow (const juce::StringArray& before, const juce::StringArray& after)
    {
        if (before.size() != after.size())
            return;

        for (int i = 0; i < after.size(); ++i)
        {
            const SceneId was { before[i], i }, now { after[i], i };
            if (before[i] == after[i] || (after[i].isNotEmpty() && before.contains (after[i])))
                continue;

            const auto matching = [this] (const SceneId& s) { return std::find_if (entries.begin(), entries.end(), [&s] (const Entry& e) { return e.scene.matches (s); }); };
            const auto entry = matching (was);
            if (entry == entries.end() || matching (now) != entries.end())
                continue;

            if (before[i].isNotEmpty() && after.contains (before[i]))
            {
                auto copy = *entry;
                copy.key = nextKey++;
                copy.scene = now;
                entries.push_back (std::move (copy));
            }
            else
                entry->scene = now;
        }
    }

    int countOwn() const    { return (int) std::count_if (entries.begin(), entries.end(), [] (const Entry& e) { return e.own; }); }

    template <typename Function>
    void forEachPattern (Function&& f)
    {
        f (common);
        for (auto& e : entries)
            if (e.own)
                f (e.pattern);
    }

    Pattern common;
    std::vector<Entry> entries;

private:
    int nextKey = 1;
};

} // namespace bs
