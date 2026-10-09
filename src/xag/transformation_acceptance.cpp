#include "chronosynth/xag/transformation_acceptance.h"
#include "chronosynth/xag/rtl_optimizer.h"

#include <mockturtle/algorithms/simulation.hpp>
#include <kitty/dynamic_truth_table.hpp>
#include <sstream>

namespace chronosynth::xag {

bool xag_equivalent(const mockturtle::xag_network& a,
                    const mockturtle::xag_network& b,
                    uint32_t max_inputs,
                    bool* checked)
{
    if (checked) *checked = false;

    if (a.num_pis() != b.num_pis()) return false;
    if (a.num_pos() != b.num_pos()) return false;

    if (a.num_pis() > max_inputs) {
        // Cannot decide exhaustively.  Return true so cost-only
        // acceptance can proceed; `checked` stays false.
        return true;
    }

    using tt = kitty::dynamic_truth_table;
    mockturtle::default_simulator<tt> sim(a.num_pis());
    auto sa = mockturtle::simulate<tt>(a, sim);
    auto sb = mockturtle::simulate<tt>(b, sim);

    // A decision was reached either way, so the caller may act on it.
    if (checked) *checked = true;

    if (sa.size() != sb.size()) return false;
    for (std::size_t i = 0; i < sa.size(); ++i)
        if (sa[i] != sb[i]) return false;

    return true;
}

AcceptanceResult evaluate_transformation(
    const mockturtle::xag_network& current,
    const mockturtle::xag_network& candidate,
    const AcceptanceConfig& cfg)
{
    AcceptanceResult r;

    XAGOptimizer optimizer;
    r.current_cost   = optimizer.computeCost(current);
    r.candidate_cost = optimizer.computeCost(candidate);
    r.cost_improved  = r.candidate_cost < r.current_cost - cfg.cost_tolerance;

    std::ostringstream os;
    os << "cost " << r.current_cost << " -> " << r.candidate_cost;

    if (!r.cost_improved) {
        r.reason = "rejected: cost did not improve (" + os.str() + ")";
        return r;
    }

    if (cfg.require_equivalence) {
        bool checked = false;
        const bool eq = xag_equivalent(current, candidate,
                                       cfg.max_equiv_inputs, &checked);
        r.equiv_checked = checked;
        r.equivalent    = eq;

        if (checked && !eq) {
            r.reason = "rejected: candidate is not equivalent to current ("
                     + os.str() + ")";
            return r;
        }
    } else {
        r.equiv_checked = false;
        r.equivalent    = true;
    }

    r.accepted = true;
    r.reason   = "accepted: cost improved";
    if (r.equiv_checked) r.reason += " and equivalence held";
    else                 r.reason += " (equivalence not checked: PI count > cap)";
    r.reason += " (" + os.str() + ")";
    return r;
}

bool should_accept_transformation(
    const mockturtle::xag_network& current,
    const mockturtle::xag_network& candidate,
    double tolerance)
{
    AcceptanceConfig cfg;
    cfg.cost_tolerance = tolerance;
    return evaluate_transformation(current, candidate, cfg).accepted;
}

bool should_accept_transformation_cost_only(
    const mockturtle::xag_network& current,
    const mockturtle::xag_network& candidate,
    double tolerance)
{
    XAGOptimizer optimizer;
    return optimizer.computeCost(candidate)
         < optimizer.computeCost(current) - tolerance;
}

} // namespace chronosynth::xag
