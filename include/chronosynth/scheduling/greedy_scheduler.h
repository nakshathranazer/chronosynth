#ifndef CHRONOSYNTH_SCHEDULING_GREEDY_SCHEDULER_H
#define CHRONOSYNTH_SCHEDULING_GREEDY_SCHEDULER_H

#include "chronosynth/scheduling/scheduler.h"
#include <optional>

namespace chronosynth::scheduling {

// Greedy fallback scheduler – union‑find inspired.
// Schedules deadline‑critical ops first, merges operations sharing hardware
// (by serialising them), and accepts a small gate‑count increase to guarantee timing.
class GreedyScheduler {
public:
    // Returns a schedule (always returns a valid schedule; may miss deadlines).
    std::optional<Schedule> schedule(const std::vector<Operation>& ops);
};

} // namespace chronosynth::scheduling

#endif
