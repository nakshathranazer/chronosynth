#include <cassert>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>

#include "chronosynth/decoder/union_find_types.h"

using namespace chronosynth::decoder;

static void test_fixed_point_basics() {
    // 12 fractional bits => SCALE = 4096.
    assert(FixedPoint12::FRAC_BITS == 12);
    assert(FixedPoint12::SCALE == 4096);

    // Exact mapping.
    assert(FixedPoint12::fromDouble(0.0).rawValue() == 0);
    assert(FixedPoint12::fromDouble(1.0).rawValue() == 4096);
    assert(FixedPoint12::fromDouble(1.5).rawValue() == 6144);
    assert(FixedPoint12::fromRaw(6144).toDouble() == 1.5);

    // Clamping.
    assert(FixedPoint12::fromDouble(-3.0).rawValue() == 0);
    assert(FixedPoint12::fromDouble(1e9).rawValue()  == FixedPoint12::MAX_RAW);

    // ~1/4096 precision on a fractional value.
    const auto w = FixedPoint12::fromDouble(0.375);
    assert(w.rawValue() == 1536);                     // 0.375 * 4096
    assert(std::fabs(w.toDouble() - 0.375) < 1e-9);

    std::cout << "[OK] FixedPoint12: scale, clamping, round-trip.\n";
}

static void test_fixed_point_saturating_add_and_compare() {
    const auto a = FixedPoint12::fromDouble(1.0);     // raw 4096
    const auto b = FixedPoint12::fromDouble(2.5);     // raw 10240
    assert((a + b).rawValue() == 4096 + 10240);

    // Saturation at MAX_RAW.
    const auto big = FixedPoint12::fromRaw(FixedPoint12::MAX_RAW);
    const auto sum = big + FixedPoint12::fromDouble(1.0);
    assert(sum.rawValue() == FixedPoint12::MAX_RAW);

    assert(a < b);
    assert(b > a);
    assert(a == FixedPoint12::fromRaw(4096));
    assert(a != b);

    std::cout << "[OK] FixedPoint12: saturating add, comparisons.\n";
}

static void test_struct_layouts() {
    // Task 27 gives exact fields; structs should be tightly packed
    // (2 + 2 + 1 = 5, padded to 6 for uint16_t alignment).
    static_assert(sizeof(Node) <= 6, "Node should be <= 6 bytes");
    static_assert(sizeof(Edge) <= 6, "Edge should be <= 6 bytes");

    Node n{0, 0, false};
    assert(n.parent == 0 && n.rank == 0 && n.boundary == false);

    Edge e{1, 2, 100};
    assert(e.node_a == 1 && e.node_b == 2 && e.weight == 100);

    std::cout << "[OK] Node/Edge layout matches spec ("
              << sizeof(Node) << "B, " << sizeof(Edge) << "B).\n";
}

static void test_detector_graph_basics() {
    DetectorGraph g;
    const uint16_t a = g.addNode(/*boundary=*/false);
    const uint16_t b = g.addNode(/*boundary=*/false);
    const uint16_t c = g.addNode(/*boundary=*/true);

    assert(a == 0 && b == 1 && c == 2);
    assert(g.numNodes() == 3);
    assert(g.node(2).boundary == true);

    g.addEdge(a, b, 16);
    g.addEdge(b, c, 32);
    assert(g.numEdges() == 2);

    // Undirected adjacency.
    assert(g.neighbours(a).size() == 1 && g.neighbours(a)[0] == b);
    assert(g.neighbours(b).size() == 2);
    assert(g.neighbours(c).size() == 1 && g.neighbours(c)[0] == b);

    // Self-loop and out-of-range rejected.
    bool threw = false;
    try { g.addEdge(a, a, 1); } catch (const std::invalid_argument&) { threw = true; }
    assert(threw);

    threw = false;
    try { g.addEdge(a, 999, 1); } catch (const std::invalid_argument&) { threw = true; }
    assert(threw);

    std::cout << "[OK] DetectorGraph: add, adjacency, self-loop/range checks.\n";
}

static void test_weight_to_fixed() {
    // byte << 4 => upper 8 bits of Q4.12 fraction.
    assert(DetectorGraph::weightToFixed(0).rawValue()   == 0);
    assert(DetectorGraph::weightToFixed(16).rawValue()  == 256);
    assert(DetectorGraph::weightToFixed(255).rawValue() == 4080);

    // weight == 16 maps to 0.0625 in Q4.12 (256/4096).
    const double w16 = DetectorGraph::weightToFixed(16).toDouble();
    assert(std::fabs(w16 - 0.0625) < 1e-9);

    // weight == 255 -> ~0.9961.
    const double w255 = DetectorGraph::weightToFixed(255).toDouble();
    assert(w255 > 0.995 && w255 < 1.0);

    std::cout << "[OK] weightToFixed: byte -> Q4.12 mapping.\n";
}

static void test_validate() {
    DetectorGraph g;
    g.addNode(); g.addNode(); g.addNode();
    g.addEdge(0, 1, 10);
    g.addEdge(1, 2, 20);
    g.validate();       // should not throw

    // Duplicate edge (undirected) detected.
    DetectorGraph g2;
    g2.addNode(); g2.addNode();
    g2.addEdge(0, 1, 10);
    g2.addEdge(1, 0, 20);   // same pair, reversed
    bool threw = false;
    try { g2.validate(); } catch (const std::runtime_error& e) {
        threw = true;
        assert(std::string(e.what()).find("duplicate") != std::string::npos);
    }
    assert(threw);

    std::cout << "[OK] DetectorGraph::validate detects duplicates.\n";
}

static void test_json_round_trip() {
    DetectorGraph g;
    g.addNode(false); g.addNode(true); g.addNode(false);
    g.addEdge(0, 1, 16);
    g.addEdge(1, 2, 255);

    auto j = g.toJson();
    assert(j["nodes"].size() == 3);
    assert(j["edges"].size() == 2);
    assert(j["nodes"][1]["boundary"] == true);
    assert(j["edges"][1]["weight"]   == 255);

    DetectorGraph g2 = DetectorGraph::fromJson(j);
    assert(g2.numNodes() == g.numNodes());
    assert(g2.numEdges() == g.numEdges());
    assert(g2.node(1).boundary == true);
    assert(g2.edge(1).weight    == 255);
    assert(g2.neighbours(2).size() == 1);

    std::cout << "[OK] JSON round-trip preserves nodes, edges, boundary flags.\n";
}

static void test_union_find_basics() {
    UnionFind uf(5);
    assert(uf.components() == 5);

    assert(uf.unite(0, 1));
    assert(uf.components() == 4);
    assert(uf.find(0) == uf.find(1));

    assert(!uf.unite(0, 1));       // already same component
    assert(uf.components() == 4);

    assert(uf.unite(2, 3));
    assert(uf.unite(1, 3));
    assert(uf.components() == 2);
    assert(uf.find(0) == uf.find(3));

    // Path compression: after find, parents should be near-root.
    uint16_t r = uf.find(0);
    assert(uf.raw()[0].parent == r);
    assert(uf.raw()[3].parent == r);

    std::cout << "[OK] UnionFind: unite, components count, path halving.\n";
}

static void test_union_find_on_graph() {
    // Build a graph that mirrors a small surface-code detector patch:
    //   0 -- 1 -- 2
    //   |         |
    //   3 ------- 4
    DetectorGraph g;
    for (int i = 0; i < 5; ++i) g.addNode(/*boundary=*/ (i == 0 || i == 4));
    g.addEdge(0, 1, 16);
    g.addEdge(1, 2, 16);
    g.addEdge(2, 4, 16);
    g.addEdge(0, 3, 16);
    g.addEdge(3, 4, 16);
    g.validate();

    UnionFind uf(g.numNodes());
    for (std::size_t i = 0; i < g.numEdges(); ++i) {
        const Edge& e = g.edge(i);
        uf.unite(e.node_a, e.node_b);
    }
    // All 5 nodes connected -> 1 component.
    assert(uf.components() == 1);

    // Drop one bridge -> 2 components.
    UnionFind uf2(g.numNodes());
    uf2.unite(0, 1);
    uf2.unite(1, 2);
    uf2.unite(2, 4);
    uf2.unite(0, 3);
    // (deliberately omit 3-4)
    assert(uf2.components() == 1);   // still 1: 3 attaches via 0
    // Now truly break it: two disjoint pairs.
    UnionFind uf3(g.numNodes());
    uf3.unite(0, 1);
    uf3.unite(2, 3);
    assert(uf3.components() == 3);   // {0,1}, {2,3}, {4}

    std::cout << "[OK] UnionFind integrated over DetectorGraph.\n";
}

int main() {
    std::cout << "=== Task 27: union-find data structures + 12-bit fixed point ===\n";
    test_fixed_point_basics();
    test_fixed_point_saturating_add_and_compare();
    test_struct_layouts();
    test_detector_graph_basics();
    test_weight_to_fixed();
    test_validate();
    test_json_round_trip();
    test_union_find_basics();
    test_union_find_on_graph();
    std::cout << "\nAll union-find / fixed-point tests passed.\n";
    return 0;
}
