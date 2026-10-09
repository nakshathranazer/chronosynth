#ifndef CHRONOSYNTH_ARBITRATION_CHANNEL_BUSY_H
#define CHRONOSYNTH_ARBITRATION_CHANNEL_BUSY_H

#include "chronosynth/scheduling/scheduler.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::arbitration {

// ---------------------------------------------------------------------
// Task 35 – Resource arbitration with channel_busy bitmask.
//
// Two enforcement points:
//   * compile time  – ResourceArbitrator::validateSchedule() refuses any
//                     schedule where two requests overlap on one channel.
//   * runtime       – ChannelBusyMask is the software model of the HW
//                     register the RTL actually consults.  If the compiler
//                     is wrong, the hardware still refuses to grant.
//
// The bitmask is 64 bits wide (one bit per channel).  The emitted RTL
// uses the same width so the model and the hardware agree bit-for-bit.
// ---------------------------------------------------------------------

class ChannelBusyMask {
public:
    static constexpr uint32_t NUM_CHANNELS = 64;

    ChannelBusyMask() = default;
    explicit ChannelBusyMask(uint64_t initial_bits) : bits_(initial_bits) {}

    // Throws std::out_of_range if channel >= NUM_CHANNELS.
    void set(uint32_t channel);
    void clear(uint32_t channel);

    void clearAll() { bits_ = 0; }
    void setAll()   { bits_ = ~uint64_t{0}; }

    bool isBusy(uint32_t channel) const;   // throws on out-of-range
    bool anyBusy() const { return bits_ != 0; }
    bool allFree() const { return bits_ == 0; }

    // Lowest-index free channel in [from, 63]; -1 if none.
    int findFirstFree(uint32_t from = 0) const;
    // Highest-index free channel in [0, from]; -1 if none.
    int findLastFree(uint32_t from = ChannelBusyMask::NUM_CHANNELS - 1) const;
    // Lowest-index busy channel in [from, 63]; -1 if none.
    int findFirstBusy(uint32_t from = 0) const;

    uint32_t countBusy() const;
    uint32_t countFree(uint32_t total_channels) const;

    uint64_t raw() const { return bits_; }

private:
    uint64_t bits_ = 0;
};

// A single op's request for one channel.
struct ResourceRequest {
    uint64_t op_id         = 0;
    uint32_t channel       = 0;
    uint64_t start_time_ns = 0;
    uint64_t duration_ns   = 0;

    uint64_t end_time_ns() const { return start_time_ns + duration_ns; }
};

struct ConflictReport {
    bool        has_conflict     = false;
    uint64_t    op_a             = 0;
    uint64_t    op_b             = 0;
    uint32_t    channel          = 0;
    uint64_t    overlap_start_ns = 0;
    uint64_t    overlap_end_ns   = 0;
    std::string diagnostic;
};

struct GrantEvent {
    uint64_t op_id;
    uint32_t channel;
    uint64_t requested_at_ns;
    uint64_t granted_at_ns;
    uint64_t released_at_ns;
    bool     hardware_blocked;   // true iff the first attempt was refused
};

struct SimulationReport {
    std::vector<GrantEvent> grants;
    uint32_t hardware_block_count = 0;
    uint64_t simulated_until_ns   = 0;
};

class ResourceArbitrator {
public:
    // num_channels must be in [1, 64].
    explicit ResourceArbitrator(uint32_t num_channels);

    uint32_t numChannels() const { return num_channels_; }

    // Compile-time validation.  No two requests share a channel within
    // their [start, start+duration) window, and every channel index is
    // in range, and every duration is > 0.
    ConflictReport validateSchedule(
        const std::vector<ResourceRequest>& reqs) const;

    // Runtime simulation with the busy mask.  If the compiler was right,
    // hardware_block_count == 0.  If it wasn't, the mask defers the
    // offending grant to the next clock tick and counts the block.
    SimulationReport simulate(std::vector<ResourceRequest> reqs,
                              uint64_t clock_period_ns) const;

    nlohmann::json toJson(const ConflictReport& r) const;
    nlohmann::json toJson(const SimulationReport& r) const;

private:
    uint32_t num_channels_;
};

// Convenience bridge: build ResourceRequests from an existing
// scheduling::Operation vector + Schedule.  Caller supplies the
// resource-name -> channel-index mapping.
std::vector<ResourceRequest> requestsFromSchedule(
    const std::vector<scheduling::Operation>& ops,
    const scheduling::Schedule& sched,
    const std::unordered_map<std::string, uint32_t>& resource_to_channel);

// ---------------------------------------------------------------------
// SystemVerilog emission.
//
// There is ONE description of the arbiter logic, emitted by
// emitBusyMaskArbiterBodySV().  It is a sequence of statements that
// reference these signals, which the *caller* must declare in the
// enclosing module scope with matching widths:
//
//     logic [N-1:0] req;             // one bit per channel
//     logic [N-1:0] release;         // pulse to free a granted channel
//     logic [N-1:0] channel_busy;    // register; held while granted
//     logic [N-1:0] grant;           // one-hot; set by the encoder
//     logic         conflict_stall;  // 1 if req overlaps channel_busy
//     logic [N-1:0] eligible;        // scratch; req & ~channel_busy
//
// emitBusyMaskArbiterSV() wraps that body in a self-contained module,
// so the standalone-arbiter and inline-in-another-module cases share
// the same logic exactly.
// ---------------------------------------------------------------------
std::string emitBusyMaskArbiterBodySV(uint32_t num_channels);

std::string emitBusyMaskArbiterSV(uint32_t num_channels,
                                  const std::string& module_prefix = "chronosynth");

} // namespace chronosynth::arbitration

#endif
