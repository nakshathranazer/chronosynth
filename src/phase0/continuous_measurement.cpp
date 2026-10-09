#include "chronosynth/phase0/continuous_measurement.h"
#include "chronosynth/phase0/chronolr_stabilizer.h"
#include "chronosynth/hardware/decoder_model.h"

#include <algorithm>
#include <cassert>
#include <stdexcept>

namespace chronosynth::phase0 {

namespace {

// Pull the measure-phase start / duration out of the ChronolR round so the
// two views cannot drift.  If the round changes, this changes with it.
struct MeasureWindow {
    uint64_t start_ns;
    uint64_t duration_ns;
    uint32_t total_bits;
};

MeasureWindow measureWindowFromRound() {
    auto round = buildStabilizerRound(5);

    uint64_t measure_start    = 0;
    uint64_t measure_duration = 0;
    bool     found            = false;

    for (const auto& op : round.ops) {
        if (op.kind != "measure") continue;
        measure_start    = op.start_ns;
        measure_duration = op.duration_ns;
        found            = true;
        break;
    }
    if (!found)
        throw std::runtime_error(
            "continuous_measurement: ChronolR round has no measure op");

    return { measure_start, measure_duration, round.syndrome_bits };
}

} // namespace

ContinuousRoundSchedule getContinuousRoundSchedule() {
    ContinuousRoundSchedule sched;
    sched.round_deadline_ns = 1000;

    const auto w = measureWindowFromRound();

    // Stream the syndrome bits in 4 equal-size chunks across the measurement
    // window.  Chunk i becomes available at
    //     measure_start + i * (measure_duration / num_chunks).
    const uint32_t num_chunks     = 4;
    const uint64_t bits_per_chunk = w.total_bits / num_chunks;      // 6
    const uint64_t spacing_ns     = w.duration_ns / num_chunks;     // 12

    sched.chunks.clear();
    sched.chunks.reserve(num_chunks);
    for (uint32_t i = 0; i < num_chunks; ++i) {
        sched.chunks.push_back({ w.start_ns + i * spacing_ns, bits_per_chunk });
    }

    // The decoder can start as soon as the first chunk lands.
    sched.decoder_start_ns = sched.chunks.front().available_time_ns;

    // The next round's ancilla prep can begin as soon as this round's
    // measurement finishes -- measurement hardware is the resource, not
    // the decoder.  This is what hides the decoder's latency.
    sched.next_ancilla_prep_start_ns = w.start_ns + w.duration_ns;

    // Effective round latency is the decoder latency, because ancilla prep
    // for the next round runs in parallel with it.
    const uint64_t decoder_latency_ns =
        chronosynth::hardware::DecoderModel{}.latency_ns;
    sched.total_latency_ns = decoder_latency_ns;

    return sched;
}

uint64_t getOverlapAmountNs() {
    const auto sched = getContinuousRoundSchedule();
    const uint64_t decoder_latency_ns =
        chronosynth::hardware::DecoderModel{}.latency_ns;

    const uint64_t decoder_end  = sched.decoder_start_ns + decoder_latency_ns;
    const uint64_t prep_start   = sched.next_ancilla_prep_start_ns;
    const uint64_t prep_ns      = 50;   // from the ChronolR round
    const uint64_t prep_end     = prep_start + prep_ns;

    if (decoder_end <= prep_start) return 0;
    return std::min(prep_end, decoder_end) - prep_start;
}

} // namespace chronosynth::phase0
