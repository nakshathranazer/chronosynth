#ifndef CHRONOSYNTH_TIMING_TIMING_CLOSURE_H
#define CHRONOSYNTH_TIMING_TIMING_CLOSURE_H

#include "chronosynth/scheduling/scheduler.h"
#include "chronosynth/control/pipeline_extractor.h"

#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::timing {

// ---------------------------------------------------------------------
// Task 33 – Automated timing closure.
//
// The stage type used here is control::PipelinedStage.  There is ONE
// description of a pipeline stage in the codebase; this pass produces
// the same struct the extractor produces.  The closure pass leaves the
// wavefront-derived fields (original_wavefront, sub_stage, was_split)
// at their defaults, because closure-built stages have no source
// wavefront.
// ---------------------------------------------------------------------
using ClosureStage = control::PipelinedStage;

struct ClosureConfig {
    uint64_t clock_period_ns = 100;
    uint32_t max_fanout      = 32;
    uint32_t max_iterations  = 16;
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
    std::vector<scheduling::Operation> ops;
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
