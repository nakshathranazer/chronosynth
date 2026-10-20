#ifndef CHRONOSYNTH_SCHEDULING_GREEDY_SCHEDULER_H
#define CHRONOSYNTH_SCHEDULING_GREEDY_SCHEDULER_H

#include "chronosynth/scheduling/scheduler.h"
#include <optional>

namespace chronosynth::scheduling {

// Fallback scheduler used when the Z3 solver returns UNSAT or is
// unavailable in the current build.
//
// Model: topological sort (Kahn), then per-operation earliest-start
// computed from predecessors + resource and memory-port interval
// reservation.  Jitter alignment is applied after conflict resolution,
// with a re-check of resource conflicts.
//
// Deadline misses are reported in `Schedule::diagnostic` but do NOT
// clear the `feasible` flag — the caller decides whether to accept a
// late schedule.  There is no gate-count increase and no union-find
// merge step here.  This is a correctness fallback, not the plan's
// "union-find deadline-first" scheduler.
//
// See also: chronosynth::scheduling::Scheduler for the Z3-based
// scheduler that this class complements.
class GreedyScheduler {
public:
    // Returns a schedule.  On success (acyclic precedence graph)
    // `feasible == true` and every operation has a start time.  On
    // cycle detection, `feasible == false` and `diagnostic` explains
    // the cycle.  The returned optional is always engaged on return.
    std::optional<Schedule> schedule(const std::vector<Operation>& ops);
};

} // namespace chronosynth::scheduling

#endif
