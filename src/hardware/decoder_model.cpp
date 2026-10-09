#include "chronosynth/hardware/decoder_model.h"
#include "chronosynth/hardware/decoder_pipeline.h"

namespace chronosynth::hardware {

uint64_t defaultDecoderLatencyNs() {
    // DecoderPipeline::analyze() throws on an invalid stage list.  The
    // default stage list is fixed and known-valid, so this cannot throw
    // at static-init time.  Cached in a function-local static so the
    // pipeline is analyzed exactly once per process.
    static const uint64_t v = DecoderPipeline{}.analyze().total_latency_ns;
    return v;
}

uint64_t defaultDecoderDeadlineNs() {
    // Delegates to DecoderPipelineConfig so the two representations of
    // "the decoder budget" (config and model) share a single literal.
    static const uint64_t v = DecoderPipelineConfig{}.deadline_ns;
    return v;
}

} // namespace chronosynth::hardware
