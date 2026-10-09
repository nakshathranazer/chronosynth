#include "chronosynth/phase0/continuous_measurement.h"
#include "chronosynth/phase0/chronolr_stabilizer.h"
#include "chronosynth/phase0/round_budget.h"
#include "chronosynth/hardware/decoder_model.h"

#include <algorithm>
#include <cassert>
#include <stdexcept>

namespace chronosynth::phase0 {

namespace {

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
    sched.round_deadline_ns = defaultRoundBudget().round_deadline_ns;

    const auto w = measureWindowFromRound();

    const uint32_t num_chunks     = 4;
    const uint64_t bits_per_chunk = w.total_bits / num_chunks;
    const uint64_t spacing_ns     = w.duration_ns / num_chunks;

    sched.chunks.clear();
    sched.chunks.reserve(num_chunks);
    for (uint32_t i = 0; i < num_chunks; ++i) {
        sched.chunks.push_back({ w.start_ns + i * spacing_ns, bits_per_chunk });
    }

    sched.decoder_start_ns = sched.chunks.front().available_time_ns;

    sched.next_ancilla_prep_start_ns = w.start_ns + w.duration_ns;

    // Effective round latency is the decoder latency.  Both numbers
    // come from a single source: hardware::DecoderModel, which itself
    // delegates to hardware::DecoderPipeline.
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
    const uint64_t prep_ns      = 50;
    const uint64_t prep_end     = prep_start + prep_ns;

    if (decoder_end <= prep_start) return 0;
    return std::min(prep_end, decoder_end) - prep_start;
}

} // namespace chronosynth::phase0
