#ifndef CHRONOSYNTH_XAG_FEEDFORWARD_DETECTOR_H
#define CHRONOSYNTH_XAG_FEEDFORWARD_DETECTOR_H

#include <mockturtle/networks/xag.hpp>
#include <vector>
#include <set>
#include <cstdint>

namespace chronosynth::xag {

// Extracts the truth table of a node as a 64-bit word (max 6 inputs)
uint64_t compute_node_truth_table(const mockturtle::xag_network& xag,
                                  mockturtle::xag_network::node n,
                                  uint32_t num_inputs);

// Returns a set of nodes that depend (transitively) on any of the measurement inputs.
// measurement_input_indices: list of primary input indices (0‑based) that carry measurement results.
std::set<mockturtle::xag_network::node> find_nodes_dependent_on_measurements(
    const mockturtle::xag_network& xag,
    const std::vector<uint32_t>& measurement_input_indices);

// Returns a set of nodes that belong to feedforward regions (nodes that are not part of any feedback loop).
// In acyclic XAG, this is simply all nodes that depend on measurements.
std::set<mockturtle::xag_network::node> find_feedforward_regions(
    const mockturtle::xag_network& xag,
    const std::vector<uint32_t>& measurement_input_indices);

} // namespace chronosynth::xag

#endif
