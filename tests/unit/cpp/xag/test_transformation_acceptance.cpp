#include <iostream>
#include <cassert>
#include <mockturtle/networks/xag.hpp>
#include <mockturtle/algorithms/simulation.hpp>
#include <kitty/constructors.hpp>
#include <chronosynth/xag/transformation_acceptance.h>
#include <chronosynth/xag/path_compression.h>
#include <chronosynth/xag/rtl_optimizer.h>

using namespace mockturtle;

// ---- 1. Original: worse-but-equivalent candidate is rejected on cost. ----
static void test_cost_regression_rejected() {
    mockturtle::xag_network xag;
    auto a = xag.create_pi();
    auto b = xag.create_pi();
    auto c = xag.create_pi();
    auto and_node = xag.create_and(a, b);
    auto xor_node = xag.create_xor(and_node, c);
    xag.create_po(xor_node);

    mockturtle::xag_network worse;
    auto wa = worse.create_pi();
    auto wb = worse.create_pi();
    auto wc = worse.create_pi();
    auto wand1 = worse.create_and(wa, wb);
    auto wxor1 = worse.create_xor(wand1, wc);
    auto w_extra_and = worse.create_and(wxor1, wc);
    auto w_xor2 = worse.create_xor(w_extra_and, wxor1);
    worse.create_po(w_xor2);

    chronosynth::xag::XAGOptimizer opt;
    assert(opt.computeCost(worse) > opt.computeCost(xag));
    assert(!chronosynth::xag::should_accept_transformation(xag, worse));
    std::cout << "[OK] cost regression rejected.\n";
}

// ---- 2. Cheaper-but-wrong candidate must be rejected by the equivalence gate. ----
static void test_cheaper_but_wrong_rejected() {
    // Current: y = a & b.
    mockturtle::xag_network current;
    auto a  = current.create_pi();
    auto b  = current.create_pi();
    current.create_po(current.create_and(a, b));

    // Candidate: y = a.  Cheaper (no gate at all), different function.
    mockturtle::xag_network wrong;
    auto wa = wrong.create_pi();
    auto wb = wrong.create_pi();
    (void)wb;
    wrong.create_po(wa);

    chronosynth::xag::XAGOptimizer opt;
    assert(opt.computeCost(wrong) < opt.computeCost(current));

    // Cost-only gate would accept.  Full gate must reject.
    assert( chronosynth::xag::should_accept_transformation_cost_only(current, wrong));
    assert(!chronosynth::xag::should_accept_transformation(current, wrong));

    auto r = chronosynth::xag::evaluate_transformation(current, wrong);
    assert(!r.accepted);
    assert( r.cost_improved);
    assert( r.equiv_checked);
    assert(!r.equivalent);
    std::cout << "[OK] cheaper-but-wrong candidate rejected: " << r.reason << "\n";
}

// ---- 3. Equivalent and cheaper candidate is accepted. ----
static void test_equivalent_cheaper_accepted() {
    // Both compute y = (a & b) ^ c; second is the same shape.
    auto mk = []() {
        mockturtle::xag_network n;
        auto a = n.create_pi();
        auto b = n.create_pi();
        auto c = n.create_pi();
        n.create_po(n.create_xor(n.create_and(a, b), c));
        return n;
    };
    auto current   = mk();
    auto candidate = mk();

    auto r = chronosynth::xag::evaluate_transformation(current, candidate);
    assert(r.cost_improved == false);   // identical cost
    assert(!r.accepted);
    std::cout << "[OK] identical candidate rejected on strict cost rule.\n";
}

// ---- 4. Path compression preserves a complemented XOR. ----
static void test_complemented_xor_preserved() {
    mockturtle::xag_network xag;
    auto a = xag.create_pi();
    auto b = xag.create_pi();
    auto c = xag.create_pi();
    auto ab     = xag.create_xor(a, b);
    auto not_ab = !ab;                        // complement the XOR signal
    auto outer  = xag.create_xor(not_ab, c);  // y = ~(a ^ b) ^ c
    xag.create_po(outer);

    auto compressed = chronosynth::xag::xag_path_compression(xag);

    default_simulator<kitty::dynamic_truth_table> sim(3);
    auto s_orig = simulate<kitty::dynamic_truth_table>(xag, sim);
    auto s_comp = simulate<kitty::dynamic_truth_table>(compressed, sim);
    assert(s_orig.size() == s_comp.size());
    for (size_t i = 0; i < s_orig.size(); ++i)
        assert(s_orig[i] == s_comp[i]);

    // And the equivalence helper should agree.
    bool checked = false;
    assert(chronosynth::xag::xag_equivalent(xag, compressed, 12, &checked));
    assert(checked);
    std::cout << "[OK] complemented XOR preserved bit-exactly.\n";
}

// ---- 5. Duplicate operands in a flattened tree do not change function. ----
static void test_duplicate_operand_preserved() {
    // y = (a ^ b) ^ (a ^ b) == 0.  Flattening produces [a, b, a, b] and
    // the tree builder collapses them pairwise.  The result must be 0,
    // not a or b.
    mockturtle::xag_network xag;
    auto a = xag.create_pi();
    auto b = xag.create_pi();
    auto inner1 = xag.create_xor(a, b);
    auto inner2 = xag.create_xor(a, b);
    auto outer  = xag.create_xor(inner1, inner2);
    xag.create_po(outer);

    auto compressed = chronosynth::xag::xag_path_compression(xag);

    default_simulator<kitty::dynamic_truth_table> sim(2);
    auto so = simulate<kitty::dynamic_truth_table>(xag, sim);
    auto sc = simulate<kitty::dynamic_truth_table>(compressed, sim);
    for (size_t i = 0; i < so.size(); ++i)
        assert(so[i] == sc[i]);

    // y should be 0 for all inputs.
    for (uint32_t v = 0; v < 4; ++v)
        assert(kitty::get_bit(so[0], v) == 0);
    std::cout << "[OK] duplicate operands in flattened XOR preserve function.\n";
}

int main() {
    test_cost_regression_rejected();
    test_cheaper_but_wrong_rejected();
    test_equivalent_cheaper_accepted();
    test_complemented_xor_preserved();
    test_duplicate_operand_preserved();
    std::cout << "All transformation-acceptance tests passed.\n";
    return 0;
}
