#ifndef CHRONOSYNTH_PHASE0_TIMING_BUDGET_H
#define CHRONOSYNTH_PHASE0_TIMING_BUDGET_H

#include "chronosynth/phase0/round_budget.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace chronosynth::phase0 {

// The numbers returned here are read from defaultRoundBudget() in
// round_budget.h.  Do not add a second copy of them anywhere else.

// Returns the full timing budget table as a map name -> duration.
// Kept as a map for backwards compatibility with existing callers.
std::unordered_map<std::string, uint64_t> getTimingBudget();

// Total allocated time across the five phases.
uint64_t getTotalBudgetNs();

// The safety margin inside round_deadline_ns.
uint64_t getSafetyMarginNs();

} // namespace chronosynth::phase0

#endif
