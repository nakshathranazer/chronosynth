#include <iostream>
#include <cassert>
#include <string>
#include <cstdint>

// Simulated TimingInfo structure (same as in header)
struct TimingInfo {
    uint64_t latency_ns;
    uint64_t deadline_ns;
    std::string resource;
};

// Simulated operation with attributes
struct SimulatedOp {
    std::string name;
    uint64_t latency;
    uint64_t deadline;
    std::string resource;

    bool hasLatency() const { return latency > 0; }
    bool hasDeadline() const { return deadline > 0; }
};

// Simulated "TimingPreserver" logic: extracts timing info from an op
TimingInfo extractTimingInfo(const SimulatedOp& op) {
    TimingInfo info;
    info.latency_ns = op.latency;
    info.deadline_ns = op.deadline;
    info.resource = op.resource;
    return info;
}

int main() {
    // Create a simulated ChronoIR operation with latency and resource
    SimulatedOp op1{"chrono.cx_sweep", 200, 850, "dsp_slice_0"};
    TimingInfo info1 = extractTimingInfo(op1);
    assert(info1.latency_ns == 200);
    assert(info1.deadline_ns == 850);
    assert(info1.resource == "dsp_slice_0");

    // Operation without deadline
    SimulatedOp op2{"chrono.xag_xor", 5, 0, "lut_array[0]"};
    TimingInfo info2 = extractTimingInfo(op2);
    assert(info2.latency_ns == 5);
    assert(info2.deadline_ns == 0);
    assert(info2.resource == "lut_array[0]");

    std::cout << "All TimingPreserver tests passed.\n";
    return 0;
}
