#include "chronosynth/arbitration/channel_busy.h"

#include <algorithm>
#include <sstream>
#include <stdexcept>

namespace chronosynth::arbitration {

// ---------------------------------------------------------------------
// ChannelBusyMask
// ---------------------------------------------------------------------
static void check_channel(uint32_t ch, const char* who) {
    if (ch >= ChannelBusyMask::NUM_CHANNELS) {
        throw std::out_of_range(std::string(who)
            + ": channel " + std::to_string(ch)
            + " >= NUM_CHANNELS " + std::to_string(ChannelBusyMask::NUM_CHANNELS));
    }
}

void ChannelBusyMask::set(uint32_t channel) {
    check_channel(channel, "ChannelBusyMask::set");
    bits_ |= (uint64_t{1} << channel);
}

void ChannelBusyMask::clear(uint32_t channel) {
    check_channel(channel, "ChannelBusyMask::clear");
    bits_ &= ~(uint64_t{1} << channel);
}

bool ChannelBusyMask::isBusy(uint32_t channel) const {
    check_channel(channel, "ChannelBusyMask::isBusy");
    return (bits_ & (uint64_t{1} << channel)) != 0;
}

int ChannelBusyMask::findFirstFree(uint32_t from) const {
    if (from >= NUM_CHANNELS) return -1;
    const uint64_t free_bits = ~bits_;
    // Mask off bits below `from`.
    const uint64_t mask = (from == 0)
                        ? ~uint64_t{0}
                        : (~uint64_t{0} << from);
    const uint64_t candidates = free_bits & mask;
    if (candidates == 0) return -1;
    return static_cast<int>(__builtin_ctzll(candidates));
}

int ChannelBusyMask::findLastFree(uint32_t from) const {
    if (from >= NUM_CHANNELS) from = NUM_CHANNELS - 1;
    const uint64_t free_bits = ~bits_;
    // Keep only bits [0, from].
    const uint64_t mask = (from == NUM_CHANNELS - 1)
                        ? ~uint64_t{0}
                        : ((uint64_t{1} << (from + 1)) - 1);
    const uint64_t candidates = free_bits & mask;
    if (candidates == 0) return -1;
    return 63 - static_cast<int>(__builtin_clzll(candidates));
}

int ChannelBusyMask::findFirstBusy(uint32_t from) const {
    if (from >= NUM_CHANNELS) return -1;
    const uint64_t mask = (from == 0)
                        ? ~uint64_t{0}
                        : (~uint64_t{0} << from);
    const uint64_t candidates = bits_ & mask;
    if (candidates == 0) return -1;
    return static_cast<int>(__builtin_ctzll(candidates));
}

uint32_t ChannelBusyMask::countBusy() const {
    return static_cast<uint32_t>(__builtin_popcountll(bits_));
}

uint32_t ChannelBusyMask::countFree(uint32_t total_channels) const {
    if (total_channels > NUM_CHANNELS) total_channels = NUM_CHANNELS;
    return total_channels - countBusy();
}

// ---------------------------------------------------------------------
// ResourceArbitrator
// ---------------------------------------------------------------------
ResourceArbitrator::ResourceArbitrator(uint32_t num_channels)
    : num_channels_(num_channels)
{
    if (num_channels_ == 0)
        throw std::invalid_argument("ResourceArbitrator: num_channels must be > 0");
    if (num_channels_ > ChannelBusyMask::NUM_CHANNELS)
        throw std::invalid_argument("ResourceArbitrator: num_channels must be <= 64");
}

ConflictReport ResourceArbitrator::validateSchedule(
    const std::vector<ResourceRequest>& reqs) const
{
    ConflictReport rep;

    // Single-request sanity: channel in range, positive duration.
    for (const auto& r : reqs) {
        if (r.channel >= num_channels_) {
            rep.has_conflict = true;
            rep.op_a    = r.op_id;
            rep.channel = r.channel;
            rep.diagnostic = "Op " + std::to_string(r.op_id)
                + " requests channel " + std::to_string(r.channel)
                + " but only " + std::to_string(num_channels_)
                + " channels exist.";
            return rep;
        }
        if (r.duration_ns == 0) {
            rep.has_conflict = true;
            rep.op_a    = r.op_id;
            rep.channel = r.channel;
            rep.diagnostic = "Op " + std::to_string(r.op_id)
                + " has zero duration on channel " + std::to_string(r.channel)
                + " (cannot be arbitrated).";
            return rep;
        }
    }

    // Pairwise overlap check on the same channel.
    for (std::size_t i = 0; i < reqs.size(); ++i) {
        for (std::size_t j = i + 1; j < reqs.size(); ++j) {
            if (reqs[i].channel != reqs[j].channel) continue;

            const uint64_t a_lo = reqs[i].start_time_ns;
            const uint64_t a_hi = reqs[i].end_time_ns();
            const uint64_t b_lo = reqs[j].start_time_ns;
            const uint64_t b_hi = reqs[j].end_time_ns();

            if (a_lo < b_hi && b_lo < a_hi) {
                rep.has_conflict     = true;
                rep.op_a             = reqs[i].op_id;
                rep.op_b             = reqs[j].op_id;
                rep.channel          = reqs[i].channel;
                rep.overlap_start_ns = std::max(a_lo, b_lo);
                rep.overlap_end_ns   = std::min(a_hi, b_hi);

                std::ostringstream os;
                os << "Channel " << reqs[i].channel << ": op "
                   << reqs[i].op_id << " [" << a_lo << "," << a_hi
                   << ") overlaps op " << reqs[j].op_id
                   << " [" << b_lo << "," << b_hi << ")";
                rep.diagnostic = os.str();
                return rep;
            }
        }
    }

    rep.diagnostic = "No conflicts: "
                   + std::to_string(reqs.size())
                   + " request(s) arbitrated cleanly.";
    return rep;
}

SimulationReport ResourceArbitrator::simulate(
    std::vector<ResourceRequest> reqs,
    uint64_t T) const
{
    SimulationReport rep;
    if (T == 0)
        throw std::invalid_argument("ResourceArbitrator::simulate: T must be > 0");

    // Sort requests by (requested_at, op_id) for determinism.
    std::sort(reqs.begin(), reqs.end(),
              [](const ResourceRequest& a, const ResourceRequest& b) {
                  if (a.start_time_ns != b.start_time_ns)
                      return a.start_time_ns < b.start_time_ns;
                  return a.op_id < b.op_id;
              });

    // release[c] = 0 means channel c is free; otherwise it is the ns
    // at which the in-flight grant ends.
    std::vector<uint64_t> release(num_channels_, 0);

    struct Attempt {
        std::size_t idx;
        uint64_t    ready_at;
        bool        deferred;
    };
    std::vector<Attempt> pending;
    pending.reserve(reqs.size());
    for (std::size_t i = 0; i < reqs.size(); ++i)
        pending.push_back({i, reqs[i].start_time_ns, false});

    // Guard against pathological input.
    const std::size_t max_iter = reqs.size() * 256 + 4096;
    std::size_t iter = 0;

    while (!pending.empty()) {
        if (++iter > max_iter) {
            rep.hardware_block_count = UINT32_MAX;
            break;
        }

        // Pick the earliest ready_at (ties by op_id).
        std::size_t best = 0;
        for (std::size_t k = 1; k < pending.size(); ++k) {
            const auto& pk = pending[k];
            const auto& pb = pending[best];
            if (pk.ready_at < pb.ready_at ||
                (pk.ready_at == pb.ready_at &&
                 reqs[pk.idx].op_id < reqs[pb.idx].op_id)) {
                best = k;
            }
        }
        Attempt a = pending[best];
        pending.erase(pending.begin() + static_cast<std::ptrdiff_t>(best));

        const auto& req = reqs[a.idx];
        if (req.channel >= num_channels_) continue;   // hard reject

        if (release[req.channel] > a.ready_at) {
            // HW defensive path: busy flag is set, refuse this tick.
            rep.hardware_block_count++;
            const uint64_t next = release[req.channel];
            const uint64_t aligned = ((next + T - 1) / T) * T;
            pending.push_back({a.idx, aligned, true});
            continue;
        }

        GrantEvent ev;
        ev.op_id            = req.op_id;
        ev.channel          = req.channel;
        ev.requested_at_ns  = req.start_time_ns;
        ev.granted_at_ns    = a.ready_at;
        ev.released_at_ns   = a.ready_at + req.duration_ns;
        ev.hardware_blocked = a.deferred;

        rep.grants.push_back(ev);
        release[req.channel] = ev.released_at_ns;
        rep.simulated_until_ns = std::max(rep.simulated_until_ns, ev.released_at_ns);
    }

    return rep;
}

nlohmann::json ResourceArbitrator::toJson(const ConflictReport& r) const {
    nlohmann::json j;
    j["has_conflict"]     = r.has_conflict;
    j["op_a"]             = r.op_a;
    j["op_b"]             = r.op_b;
    j["channel"]          = r.channel;
    j["overlap_start_ns"] = r.overlap_start_ns;
    j["overlap_end_ns"]   = r.overlap_end_ns;
    j["diagnostic"]       = r.diagnostic;
    return j;
}

nlohmann::json ResourceArbitrator::toJson(const SimulationReport& r) const {
    nlohmann::json j;
    j["hardware_block_count"] = r.hardware_block_count;
    j["simulated_until_ns"]   = r.simulated_until_ns;
    j["grants"] = nlohmann::json::array();
    for (const auto& g : r.grants) {
        j["grants"].push_back({
            {"op_id",            g.op_id},
            {"channel",          g.channel},
            {"requested_at_ns",  g.requested_at_ns},
            {"granted_at_ns",    g.granted_at_ns},
            {"released_at_ns",   g.released_at_ns},
            {"hardware_blocked", g.hardware_blocked}
        });
    }
    return j;
}

// ---------------------------------------------------------------------
// Bridge from Operation/Schedule to ResourceRequest.
// ---------------------------------------------------------------------
std::vector<ResourceRequest> requestsFromSchedule(
    const std::vector<scheduling::Operation>& ops,
    const scheduling::Schedule& sched,
    const std::unordered_map<std::string, uint32_t>& resource_to_channel)
{
    std::vector<ResourceRequest> out;
    out.reserve(ops.size());

    for (const auto& op : ops) {
        if (op.resource.empty()) continue;

        auto cit = resource_to_channel.find(op.resource);
        if (cit == resource_to_channel.end())
            throw std::out_of_range(
                "requestsFromSchedule: resource '" + op.resource
                + "' not mapped to a channel");

        auto sit = sched.start_times.find(op.id);
        if (sit == sched.start_times.end()) continue;   // unscheduled

        ResourceRequest r;
        r.op_id         = op.id;
        r.channel       = cit->second;
        r.start_time_ns = sit->second;
        r.duration_ns   = op.latency_ns;
        out.push_back(r);
    }
    return out;
}

// ---------------------------------------------------------------------
// SystemVerilog emission.
// ---------------------------------------------------------------------
std::string emitBusyMaskArbiterSV(uint32_t num_channels,
                                  const std::string& module_prefix)
{
    if (num_channels == 0 || num_channels > ChannelBusyMask::NUM_CHANNELS)
        throw std::invalid_argument(
            "emitBusyMaskArbiterSV: num_channels must be in [1, 64]");
    if (module_prefix.empty())
        throw std::invalid_argument(
            "emitBusyMaskArbiterSV: module_prefix must not be empty");

    const std::string p = module_prefix;
    std::ostringstream os;

    os << "// ---------------------------------------------------------------------\n";
    os << "// " << p << "_busy_mask_arbiter\n";
    os << "//   channel_busy  : one bit per channel; set while a channel is in use\n";
    os << "//   grant         : one-hot priority-encoded, only to free channels\n";
    os << "//   conflict_stall: defensive; 1 if any req targets a busy channel\n";
    os << "// ---------------------------------------------------------------------\n";
    os << "module " << p << "_busy_mask_arbiter #(\n";
    os << "  parameter int NUM_CHANNELS = " << num_channels << "\n";
    os << ") (\n";
    os << "  input  logic                    clk,\n";
    os << "  input  logic                    rst_n,\n";
    os << "  input  logic [NUM_CHANNELS-1:0] req,\n";
    os << "  input  logic [NUM_CHANNELS-1:0] release,\n";
    os << "  output logic [NUM_CHANNELS-1:0] channel_busy,\n";
    os << "  output logic [NUM_CHANNELS-1:0] grant,\n";
    os << "  output logic                    conflict_stall\n";
    os << ");\n";
    os << "  logic [NUM_CHANNELS-1:0] busy_q;\n";
    os << "  logic [NUM_CHANNELS-1:0] eligible;\n";
    os << "  assign eligible     = req & ~busy_q;\n";
    os << "  assign channel_busy = busy_q;\n";
    os << "  // Hardware refuses to grant any channel whose busy bit is set,\n";
    os << "  // even if the compiler scheduled a request there.\n";
    os << "  assign conflict_stall = |(req & busy_q);\n";
    os << "  // Priority encoder over eligible (lowest index wins).\n";
    os << "  always_comb begin\n";
    os << "    grant = '0;\n";
    for (uint32_t k = 0; k < num_channels; ++k) {
        os << "    " << (k == 0 ? "if      " : "else if ")
           << "(eligible[" << k << "]) grant[" << k << "] = 1'b1;\n";
    }
    os << "  end\n";
    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n) begin\n";
    os << "      busy_q <= '0;\n";
    os << "    end else begin\n";
    os << "      busy_q <= (busy_q | grant) & ~release;\n";
    os << "    end\n";
    os << "  end\n";
    os << "endmodule\n\n";
    return os.str();
}

} // namespace chronosynth::arbitration
