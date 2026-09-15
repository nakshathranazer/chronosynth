#ifndef CHRONOSYNTH_MULTIFPGA_INTER_FPGA_LINK_H
#define CHRONOSYNTH_MULTIFPGA_INTER_FPGA_LINK_H

#include <cstdint>
#include <deque>
#include <stdexcept>
#include <string>
#include <vector>

namespace chronosynth::multifpga {

struct SyndromePacket {
    uint32_t syndrome_bits = 0;
    uint32_t timestamp_ns  = 0;
};

inline uint64_t packSyndromePacket(const SyndromePacket& p) {
    return (static_cast<uint64_t>(p.timestamp_ns) << 32) |
           static_cast<uint64_t>(p.syndrome_bits);
}

inline SyndromePacket unpackSyndromePacket(uint64_t v) {
    SyndromePacket p;
    p.syndrome_bits = static_cast<uint32_t>(v & 0xFFFFFFFFULL);
    p.timestamp_ns  = static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFULL);
    return p;
}

struct LinkMetrics {
    uint64_t transfers_sent          = 0;
    uint64_t transfers_received      = 0;
    uint64_t cycles_blocked_on_ready = 0;
    uint64_t cycles_blocked_on_full  = 0;  // NEW: buffer full
    uint64_t cycles_idle             = 0;
};

// Cycle-accurate valid/ready handshake with an elastic buffer.
//
// Occupancy = in_flight_.size() + (sink_valid_ ? 1 : 0).
// A new transfer is accepted only when occupancy < capacity_.
class InterFPGALink {
public:
    explicit InterFPGALink(uint32_t latency_cycles = 10,
                           uint64_t clock_period_ns = 1,
                           uint32_t capacity = 1)
        : latency_cycles_(latency_cycles),
          clock_period_ns_(clock_period_ns),
          capacity_(capacity) {
        if (latency_cycles_ == 0)
            throw std::invalid_argument("InterFPGALink latency must be > 0");
        if (clock_period_ns_ == 0)
            throw std::invalid_argument("InterFPGALink clock_period_ns must be > 0");
        if (capacity_ == 0)
            throw std::invalid_argument("InterFPGALink capacity must be > 0");
    }

    void step(bool src_valid, uint64_t payload, bool dst_ready);

    bool     sinkValid()         const { return sink_valid_; }
    uint64_t sinkPayload()       const { return sink_payload_; }
    bool     acceptedThisCycle() const { return accepted_this_cycle_; }

    uint32_t latencyCycles()     const { return latency_cycles_; }
    uint64_t clockPeriodNs()     const { return clock_period_ns_; }
    uint64_t latencyNs()         const { return latency_cycles_ * clock_period_ns_; }
    uint32_t capacity()          const { return capacity_; }
    const LinkMetrics& metrics() const { return metrics_; }
    void resetMetrics() { metrics_ = LinkMetrics{}; }

private:
    struct InFlight {
        uint64_t payload;
        uint32_t remaining;
    };

    uint32_t latency_cycles_;
    uint64_t clock_period_ns_;
    uint32_t capacity_;
    std::deque<InFlight> in_flight_;
    bool     sink_valid_  = false;
    uint64_t sink_payload_ = 0;
    bool     accepted_this_cycle_ = false;
    LinkMetrics metrics_{};
};

} // namespace chronosynth::multifpga

#endif
