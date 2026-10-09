#include <iostream>
#include <cassert>
#include "chronosynth/hardware/decoder_model.h"
#include "chronosynth/hardware/decoder_pipeline.h"

int main() {
    using namespace chronosynth::hardware;

    // The model's latency and deadline must agree with the authoritative
    // pipeline.  If someone changes the pipeline, these assertions fail
    // and the model has to be updated in the same commit.
    const uint64_t pipeline_latency =
        DecoderPipeline{}.analyze().total_latency_ns;
    const uint64_t pipeline_deadline =
        DecoderPipelineConfig{}.deadline_ns;

    DecoderModel decoder;
    assert(decoder.latency_ns  == pipeline_latency);
    assert(decoder.deadline_ns == pipeline_deadline);

    // Link latencies are physical constants, not pipeline-derived.
    assert(decoder.send_latency_ns    == 10);
    assert(decoder.receive_latency_ns == 10);

    std::cout << "Decoder model test passed:"
              << " latency=" << decoder.latency_ns << " ns,"
              << " deadline=" << decoder.deadline_ns << " ns (both derived"
              << " from DecoderPipeline).\n";
    return 0;
}
