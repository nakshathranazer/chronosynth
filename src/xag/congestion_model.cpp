#include "chronosynth/xag/congestion_model.h"
#include <mockturtle/views/depth_view.hpp>
#include <unordered_map>
#include <set>

namespace chronosynth::xag {

CongestionMetrics compute_congestion_metrics(const mockturtle::xag_network& xag) {
    CongestionMetrics metrics;
    metrics.fanout_penalty = 0.0;
    metrics.avg_manhattan_distance = 0.0;
    metrics.memory_port_penalty = 0.0;

    // 1. Fanout penalty (sum of (fanout - 1) for each gate)
    xag.foreach_node([&](auto node) {
        if (xag.is_constant(node) || xag.is_pi(node)) return;
        uint32_t fanout = xag.fanout_size(node);
        if (fanout > 1) metrics.fanout_penalty += (fanout - 1);
    });

    // 2. Manhattan distance approximation: average absolute level difference between fanin and fanout
    mockturtle::depth_view depth{xag};
    double total_dist = 0.0;
    uint32_t edge_count = 0;
    xag.foreach_node([&](auto node) {
        if (xag.is_constant(node) || xag.is_pi(node)) return;
        xag.foreach_fanin(node, [&](auto const& fanin) {
            auto child = xag.get_node(fanin);
            if (xag.is_constant(child) || xag.is_pi(child)) return;
            int d_child = depth.level(child);
            int d_node = depth.level(node);
            total_dist += std::abs(d_child - d_node);
            edge_count++;
        });
    });
    if (edge_count > 0) metrics.avg_manhattan_distance = total_dist / edge_count;

    // 3. Memory port arbitration: count nodes that have multiple fanouts at the same depth level
    //    (potential read-after-write/write-after-read conflicts)
    std::unordered_map<int, std::set<mockturtle::xag_network::node>> nodes_at_level;
    xag.foreach_node([&](auto node) {
        if (xag.is_constant(node) || xag.is_pi(node)) return;
        int lvl = depth.level(node);
        nodes_at_level[lvl].insert(node);
    });
    for (const auto& [lvl, nodes] : nodes_at_level) {
        if (nodes.size() > 1) {
            // For each pair of nodes at the same level, add a penalty (quadratic // linear approximation)
            metrics.memory_port_penalty += (nodes.size() - 1);
        }
    }

    return metrics;
}

} // namespace chronosynth::xag
