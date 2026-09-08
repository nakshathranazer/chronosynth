#include "chronosynth/xag/path_compression.h"
#include <mockturtle/views/topo_view.hpp>
#include <mockturtle/algorithms/cleanup.hpp>
#include <unordered_map>
#include <vector>
#include <queue>

namespace chronosynth::xag {

static void collect_xor_signals(const mockturtle::xag_network& xag,
                                mockturtle::xag_network::signal sig,
                                std::vector<mockturtle::xag_network::signal>& signals) {
    auto node = xag.get_node(sig);
    if (!xag.is_xor(node)) {
        signals.push_back(sig);
        return;
    }
    xag.foreach_fanin(node, [&](auto const& f) {
        collect_xor_signals(xag, f, signals);
    });
}

static mockturtle::xag_network::signal build_balanced_xor_tree(
    mockturtle::xag_network& new_xag,
    const std::vector<mockturtle::xag_network::signal>& signals) {
    if (signals.empty()) return new_xag.get_constant(false);
    if (signals.size() == 1) return signals[0];

    std::queue<mockturtle::xag_network::signal> q;
    for (auto sig : signals) q.push(sig);

    while (q.size() > 1) {
        auto a = q.front(); q.pop();
        auto b = q.front(); q.pop();
        q.push(new_xag.create_xor(a, b));
    }
    return q.front();
}

mockturtle::xag_network xag_path_compression(const mockturtle::xag_network& xag) {
    mockturtle::xag_network new_xag;
    std::unordered_map<mockturtle::xag_network::node, mockturtle::xag_network::signal> old_to_new;

    xag.foreach_pi([&](auto node) {
        old_to_new[node] = new_xag.create_pi();
    });

    old_to_new[xag.get_node(xag.get_constant(false))] = new_xag.get_constant(false);
    old_to_new[xag.get_node(xag.get_constant(true))]  = new_xag.get_constant(true);

    mockturtle::topo_view topo{xag};
    topo.foreach_node([&](auto node) {
        if (xag.is_constant(node) || xag.is_pi(node)) return;

        if (xag.is_and(node)) {
            std::vector<mockturtle::xag_network::signal> children;
            xag.foreach_fanin(node, [&](auto const& f) {
                auto child_node = xag.get_node(f);
                auto new_sig = old_to_new[child_node];
                if (xag.is_complemented(f)) new_sig = !new_sig;
                children.push_back(new_sig);
            });
            auto new_sig = new_xag.create_and(children[0], children[1]);
            for (size_t i = 2; i < children.size(); ++i)
                new_sig = new_xag.create_and(new_sig, children[i]);
            old_to_new[node] = new_sig;
        }
        else if (xag.is_xor(node)) {
            std::vector<mockturtle::xag_network::signal> flat_signals;
            xag.foreach_fanin(node, [&](auto const& f) {
                collect_xor_signals(xag, f, flat_signals);
            });

            std::vector<mockturtle::xag_network::signal> mapped_signals;
            for (auto sig : flat_signals) {
                auto child_node = xag.get_node(sig);
                auto new_sig = old_to_new[child_node];
                if (xag.is_complemented(sig)) new_sig = !new_sig;
                mapped_signals.push_back(new_sig);
            }

            old_to_new[node] = build_balanced_xor_tree(new_xag, mapped_signals);
        }
    });

    xag.foreach_po([&](auto const& po) {
        auto node = xag.get_node(po);
        auto new_sig = old_to_new[node];
        if (xag.is_complemented(po)) new_sig = !new_sig;
        new_xag.create_po(new_sig);
    });

    return mockturtle::cleanup_dangling(new_xag);
}

} // namespace chronosynth::xag
