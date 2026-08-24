#ifndef CHRONOSYNTH_TRANSFORMS_TIMING_PRESERVER_H
#define CHRONOSYNTH_TRANSFORMS_TIMING_PRESERVER_H

#include "mlir/Pass/Pass.h"
#include <cstdint>
#include <string>

namespace chrono {

// A simple structure to hold timing information.
struct TimingInfo {
    uint64_t latency_ns;
    uint64_t deadline_ns;
    std::string resource;
};

// This pass extracts latency, resource, and deadline attributes from ChronoIR
// operations and attaches them to the corresponding XAG nodes (or stores them
// in a side table). In this simplified version, we just print the annotations.
std::unique_ptr<mlir::Pass> createTimingPreserverPass();

} // namespace chrono

#endif
