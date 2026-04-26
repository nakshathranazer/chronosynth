#include "chronosynth/xag/path_compression.h"
#include <mockturtle/views/topo_view.hpp>
#include <mockturtle/algorithms/cleanup.hpp>
#include <unordered_map>
#include <vector>

namespace chronosynth::xag {

mockturtle::xag_network xag_path_compression(const mockturtle::xag_network& xag) {
    mockturtle::xag_network new_xag;
    std::unordered_map<mockturtle::xag_network::node, mockturtle::xag_network::signal> old_to_new;

    // Copy primary inputs
    xag.foreach_pi([&](auto node) {
        auto new_sig = new_xag.create_pi();
        old_to_new[node] = new_sig;
    });

    // Constants
    auto const0 = new_xag.get_constant(false);
    old_to_new[xag.get_node(xag.get_constant(false))] = const0;
    auto const1 = new_xag.get_constant(true);
    old_to_new[xag.get_node(xag.get_constant(true))] = const1;

    // Process nodes in topological order
    mockturtle::topo_view topo{xag};
    topo.foreach_node([&](auto node) {
        if (xag.is_constant(node) || xag.is_pi(node)) return;

        // For AND nodes: simple copy
        if (xag.is_and(node)) {
            std::vector<mockturtle::xag_network::signal> children;
            xag.foreach_fanin(node, [&](auto const& f) {
                auto child_node = xag.get_node(f);
                auto new_sig = old_to_new[child_node];
                if (xag.is_complemented(f)) new_sig = !new_sig;
                children.push_back(new_sig);
            });
            // Build binary AND tree
            auto new_sig = new_xag.create_and(children[0], children[1]);
            for (size_t i = 2; i < children.size(); ++i) {
                new_sig = new_xag.create_and(new_sig, children[i]);
            }
            old_to_new[node] = new_sig;
        }
        // For XOR nodes: flatten chain
        else if (xag.is_xor(node)) {
            // Collect all leaf signals under this XOR (ignoring intermediate XORs)
            std::vector<mockturtle::xag_network::signal> leaf_signals;
            std::vector<mockturtle::xag_network::node> stack;
            stack.push_back(node);
            while (!stack.empty()) {
                auto cur = stack.back();
                stack.pop_back();
                if (xag.is_xor(cur)) {
                    xag.foreach_fanin(cur, [&](auto const& f) {
                        auto child_node = xag.get_node(f);
                        // If the child is also an XOR, add it to stack; otherwise collect leaf.
                        if (xag.is_xor(child_node)) {
                            stack.push_back(child_node);
                        } else {
                            auto new_sig = old_to_new[child_node];
                            if (xag.is_complemented(f)) new_sig = !new_sig;
                            leaf_signals.push_back(new_sig);
                        }
                    });
                } else {
                    // Not XOR? Should not happen because only pushing of XOR nodes is expected.
                }
            }
            // XOR all leaf signals
            if (leaf_signals.empty()) {
                old_to_new[node] = const0;
            } else {
                auto new_sig = leaf_signals[0];
                for (size_t i = 1; i < leaf_signals.size(); ++i) {
                    new_sig = new_xag.create_xor(new_sig, leaf_signals[i]);
                }
                old_to_new[node] = new_sig;
            }
        }
    });

    // Create primary outputs
    xag.foreach_po([&](auto const& po) {
        auto node = xag.get_node(po);
        auto new_sig = old_to_new[node];
        if (xag.is_complemented(po)) new_sig = !new_sig;
        new_xag.create_po(new_sig);
    });

    return mockturtle::cleanup_dangling(new_xag);
}

} // namespace chronosynth::xag
