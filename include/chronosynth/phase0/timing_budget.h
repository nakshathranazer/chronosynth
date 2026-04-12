#ifndef CHRONOSYNTH_PHASE0_TIMING_BUDGET_H
#define CHRONOSYNTH_PHASE0_TIMING_BUDGET_H

#include <cstdint>
#include <string>
#include <unordered_map>

namespace chronosynth::phase0 {

// Timing budget entries (from PDF Task 3)
struct TimingEntry {
    std::string name;
    uint64_t duration_ns;
};

// Returns the full timing budget table as a map name -> duration
std::unordered_map<std::string, uint64_t> getTimingBudget();

// Returns the total budget (944 ns)
uint64_t getTotalBudgetNs();

// Returns the safety margin (56 ns)
uint64_t getSafetyMarginNs();

} // namespace chronosynth::phase0

#endif
