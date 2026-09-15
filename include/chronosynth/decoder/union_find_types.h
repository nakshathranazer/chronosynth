#ifndef CHRONOSYNTH_DECODER_UNION_FIND_TYPES_H
#define CHRONOSYNTH_DECODER_UNION_FIND_TYPES_H

#include <cstdint>
#include <cstddef>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::decoder {

// ---------------------------------------------------------------------
// Task 27 – 12-bit fixed-point value stored in a uint16_t.
//
// Layout: Q4.12.  value = raw / 4096.  Range [0, 16).
// The spec's stored Edge::weight is 8 bits; the decoder accumulates /
// compares weights in this 12-bit fixed-point form.
// ---------------------------------------------------------------------
struct FixedPoint12 {
    static constexpr uint32_t FRAC_BITS = 12;
    static constexpr uint32_t SCALE     = 1u << FRAC_BITS;   // 4096
    static constexpr uint16_t MAX_RAW   = 0xFFFF;

    uint16_t raw = 0;

    FixedPoint12() = default;
    explicit FixedPoint12(uint16_t r) : raw(r) {}

    static FixedPoint12 fromRaw(uint16_t r) { return FixedPoint12(r); }

    // Clamps to [0, 16).  Non-finite / <=0 -> 0; >= 16 -> MAX_RAW.
    static FixedPoint12 fromDouble(double v) {
        if (!(v > 0.0)) return FixedPoint12(0);          // catches NaN too
        const double scaled = v * static_cast<double>(SCALE);
        if (scaled >= static_cast<double>(MAX_RAW))
            return FixedPoint12(MAX_RAW);
        return FixedPoint12(static_cast<uint16_t>(scaled + 0.5));
    }

    double   toDouble() const { return static_cast<double>(raw) / SCALE; }
    uint16_t rawValue() const { return raw; }

    // Saturating addition.
    FixedPoint12& operator+=(FixedPoint12 o) {
        const uint32_t s = static_cast<uint32_t>(raw) + o.raw;
        raw = (s > MAX_RAW) ? MAX_RAW : static_cast<uint16_t>(s);
        return *this;
    }
    FixedPoint12 operator+(FixedPoint12 o) const {
        FixedPoint12 t = *this; t += o; return t;
    }

    bool operator<(FixedPoint12 o)  const { return raw <  o.raw; }
    bool operator>(FixedPoint12 o)  const { return raw >  o.raw; }
    bool operator==(FixedPoint12 o) const { return raw == o.raw; }
    bool operator!=(FixedPoint12 o) const { return raw != o.raw; }
};

// ---------------------------------------------------------------------
// Union-find node.  Exact layout required by Task 27.
// ---------------------------------------------------------------------
struct Node {
    uint16_t parent;    // index of parent node (self == root)
    uint16_t rank;      // union-by-rank
    bool     boundary;  // true if this node touches the code boundary
};

// ---------------------------------------------------------------------
// Edge between two nodes with a compact 8-bit weight.
// The byte is interpreted as the upper 8 bits of a Q4.12 fraction, i.e.
//   FixedPoint12::fromRaw(uint16_t(weight) << 4)
// so weight == 0   -> 0.0,  weight == 16 -> 0.0625,
//    weight == 255 -> ~0.9961 (largest representable sub-unity).
// ---------------------------------------------------------------------
struct Edge {
    uint16_t node_a;
    uint16_t node_b;
    uint8_t  weight;
};

// ---------------------------------------------------------------------
// DetectorGraph: owns nodes + edges, exposes adjacency, validation, JSON.
// ---------------------------------------------------------------------
class DetectorGraph {
public:
    // Returns the index of the newly added node.
    uint16_t addNode(bool boundary = false);

    // Adds an undirected edge.  Throws std::invalid_argument if either
    // endpoint is out of range, or if the edge is a self-loop.
    uint16_t addEdge(uint16_t a, uint16_t b, uint8_t weight);

    std::size_t numNodes() const { return nodes_.size(); }
    std::size_t numEdges() const { return edges_.size(); }

    const Node& node(uint16_t i) const { return nodes_.at(i); }
    Node&       node(uint16_t i)       { return nodes_.at(i); }
    const Edge& edge(std::size_t i) const { return edges_.at(i); }

    const std::vector<uint16_t>& neighbours(uint16_t n) const {
        return adjacency_.at(n);
    }

    // byte -> Q4.12 fixed point.
    static FixedPoint12 weightToFixed(uint8_t w) {
        return FixedPoint12::fromRaw(static_cast<uint16_t>(w) << 4);
    }

    // Throws std::runtime_error if any edge references an out-of-range
    // node, is a self-loop, or is a duplicate of another edge.
    void validate() const;

    nlohmann::json toJson() const;
    static DetectorGraph fromJson(const nlohmann::json& j);

private:
    std::vector<Node>                  nodes_;
    std::vector<Edge>                  edges_;
    std::vector<std::vector<uint16_t>> adjacency_;
};

// ---------------------------------------------------------------------
// Union-find over a DetectorGraph.  Path-halving + union-by-rank.
// ---------------------------------------------------------------------
class UnionFind {
public:
    explicit UnionFind(std::size_t n)
        : nodes_(n), components_(n) {
        for (std::size_t i = 0; i < n; ++i) {
            nodes_[i].parent   = static_cast<uint16_t>(i);
            nodes_[i].rank     = 0;
            nodes_[i].boundary = false;
        }
    }

    uint16_t find(uint16_t x);
    bool     unite(uint16_t a, uint16_t b);   // true if a merge happened

    std::size_t              components() const { return components_; }
    const std::vector<Node>& raw() const { return nodes_; }

private:
    std::vector<Node> nodes_;
    std::size_t       components_;
};

} // namespace chronosynth::decoder

#endif
