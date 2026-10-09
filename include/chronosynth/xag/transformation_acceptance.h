#ifndef CHRONOSYNTH_XAG_TRANSFORMATION_ACCEPTANCE_H
#define CHRONOSYNTH_XAG_TRANSFORMATION_ACCEPTANCE_H

#include <mockturtle/networks/xag.hpp>
#include <cstdint>
#include <string>

namespace chronosynth::xag {

struct AcceptanceConfig {
    double   cost_tolerance      = 1e-9;
    // Networks with more than this many PIs cannot be exhaustively
    // simulated.  The gate falls back to cost-only for those.
    uint32_t max_equiv_inputs    = 12;   // 2^12 = 4096 patterns
    bool     require_equivalence = true;
};

struct AcceptanceResult {
    bool        accepted       = false;
    bool        cost_improved  = false;
    bool        equivalent     = false;
    bool        equiv_checked  = false;   // false if too many PIs
    double      current_cost   = 0.0;
    double      candidate_cost = 0.0;
    std::string reason;
};

// Truth-table equivalence.  Returns false on differing PI/PO counts.
// If either side has more than `max_inputs` PIs, returns true (assume
// equivalent) and clears `*checked` so the caller knows the check did
// not run.
bool xag_equivalent(const mockturtle::xag_network& a,
                    const mockturtle::xag_network& b,
                    uint32_t max_inputs,
                    bool* checked = nullptr);

// Both gates, in order: strict cost improvement, then equivalence.
// The equivalence gate is skipped (treated as satisfied) if the check
// is infeasible for the input size.
AcceptanceResult evaluate_transformation(
    const mockturtle::xag_network& current,
    const mockturtle::xag_network& candidate,
    const AcceptanceConfig& cfg = {});

// Convenience wrapper used by the e2e test and by any transform driver
// that wants a single boolean.
bool should_accept_transformation(
    const mockturtle::xag_network& current,
    const mockturtle::xag_network& candidate,
    double tolerance = 1e-9);

// Quality-only check.  Keep this for callers that already know the
// candidate is functionally equivalent by construction (e.g. a
// semantics-preserving peephole rewrite with a proof attached).
bool should_accept_transformation_cost_only(
    const mockturtle::xag_network& current,
    const mockturtle::xag_network& candidate,
    double tolerance = 1e-9);

} // namespace chronosynth::xag

#endif
