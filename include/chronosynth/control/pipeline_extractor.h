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
// PipelinedStage is the *single* description of "a group of ops that
// run together in one clock cycle" used everywhere in the project.
// Both PipelineExtractor (Task 29) and TimingClosurePass (Task 33)
// produce and consume it; ClosureStage is a type alias, not a second
// struct.
//
// Field semantics
//   stage_index        0-based position in the output pipeline
//   op_ids             ops assigned to this stage.  When a wavefront is
//                      split (see PipelineExtractor::extract), op_ids is
//                      populated on sub_stage == 0 only; sub-stages 1..N
//                      are retiming buffers with no ops of their own.
//   stage_delay_ns     combinational delay through this stage, <= T
//   slack_ns           T - stage_delay_ns.  Negative means the stage
//                      overruns the clock.  Set at construction time
//                      by whichever pass builds the stage.
//   original_wavefront input scheduled cycle (start_time / T) that this
//                      stage was derived from.  0 for stages built
//                      directly by the closure pass (no wavefront).
//   sub_stage          0-based index within a split wavefront.
//   was_split          true iff its originating wavefront was split.
// ---------------------------------------------------------------------
//
// NOTE ON RETIMING (added during Task 29 review):
//
// This class handles the *first half* of pointer 29's description —
// grouping concurrent ops per scheduled cycle and splitting wavefronts
// that exceed the clock period into multiple sub-stages.
//
// The *second half* — Leiserson-Saxe-style register retiming, i.e.
// moving operations across stage boundaries to reduce per-stage delay —
// lives in chronosynth::timing::TimingClosurePass
// (src/timing/timing_closure.cpp), which operates on the same
// PipelinedStage representation.
//
// A caller that wants the full "extractor + retiming" flow should run
// PipelineExtractor::extract() first, then feed the resulting schedule
// into TimingClosurePass::run().  Neither step alone satisfies the
// plan's pointer 29 end-to-end.
// ---------------------------------------------------------------------
struct PipelinedStage {
    uint32_t              stage_index         = 0;
    std::vector<uint64_t> op_ids;
    uint64_t              stage_delay_ns      = 0;
    int64_t               slack_ns            = 0;
    uint32_t              original_wavefront  = 0;
    uint32_t              sub_stage           = 0;
    bool                  was_split           = false;
};

struct PipelinedDesign {
    uint64_t                    clock_period_ns = 0;
    uint32_t                    num_wavefronts  = 0;
    uint32_t                    num_stages      = 0;
    uint32_t                    total_splits    = 0;
    uint64_t                    critical_path_ns = 0;
    uint64_t                    total_latency_ns = 0;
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
