#ifndef CHRONOSYNTH_HARDWARE_DECODER_MODEL_H
#define CHRONOSYNTH_HARDWARE_DECODER_MODEL_H

#include <cstdint>

namespace chronosynth::hardware {

struct DecoderModel {
    uint64_t latency_ns = 600;
    uint64_t deadline_ns = 850;
    uint64_t send_latency_ns = 10;
    uint64_t receive_latency_ns = 10;
};

} // namespace chronosynth::hardware

#endif
