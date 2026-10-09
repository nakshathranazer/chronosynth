#include "chronosynth/timing/pulse_constraints.h"

#include <algorithm>
#include <climits>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

namespace chronosynth::timing {

namespace {

uint64_t op_latency_ps(const scheduling::Operation& op) {
    return ns_to_ps(op.latency_ns);
}

// Deterministic op lookup.
struct OpIndex {
    std::unordered_map<uint64_t, const scheduling::Operation*> by_id;
};

OpIndex buildIndex(const std::vector<scheduling::Operation>& ops) {
    OpIndex ix;
    ix.by_id.reserve(ops.size());
    for (const auto& op : ops) ix.by_id[op.id] = &op;
    return ix;
}

} // namespace

PulseConstraintChecker::PulseConstraintChecker(PulseConstraintConfig cfg)
    : cfg_(std::move(cfg))
{
    if (cfg_.channel_alignment_ps == 0)
        throw std::invalid_argument(
            "PulseConstraintChecker: channel_alignment_ps must be > 0");
    if (cfg_.pulse_opcode.empty())
        throw std::invalid_argument(
            "PulseConstraintChecker: pulse_opcode must not be empty");
}

// ---------------------------------------------------------------------
// Validation.
// ---------------------------------------------------------------------
PulseConstraintReport PulseConstraintChecker::validate(
    const std::vector<scheduling::Operation>& ops,
    const scheduling::Schedule& sched,
    const std::vector<AlignmentGroup>& groups) const
{
    PulseConstraintReport rep;
    const auto ix = buildIndex(ops);

    // -----------------------------------------------------------------
    // 1. Alignment groups.
    // -----------------------------------------------------------------
    for (const auto& g : groups) {
        std::vector<uint64_t> starts;
        std::vector<uint64_t> members;

        for (uint64_t op_id : g.op_ids) {
            auto sit = sched.start_times.find(op_id);
            if (sit == sched.start_times.end()) continue;   // unscheduled
            if (!ix.by_id.count(op_id)) continue;           // unknown op
            starts.push_back(ns_to_ps(sit->second));
            members.push_back(op_id);
        }
        if (starts.size() < 2) continue;

        const uint64_t lo = *std::min_element(starts.begin(), starts.end());
        const uint64_t hi = *std::max_element(starts.begin(), starts.end());
        const uint64_t spread = hi - lo;

        if (spread > cfg_.channel_alignment_ps) {
            AlignmentViolation v;
            v.group_id        = g.id;
            v.min_start_ps    = lo;
            v.max_start_ps    = hi;
            v.spread_ps       = spread;
            v.tolerance_ps    = cfg_.channel_alignment_ps;
            v.member_op_ids   = members;

            std::ostringstream os;
            os << "Alignment group " << g.id
               << ": spread " << spread << " ps > tolerance "
               << cfg_.channel_alignment_ps << " ps ("
               << members.size() << " members)";
            v.diagnostic = os.str();

            rep.alignment_violations.push_back(std::move(v));
            rep.alignment_ok = false;
        }
    }

    // -----------------------------------------------------------------
    // 2. Strict sequential pulse generation.
    // -----------------------------------------------------------------
    if (cfg_.strictly_sequential) {
        struct Span { uint64_t op_id; uint64_t start; uint64_t end; };
        std::vector<Span> spans;

        for (const auto& op : ops) {
            if (op.opcode != cfg_.pulse_opcode) continue;
            auto sit = sched.start_times.find(op.id);
            if (sit == sched.start_times.end()) continue;
            const uint64_t s = ns_to_ps(sit->second);
            spans.push_back({op.id, s, s + op_latency_ps(op)});
        }

        std::sort(spans.begin(), spans.end(),
                  [](const Span& a, const Span& b) {
                      if (a.start != b.start) return a.start < b.start;
                      return a.op_id < b.op_id;
                  });

        for (std::size_t i = 1; i < spans.size(); ++i) {
            const Span& a = spans[i - 1];
            const Span& b = spans[i];
            if (b.start < a.end) {
                SequencingViolation v;
                v.op_a        = a.op_id;
                v.op_b        = b.op_id;
                v.a_start_ps  = a.start;
                v.a_end_ps    = a.end;
                v.b_start_ps  = b.start;
                v.b_end_ps    = b.end;
                v.overlap_ps  = a.end - b.start;

                std::ostringstream os;
                os << "Strictly-sequential violation: pulse "
                   << a.op_id << " [" << a.start << "," << a.end
                   << ") overlaps pulse " << b.op_id
                   << " [" << b.start << "," << b.end
                   << ") by " << v.overlap_ps << " ps";
                v.diagnostic = os.str();

                rep.sequencing_violations.push_back(std::move(v));
                rep.sequencing_ok = false;
            }
        }
    }

    rep.overall_ok = rep.alignment_ok && rep.sequencing_ok;
    if (rep.overall_ok) {
        rep.diagnostic = "All pulse timing constraints satisfied.";
    } else {
        std::ostringstream os;
        os << "Constraints violated: "
           << rep.alignment_violations.size()  << " alignment, "
           << rep.sequencing_violations.size() << " sequencing.";
        rep.diagnostic = os.str();
    }
    return rep;
}

// ---------------------------------------------------------------------
// Enforcement.
// ---------------------------------------------------------------------
EnforceResult PulseConstraintChecker::enforce(
    const std::vector<scheduling::Operation>& ops,
    const scheduling::Schedule& sched,
    const std::vector<AlignmentGroup>& groups) const
{
    EnforceResult r;
    const auto ix = buildIndex(ops);

    r.before = validate(ops, sched, groups);

    // 1. Copy start times into ps.
    for (const auto& op : ops) {
        auto sit = sched.start_times.find(op.id);
        if (sit != sched.start_times.end())
            r.start_times_ps[op.id] = ns_to_ps(sit->second);
    }

    // Helper: find the ps start of op, defaulting to 0 if missing.
    auto get_start = [&](uint64_t id) -> uint64_t {
        auto it = r.start_times_ps.find(id);
        return (it == r.start_times_ps.end()) ? 0ULL : it->second;
    };

    // 2. Align each group to a start that is simultaneously
    //    (a) no later than the earliest member's scheduled start, and
    //    (b) no earlier than any member's dependency-required start.
    //
    //    Aligning purely to the earliest member is wrong when a member
    //    has a predecessor: the subsequent dependency pass would push it
    //    back past the aligned point, leaving the group misaligned and
    //    the "after" report showing an alignment violation.  Taking the
    //    max of the earliest start and each member's required start
    //    produces a value that satisfies both constraints at once.
    for (const auto& g : groups) {
        std::vector<uint64_t> present;
        uint64_t earliest_scheduled = UINT64_MAX;   // min over members
        uint64_t required            = 0;           // max dependency bound

        for (uint64_t op_id : g.op_ids) {
            auto sit = r.start_times_ps.find(op_id);
            if (sit == r.start_times_ps.end()) continue;
            present.push_back(op_id);
            earliest_scheduled = std::min(earliest_scheduled, sit->second);

            auto oit = ix.by_id.find(op_id);
            if (oit == ix.by_id.end()) continue;
            for (uint64_t p : oit->second->predecessors) {
                auto pit = ix.by_id.find(p);
                if (pit == ix.by_id.end()) continue;
                auto psit = r.start_times_ps.find(p);
                if (psit == r.start_times_ps.end()) continue;
                const uint64_t p_end = psit->second + op_latency_ps(*pit->second);
                if (p_end > required) required = p_end;
            }
        }
        if (present.size() < 2) continue;

        const uint64_t aligned = std::max(earliest_scheduled, required);

        bool group_moved = false;
        for (uint64_t op_id : present) {
            const uint64_t cur = r.start_times_ps[op_id];
            if (cur == aligned) continue;
            const uint64_t delta = (cur > aligned) ? (cur - aligned)
                                                   : (aligned - cur);
            r.max_alignment_delta_ps = std::max(r.max_alignment_delta_ps, delta);
            r.start_times_ps[op_id] = aligned;
            group_moved = true;
        }
        if (group_moved) ++r.alignments_snapped;
    }

    // 3. Serialise pulses in schedule order.
    if (cfg_.strictly_sequential) {
        struct Span { uint64_t op_id; uint64_t start; uint64_t dur; };
        std::vector<Span> spans;
        for (const auto& op : ops) {
            if (op.opcode != cfg_.pulse_opcode) continue;
            if (!r.start_times_ps.count(op.id)) continue;
            spans.push_back({op.id, r.start_times_ps[op.id],
                             op_latency_ps(op)});
        }
        std::sort(spans.begin(), spans.end(),
                  [](const Span& a, const Span& b) {
                      if (a.start != b.start) return a.start < b.start;
                      return a.op_id < b.op_id;
                  });

        uint64_t cursor = 0;
        for (const auto& s : spans) {
            const uint64_t new_start = std::max(s.start, cursor);
            if (new_start != s.start) {
                const uint64_t shift = new_start - s.start;
                r.max_sequence_shift_ps =
                    std::max(r.max_sequence_shift_ps, shift);
                r.start_times_ps[s.op_id] = new_start;
                ++r.sequence_shifts_applied;
            }
            cursor = new_start + s.dur;
        }
    }

    // 4. Fix dependency edges: for each op, start >= all predecessor ends.
    //    Bounded iteration so mutual constraints can't loop forever.
    for (int pass = 0; pass < 8; ++pass) {
        bool changed = false;
        for (const auto& op : ops) {
            if (!r.start_times_ps.count(op.id)) continue;
            uint64_t min_start = r.start_times_ps[op.id];
            for (uint64_t p : op.predecessors) {
                auto pit = ix.by_id.find(p);
                if (pit == ix.by_id.end()) continue;
                auto sit = r.start_times_ps.find(p);
                if (sit == r.start_times_ps.end()) continue;
                const uint64_t p_end = sit->second + op_latency_ps(*pit->second);
                if (min_start < p_end) {
                    min_start = p_end;
                    ++r.dependency_pushes;
                    changed = true;
                }
            }
            r.start_times_ps[op.id] = min_start;
        }
        if (!changed) break;
    }

    // 5. Rewrite into the ns-based Schedule.
    r.adjusted             = sched;
    r.adjusted.feasible    = true;
    r.adjusted.start_times.clear();
    uint64_t makespan_ps = 0;
    for (const auto& op : ops) {
        auto sit = r.start_times_ps.find(op.id);
        if (sit == r.start_times_ps.end()) continue;
        r.adjusted.start_times[op.id] = ps_to_ns_ceil(sit->second);
        const uint64_t end_ps = sit->second + op_latency_ps(op);
        makespan_ps = std::max(makespan_ps, end_ps);
    }
    r.adjusted.makespan_ns = ps_to_ns_ceil(makespan_ps);

    // 6. Re-validate against the adjusted schedule.
    r.after = validate(ops, r.adjusted, groups);

    return r;
}

// ---------------------------------------------------------------------
// JSON.
// ---------------------------------------------------------------------
nlohmann::json PulseConstraintChecker::toJson(
    const PulseConstraintReport& r) const
{
    nlohmann::json j;
    j["alignment_ok"]  = r.alignment_ok;
    j["sequencing_ok"] = r.sequencing_ok;
    j["overall_ok"]    = r.overall_ok;
    j["diagnostic"]    = r.diagnostic;

    j["alignment_violations"] = nlohmann::json::array();
    for (const auto& v : r.alignment_violations) {
        j["alignment_violations"].push_back({
            {"group_id",       v.group_id},
            {"min_start_ps",   v.min_start_ps},
            {"max_start_ps",   v.max_start_ps},
            {"spread_ps",      v.spread_ps},
            {"tolerance_ps",   v.tolerance_ps},
            {"member_op_ids",  v.member_op_ids},
            {"diagnostic",     v.diagnostic}
        });
    }
    j["sequencing_violations"] = nlohmann::json::array();
    for (const auto& v : r.sequencing_violations) {
        j["sequencing_violations"].push_back({
            {"op_a",       v.op_a},
            {"op_b",       v.op_b},
            {"a_start_ps", v.a_start_ps},
            {"a_end_ps",   v.a_end_ps},
            {"b_start_ps", v.b_start_ps},
            {"b_end_ps",   v.b_end_ps},
            {"overlap_ps", v.overlap_ps},
            {"diagnostic", v.diagnostic}
        });
    }
    return j;
}

nlohmann::json PulseConstraintChecker::toJson(const EnforceResult& r) const {
    nlohmann::json j;
    j["alignments_snapped"]      = r.alignments_snapped;
    j["sequence_shifts_applied"] = r.sequence_shifts_applied;
    j["dependency_pushes"]       = r.dependency_pushes;
    j["max_alignment_delta_ps"]  = r.max_alignment_delta_ps;
    j["max_sequence_shift_ps"]   = r.max_sequence_shift_ps;
    j["before"] = toJson(r.before);
    j["after"]  = toJson(r.after);
    return j;
}

// ---------------------------------------------------------------------
// SV emission.
// ---------------------------------------------------------------------
std::string emitPulseTimingMonitorSV(const PulseConstraintConfig& cfg,
                                     const std::string& module_prefix)
{
    if (module_prefix.empty())
        throw std::invalid_argument(
            "emitPulseTimingMonitorSV: module_prefix must not be empty");
    if (cfg.channel_alignment_ps == 0)
        throw std::invalid_argument(
            "emitPulseTimingMonitorSV: channel_alignment_ps must be > 0");

    const std::string p = module_prefix;
    std::ostringstream os;

    os << "// ---------------------------------------------------------------------\n";
    os << "// " << p << "_pulse_timing_monitor\n";
    os << "//   Four pulse channels, four start / end ps timestamps.\n";
    os << "//   * alignment_violation  : max(start) - min(start) > TOL_PS\n";
    os << "//   * sequencing_violation : end_i > start_(i+1) for i in {0,1,2}\n";
    os << "// ---------------------------------------------------------------------\n";
    os << "module " << p << "_pulse_timing_monitor #(\n";
    os << "  parameter logic [31:0] TOL_PS = 32'd"
       << cfg.channel_alignment_ps << "\n";
    os << ") (\n";
    os << "  input  logic        clk,\n";
    os << "  input  logic        rst_n,\n";
    os << "  input  logic [31:0] start_ps_0,\n";
    os << "  input  logic [31:0] start_ps_1,\n";
    os << "  input  logic [31:0] start_ps_2,\n";
    os << "  input  logic [31:0] start_ps_3,\n";
    os << "  input  logic [31:0] end_ps_0,\n";
    os << "  input  logic [31:0] end_ps_1,\n";
    os << "  input  logic [31:0] end_ps_2,\n";
    os << "  input  logic [31:0] end_ps_3,\n";
    os << "  output logic        alignment_violation,\n";
    os << "  output logic        sequencing_violation,\n";
    os << "  output logic [31:0] max_alignment_spread_ps,\n";
    os << "  output logic [31:0] max_sequence_overlap_ps\n";
    os << ");\n\n";

    os << "  // --- Alignment: max(start) - min(start) <= TOL_PS ---\n";
    os << "  logic [31:0] max_start, min_start;\n";
    os << "  always_comb begin\n";
    os << "    max_start = start_ps_0;\n";
    os << "    if (start_ps_1 > max_start) max_start = start_ps_1;\n";
    os << "    if (start_ps_2 > max_start) max_start = start_ps_2;\n";
    os << "    if (start_ps_3 > max_start) max_start = start_ps_3;\n";
    os << "    min_start = start_ps_0;\n";
    os << "    if (start_ps_1 < min_start) min_start = start_ps_1;\n";
    os << "    if (start_ps_2 < min_start) min_start = start_ps_2;\n";
    os << "    if (start_ps_3 < min_start) min_start = start_ps_3;\n";
    os << "  end\n";
    os << "  assign max_alignment_spread_ps = max_start - min_start;\n";
    os << "  assign alignment_violation     = (max_alignment_spread_ps > TOL_PS);\n\n";

    os << "  // --- Sequencing: consecutive pairs must not overlap ---\n";
    os << "  logic [31:0] ov_01, ov_12, ov_23;\n";
    os << "  assign ov_01 = (end_ps_0 > start_ps_1) ? (end_ps_0 - start_ps_1) : 32'd0;\n";
    os << "  assign ov_12 = (end_ps_1 > start_ps_2) ? (end_ps_1 - start_ps_2) : 32'd0;\n";
    os << "  assign ov_23 = (end_ps_2 > start_ps_3) ? (end_ps_2 - start_ps_3) : 32'd0;\n";
    os << "  always_comb begin\n";
    os << "    max_sequence_overlap_ps = ov_01;\n";
    os << "    if (ov_12 > max_sequence_overlap_ps) max_sequence_overlap_ps = ov_12;\n";
    os << "    if (ov_23 > max_sequence_overlap_ps) max_sequence_overlap_ps = ov_23;\n";
    os << "  end\n";
    os << "  assign sequencing_violation = (max_sequence_overlap_ps != 32'd0);\n\n";

    os << "  // clk / rst_n are unused combinationally; keep the interface\n";
    os << "  // consistent with the rest of the emitted monitors.\n";
    os << "  logic _unused_ok;\n";
    os << "  assign _unused_ok = clk ^ rst_n;\n";
    os << "endmodule\n\n";
    return os.str();
}

} // namespace chronosynth::timing
