#include "chronosynth/timing/timing_closure.h"

#include <algorithm>
#include <climits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace chronosynth::timing {

TimingClosurePass::TimingClosurePass(ClosureConfig cfg) : cfg_(cfg) {
    if (cfg_.clock_period_ns == 0)
        throw std::invalid_argument(
            "TimingClosurePass: clock_period_ns must be > 0");
    if (cfg_.max_fanout == 0)
        throw std::invalid_argument(
            "TimingClosurePass: max_fanout must be > 0");
    if (cfg_.max_iterations == 0)
        throw std::invalid_argument(
            "TimingClosurePass: max_iterations must be > 0");
}

uint32_t TimingClosurePass::occupancy(uint64_t latency_ns, uint64_t T) {
    if (T == 0) return 1;
    if (latency_ns == 0) return 1;
    return static_cast<uint32_t>((latency_ns + T - 1) / T);
}

namespace {

// ---------------------------------------------------------------------
// Small helpers.
// ---------------------------------------------------------------------
struct OpIndex {
    std::unordered_map<uint64_t, std::size_t> by_id;
    const std::vector<scheduling::Operation>* ops = nullptr;

    const scheduling::Operation& at(uint64_t id) const { return (*ops)[by_id.at(id)]; }
    bool has(uint64_t id) const { return by_id.count(id) != 0; }
};

OpIndex buildIndex(std::vector<scheduling::Operation>& ops) {
    OpIndex ix;
    ix.ops = &ops;
    ix.by_id.reserve(ops.size());
    for (std::size_t i = 0; i < ops.size(); ++i)
        ix.by_id[ops[i].id] = i;
    return ix;
}

std::unordered_map<uint64_t, std::vector<uint64_t>>
buildSuccessors(const std::vector<scheduling::Operation>& ops,
                const std::unordered_map<uint64_t, std::size_t>& by_id)
{
    std::unordered_map<uint64_t, std::vector<uint64_t>> succ;
    for (const auto& op : ops) {
        for (uint64_t p : op.predecessors) {
            if (by_id.count(p)) succ[p].push_back(op.id);
        }
    }
    return succ;
}

std::unordered_map<uint64_t, uint32_t>
computeFanout(const std::vector<scheduling::Operation>& ops)
{
    std::unordered_map<uint64_t, std::unordered_set<uint64_t>> seen;
    for (const auto& op : ops) {
        for (uint64_t p : op.predecessors) {
            seen[p].insert(op.id);
        }
    }
    std::unordered_map<uint64_t, uint32_t> f;
    f.reserve(seen.size());
    for (auto& [id, s] : seen)
        f[id] = static_cast<uint32_t>(s.size());
    return f;
}

} // namespace

// ---------------------------------------------------------------------
// Phase 1: logic replication.
// ---------------------------------------------------------------------
namespace {

uint32_t replicateHighFanout(std::vector<scheduling::Operation>& ops,
                             uint32_t max_fanout)
{
    uint32_t added = 0;

    uint64_t next_id = 1;
    for (const auto& op : ops) next_id = std::max(next_id, op.id + 1);

    // Snapshot the id list so we don't iterate over newly-created copies.
    std::vector<uint64_t> original_ids;
    original_ids.reserve(ops.size());
    for (const auto& op : ops) original_ids.push_back(op.id);

    for (uint64_t orig_id : original_ids) {
        // Recompute fanout fresh each iteration (later copies change it).
        auto fanout = computeFanout(ops);

        auto fit = fanout.find(orig_id);
        if (fit == fanout.end()) continue;
        const uint32_t F = fit->second;
        if (F <= max_fanout) continue;

        const uint32_t num_copies = (F + max_fanout - 1) / max_fanout;

        // Locate original (linear scan; test-scale fine).
        const scheduling::Operation* orig_ptr = nullptr;
        for (const auto& op : ops)
            if (op.id == orig_id) { orig_ptr = &op; break; }
        if (!orig_ptr) continue;
        const scheduling::Operation orig = *orig_ptr;

        // Create copies and collect their ids.
        std::vector<uint64_t> copy_ids;
        copy_ids.push_back(orig_id);
        for (uint32_t c = 1; c < num_copies; ++c) {
            scheduling::Operation copy = orig;
            copy.id = next_id++;
            ops.push_back(copy);
            copy_ids.push_back(copy.id);
            ++added;
        }

        // Redistribute consumers round-robin.
        uint32_t consumer_idx = 0;
        for (auto& op : ops) {
            // Skip original and copies themselves (they share orig's preds).
            for (auto& p : op.predecessors) {
                if (p == orig_id) {
                    p = copy_ids[consumer_idx % num_copies];
                    ++consumer_idx;
                    break;   // only one entry replaced per op
                }
            }
        }
    }

    return added;
}

} // namespace

// ---------------------------------------------------------------------
// Stage assignment + retiming + stage insertion.
// ---------------------------------------------------------------------
namespace {

// Assign each op a stage from its scheduled start time.
// Copies with the same start time land in the same stage as the original.
std::unordered_map<uint64_t, uint32_t>
assignInitialStages(const std::vector<scheduling::Operation>& ops,
                    const scheduling::Schedule& sched,
                    uint64_t T,
                    uint32_t& num_stages_out)
{
    std::unordered_map<uint64_t, uint32_t> stage_of;
    uint32_t max_stage = 0;

    // For each op in schedule order, assign stage = start_time / T.
    // Copies have the same scheduled start time as the original.
    std::unordered_map<uint64_t, uint64_t> start_time;
    for (const auto& op : ops) {
        auto it = sched.start_times.find(op.id);
        if (it != sched.start_times.end()) start_time[op.id] = it->second;
    }

    // Copies without explicit start times: inherit from the earliest op
    // that shares their predecessor pattern (the original).
    for (const auto& op : ops) {
        if (start_time.count(op.id)) continue;
        // Fallback: earliest pred's start + pred latency.
        uint64_t st = 0;
        for (uint64_t p : op.predecessors) {
            auto pit = start_time.find(p);
            if (pit == start_time.end()) continue;
            uint64_t plat = 0;
            for (const auto& q : ops)
                if (q.id == p) { plat = q.latency_ns; break; }
            st = std::max(st, pit->second + plat);
        }
        start_time[op.id] = st;
    }

    for (const auto& op : ops) {
        uint32_t s = static_cast<uint32_t>(start_time[op.id] / T);
        stage_of[op.id] = s;
        max_stage = std::max(max_stage, s);
    }
    num_stages_out = max_stage + 1;
    return stage_of;
}

uint64_t stageDelay(const std::vector<scheduling::Operation>& ops,
                    const std::unordered_map<uint64_t, uint32_t>& stage_of,
                    uint32_t k)
{
    uint64_t d = 0;
    for (const auto& op : ops) {
        auto it = stage_of.find(op.id);
        if (it == stage_of.end()) continue;
        if (it->second == k) d = std::max(d, op.latency_ns);
    }
    return d;
}

// One legal-move attempt: is op movable from its current stage to target?
bool isMoveLegal(uint64_t op_id,
                 uint32_t target,
                 const std::vector<scheduling::Operation>& ops,
                 const std::unordered_map<uint64_t, std::size_t>& by_id,
                 const std::unordered_map<uint64_t, std::vector<uint64_t>>& succ,
                 const std::unordered_map<uint64_t, uint32_t>& stage_of,
                 uint64_t T)
{
    const auto& op = ops[by_id.at(op_id)];
    const uint32_t occ = TimingClosurePass::occupancy(op.latency_ns, T);

    // Predecessors must still finish before `target`.
    for (uint64_t p : op.predecessors) {
        if (!by_id.count(p)) continue;
        auto pit = stage_of.find(p);
        if (pit == stage_of.end()) continue;
        const auto& p_op = ops[by_id.at(p)];
        const uint32_t p_occ = TimingClosurePass::occupancy(p_op.latency_ns, T);
        if (static_cast<uint32_t>(pit->second) + p_occ > target) return false;
    }
    // Successors must still start after `target + occ`.
    auto sit = succ.find(op_id);
    if (sit != succ.end()) {
        for (uint64_t s : sit->second) {
            auto stit = stage_of.find(s);
            if (stit == stage_of.end()) continue;
            if (target + occ > stit->second) return false;
        }
    }
    return true;
}

// Retiming: try to move movable ops out of over-budget stages into
// under-budget ones, respecting dependency constraints.
uint32_t retime(std::vector<scheduling::Operation>& ops,
                std::unordered_map<uint64_t, uint32_t>& stage_of,
                uint32_t& num_stages,
                uint64_t T,
                uint32_t max_iterations,
                uint32_t& iterations_run_out)
{
    uint32_t moves = 0;
    uint32_t iter = 0;
    auto by_id = [&]() {
        std::unordered_map<uint64_t, std::size_t> m;
        for (std::size_t i = 0; i < ops.size(); ++i) m[ops[i].id] = i;
        return m;
    }();

    for (; iter < max_iterations; ++iter) {
        // Compute delays per stage.
        std::vector<uint64_t> delays(num_stages, 0);
        std::vector<std::vector<uint64_t>> in_stage(num_stages);
        for (const auto& op : ops) {
            auto it = stage_of.find(op.id);
            if (it == stage_of.end()) continue;
            const uint32_t s = it->second;
            if (s >= delays.size()) { delays.resize(s + 1, 0); in_stage.resize(s + 1); num_stages = s + 1; }
            delays[s] = std::max(delays[s], op.latency_ns);
            in_stage[s].push_back(op.id);
        }

        // Find worst violating stage.
        int worst_k = -1;
        uint64_t worst_d = 0;
        for (uint32_t k = 0; k < num_stages; ++k) {
            if (delays[k] > T && delays[k] > worst_d) {
                worst_d = delays[k];
                worst_k = static_cast<int>(k);
            }
        }
        if (worst_k < 0) break;    // no violations left

        // Sort ops in that stage by latency descending (move the worst first).
        auto& ids = in_stage[worst_k];
        std::sort(ids.begin(), ids.end(), [&](uint64_t a, uint64_t b) {
            return ops[by_id[a]].latency_ns > ops[by_id[b]].latency_ns;
        });

        auto succ = buildSuccessors(ops, by_id);
        bool moved = false;

        for (uint64_t op_id : ids) {
            // An op whose own latency exceeds T can never fit any stage;
            // moving it just creates an empty stage that then gets split
            // by insertStages() as well, inflating the stage count.  Leave
            // it where it is — insertStages() will split correctly.
            if (ops[by_id[op_id]].latency_ns > T) continue;
            for (uint32_t target = worst_k + 1; target <= num_stages; ++target) {
                if (!isMoveLegal(op_id, target, ops, by_id, succ, stage_of, T))
                    continue;

                // Destination delay after receiving the op.
                const uint64_t op_lat = ops[by_id[op_id]].latency_ns;
                if (target < num_stages) {
                    const uint64_t new_dst = std::max(delays[target], op_lat);
                    // Disallow creating a new violation in a currently-good stage.
                    if (new_dst > T && delays[target] <= T) continue;
                }

                // Move.
                stage_of[op_id] = target;
                if (target >= num_stages) {
                    num_stages = target + 1;
                }
                ++moves;
                moved = true;
                break;
            }
            if (moved) break;
        }
        if (!moved) break;    // no op can be moved
    }
    iterations_run_out = iter;
    return moves;
}

// Stage insertion: split any stage whose delay exceeds T.
uint32_t insertStages(std::vector<ClosureStage>& out_stages,
                      const std::vector<scheduling::Operation>& ops,
                      const std::unordered_map<uint64_t, uint32_t>& stage_of,
                      uint32_t num_stages,
                      uint64_t T)
{
    uint32_t inserted = 0;
    uint32_t cur = 0;

    for (uint32_t k = 0; k < num_stages; ++k) {
        const uint64_t D = stageDelay(ops, stage_of, k);
        std::vector<uint64_t> ids;
        for (const auto& op : ops) {
            auto it = stage_of.find(op.id);
            if (it != stage_of.end() && it->second == k) ids.push_back(op.id);
        }

        if (D <= T) {
            ClosureStage st;
            st.stage_index = cur++;
            st.op_ids      = ids;
            st.delay_ns    = D;
            st.slack_ns    = static_cast<int64_t>(T) - static_cast<int64_t>(D);
            out_stages.push_back(std::move(st));
        } else {
            const uint32_t num_sub = static_cast<uint32_t>((D + T - 1) / T);
            const uint64_t sub_d   = (D + num_sub - 1) / num_sub;
            for (uint32_t s = 0; s < num_sub; ++s) {
                ClosureStage st;
                st.stage_index = cur++;
                st.op_ids      = ids;
                st.delay_ns    = sub_d;
                st.slack_ns    = static_cast<int64_t>(T) - static_cast<int64_t>(sub_d);
                out_stages.push_back(std::move(st));
            }
            inserted += (num_sub - 1);
        }
    }
    return inserted;
}

ClosureMetrics computeMetrics(const std::vector<ClosureStage>& stages,
                              uint64_t T)
{
    ClosureMetrics m;
    m.clock_period_ns = T;
    m.stages          = stages;
    m.total_stages    = static_cast<uint32_t>(stages.size());

    if (stages.empty()) {
        m.wns_ns    = 0;
        m.tns_ns    = 0;
        m.timing_met = true;
        return m;
    }

    int64_t wns = INT64_MAX;
    int64_t tns = 0;
    for (const auto& s : stages) {
        m.total_delay_ns += s.delay_ns;
        if (s.slack_ns < wns) wns = s.slack_ns;
        if (s.slack_ns < 0) {
            tns += s.slack_ns;
            ++m.violating_stages;
        }
    }
    m.wns_ns     = wns;
    m.tns_ns     = tns;
    m.timing_met = (m.violating_stages == 0);
    return m;
}

} // namespace

// ---------------------------------------------------------------------
// Top-level run.
// ---------------------------------------------------------------------
ClosureResult TimingClosurePass::run(
    const std::vector<scheduling::Operation>& ops_in,
    const scheduling::Schedule& sched) const
{
    ClosureResult r;

    // ---- Baseline (on the un-augmented ops) -----------------------
    {
        uint32_t baseline_stages = 0;
        auto stage_of_base = assignInitialStages(ops_in, sched,
                                                 cfg_.clock_period_ns,
                                                 baseline_stages);
        std::vector<ClosureStage> base_stages;
        base_stages.reserve(baseline_stages);
        for (uint32_t k = 0; k < baseline_stages; ++k) {
            ClosureStage st;
            st.stage_index = k;
            for (const auto& op : ops_in) {
                auto it = stage_of_base.find(op.id);
                if (it != stage_of_base.end() && it->second == k)
                    st.op_ids.push_back(op.id);
            }
            uint64_t d = 0;
            for (uint64_t id : st.op_ids) {
                for (const auto& op : ops_in) {
                    if (op.id == id) { d = std::max(d, op.latency_ns); break; }
                }
            }
            st.delay_ns = d;
            st.slack_ns = static_cast<int64_t>(cfg_.clock_period_ns)
                        - static_cast<int64_t>(d);
            base_stages.push_back(std::move(st));
        }
        r.before = computeMetrics(base_stages, cfg_.clock_period_ns);
    }

    if (ops_in.empty()) {
        r.ops = ops_in;
        r.after = r.before;
        r.diagnostic = "No operations; nothing to close.";
        return r;
    }

    // ---- Augment ops with replication copies ----------------------
    std::vector<scheduling::Operation> ops = ops_in;
    r.replications_added = replicateHighFanout(ops, cfg_.max_fanout);

    // ---- Initial stage assignment --------------------------------
    uint32_t num_stages = 0;
    auto stage_of = assignInitialStages(ops, sched,
                                        cfg_.clock_period_ns,
                                        num_stages);

    // ---- Retiming ------------------------------------------------
    uint32_t iters = 0;
    r.retiming_moves = retime(ops, stage_of, num_stages,
                              cfg_.clock_period_ns,
                              cfg_.max_iterations, iters);
    r.iterations_run = iters;

    // ---- Stage insertion for anything still over T ---------------
    std::vector<ClosureStage> final_stages;
    r.stages_inserted = insertStages(final_stages, ops, stage_of,
                                     num_stages, cfg_.clock_period_ns);

    // ---- Final metrics -------------------------------------------
    r.after = computeMetrics(final_stages, cfg_.clock_period_ns);

    // ---- Publish ops and diagnostic ------------------------------
    r.ops = std::move(ops);
    {
        std::ostringstream os;
        os << "Timing closure: stages " << r.before.total_stages
           << " -> " << r.after.total_stages
           << ", WNS " << r.before.wns_ns << " -> " << r.after.wns_ns << " ns"
           << ", TNS " << r.before.tns_ns << " -> " << r.after.tns_ns << " ns"
           << ", replications=" << r.replications_added
           << ", retiming_moves=" << r.retiming_moves
           << ", stages_inserted=" << r.stages_inserted
           << ", iterations=" << r.iterations_run << ".";
        r.diagnostic = os.str();
    }
    return r;
}

// ---------------------------------------------------------------------
// JSON export.
// ---------------------------------------------------------------------
nlohmann::json TimingClosurePass::toJson(const ClosureResult& r) const {
    auto stages_json = [](const std::vector<ClosureStage>& ss) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& s : ss) {
            arr.push_back({
                {"stage_index", s.stage_index},
                {"op_ids",      s.op_ids},
                {"delay_ns",    s.delay_ns},
                {"slack_ns",    s.slack_ns}
            });
        }
        return arr;
    };

    nlohmann::json j;
    j["clock_period_ns"]    = r.before.clock_period_ns;
    j["replications_added"] = r.replications_added;
    j["retiming_moves"]     = r.retiming_moves;
    j["stages_inserted"]    = r.stages_inserted;
    j["iterations_run"]     = r.iterations_run;
    j["diagnostic"]         = r.diagnostic;

    j["before"] = {
        {"wns_ns",            r.before.wns_ns},
        {"tns_ns",            r.before.tns_ns},
        {"total_stages",      r.before.total_stages},
        {"violating_stages",  r.before.violating_stages},
        {"total_delay_ns",    r.before.total_delay_ns},
        {"timing_met",        r.before.timing_met},
        {"stages",            stages_json(r.before.stages)}
    };
    j["after"] = {
        {"wns_ns",            r.after.wns_ns},
        {"tns_ns",            r.after.tns_ns},
        {"total_stages",      r.after.total_stages},
        {"violating_stages",  r.after.violating_stages},
        {"total_delay_ns",    r.after.total_delay_ns},
        {"timing_met",        r.after.timing_met},
        {"stages",            stages_json(r.after.stages)}
    };

    return j;
}

} // namespace chronosynth::timing
