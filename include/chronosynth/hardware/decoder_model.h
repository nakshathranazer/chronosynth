#ifndef CHRONOSYNTH_HARDWARE_DECODER_MODEL_H
#define CHRONOSYNTH_HARDWARE_DECODER_MODEL_H

#include <cstdint>

namespace chronosynth::hardware {

// Free accessors defined in decoder_model.cpp.  They query the
// authoritative DecoderPipeline so the two descriptions of "how long
// does the decoder take?" cannot drift apart.
//
// Declared as functions (not constants) because decoder_model.h is
// included by decoder_pipeline.h, so it cannot itself include
// decoder_pipeline.h without creating a cycle.
uint64_t defaultDecoderLatencyNs();
uint64_t defaultDecoderDeadlineNs();

struct DecoderModel {
    // The latency is the total cycle time of the 7-stage DecoderPipeline
    // with the default configuration.  Currently 308 ns.
    uint64_t latency_ns         = defaultDecoderLatencyNs();

    // The deadline is whatever DecoderPipelineConfig::deadline_ns says.
    // Currently 600 ns (the residual of the 1000 ns round after the
    // ~400 ns of measurement + correction work budgeted elsewhere).
    uint64_t deadline_ns        = defaultDecoderDeadlineNs();

    // Link latencies are not part of the pipeline; they are physical
    // constants of the inter-FPGA fabric.  Stored here so that every
    // caller that needs "the decoder model" gets a complete picture.
    uint64_t send_latency_ns    = 10;
    uint64_t receive_latency_ns = 10;
};

} // namespace chronosynth::hardware

#endif
