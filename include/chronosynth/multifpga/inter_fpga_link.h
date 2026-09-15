#ifndef CHRONOSYNTH_MULTIFPGA_INTER_FPGA_LINK_H
#define CHRONOSYNTH_MULTIFPGA_INTER_FPGA_LINK_H

#include <cstdint>
#include <deque>
#include <stdexcept>
#include <string>
#include <vector>

namespace chronosynth::multifpga {

// ---------------------------------------------------------------------
// 64-bit payload packing: syndrome bits (low 32) + timestamp (high 32).
// For distance-5 surface code, only 24 syndrome bits are actually used;
// the upper 8 bits of the syndrome field are reserved for future growth.
// ---------------------------------------------------------------------
struct SyndromePacket {
    uint32_t syndrome_bits = 0;  // 24 used today for d=5
    uint32_t timestamp_ns  = 0;  // 0 .. ~1us typical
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

// ---------------------------------------------------------------------
// Link metrics (accumulated across ticks).
// ---------------------------------------------------------------------
struct LinkMetrics {
    uint64_t transfers_sent          = 0;
    uint64_t transfers_received      = 0;
    uint64_t cycles_blocked_on_ready = 0;  // source had data, sink wasn't ready
    uint64_t cycles_idle             = 0;  // link did nothing this cycle
};

// ---------------------------------------------------------------------
// Cycle-accurate model of a 64-bit valid/ready handshake link.
//
// Protocol: on each cycle, the source presents valid + payload; the sink
// presents ready. If both are high and the link has capacity (no in-flight
// transfer AND sink is not full), the payload is latched into the link's
// in-flight queue with `latency_cycles` remaining. Each subsequent tick
// decrements the counter; when it reaches zero, the payload is presented
// at the sink. The sink clears on the cycle after a successful handshake.
// ---------------------------------------------------------------------
class InterFPGALink {
public:
    explicit InterFPGALink(uint32_t latency_cycles = 10)
        : latency_cycles_(latency_cycles) {
        if (latency_cycles_ == 0)
            throw std::invalid_argument("InterFPGALink latency must be > 0");
    }

    // Advance one clock cycle given the source/destination signals.
    //   src_valid : source is presenting a payload this cycle
    //   payload   : the 64-bit value presented by the source (ignored if !src_valid)
    //   dst_ready : destination can accept a payload this cycle
    void step(bool src_valid, uint64_t payload, bool dst_ready);

    // Observers (valid after step()).
    bool sinkValid() const { return sink_valid_; }
    uint64_t sinkPayload() const { return sink_payload_; }
    bool acceptedThisCycle() const { return accepted_this_cycle_; }

    // Config / introspection.
    uint32_t latencyCycles() const { return latency_cycles_; }
    const LinkMetrics& metrics() const { return metrics_; }
    void resetMetrics() { metrics_ = LinkMetrics{}; }

private:
    struct InFlight {
        uint64_t payload;
        uint32_t remaining;
    };

    uint32_t latency_cycles_;
    std::deque<InFlight> in_flight_;
    bool     sink_valid_  = false;
    uint64_t sink_payload_ = 0;
    bool     accepted_this_cycle_ = false;
    LinkMetrics metrics_{};
};

} // namespace chronosynth::multifpga

#endif
