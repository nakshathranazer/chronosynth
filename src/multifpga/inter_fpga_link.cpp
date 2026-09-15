#include "chronosynth/multifpga/inter_fpga_link.h"
#include <stdexcept>

namespace chronosynth::multifpga {

void InterFPGALink::step(bool src_valid, uint64_t payload, bool dst_ready) {
    accepted_this_cycle_ = false;

    // 1. Consume the sink if the destination read it this cycle.
    if (sink_valid_ && dst_ready) {
        sink_valid_ = false;
    }

    // 2. Advance every in-flight transfer by one cycle.
    for (auto& t : in_flight_) {
        if (t.remaining > 0) --t.remaining;
    }
    while (!in_flight_.empty() && in_flight_.front().remaining == 0) {
        sink_payload_ = in_flight_.front().payload;
        sink_valid_   = true;
        in_flight_.pop_front();
        metrics_.transfers_received++;
    }

    // 3. Accept a new transfer only if the elastic buffer has room.
    const uint32_t occupied = static_cast<uint32_t>(in_flight_.size())
                            + (sink_valid_ ? 1u : 0u);
    const bool has_room = occupied < capacity_;

    if (src_valid && dst_ready && has_room) {
        in_flight_.push_back({payload, latency_cycles_});
        metrics_.transfers_sent++;
        accepted_this_cycle_ = true;
    }

    // 4. Metrics.
    if (src_valid && !dst_ready) {
        metrics_.cycles_blocked_on_ready++;
    } else if (src_valid && dst_ready && !has_room) {
        metrics_.cycles_blocked_on_full++;
    } else if (!src_valid && !sink_valid_ && in_flight_.empty()) {
        metrics_.cycles_idle++;
    }
}

} // namespace chronosynth::multifpga
