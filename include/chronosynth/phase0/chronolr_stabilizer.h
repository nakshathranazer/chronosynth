#ifndef CHRONOSYNTH_PHASE0_CHRONOLR_STABILIZER_H
#define CHRONOSYNTH_PHASE0_CHRONOLR_STABILIZER_H

#include <string>

namespace chronosynth::phase0 {

// Returns a string containing the ChronolR function for stabilizer extraction
// with explicit parallelism for X and Z ancilla preparation, deadline 50 ns.
std::string getChronolRStabilizerFunction();

} // namespace chronosynth::phase0

#endif
