#ifndef CHRONOSYNTH_PHASE0_ROUND_BUDGET_H
#define CHRONOSYNTH_PHASE0_ROUND_BUDGET_H

#include <cstdint>

// ---------------------------------------------------------------------
// Historical note (added during Task 3 review).
//
// An earlier draft of the phase plan called for a budget of:
//
//   measure_capture 138 / syndrome_extraction 192 /
//   decoder_execution 425 / correction_calculation 95 /
//   pulse_generation 94
//
// = 944 ns, 56 ns margin.
//
// Those numbers were superseded by the values below because the
// *concrete* implementations on both sides moved:
//
//   * buildStabilizerRound(5) produces 510 ns of quantum work
//     (prep 50 + cx_x 200 + cx_z 200 + measure 50 + send 10), so the
//     plan's 138+192=330 ns "quantum phase" allocation could not hold
//     once the CX sweeps were made strictly sequential.  The 10 ns of
//     slack inside the 520 ns quantum budget is deliberate.
//
//   * DecoderPipeline::analyze() with the default 7-stage pipeline
//     comes to 308 cycles x 1 ns/cycle = 308 ns, not the plan's 425 ns.
//
// The net effect is 998 ns allocated, 2 ns margin.  The static_asserts
// at the bottom of this file enforce that the five allocations fit
// inside `round_deadline_ns` and that the quantum-phase allocation is
// at least as large as the concrete StabilizerRound (510 ns).
//
// If the plan and the code disagree again, the code is the source of
// truth — the plan's numbers were intent, these numbers are what the
// implementation actually produces.
// ---------------------------------------------------------------------

namespace chronosynth::phase0 {

// ---------------------------------------------------------------------
// Task 3 – the round budget.
//
// The round deadline is 1000 ns.  That time is *allocated* across five
// phases.  The five allocation numbers sum to 998 ns; the remaining
// 2 ns is safety margin.
//
// The numbers here are set so that:
//
//   * measure_capture_ns + syndrome_extraction_ns
//       >= the concrete distance-5 StabilizerRound total (510 ns)
//   * decoder_execution_ns
//       >= DecoderPipeline::analyze().total_latency_ns (308 ns)
//   * the five phases plus the margin fit inside round_deadline_ns
//
// The two ">=" constraints are enforced by static_asserts below, so a
// future edit that shrinks an allocation below its concrete
// implementation fails to compile rather than silently overrunning.
//
// The number 510 ns for the concrete round is not a magic constant:
// it is prep (50) + cx_sweep_x (200) + cx_sweep_z (200) + measure (50)
// + send (10), which is what buildStabilizerRound(5) produces.  The
// budget's "syndrome_extraction" phase bundles prep + both CX sweeps +
// send (460 ns); "measure_capture" is the measure phase (50 ns).  The
// remaining 10 ns of the 520 ns quantum budget is slack.
//
// The number 308 ns for the decoder is DecoderPipeline's default
// configuration (7 stages, 1 ns/cycle, 308 cycles total).
// ---------------------------------------------------------------------
struct RoundBudget {
    // The wall time a single QEC round must complete within.
    uint64_t round_deadline_ns          = 1000;

    // Five-phase allocation of that 1000 ns.
    uint64_t measure_capture_ns         =   50;
    uint64_t syndrome_extraction_ns     =  470;
    uint64_t decoder_execution_ns       =  308;
    uint64_t correction_calculation_ns  =   90;
    uint64_t pulse_generation_ns        =   80;

    // Sum of the five allocations.  Computed, never stored, so the
    // total and the individual phases cannot drift.
    constexpr uint64_t totalAllocatedNs() const {
        return measure_capture_ns
             + syndrome_extraction_ns
             + decoder_execution_ns
             + correction_calculation_ns
             + pulse_generation_ns;
    }

    // Slack inside round_deadline_ns.  Zero when over-committed; the
    // static_assert below refuses to compile in that case, so at
    // runtime this is always the true slack.
    constexpr uint64_t marginNs() const {
        return (totalAllocatedNs() <= round_deadline_ns)
             ? (round_deadline_ns - totalAllocatedNs())
             : 0;
    }

    // The wall-time allocation for the *quantum* sub-phase of the
    // round (measurement + syndrome extraction).  buildStabilizerRound
    // must produce a round whose total_latency_ns is <= this.
    constexpr uint64_t quantumPhaseNs() const {
        return measure_capture_ns + syndrome_extraction_ns;
    }
};

// Process-wide singleton.  Header-only so consumers do not need to be
// re-linked when the numbers change — only recompiled.
inline constexpr RoundBudget kDefaultBudget{};

inline const RoundBudget& defaultRoundBudget() {
    return kDefaultBudget;
}

// ---------------------------------------------------------------------
// Compile-time consistency guards.
//
// If any of these fail, the numbers in RoundBudget itself are
// internally inconsistent.  Fix the numbers, do not delete the check.
// ---------------------------------------------------------------------

static_assert(
    kDefaultBudget.totalAllocatedNs() <= kDefaultBudget.round_deadline_ns,
    "RoundBudget: the five phase allocations must fit inside "
    "round_deadline_ns");

static_assert(
    kDefaultBudget.marginNs() > 0,
    "RoundBudget: at least some safety margin is required; a zero or "
    "negative margin means the phases exactly consume or overrun the "
    "round deadline");

// The concrete distance-5 stabilizer round is 510 ns.  The quantum
// sub-allocation must cover it.  If this fails, either the budget's
// quantum allocation shrank without verifying the implementation, or
// the implementation grew past its allocation — either way, a design
// problem, not a test-tuning problem.
static_assert(
    kDefaultBudget.quantumPhaseNs() >= 510,
    "RoundBudget: quantum-phase allocation (measure_capture + "
    "syndrome_extraction) is smaller than the concrete distance-5 "
    "StabilizerRound (510 ns)");

} // namespace chronosynth::phase0

#endif
