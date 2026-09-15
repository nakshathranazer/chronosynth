#ifndef CHRONOSYNTH_CONTROL_PIPELINE_EXTRACTOR_H
#define CHRONOSYNTH_CONTROL_PIPELINE_EXTRACTOR_H

#include "chronosynth/scheduling/scheduler.h"

#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::control {

// ---------------------------------------------------------------------
// Task 29 – Pipeline extractor.
//
// Input:
//   ops       = the same scheduling::Operation vector that was scheduled
//   schedule  = the Z3 (or greedy) schedule over those ops
//   T         = target clock period in ns
//
// Output: a linear sequence of PipelineStages, each ≤ T ns, that mirrors
// the schedule's wavefronts.  A "wavefront" is a set of ops whose
// scheduled start time falls in the same clock bucket; it becomes one
// pipeline stage unless its delay exceeds T, in which case it is split
// into ceil(delay / T) sub-stages of equal delay — the Leiserson-Saxe
// retiming label r(v) in its simplest (single-wavefront) form.
// ---------------------------------------------------------------------

struct PipelinedStage {
    uint32_t              stage_index;         // 0-based position in output pipeline
    uint32_t              original_wavefront;  // input scheduled cycle (start_time / T)
    uint32_t              sub_stage;           // 0-based within a split wavefront
    std::vector<uint64_t> op_ids;              // ops mapped to this stage
    uint64_t              stage_delay_ns;      // <= T after splitting
    bool                  was_split;           // true iff its wavefront was split
};

struct PipelinedDesign {
    uint64_t                    clock_period_ns = 0;
    uint32_t                    num_wavefronts  = 0;  // distinct scheduled cycles
    uint32_t                    num_stages      = 0;  // output pipeline depth
    uint32_t                    total_splits    = 0;  // wavefronts that got split
    uint64_t                    critical_path_ns = 0; // longest dependency chain (DAG)
    uint64_t                    total_latency_ns = 0; // sum of stage delays
    bool                        meets_clock     = true;
    std::string                 diagnostic;
    std::vector<PipelinedStage> stages;
};

class PipelineExtractor {
public:
    explicit PipelineExtractor(uint64_t clock_period_ns);

    PipelinedDesign extract(
        const std::vector<scheduling::Operation>& ops,
        const scheduling::Schedule& schedule) const;

    // Longest dependency-chain latency, computed directly from the DAG
    // formed by Operation::predecessors.  Independent of the schedule.
    static uint64_t computeCriticalPath(
        const std::vector<scheduling::Operation>& ops);

    nlohmann::json toJson(const PipelinedDesign& d) const;

    uint64_t clockPeriodNs() const { return clock_period_ns_; }

private:
    uint64_t clock_period_ns_;
};

} // namespace chronosynth::control

#endif
