#include <iostream>
#include <cassert>
#include "chronosynth/hardware/decoder_model.h"

int main() {
    chronosynth::hardware::DecoderModel decoder;
    assert(decoder.latency_ns == 600);
    assert(decoder.deadline_ns == 850);
    assert(decoder.send_latency_ns == 10);
    assert(decoder.receive_latency_ns == 10);
    std::cout << "Decoder model test passed.\n";
    return 0;
}
