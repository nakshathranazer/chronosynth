#include "chronosynth/xag/feedforward_detector.h"
#include <mockturtle/views/topo_view.hpp>
#include <unordered_map>
#include <algorithm>
#include <set>

namespace chronosynth::xag {

uint64_t compute_node_truth_table(const mockturtle::xag_network&, mockturtle::xag_network::node, uint32_t) {
    return 0; // stub
}

std::set<mockturtle::xag_network::node> find_nodes_dependent_on_measurements(
    const mockturtle::xag_network& xag,
    const std::vector<uint32_t>& measurement_input_indices) {
    
    std::vector<bool> is_meas_pi(xag.num_pis(), false);
    for (auto idx : measurement_input_indices) {
        if (idx < xag.num_pis()) is_meas_pi[idx] = true;
    }
    
    mockturtle::topo_view topo{xag};
    std::set<mockturtle::xag_network::node> dependent;
    std::unordered_map<mockturtle::xag_network::node, bool> depends_on_meas;
    
    topo.foreach_node([&](auto node) {
        if (xag.is_constant(node)) {
            depends_on_meas[node] = false;
            return;
        }
        if (xag.is_pi(node)) {
            uint32_t index = xag.node_to_index(node);
            bool is_meas = std::find(measurement_input_indices.begin(),
                                     measurement_input_indices.end(),
                                     index) != measurement_input_indices.end();
            depends_on_meas[node] = is_meas;
            if (is_meas) dependent.insert(node);
            return;
        }
        bool dep = false;
        xag.foreach_fanin(node, [&](auto const& fanin) {
            auto child = xag.get_node(fanin);
            if (depends_on_meas[child]) dep = true;
        });
        depends_on_meas[node] = dep;
        if (dep) dependent.insert(node);
    });
    return dependent;
}

std::set<mockturtle::xag_network::node> find_feedforward_regions(
    const mockturtle::xag_network& xag,
    const std::vector<uint32_t>& measurement_input_indices) {
    return find_nodes_dependent_on_measurements(xag, measurement_input_indices);
}

} // namespace chronosynth::xag
