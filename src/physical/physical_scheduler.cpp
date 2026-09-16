#include "chronosynth/physical/physical_scheduler.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

namespace chronosynth::physical {

// ---------------------------------------------------------------------
// RegionGrid
// ---------------------------------------------------------------------
RegionGrid::RegionGrid(uint16_t width, uint16_t height,
                       uint64_t intra_delay_ps, uint64_t inter_delay_ps)
    : width_(width), height_(height),
      intra_delay_ps_(intra_delay_ps), inter_delay_ps_(inter_delay_ps)
{
    if (width_ == 0 || height_ == 0)
        throw std::invalid_argument("RegionGrid: dimensions must be > 0");
    if (intra_delay_ps_ == 0 || inter_delay_ps_ == 0)
        throw std::invalid_argument("RegionGrid: delays must be > 0");
    if (intra_delay_ps_ >= inter_delay_ps_)
        throw std::invalid_argument("RegionGrid: intra must be < inter");
}

RegionGrid RegionGrid::fromFPGAModel(const hardware::FPGAModel& m) {
    const uint64_t n = m.getClockRegions();
    if (n == 0)
        throw std::invalid_argument("RegionGrid::fromFPGAModel: zero clock regions");

    // Pick the largest factor d <= sqrt(n), then (w, h) = (n/d, d).
    uint16_t w = 1, h = 1;
    for (uint16_t d = 1; uint64_t(d) * d <= n; ++d) {
        if (n % d == 0) {
            h = d;
            w = static_cast<uint16_t>(n / d);
        }
    }
    if (w < h) std::swap(w, h);

    return RegionGrid(w, h, m.getIntraRegionDelayPs(), m.getInterRegionDelayPs());
}

RegionCoord RegionGrid::indexToCoord(uint32_t idx) const {
    if (idx >= numRegions())
        throw std::out_of_range("RegionGrid::indexToCoord");
    return RegionCoord{
        static_cast<uint16_t>(idx % width_),
        static_cast<uint16_t>(idx / width_)
    };
}

uint32_t RegionGrid::coordToIndex(RegionCoord c) const {
    if (c.x >= width_ || c.y >= height_)
        throw std::out_of_range("RegionGrid::coordToIndex");
    return static_cast<uint32_t>(c.y) * width_ + c.x;
}

uint32_t RegionGrid::manhattan(RegionCoord a, RegionCoord b) const {
    const int dx = std::abs(static_cast<int>(a.x) - static_cast<int>(b.x));
    const int dy = std::abs(static_cast<int>(a.y) - static_cast<int>(b.y));
    return static_cast<uint32_t>(dx + dy);
}

uint64_t RegionGrid::wireDelayPs(RegionCoord a, RegionCoord b) const {
    return (a == b) ? intra_delay_ps_ : inter_delay_ps_;
}

// ---------------------------------------------------------------------
// PhysicalScheduler
// ---------------------------------------------------------------------
PhysicalScheduler::PhysicalScheduler(const hardware::FPGAModel& fpga,
                                     uint32_t max_ops_per_group)
    : grid_(RegionGrid::fromFPGAModel(fpga)),
      max_ops_per_group_(max_ops_per_group)
{
    if (max_ops_per_group_ == 0)
        throw std::invalid_argument(
            "PhysicalScheduler: max_ops_per_group must be > 0");
}

namespace {

struct PlacementCost {
    uint64_t total_delay_ps = 0;
    uint32_t intra_edges = 0;
    uint32_t inter_edges = 0;
};

} // namespace

PhysicalSchedule PhysicalScheduler::schedule(
    const std::vector<scheduling::Operation>& ops,
    const scheduling::Schedule& /*sched*/) const
{
    PhysicalSchedule result;
    result.grid = grid_;

    if (ops.empty()) {
        result.diagnostic = "No operations.";
        return result;
    }

    // 1. Op index map + predecessor-derived weighted edges.
    std::unordered_map<uint64_t, std::size_t> op_index;
    op_index.reserve(ops.size());
    for (std::size_t i = 0; i < ops.size(); ++i) op_index[ops[i].id] = i;

    std::map<std::pair<uint64_t, uint64_t>, uint32_t> edge_weight;
    for (const auto& op : ops) {
        for (uint64_t p : op.predecessors) {
            if (!op_index.count(p)) continue;
            uint64_t a = std::min(p, op.id);
            uint64_t b = std::max(p, op.id);
            edge_weight[{a, b}]++;
        }
    }

    // Adjacency for fast placement-cost queries.
    std::unordered_map<uint64_t, std::vector<std::pair<uint64_t, uint32_t>>> adj;
    adj.reserve(ops.size());
    for (const auto& [k, w] : edge_weight) {
        adj[k.first].push_back({k.second, w});
        adj[k.second].push_back({k.first, w});
    }

    // 2. Form placement groups via bounded union-find.
    std::vector<uint16_t> parent(ops.size());
    std::vector<uint32_t> gsize(ops.size(), 1);
    for (std::size_t i = 0; i < ops.size(); ++i)
        parent[i] = static_cast<uint16_t>(i);

    auto find = [&](uint16_t x) {
        uint16_t r = x;
        while (parent[r] != r) r = parent[r];
        while (parent[x] != r) { uint16_t nx = parent[x]; parent[x] = r; x = nx; }
        return r;
    };

    std::vector<std::pair<std::pair<uint64_t, uint64_t>, uint32_t>> sorted_edges(
        edge_weight.begin(), edge_weight.end());
    std::sort(sorted_edges.begin(), sorted_edges.end(),
              [](const auto& a, const auto& b) {
                  if (a.second != b.second) return a.second > b.second;
                  return a.first < b.first;     // deterministic tie-break
              });

    for (const auto& [k, /*w*/ _] : sorted_edges) {
        uint16_t ra = find(static_cast<uint16_t>(op_index[k.first]));
        uint16_t rb = find(static_cast<uint16_t>(op_index[k.second]));
        if (ra == rb) continue;
        if (gsize[ra] + gsize[rb] > max_ops_per_group_) continue;
        if (gsize[ra] < gsize[rb]) std::swap(ra, rb);
        parent[rb] = ra;
        gsize[ra] += gsize[rb];
    }

    // 3. Collect groups.
    std::map<uint16_t, std::vector<uint64_t>> group_ops;
    for (std::size_t i = 0; i < ops.size(); ++i)
        group_ops[find(static_cast<uint16_t>(i))].push_back(ops[i].id);

    std::vector<std::pair<uint16_t, std::vector<uint64_t>>> group_list(
        group_ops.begin(), group_ops.end());
    std::sort(group_list.begin(), group_list.end(),
              [](const auto& a, const auto& b) {
                  if (a.second.size() != b.second.size())
                      return a.second.size() > b.second.size();
                  return a.first < b.first;    // deterministic tie-break
              });

    // 4. Baseline placement: round-robin each op across the grid.
    std::unordered_map<uint64_t, RegionCoord> baseline_region;
    baseline_region.reserve(ops.size());
    for (std::size_t i = 0; i < ops.size(); ++i)
        baseline_region[ops[i].id] =
            grid_.indexToCoord(static_cast<uint32_t>(i % grid_.numRegions()));

    // 5. Optimized placement: place groups greedily.
    std::unordered_map<uint64_t, RegionCoord> optimized_region;
    optimized_region.reserve(ops.size());

    // Soft cap so a single region cannot absorb everything, but still
    // large enough that max_ops_per_group-sized groups fit cleanly.
    const uint32_t avg_per_region =
        static_cast<uint32_t>((ops.size() + grid_.numRegions() - 1)
                              / grid_.numRegions());
    const uint32_t cap = std::max<uint32_t>(avg_per_region * 3,
                                            max_ops_per_group_ * 2);
    std::vector<uint32_t> region_load(grid_.numRegions(), 0);

    // Placement cost uses the same metric the final report uses:
    // intra-region edges cost 120 ps, inter-region edges cost 300 ps.
    // Minimising Manhattan distance alone would be a different objective
    // and could report an "improvement" that the delay model disagrees with.
    auto group_placement_cost = [&](const std::vector<uint64_t>& gids,
                                    RegionCoord c) -> uint64_t {
        uint64_t total = 0;
        for (uint64_t gid : gids) {
            auto ait = adj.find(gid);
            if (ait == adj.end()) continue;
            for (const auto& [other, w] : ait->second) {
                auto pit = optimized_region.find(other);
                if (pit == optimized_region.end()) continue;
                total += static_cast<uint64_t>(w)
                       * grid_.wireDelayPs(c, pit->second);
            }
        }
        return total;
    };

    for (const auto& [root, gids] : group_list) {
        RegionCoord best{0, 0};
        uint64_t best_cost = std::numeric_limits<uint64_t>::max();
        bool found = false;

        for (uint32_t r = 0; r < grid_.numRegions(); ++r) {
            if (region_load[r] + gids.size() > cap) continue;
            RegionCoord c = grid_.indexToCoord(r);
            uint64_t cost = group_placement_cost(gids, c);
            if (!found || cost < best_cost) {
                best_cost = cost;
                best = c;
                found = true;
            }
        }
        // Fallback: ignore cap if nothing fits.
        if (!found) {
            for (uint32_t r = 0; r < grid_.numRegions(); ++r) {
                RegionCoord c = grid_.indexToCoord(r);
                uint64_t cost = group_placement_cost(gids, c);
                if (!found || cost < best_cost) {
                    best_cost = cost;
                    best = c;
                    found = true;
                }
            }
        }

        const uint32_t chosen = grid_.coordToIndex(best);
        for (uint64_t gid : gids) optimized_region[gid] = best;
        region_load[chosen] += static_cast<uint32_t>(gids.size());
    }

    // 6. Wire-delay metrics.
    auto cost_of = [&](const std::unordered_map<uint64_t, RegionCoord>& placement) {
        PlacementCost pc;
        for (const auto& [k, w] : edge_weight) {
            auto ita = placement.find(k.first);
            auto itb = placement.find(k.second);
            if (ita == placement.end() || itb == placement.end()) continue;
            if (ita->second == itb->second) {
                pc.total_delay_ps += static_cast<uint64_t>(w) * grid_.intraDelayPs();
                pc.intra_edges += w;
            } else {
                pc.total_delay_ps += static_cast<uint64_t>(w) * grid_.interDelayPs();
                pc.inter_edges += w;
            }
        }
        return pc;
    };

    const PlacementCost before = cost_of(baseline_region);
    const PlacementCost after  = cost_of(optimized_region);

    result.baseline_wire_delay_ps  = before.total_delay_ps;
    result.optimized_wire_delay_ps = after.total_delay_ps;
    result.edges_intra_before = before.intra_edges;
    result.edges_inter_before = before.inter_edges;
    result.edges_intra_after  = after.intra_edges;
    result.edges_inter_after  = after.inter_edges;

    const uint32_t total_edges = before.intra_edges + before.inter_edges;
    if (total_edges > 0) {
        result.avg_wire_delay_before_ps =
            static_cast<double>(before.total_delay_ps) / total_edges;
        result.avg_wire_delay_after_ps  =
            static_cast<double>(after.total_delay_ps) / total_edges;
    }

    // 7. Publish groups + op-to-region map.
    result.op_to_region = optimized_region;
    result.groups.reserve(group_list.size());
    for (const auto& [root, gids] : group_list) {
        PlacementGroup g;
        g.id = root;
        g.op_ids = gids;
        g.region = optimized_region.at(gids.front());

        for (uint64_t a : gids) {
            auto ait = adj.find(a);
            if (ait == adj.end()) continue;
            for (const auto& [other, w] : ait->second) {
                const bool same =
                    std::find(gids.begin(), gids.end(), other) != gids.end();
                if (same) g.intra_group_edges += w;
                else      g.cross_group_edges += w;
            }
        }
        // Every intra-group edge was counted twice (once from each endpoint).
        g.intra_group_edges /= 2;

        result.groups.push_back(std::move(g));
    }

    // Diagnostic.
    if (after.total_delay_ps < before.total_delay_ps) {
        const double reduction_pct = total_edges > 0
            ? 100.0 * (result.avg_wire_delay_before_ps - result.avg_wire_delay_after_ps)
                    / result.avg_wire_delay_before_ps
            : 0.0;
        result.diagnostic =
            "Physical-aware placement reduced total wire delay from " +
            std::to_string(before.total_delay_ps) + " ps to " +
            std::to_string(after.total_delay_ps) + " ps (" +
            std::to_string(before.inter_edges) + " -> " +
            std::to_string(after.inter_edges) + " inter-region edges; avg " +
            std::to_string(result.avg_wire_delay_before_ps) + " -> " +
            std::to_string(result.avg_wire_delay_after_ps) + " ps/edge, " +
            std::to_string(reduction_pct) + "% reduction).";
    } else {
        result.diagnostic =
            "Physical-aware placement did not improve over baseline.";
    }

    return result;
}

nlohmann::json PhysicalScheduler::toJson(const PhysicalSchedule& ps) const {
    nlohmann::json j;
    j["grid"]["width"]            = ps.grid.width();
    j["grid"]["height"]           = ps.grid.height();
    j["grid"]["num_regions"]      = ps.grid.numRegions();
    j["grid"]["intra_delay_ps"]   = ps.grid.intraDelayPs();
    j["grid"]["inter_delay_ps"]   = ps.grid.interDelayPs();

    j["baseline_wire_delay_ps"]   = ps.baseline_wire_delay_ps;
    j["optimized_wire_delay_ps"]  = ps.optimized_wire_delay_ps;
    j["edges_intra_before"]       = ps.edges_intra_before;
    j["edges_inter_before"]       = ps.edges_inter_before;
    j["edges_intra_after"]        = ps.edges_intra_after;
    j["edges_inter_after"]        = ps.edges_inter_after;
    j["avg_wire_delay_before_ps"] = ps.avg_wire_delay_before_ps;
    j["avg_wire_delay_after_ps"]  = ps.avg_wire_delay_after_ps;
    j["diagnostic"]               = ps.diagnostic;

    j["groups"] = nlohmann::json::array();
    for (const auto& g : ps.groups) {
        nlohmann::json jg;
        jg["id"]                = g.id;
        jg["op_ids"]            = g.op_ids;
        jg["region"]["x"]       = g.region.x;
        jg["region"]["y"]       = g.region.y;
        jg["intra_group_edges"] = g.intra_group_edges;
        jg["cross_group_edges"] = g.cross_group_edges;
        j["groups"].push_back(std::move(jg));
    }
    return j;
}

} // namespace chronosynth::physical
