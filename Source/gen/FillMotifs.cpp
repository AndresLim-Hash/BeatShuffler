#include "gen/FillMotifs.h"

namespace bs
{

namespace
{
    #include "gen/FillMotifs.inc"
}

int getNumFillMotifs()                     { return (int) (sizeof (motifs) / sizeof (motifs[0])); }
const FillMotif& getFillMotif (int index)  { return motifs[index]; }
const FillMotifHit* getFillMotifHits()     { return motifHits; }

} // namespace bs
