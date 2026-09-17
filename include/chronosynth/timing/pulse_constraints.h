#ifndef CHRONOSYNTH_TIMING_PULSE_CONSTRAINTS_H
#define CHRONOSYNTH_TIMING_PULSE_CONSTRAINTS_H

#include "chronosynth/scheduling/scheduler.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::timing {

// ---------------------------------------------------------------------
// Task 38 – Jitter and alignment constraints.
//
//   * channel_alignment_ps = 200
//       Every op inside an AlignmentGroup must start within this
//       tolerance of every other member of the same group.
//
//   * pulse_sequencing = "strictly_sequential"
//       Pulse ops (opcode "PULSE") must not overlap in time.
//
// Both constraints are checked in picoseconds.  The schedule is ns-based
// for compatibility with the rest of the codebase; internal math is ps.
// ---------------------------------------------------------------------

inline uint64_t ns_to_ps(uint64_t ns)   { return ns * 1000ULL; }
inline uint64_t ps_to_ns_ceil(uint64_t ps) { return (ps + 999ULL) / 1000ULL; }

// A set of ops that must be aligned in time.
struct AlignmentGroup {
    uint64_t              id = 0;
    std::vector<uint64_t> op_ids;
};

// ---------------------------------------------------------------------
// Config.
// ---------------------------------------------------------------------
struct PulseConstraintConfig {
    uint64_t    channel_alignment_ps = 200;
    bool        strictly_sequential  = true;
    std::string pulse_opcode         = "PULSE";
};

// ---------------------------------------------------------------------
// Violations.
// ---------------------------------------------------------------------
struct AlignmentViolation {
    uint64_t group_id       = 0;
    uint64_t min_start_ps   = 0;
    uint64_t max_start_ps   = 0;
    uint64_t spread_ps      = 0;
    uint64_t tolerance_ps   = 0;
    std::vector<uint64_t> member_op_ids;
    std::string diagnostic;
};

struct SequencingViolation {
    uint64_t op_a           = 0;
    uint64_t op_b           = 0;
    uint64_t a_start_ps     = 0;
    uint64_t a_end_ps       = 0;
    uint64_t b_start_ps     = 0;
    uint64_t b_end_ps       = 0;
    uint64_t overlap_ps     = 0;
    std::string diagnostic;
};

struct PulseConstraintReport {
    bool alignment_ok  = true;
    bool sequencing_ok = true;
    bool overall_ok    = true;

    std::vector<AlignmentViolation>  alignment_violations;
    std::vector<SequencingViolation> sequencing_violations;
    std::string diagnostic;
};

// ---------------------------------------------------------------------
// Enforce result.
// ---------------------------------------------------------------------
struct EnforceResult {
    // ps-precise start times after enforcement.  A caller that needs
    // ns precision can ceil-divide per key.
    std::unordered_map<uint64_t, uint64_t> start_times_ps;

    // Same as above but rewritten back into an ns-based Schedule.
    scheduling::Schedule adjusted;

    // Counters so tests can see what happened.
    uint32_t alignments_snapped      = 0;
    uint32_t sequence_shifts_applied = 0;
    uint32_t dependency_pushes       = 0;
    uint64_t max_alignment_delta_ps  = 0;
    uint64_t max_sequence_shift_ps   = 0;

    PulseConstraintReport before;
    PulseConstraintReport after;
};

// ---------------------------------------------------------------------
// Checker / enforcer.
// ---------------------------------------------------------------------
class PulseConstraintChecker {
public:
    explicit PulseConstraintChecker(PulseConstraintConfig cfg = {});

    // Pure validation.  Does not modify the schedule.
    PulseConstraintReport validate(
        const std::vector<scheduling::Operation>& ops,
        const scheduling::Schedule& sched,
        const std::vector<AlignmentGroup>& groups) const;

    // Adjust start times so that:
    //   1. every alignment group is snapped to its earliest member,
    //   2. pulses are serialised in schedule order,
    //   3. dependency edges are respected (successor >= predecessor end),
    // then re-validate.
    EnforceResult enforce(
        const std::vector<scheduling::Operation>& ops,
        const scheduling::Schedule& sched,
        const std::vector<AlignmentGroup>& groups) const;

    nlohmann::json toJson(const PulseConstraintReport& r) const;
    nlohmann::json toJson(const EnforceResult& r) const;

    const PulseConstraintConfig& config() const { return cfg_; }

private:
    PulseConstraintConfig cfg_;
};

// ---------------------------------------------------------------------
// SystemVerilog emission.
//
// Single module with 4 hardcoded pulse ports.  Yosys-friendly: no
// unpacked arrays, no $clog2 in ranges, concrete bit widths.
// ---------------------------------------------------------------------
std::string emitPulseTimingMonitorSV(const PulseConstraintConfig& cfg = {},
                                     const std::string& module_prefix = "chronosynth");

} // namespace chronosynth::timing

#endif
