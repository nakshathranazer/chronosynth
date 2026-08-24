#include "chronosynth/xag/feedforward_detector.h"
#include <mockturtle/views/topo_view.hpp>
#include <mockturtle/views/fanout_view.hpp>
#include <kitty/dynamic_truth_table.hpp>
#include <kitty/constructors.hpp>
#include <unordered_map>
#include <queue>
#include <set>
#include <algorithm>

namespace chronosynth::xag {

uint64_t compute_node_truth_table(const mockturtle::xag_network& xag,
                                  mockturtle::xag_network::node n,
                                  uint32_t num_inputs) {
    std::unordered_map<mockturtle::xag_network::node, kitty::dynamic_truth_table> node_values;

    // Constants
    auto const0 = xag.get_node(xag.get_constant(false));
    kitty::dynamic_truth_table const0_tt(num_inputs);
    node_values[const0] = const0_tt;

    auto const1 = xag.get_node(xag.get_constant(true));
    kitty::dynamic_truth_table const1_tt(num_inputs);
    for (uint32_t i = 0; i < (1u << num_inputs); ++i) {
        kitty::set_bit(const1_tt, i);
    }
    node_values[const1] = const1_tt;

    // Primary inputs
    uint32_t pi_index = 0;
    xag.foreach_pi([&](auto pi) {
        kitty::dynamic_truth_table pi_tt(num_inputs);
        for (uint32_t input = 0; input < (1u << num_inputs); ++input) {
            if ((input >> pi_index) & 1) {
                kitty::set_bit(pi_tt, input);
            }
        }
        node_values[pi] = pi_tt;
        pi_index++;
    });

    // Process gates in topological order
    mockturtle::topo_view topo{xag};
    topo.foreach_node([&](auto node) {
        if (xag.is_constant(node) || xag.is_pi(node)) return;

        std::vector<kitty::dynamic_truth_table> fanin_tts;
        xag.foreach_fanin(node, [&](auto const& fanin) {
            auto child_node = xag.get_node(fanin);
            auto tt = node_values[child_node];
            if (xag.is_complemented(fanin)) {
                kitty::dynamic_truth_table comp_tt(num_inputs);
                for (uint32_t i = 0; i < (1u << num_inputs); ++i) {
                    if (kitty::get_bit(tt, i)) {
                        kitty::clear_bit(comp_tt, i);
                    } else {
                        kitty::set_bit(comp_tt, i);
                    }
                }
                tt = comp_tt;
            }
            fanin_tts.push_back(tt);
        });

        kitty::dynamic_truth_table result_tt(num_inputs);
        if (xag.is_and(node)) {
            for (uint32_t i = 0; i < (1u << num_inputs); ++i) {
                bool val = true;
                for (const auto& tt : fanin_tts) {
                    if (!kitty::get_bit(tt, i)) { val = false; break; }
                }
                if (val) kitty::set_bit(result_tt, i);
            }
        } else if (xag.is_xor(node)) {
            for (uint32_t i = 0; i < (1u << num_inputs); ++i) {
                bool val = false;
                for (const auto& tt : fanin_tts) {
                    val ^= kitty::get_bit(tt, i);
                }
                if (val) kitty::set_bit(result_tt, i);
            }
        }
        node_values[node] = result_tt;
    });

    auto it = node_values.find(n);
    if (it == node_values.end()) return 0;
    const auto& tt = it->second;
    uint64_t word = 0;
    for (uint32_t i = 0; i < (1u << num_inputs); ++i) {
        if (kitty::get_bit(tt, i)) word |= (1ull << i);
    }
    return word;
}

std::set<mockturtle::xag_network::node> find_nodes_dependent_on_measurements(
    const mockturtle::xag_network& xag,
    const std::vector<uint32_t>& measurement_input_indices) {
    std::set<mockturtle::xag_network::node> dependent;
    std::queue<mockturtle::xag_network::node> queue;

    // Seed with measurement PIs
    uint32_t pi_idx = 0;
    xag.foreach_pi([&](auto pi) {
        if (std::find(measurement_input_indices.begin(), measurement_input_indices.end(), pi_idx) != measurement_input_indices.end()) {
            dependent.insert(pi);
            queue.push(pi);
        }
        pi_idx++;
    });

    // Use fanout_view to iterate fanouts
    mockturtle::fanout_view fanout{xag};
    while (!queue.empty()) {
        auto n = queue.front(); queue.pop();
        fanout.foreach_fanout(n, [&](auto const& fanout_sig) {
            // In this mockturtle version, fanout_sig is a node (not a signal)
            auto fn = fanout_sig;
            if (dependent.insert(fn).second) {
                queue.push(fn);
            }
        });
    }

    return dependent;
}

std::set<mockturtle::xag_network::node> find_feedforward_regions(
    const mockturtle::xag_network& xag,
    const std::vector<uint32_t>& measurement_input_indices) {
    return find_nodes_dependent_on_measurements(xag, measurement_input_indices);
}

} // namespace chronosynth::xag
