#ifndef CHRONOSYNTH_TIMING_TIMING_CLOSURE_H
#define CHRONOSYNTH_TIMING_TIMING_CLOSURE_H

#include "chronosynth/scheduling/scheduler.h"

#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::timing {

// ---------------------------------------------------------------------
// Task 33 – Automated timing closure.
//
// Input : scheduled ops + clock period T.
// Output: augmented ops + final pipeline stages + WNS/TNS report.
//
// Passes, in order:
//   1. Logic replication – any op whose fanout exceeds max_fanout gets
//      (ceil(fanout / max_fanout) - 1) extra copies; consumers are
//      reassigned round-robin.  New copies share the original's latency,
//      resource and start time.
//   2. Register retiming (Leiserson-Saxe-inspired) – move ops out of
//      over-budget stages into later legal stages.  A move is legal iff
//      it respects the timing constraint on every incoming and outgoing
//      edge: stage(u) + ceil(latency_u / T) <= stage(v).
//   3. Pipeline stage insertion – any stage still exceeding T is split
//      into ceil(D / T) sub-stages of ceil(D / num_sub) ns each, so
//      every emitted stage satisfies delay <= T.
//
// WNS = min(T - delay_i); TNS = sum of (T - delay_i) for delay_i > T.
// ---------------------------------------------------------------------

struct ClosureConfig {
    uint64_t clock_period_ns = 100;
    uint32_t max_fanout      = 32;
    uint32_t max_iterations  = 16;   // retiming iterations cap
};

struct ClosureStage {
    uint32_t              stage_index = 0;
    std::vector<uint64_t> op_ids;
    uint64_t              delay_ns = 0;
    int64_t               slack_ns = 0;
};

struct ClosureMetrics {
    uint64_t clock_period_ns = 0;
    int64_t  wns_ns = 0;
    int64_t  tns_ns = 0;
    uint32_t violating_stages = 0;
    uint32_t total_stages     = 0;
    uint64_t total_delay_ns   = 0;
    bool     timing_met       = false;
    std::vector<ClosureStage> stages;
};

struct ClosureResult {
    std::vector<scheduling::Operation> ops;   // possibly augmented (replicated)
    ClosureMetrics before;
    ClosureMetrics after;

    uint32_t replications_added = 0;
    uint32_t stages_inserted    = 0;
    uint32_t retiming_moves     = 0;
    uint32_t iterations_run     = 0;

    std::string diagnostic;
};

class TimingClosurePass {
public:
    explicit TimingClosurePass(ClosureConfig cfg = {});

    ClosureResult run(const std::vector<scheduling::Operation>& ops,
                      const scheduling::Schedule& sched) const;

    nlohmann::json toJson(const ClosureResult& r) const;

    const ClosureConfig& config() const { return cfg_; }

    // Exposed for testing: ceil(latency / T), with a floor of 1.
    static uint32_t occupancy(uint64_t latency_ns, uint64_t T);

private:
    ClosureConfig cfg_;
};

} // namespace chronosynth::timing

#endif
