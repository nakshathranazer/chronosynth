#include "chronosynth/control/pipeline_extractor.h"

#include <algorithm>
#include <functional>
#include <map>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace chronosynth::control {

PipelineExtractor::PipelineExtractor(uint64_t clock_period_ns)
    : clock_period_ns_(clock_period_ns) {
    if (clock_period_ns_ == 0)
        throw std::invalid_argument("PipelineExtractor: clock_period_ns must be > 0");
}

// ---------------------------------------------------------------------
// Longest dependency chain across the DAG.
// ---------------------------------------------------------------------
uint64_t PipelineExtractor::computeCriticalPath(
    const std::vector<scheduling::Operation>& ops)
{
    if (ops.empty()) return 0;

    std::unordered_map<uint64_t, const scheduling::Operation*> by_id;
    by_id.reserve(ops.size());
    for (const auto& op : ops) by_id[op.id] = &op;

    // Iterative-friendly memoized DFS with cycle detection.
    std::unordered_map<uint64_t, uint64_t> finish;
    std::unordered_set<uint64_t>           on_stack;

    std::function<uint64_t(uint64_t)> rec = [&](uint64_t id) -> uint64_t {
        auto fit = finish.find(id);
        if (fit != finish.end()) return fit->second;

        if (!on_stack.insert(id).second)
            throw std::runtime_error(
                "PipelineExtractor::computeCriticalPath: cycle detected at op "
                + std::to_string(id));

        auto oit = by_id.find(id);
        if (oit == by_id.end()) {
            on_stack.erase(id);
            return 0;
        }

        uint64_t pred_max = 0;
        for (uint64_t p : oit->second->predecessors)
            pred_max = std::max(pred_max, rec(p));

        const uint64_t f = pred_max + oit->second->latency_ns;
        finish[id] = f;
        on_stack.erase(id);
        return f;
    };

    uint64_t cp = 0;
    for (const auto& op : ops) cp = std::max(cp, rec(op.id));
    return cp;
}

// ---------------------------------------------------------------------
// Extract pipeline.
// ---------------------------------------------------------------------
PipelinedDesign PipelineExtractor::extract(
    const std::vector<scheduling::Operation>& ops,
    const scheduling::Schedule& schedule) const
{
    PipelinedDesign d;
    d.clock_period_ns = clock_period_ns_;

    if (ops.empty()) {
        d.diagnostic = "No operations to pipeline.";
        return d;
    }

    // 1. Group ops by scheduled start cycle (start_time_ns / T).
    std::map<uint64_t, std::vector<uint64_t>> by_cycle;
    std::unordered_map<uint64_t, uint64_t>    latency_of;
    latency_of.reserve(ops.size());
    for (const auto& op : ops) latency_of[op.id] = op.latency_ns;

    for (const auto& op : ops) {
        auto it = schedule.start_times.find(op.id);
        if (it == schedule.start_times.end()) continue;   // unscheduled op
        const uint64_t cycle = it->second / clock_period_ns_;
        by_cycle[cycle].push_back(op.id);
    }
    d.num_wavefronts = static_cast<uint32_t>(by_cycle.size());

    // 2. For each wavefront, compute delay = max latency in the wavefront
    //    and split if it exceeds T.  This is the LS retiming step: with the
    //    label r(v) = output stage index, splitting a wavefront into
    //    ceil(D/T) sub-stages is exactly the retiming that reduces every
    //    stage's delay below T.
    uint32_t stage_idx = 0;
    for (auto& [cycle, ids] : by_cycle) {
        uint64_t D = 0;
        for (uint64_t id : ids) {
            auto lit = latency_of.find(id);
            if (lit != latency_of.end()) D = std::max(D, lit->second);
        }

        uint32_t num_sub = (D == 0)
            ? 1u
            : static_cast<uint32_t>((D + clock_period_ns_ - 1) / clock_period_ns_);
        if (num_sub == 0) num_sub = 1;

        // ceil(D / num_sub), guaranteed <= T.
        const uint64_t sub_delay = (D == 0) ? 0 : ((D + num_sub - 1) / num_sub);

        if (num_sub > 1) ++d.total_splits;

        for (uint32_t s = 0; s < num_sub; ++s) {
            PipelinedStage st;
            st.stage_index        = stage_idx++;
            st.original_wavefront = static_cast<uint32_t>(cycle);
            st.sub_stage          = s;
            st.op_ids             = ids;
            st.stage_delay_ns     = sub_delay;
            st.was_split          = (num_sub > 1);
            d.stages.push_back(std::move(st));
        }
    }
    d.num_stages = stage_idx;

    // 3. Total pipeline latency = sum of per-stage delays.
    for (const auto& s : d.stages) d.total_latency_ns += s.stage_delay_ns;

    // 4. Critical path (longest dependency chain).
    d.critical_path_ns = computeCriticalPath(ops);

    // 5. Verify each stage fits the clock (it must, by construction).
    d.meets_clock = true;
    for (const auto& s : d.stages) {
        if (s.stage_delay_ns > clock_period_ns_) {
            d.meets_clock = false;
            d.diagnostic += "Stage " + std::to_string(s.stage_index)
                          + " exceeds clock period: "
                          + std::to_string(s.stage_delay_ns)
                          + " ns > " + std::to_string(clock_period_ns_)
                          + " ns\n";
        }
    }

    return d;
}

// ---------------------------------------------------------------------
// JSON export.
// ---------------------------------------------------------------------
nlohmann::json PipelineExtractor::toJson(const PipelinedDesign& d) const {
    nlohmann::json j;
    j["clock_period_ns"]  = d.clock_period_ns;
    j["num_wavefronts"]   = d.num_wavefronts;
    j["num_stages"]       = d.num_stages;
    j["total_splits"]     = d.total_splits;
    j["critical_path_ns"] = d.critical_path_ns;
    j["total_latency_ns"] = d.total_latency_ns;
    j["meets_clock"]      = d.meets_clock;
    j["diagnostic"]       = d.diagnostic;

    j["stages"] = nlohmann::json::array();
    for (const auto& s : d.stages) {
        nlohmann::json js;
        js["stage_index"]        = s.stage_index;
        js["original_wavefront"] = s.original_wavefront;
        js["sub_stage"]          = s.sub_stage;
        js["op_ids"]             = s.op_ids;
        js["stage_delay_ns"]     = s.stage_delay_ns;
        js["was_split"]          = s.was_split;
        j["stages"].push_back(std::move(js));
    }
    return j;
}

} // namespace chronosynth::control
