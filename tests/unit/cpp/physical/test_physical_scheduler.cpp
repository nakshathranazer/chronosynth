#include <cassert>
#include <cmath>
#include <iostream>
#include <stdexcept>

#include "chronosynth/physical/physical_scheduler.h"
#include "chronosynth/hardware/fpga_model.h"
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth;
using namespace chronosynth::physical;
using namespace chronosynth::hardware;

static scheduling::Operation mkOp(uint64_t id, uint64_t lat,
                                  const std::string& res,
                                  const std::vector<uint64_t>& preds = {})
{
    scheduling::Operation op;
    op.id           = id;
    op.latency_ns   = lat;
    op.resource     = res;
    op.predecessors = preds;
    op.opcode       = "DIGITAL";
    return op;
}

static scheduling::Schedule trivialSched(size_t n) {
    scheduling::Schedule s;
    s.feasible = true;
    s.makespan_ns = n * 50;
    for (size_t i = 0; i < n; ++i)
        s.start_times[uint64_t(i)] = uint64_t(i) * 50;
    return s;
}

// ---------------------------------------------------------------------
// 1. RegionGrid from the default FPGA model (24 regions -> 6x4).
// ---------------------------------------------------------------------
static void test_region_grid_from_model() {
    auto m = getDefaultFPGAModel();
    auto g = RegionGrid::fromFPGAModel(m);

    assert(g.numRegions() == 24);
    assert(uint32_t(g.width()) * g.height() == 24);
    assert(g.intraDelayPs() == 120);
    assert(g.interDelayPs() == 300);
    // 6 x 4 is the expected factorisation of 24.
    assert(g.width() == 6 && g.height() == 4);

    std::cout << "[OK] RegionGrid: " << g.width() << "x" << g.height()
              << " (" << g.numRegions() << " regions), intra=120ps inter=300ps\n";
}

// ---------------------------------------------------------------------
// 2. Manhattan + wire-delay primitives.
// ---------------------------------------------------------------------
static void test_manhattan_and_delay() {
    RegionGrid g(6, 4, 120, 300);

    RegionCoord a{0, 0}, b{3, 2}, c{0, 0};
    assert(g.manhattan(a, b) == 5);
    assert(g.manhattan(a, c) == 0);
    assert(g.wireDelayPs(a, c) == 120);
    assert(g.wireDelayPs(a, b) == 300);

    // index <-> coord round-trip.
    for (uint32_t i = 0; i < g.numRegions(); ++i) {
        auto co = g.indexToCoord(i);
        assert(g.coordToIndex(co) == i);
    }
    std::cout << "[OK] Manhattan + wireDelayPs + coord round-trip.\n";
}

// ---------------------------------------------------------------------
// 3. Chain of 8 ops: baseline round-robin, optimized grouping.
//    Baseline: 7 inter edges -> avg 300 ps.
//    Optimized: 7 intra edges -> avg 120 ps.
// ---------------------------------------------------------------------
static void test_chain_improves() {
    std::vector<scheduling::Operation> ops;
    for (uint64_t i = 0; i < 8; ++i) {
        std::vector<uint64_t> preds =
            (i == 0) ? std::vector<uint64_t>{} : std::vector<uint64_t>{i - 1};
        ops.push_back(mkOp(i, 50, "lut" + std::to_string(i % 3), preds));
    }
    auto sched = trivialSched(8);

    auto fpga = getDefaultFPGAModel();
    PhysicalScheduler ps(fpga, /*max_ops_per_group=*/4);
    auto r = ps.schedule(ops, sched);

    // Every op placed.
    assert(r.op_to_region.size() == ops.size());
    for (const auto& op : ops)
        assert(r.op_to_region.count(op.id) == 1);

    // Baseline: 8 ops round-robined over 24 regions -> all 7 edges inter.
    assert(r.edges_intra_before == 0);
    assert(r.edges_inter_before == 7);
    assert(r.baseline_wire_delay_ps == 7 * 300);

    // Optimized: all 7 edges intra (two groups of 4 -> both in region 0).
    assert(r.edges_intra_after == 7);
    assert(r.edges_inter_after == 0);
    assert(r.optimized_wire_delay_ps == 7 * 120);

    assert(std::fabs(r.avg_wire_delay_before_ps - 300.0) < 1e-9);
    assert(std::fabs(r.avg_wire_delay_after_ps  - 120.0) < 1e-9);

    std::cout << "[OK] chain of 8: avg " << r.avg_wire_delay_before_ps
              << " -> " << r.avg_wire_delay_after_ps
              << " ps/edge ("
              << r.edges_inter_before << " -> " << r.edges_inter_after
              << " inter-region edges).\n";
}

// ---------------------------------------------------------------------
// 4. Two independent chains: groups should be placed near each other
//    only where there is real communication.
// ---------------------------------------------------------------------
static void test_two_chains() {
    // Two 4-op chains, no edges between them.
    std::vector<scheduling::Operation> ops;
    for (uint64_t i = 0; i < 4; ++i)
        ops.push_back(mkOp(i, 50, "r", i == 0 ? std::vector<uint64_t>{}
                                              : std::vector<uint64_t>{i - 1}));
    for (uint64_t i = 4; i < 8; ++i)
        ops.push_back(mkOp(i, 50, "r", i == 4 ? std::vector<uint64_t>{}
                                              : std::vector<uint64_t>{i - 1}));
    auto sched = trivialSched(8);

    auto fpga = getDefaultFPGAModel();
    PhysicalScheduler ps(fpga, 4);
    auto r = ps.schedule(ops, sched);

    // All 6 edges should be intra-region.
    assert(r.edges_inter_after == 0);
    assert(r.edges_intra_after == 6);
    assert(r.avg_wire_delay_after_ps == 120.0);
    std::cout << "[OK] two independent chains: 6 intra edges, no inter edges.\n";
}

// ---------------------------------------------------------------------
// 5. Single-region model -> trivially every edge is intra.
// ---------------------------------------------------------------------
static void test_single_region_model() {
    // Custom FPGA with 1 clock region.
    FPGAModel tiny(1000, 10, 10, /*clock_regions=*/1,
                   /*intra=*/120, /*inter=*/300);

    std::vector<scheduling::Operation> ops;
    for (uint64_t i = 0; i < 5; ++i)
        ops.push_back(mkOp(i, 50, "r", i == 0 ? std::vector<uint64_t>{}
                                              : std::vector<uint64_t>{i - 1}));
    auto sched = trivialSched(5);

    PhysicalScheduler ps(tiny, 2);
    auto r = ps.schedule(ops, sched);

    assert(r.grid.numRegions() == 1);
    assert(r.edges_inter_before == 0);
    assert(r.edges_inter_after  == 0);
    assert(r.edges_intra_after  == 4);
    std::cout << "[OK] single-region FPGA: all edges intra by construction.\n";
}

// ---------------------------------------------------------------------
// 6. Group formation sanity: high-weight pairs merge first.
// ---------------------------------------------------------------------
static void test_group_formation_weight() {
    // Op 0 <-> Op 1 twice (weight 2), all other edges weight 1.
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 50, "r"),
        mkOp(1, 50, "r", {0}),
        // Add a second "dependency" op 2 -> 1 duplicating the edge.
        mkOp(2, 50, "r", {1}),
        mkOp(3, 50, "r", {0}),
    };
    // Duplicate predecessor: op 1 lists op 0 twice.
    ops[1].predecessors = {0, 0};

    auto sched = trivialSched(4);
    PhysicalScheduler ps(getDefaultFPGAModel(), 2);
    auto r = ps.schedule(ops, sched);

    // Op 0 and op 1 must end up in the same group.
    uint32_t g0 = UINT32_MAX, g1 = UINT32_MAX;
    for (const auto& g : r.groups) {
        if (std::find(g.op_ids.begin(), g.op_ids.end(), 0) != g.op_ids.end()) g0 = g.id;
        if (std::find(g.op_ids.begin(), g.op_ids.end(), 1) != g.op_ids.end()) g1 = g.id;
    }
    assert(g0 != UINT32_MAX && g1 != UINT32_MAX);
    assert(g0 == g1);
    std::cout << "[OK] group formation respects edge weight (heavy pair co-located).\n";
}

// ---------------------------------------------------------------------
// 7. JSON export shape.
// ---------------------------------------------------------------------
static void test_json() {
    std::vector<scheduling::Operation> ops;
    for (uint64_t i = 0; i < 6; ++i)
        ops.push_back(mkOp(i, 50, "r", i == 0 ? std::vector<uint64_t>{}
                                              : std::vector<uint64_t>{i - 1}));
    auto sched = trivialSched(6);
    PhysicalScheduler ps(getDefaultFPGAModel(), 3);
    auto r = ps.schedule(ops, sched);
    auto j = ps.toJson(r);

    assert(j["grid"]["width"]      == 6);
    assert(j["grid"]["height"]     == 4);
    assert(j["grid"]["num_regions"]== 24);
    assert(j["grid"]["intra_delay_ps"] == 120);
    assert(j["grid"]["inter_delay_ps"] == 300);
    assert(j["groups"].is_array());
    assert(j["groups"].size() >= 1);
    assert(j.contains("baseline_wire_delay_ps"));
    assert(j.contains("optimized_wire_delay_ps"));
    assert(j.contains("avg_wire_delay_before_ps"));
    assert(j.contains("avg_wire_delay_after_ps"));

    // Every group has an (x, y) region.
    for (const auto& g : j["groups"]) {
        assert(g.contains("region"));
        assert(g["region"].contains("x"));
        assert(g["region"].contains("y"));
    }
    std::cout << "[OK] JSON export has correct shape.\n";
}

// ---------------------------------------------------------------------
// 8. Empty input.
// ---------------------------------------------------------------------
static void test_empty() {
    PhysicalScheduler ps(getDefaultFPGAModel());
    auto r = ps.schedule({}, scheduling::Schedule{});
    assert(r.groups.empty());
    assert(r.op_to_region.empty());
    assert(!r.diagnostic.empty());
    std::cout << "[OK] empty input handled.\n";
}

// ---------------------------------------------------------------------
// 9. Invalid constructor args.
// ---------------------------------------------------------------------
static void test_invalid_ctor() {
    // RegionGrid: bad dimensions.
    bool threw = false;
    try { RegionGrid g(0, 4, 120, 300); }
    catch (const std::invalid_argument&) { threw = true; }
    assert(threw);

    // RegionGrid: intra >= inter.
    threw = false;
    try { RegionGrid g(2, 2, 300, 120); }
    catch (const std::invalid_argument&) { threw = true; }
    assert(threw);

    // PhysicalScheduler: zero max_ops_per_group.
    threw = false;
    try { PhysicalScheduler ps(getDefaultFPGAModel(), 0); }
    catch (const std::invalid_argument&) { threw = true; }
    assert(threw);

    std::cout << "[OK] invalid ctor args rejected.\n";
}

int main() {
    std::cout << "=== Task 31: physical-aware scheduling tests ===\n";
    test_region_grid_from_model();
    test_manhattan_and_delay();
    test_chain_improves();
    test_two_chains();
    test_single_region_model();
    test_group_formation_weight();
    test_json();
    test_empty();
    test_invalid_ctor();
    std::cout << "\nAll physical-scheduler tests passed.\n";
    return 0;
}
