#include "chronosynth/xag/path_compression.h"
#include <mockturtle/networks/xag.hpp>
#include <mockturtle/views/depth_view.hpp>
#include <unordered_map>
#include <vector>
#include <algorithm>

using namespace mockturtle;

namespace chronosynth::xag {

// Collect all XOR operands as signals, preserving complements and duplicates.
static void collect_xor_operands(const xag_network& xag, signal<xag_network> s,
                                 std::vector<signal<xag_network>>& operands) {
    auto node = xag.get_node(s);
    if (xag.is_constant(node) || xag.is_pi(node)) {
        operands.push_back(s);
        return;
    }
    if (xag.is_xor(node)) {
        auto c0 = xag.get_child(node, 0);
        auto c1 = xag.get_child(node, 1);
        collect_xor_operands(xag, c0, operands);
        collect_xor_operands(xag, c1, operands);
    } else {
        operands.push_back(s);
    }
}

// Rebuild a balanced XOR tree, copying only needed nodes.
static xag_network rebuild_xor_tree(const xag_network& orig,
                                    std::vector<signal<xag_network>> operands) {
    xag_network net;
    std::unordered_map<uint32_t, signal<xag_network>> signal_map;
    std::function<signal<xag_network>(signal<xag_network>)> copy_signal =
        [&](signal<xag_network> s) -> signal<xag_network> {
            auto n = orig.get_node(s);
            if (signal_map.find(n) != signal_map.end())
                return signal_map[n];
            if (orig.is_constant(n)) {
                signal_map[n] = net.get_constant(orig.constant_value(n));
            } else if (orig.is_pi(n)) {
                signal_map[n] = net.create_pi();
            } else {
                auto c0 = orig.get_child(n, 0);
                auto c1 = orig.get_child(n, 1);
                auto nc0 = copy_signal(c0);
                auto nc1 = copy_signal(c1);
                if (orig.is_and(n))
                    signal_map[n] = net.create_and(nc0, nc1);
                else if (orig.is_xor(n))
                    signal_map[n] = net.create_xor(nc0, nc1);
            }
            if (orig.is_complemented(s))
                signal_map[n] = !signal_map[n];
            return signal_map[n];
        };

    std::vector<signal<xag_network>> new_operands;
    for (auto s : operands) new_operands.push_back(copy_signal(s));

    while (new_operands.size() > 1) {
        std::vector<signal<xag_network>> next;
        for (size_t i = 0; i < new_operands.size(); i += 2) {
            if (i+1 < new_operands.size())
                next.push_back(net.create_xor(new_operands[i], new_operands[i+1]));
            else
                next.push_back(new_operands[i]);
        }
        new_operands.swap(next);
    }
    net.create_po(new_operands[0]);
    return net;
}

xag_network xag_path_compression(const xag_network& xag) {
    if (xag.num_pos() == 0) return xag;
    auto po = xag.get_node(xag.make_signal(xag.get_po(0)));
    if (!xag.is_xor(po)) return xag;
    std::vector<signal<xag_network>> operands;
    collect_xor_operands(xag, xag.make_signal(po), operands);
    return rebuild_xor_tree(xag, operands);
}

} // namespace chronosynth::xag
