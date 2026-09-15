#include "chronosynth/decoder/union_find_types.h"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace chronosynth::decoder {

uint16_t DetectorGraph::addNode(bool boundary) {
    if (nodes_.size() >= 0xFFFFu)
        throw std::length_error("DetectorGraph: exceeded 65535 nodes");

    Node n;
    n.parent   = static_cast<uint16_t>(nodes_.size());
    n.rank     = 0;
    n.boundary = boundary;
    nodes_.push_back(n);
    adjacency_.emplace_back();
    return n.parent;
}

uint16_t DetectorGraph::addEdge(uint16_t a, uint16_t b, uint8_t weight) {
    if (a >= nodes_.size() || b >= nodes_.size())
        throw std::invalid_argument("DetectorGraph::addEdge: node index out of range");
    if (a == b)
        throw std::invalid_argument("DetectorGraph::addEdge: self-loop not allowed");

    Edge e{a, b, weight};
    edges_.push_back(e);
    adjacency_[a].push_back(b);
    adjacency_[b].push_back(a);
    return static_cast<uint16_t>(edges_.size() - 1);
}

void DetectorGraph::validate() const {
    std::set<std::pair<uint16_t, uint16_t>> seen;
    for (std::size_t i = 0; i < edges_.size(); ++i) {
        const Edge& e = edges_[i];
        if (e.node_a >= nodes_.size() || e.node_b >= nodes_.size())
            throw std::runtime_error("DetectorGraph::validate: edge " +
                                     std::to_string(i) + " references out-of-range node");
        if (e.node_a == e.node_b)
            throw std::runtime_error("DetectorGraph::validate: edge " +
                                     std::to_string(i) + " is a self-loop");

        const uint16_t lo = std::min(e.node_a, e.node_b);
        const uint16_t hi = std::max(e.node_a, e.node_b);
        if (!seen.emplace(lo, hi).second)
            throw std::runtime_error("DetectorGraph::validate: duplicate edge (" +
                                     std::to_string(lo) + "," + std::to_string(hi) + ")");
    }
}

nlohmann::json DetectorGraph::toJson() const {
    nlohmann::json j;
    j["nodes"] = nlohmann::json::array();
    for (const auto& n : nodes_) {
        j["nodes"].push_back({
            {"parent",   n.parent},
            {"rank",     n.rank},
            {"boundary", n.boundary}
        });
    }
    j["edges"] = nlohmann::json::array();
    for (const auto& e : edges_) {
        j["edges"].push_back({
            {"a",      e.node_a},
            {"b",      e.node_b},
            {"weight", e.weight}
        });
    }
    return j;
}

DetectorGraph DetectorGraph::fromJson(const nlohmann::json& j) {
    DetectorGraph g;
    for (const auto& jn : j.at("nodes")) {
        g.addNode(jn.value("boundary", false));
    }
    for (const auto& je : j.at("edges")) {
        g.addEdge(static_cast<uint16_t>(je.at("a").get<unsigned>()),
                  static_cast<uint16_t>(je.at("b").get<unsigned>()),
                  static_cast<uint8_t>(je.at("weight").get<unsigned>()));
    }
    return g;
}

// ---- UnionFind ----

uint16_t UnionFind::find(uint16_t x) {
    // Path halving.
    while (nodes_[x].parent != x) {
        const uint16_t p  = nodes_[x].parent;
        const uint16_t gp = nodes_[p].parent;
        nodes_[x].parent  = gp;
        x = gp;
    }
    return x;
}

bool UnionFind::unite(uint16_t a, uint16_t b) {
    uint16_t ra = find(a);
    uint16_t rb = find(b);
    if (ra == rb) return false;

    if (nodes_[ra].rank < nodes_[rb].rank) std::swap(ra, rb);
    nodes_[rb].parent = ra;
    if (nodes_[ra].rank == nodes_[rb].rank) ++nodes_[ra].rank;

    --components_;
    return true;
}

} // namespace chronosynth::decoder
