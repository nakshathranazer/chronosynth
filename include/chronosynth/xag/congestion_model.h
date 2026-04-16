#ifndef CHRONOSYNTH_XAG_CONGESTION_MODEL_H
#define CHRONOSYNTH_XAG_CONGESTION_MODEL_H

#include <mockturtle/networks/xag.hpp>

namespace chronosynth::xag {

struct CongestionMetrics {
    double fanout_penalty;          // sum of (fanout-1) over all gates
    double avg_manhattan_distance;   // average topological distance between fanin/fanout pairs
    double memory_port_penalty;      // penalty for read-after-write/write-after-read conflicts
};

// Compute routing congestion and memory port arbitration metrics
CongestionMetrics compute_congestion_metrics(const mockturtle::xag_network& xag);

} // namespace chronosynth::xag

#endif
