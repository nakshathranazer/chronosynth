#include "chronosynth/multifpga/inter_fpga_link.h"
#include <stdexcept>

namespace chronosynth::multifpga {

void InterFPGALink::step(bool src_valid, uint64_t payload, bool dst_ready) {
    accepted_this_cycle_ = false;

    // 1. Consume the sink if the destination read it this cycle.
    if (sink_valid_ && dst_ready) {
        sink_valid_ = false;
    }

    // 2. Advance every in-flight transfer by one cycle; any that reach zero
    //    move to the sink (there can only be one due to the capacity check
    //    below, but the loop is written defensively for future pipelining).
    for (auto& t : in_flight_) {
        if (t.remaining > 0) --t.remaining;
    }
    while (!in_flight_.empty() && in_flight_.front().remaining == 0) {
        sink_payload_ = in_flight_.front().payload;
        sink_valid_   = true;
        in_flight_.pop_front();
        metrics_.transfers_received++;
    }

    // 3. Accept a new transfer only if the link has capacity.
    const bool link_busy = !in_flight_.empty() || sink_valid_;
    if (src_valid && dst_ready && !link_busy) {
        in_flight_.push_back({payload, latency_cycles_});
        metrics_.transfers_sent++;
        accepted_this_cycle_ = true;
    }

    // 4. Metrics.
    if (src_valid && !dst_ready) {
        metrics_.cycles_blocked_on_ready++;
    } else if (!src_valid && !sink_valid_) {
        metrics_.cycles_idle++;
    }
}

} // namespace chronosynth::multifpga
