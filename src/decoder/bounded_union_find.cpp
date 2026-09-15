#include "chronosynth/decoder/bounded_union_find.h"

#include <algorithm>
#include <stdexcept>

namespace chronosynth::decoder {

uint16_t BoundedUnionFind::find(uint16_t x) {
    ++stats_.find_calls;

    // Path halving: on each step, set parent(x) <- parent(parent(x)).
    while (nodes_[x].parent != x) {
        const uint16_t p  = nodes_[x].parent;
        const uint16_t gp = nodes_[p].parent;
        if (nodes_[x].parent != gp) ++stats_.path_compressions;
        nodes_[x].parent = gp;
        x = gp;
    }
    return x;
}

UniteResult BoundedUnionFind::unite(uint16_t a, uint16_t b) {
    ++stats_.merge_attempts;

    uint16_t ra = find(a);
    uint16_t rb = find(b);

    if (ra == rb) {
        UniteResult r{UniteOutcome::AlreadySameComponent, ra, sizes_[ra]};
        return r;
    }

    const uint32_t combined = static_cast<uint32_t>(sizes_[ra]) + sizes_[rb];
    if (combined > max_cluster_size_) {
        ++stats_.merges_rejected;
        // Root chosen deterministically: the one with the higher rank,
        // tie-broken by lower index. Keeps the operation idempotent for
        // tests that replay the same edge list.
        uint16_t root = ra;
        if (nodes_[rb].rank > nodes_[ra].rank ||
            (nodes_[rb].rank == nodes_[ra].rank && rb < ra)) {
            root = rb;
        }
        UniteResult r{UniteOutcome::RejectedMaxSize, root, sizes_[root]};
        return r;
    }

    // Union by rank.
    if (nodes_[ra].rank < nodes_[rb].rank) std::swap(ra, rb);
    nodes_[rb].parent = ra;
    if (nodes_[ra].rank == nodes_[rb].rank) ++nodes_[ra].rank;

    // Boundary flag ORs onto the surviving root.
    nodes_[ra].boundary = nodes_[ra].boundary || nodes_[rb].boundary;

    sizes_[ra] = static_cast<uint16_t>(combined);
    sizes_[rb] = 0;                                    // no longer a root

    --components_;
    ++stats_.merges_succeeded;
    stats_.components_current = static_cast<uint32_t>(components_);
    stats_.largest_cluster_size = std::max<uint32_t>(
        stats_.largest_cluster_size, combined);

    UniteResult r{UniteOutcome::Merged, ra, sizes_[ra]};
    return r;
}

void BoundedUnionFind::setBoundary(uint16_t x, bool boundary) {
    const uint16_t r = find(x);
    nodes_[r].boundary = boundary;
}

bool BoundedUnionFind::isBoundary(uint16_t x) {
    return nodes_[find(x)].boundary;
}

uint16_t BoundedUnionFind::clusterSize(uint16_t node) {
    return sizes_[find(node)];
}

} // namespace chronosynth::decoder
