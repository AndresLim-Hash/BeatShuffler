#include "gen/FillMotifs.h"
#include <vector>

namespace bs
{

namespace
{
    #include "gen/FillMotifs.inc"
    #include "gen/LibraryFills.inc"

    /** Los fills del Groove MIDI Dataset y los de la biblioteca MIDI (family = key del
        estilo, style = "lib"), en una sola tabla. */
    struct AllFills
    {
        std::vector<FillMotif> motifs;
        std::vector<FillMotifHit> hits;

        AllFills()
        {
            hits.assign (std::begin (motifHits), std::end (motifHits));
            motifs.assign (std::begin (bs::motifs), std::end (bs::motifs));
            const int offset = (int) hits.size();
            hits.insert (hits.end(), std::begin (libraryFillHits), std::end (libraryFillHits));
            for (auto m : libraryFills)
            {
                m.first += offset;
                motifs.push_back (m);
            }
        }
    };

    const AllFills& all()
    {
        static const AllFills a;
        return a;
    }
}

int getNumFillMotifs()                     { return (int) all().motifs.size(); }
const FillMotif& getFillMotif (int index)  { return all().motifs[(size_t) index]; }
const FillMotifHit* getFillMotifHits()     { return all().hits.data(); }

} // namespace bs
