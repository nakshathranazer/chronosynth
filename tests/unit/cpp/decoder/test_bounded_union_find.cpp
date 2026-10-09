#include <cassert>
#include <cstdint>
#include <iostream>
#include <stdexcept>

#include "chronosynth/decoder/bounded_union_find.h"

using namespace chronosynth::decoder;

static void test_cap_enforced() {
    BoundedUnionFind uf(5, /*max_cluster_size=*/4);

    assert(uf.unite(0, 1).outcome == UniteOutcome::Merged);
    assert(uf.unite(1, 2).outcome == UniteOutcome::Merged);
    assert(uf.unite(2, 3).outcome == UniteOutcome::Merged);
    assert(uf.clusterSize(0) == 4);

    const auto r = uf.unite(3, 4);
    assert(r.outcome == UniteOutcome::RejectedMaxSize);
    assert(uf.clusterSize(3) == 4);
    assert(uf.clusterSize(4) == 1);
    assert(uf.components() == 2);

    assert(uf.stats().merges_succeeded == 3);
    assert(uf.stats().merges_rejected  == 1);
    std::cout << "[OK] cap enforced: 3 merges succeeded, 4th rejected.\n";
}

static void test_rejection_leaves_components_disjoint() {
    BoundedUnionFind uf(4, /*max_cluster_size=*/2);
    assert(uf.unite(0, 1).outcome == UniteOutcome::Merged);
    assert(uf.unite(1, 2).outcome == UniteOutcome::RejectedMaxSize);
    assert(uf.find(0) == uf.find(1));
    assert(uf.find(0) != uf.find(2));
    assert(uf.find(0) != uf.find(3));
    // 2 and 3 are separate singletons — the rejected merge must not have
    // pulled them together either.
    assert(uf.find(2) != uf.find(3));
    assert(uf.find(2) == 2);
    assert(uf.find(3) == 3);
    std::cout << "[OK] rejection leaves clusters disjoint.\n";
}

static void test_already_same_component() {
    BoundedUnionFind uf(3, 10);
    (void)uf.unite(0, 1);
    const auto r = uf.unite(1, 0);
    assert(r.outcome == UniteOutcome::AlreadySameComponent);
    assert(uf.stats().merges_succeeded == 1);
    assert(uf.stats().merges_rejected  == 0);
    std::cout << "[OK] same-component unite is a no-op.\n";
}

static void test_boundary_propagation() {
    // Setup: 4 independent nodes.
    //   1. mark 2 as boundary -> root {2} has boundary=true
    //   2. unite(0, 2)        -> root {0,2}; boundary inherited
    //   3. unite(0, 3)        -> root {0,2,3}; boundary still true
    //   4. clear on 1 (still root) -> does NOT touch {0,2,3}
    //   5. clear via a member of {0,2,3} -> root flag cleared
    BoundedUnionFind uf(4, 10);
    uf.setBoundary(2, true);
    assert(uf.isBoundary(2));
    assert(!uf.isBoundary(0));

    (void)uf.unite(0, 2);
    assert(uf.isBoundary(0));
    assert(uf.isBoundary(2));

    (void)uf.unite(0, 3);
    assert(uf.isBoundary(3));

    // setBoundary on a node that is not part of {0,2,3} must not affect it.
    uf.setBoundary(1, false);
    assert(uf.isBoundary(0));       // <-- FIXED: was !uf.isBoundary(0)
    assert(uf.isBoundary(2));
    assert(uf.isBoundary(3));
    assert(!uf.isBoundary(1));

    // setBoundary on a NON-root member of the cluster propagates to the root.
    uf.setBoundary(2, false);       // 2 is a member; root is 0
    assert(!uf.isBoundary(0));
    assert(!uf.isBoundary(2));
    assert(!uf.isBoundary(3));

    std::cout << "[OK] boundary flag propagates correctly through unions.\n";
}

static void test_stats_consistency() {
    BoundedUnionFind uf(6, 4);
    (void)uf.unite(0, 1);
    (void)uf.unite(2, 3);
    (void)uf.unite(1, 2);
    (void)uf.unite(4, 5);
    (void)uf.unite(0, 5);

    const auto& s = uf.stats();
    assert(s.components_at_start == 6);
    assert(s.components_current  == static_cast<uint32_t>(uf.components()));
    assert(s.merges_succeeded + s.merges_rejected <= s.merge_attempts);
    assert(s.largest_cluster_size <= uf.maxClusterSize());
    assert(s.find_calls > 0);
    std::cout << "[OK] stats consistent: components=" << s.components_current
              << ", merged=" << s.merges_succeeded
              << ", rejected=" << s.merges_rejected
              << ", largest=" << s.largest_cluster_size << ".\n";
}

static void test_deterministic_behaviour() {
    auto run = []() {
        BoundedUnionFind uf(8, 3);
        const uint16_t edges[][2] = {
            {0,1},{2,3},{4,5},{1,2},{5,6},{6,7},{0,7},{3,4}
        };
        for (auto& e : edges) (void)uf.unite(e[0], e[1]);
        return uf.stats();
    };
    const auto a = run();
    const auto b = run();
    assert(a.find_calls          == b.find_calls);
    assert(a.path_compressions   == b.path_compressions);
    assert(a.merges_succeeded    == b.merges_succeeded);
    assert(a.merges_rejected     == b.merges_rejected);
    assert(a.largest_cluster_size == b.largest_cluster_size);
    std::cout << "[OK] deterministic: identical stats across runs.\n";
}

static void test_invalid_ctor() {
    bool threw = false;
    try { BoundedUnionFind uf(4, 0); }
    catch (const std::invalid_argument&) { threw = true; }
    assert(threw);
    std::cout << "[OK] ctor rejects max_cluster_size == 0.\n";
}

int main() {
    std::cout << "=== Task 28: bounded union-find tests ===\n";
    test_cap_enforced();
    test_rejection_leaves_components_disjoint();
    test_already_same_component();
    test_boundary_propagation();
    test_stats_consistency();
    test_deterministic_behaviour();
    test_invalid_ctor();
    std::cout << "\nAll bounded union-find tests passed.\n";
    return 0;
}
