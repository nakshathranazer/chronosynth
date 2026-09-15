#ifndef CHRONOSYNTH_DECODER_BOUNDED_UNION_FIND_H
#define CHRONOSYNTH_DECODER_BOUNDED_UNION_FIND_H

#include "chronosynth/decoder/union_find_types.h"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace chronosynth::decoder {

// ---------------------------------------------------------------------
// Task 28 – Bounded cluster growth union-find.
//
// Same inverse-Ackermann amortised cost as classic union-find, but with a
// hard cap on any single cluster's size.  Rationale:
//
//   * Union by rank gives O(log N) path length.  With a cap M on cluster
//     size, path length is O(log M) — a *fixed* constant, independent of
//     the syndrome length N.  That is what "deterministic latency" means
//     for the UnionLogic stage of Task 26 (<= 200 cycles).
//
//   * Rejected merges leave the two clusters disjoint.  The decode then
//     either grows one of them toward the boundary, or hands off to the
//     fallback path.  The LER cost is small in practice (a handful of
//     extra rounds), the latency cost is zero, and the memory is fixed.
//
//   * Rejection is the only bounded-growth policy that keeps the
//     amortised O(N a(N)) scaling claim honest.  Pre-emptively "freezing"
//     a cluster that touches the boundary would also work, but complicates
//     the analysis.  We choose the simpler rule.
// ---------------------------------------------------------------------

enum class UniteOutcome : uint8_t {
    Merged,                  // two distinct clusters were combined
    AlreadySameComponent,    // no-op; both nodes already shared a root
    RejectedMaxSize          // merge refused because size cap would be exceeded
};

struct UniteResult {
    UniteOutcome outcome;
    uint16_t     new_root;   // root of the (possibly merged) cluster
    uint32_t     new_size;   // resulting cluster size
};

struct BoundedUnionFindStats {
    uint64_t find_calls             = 0;
    uint64_t path_compressions      = 0;
    uint64_t merge_attempts         = 0;
    uint64_t merges_succeeded       = 0;
    uint64_t merges_rejected        = 0;
    uint32_t largest_cluster_size   = 1;
    uint32_t components_at_start    = 0;
    uint32_t components_current     = 0;
};

class BoundedUnionFind {
public:
    // n               : number of nodes (<= 65535)
    // max_cluster_size: hard cap; must be > 0
    BoundedUnionFind(std::size_t n, uint16_t max_cluster_size)
        : nodes_(n), sizes_(n, 1),
          max_cluster_size_(max_cluster_size),
          components_(n)
    {
        if (max_cluster_size == 0)
            throw std::invalid_argument(
                "BoundedUnionFind: max_cluster_size must be > 0");
        if (n > 0xFFFFu)
            throw std::length_error(
                "BoundedUnionFind: n > 65535 is not representable in uint16_t");

        for (std::size_t i = 0; i < n; ++i) {
            nodes_[i].parent   = static_cast<uint16_t>(i);
            nodes_[i].rank     = 0;
            nodes_[i].boundary = false;
        }
        stats_.components_at_start = static_cast<uint32_t>(n);
        stats_.components_current  = static_cast<uint32_t>(n);
    }

    uint16_t    find(uint16_t x);
    UniteResult unite(uint16_t a, uint16_t b);

    void setBoundary(uint16_t x, bool boundary);
    bool isBoundary(uint16_t x);

    std::size_t components() const { return components_; }
    uint16_t    maxClusterSize() const { return max_cluster_size_; }
    uint16_t    clusterSize(uint16_t node);

    const BoundedUnionFindStats& stats() const { return stats_; }

private:
    std::vector<Node>     nodes_;    // parent / rank / boundary (Task 27 layout)
    std::vector<uint16_t> sizes_;    // meaningful only at roots
    uint16_t              max_cluster_size_;
    std::size_t           components_;
    BoundedUnionFindStats stats_;
};

} // namespace chronosynth::decoder

#endif
