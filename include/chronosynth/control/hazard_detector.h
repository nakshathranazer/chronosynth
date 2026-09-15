#ifndef CHRONOSYNTH_CONTROL_HAZARD_DETECTOR_H
#define CHRONOSYNTH_CONTROL_HAZARD_DETECTOR_H

#include "chronosynth/scheduling/scheduler.h"

#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::control {

// ---------------------------------------------------------------------
// Task 30 – Pipeline hazard detector.
//
// Inputs:  ops + schedule + clock period.
// Model:   each op occupies a contiguous range of pipeline stages:
//              issue_stage(op) = start_time_ns / T
//              wb_stage(op)    = issue_stage + ceil(latency / T) - 1
//          "Reads at the start of issue_stage; produces at the end of
//           wb_stage" — the standard synchronous-pipeline abstraction.
//
// Hazards detected:
//   RAW  – producer writes r, consumer reads r, wb(producer) >= issue(consumer)
//   WAR  – reader reads r, writer writes r, writer overruns reader's read window
//   WAW  – two writers of r; the program-later one finishes first
//   Structural – two ops in the same stage demanding the same resource
//   Control – a branch op forces a flush of speculative downstream stages
//
// Each hazard is paired with a Resolution:
//   Forward (RAW with delta >= 1) – source stage, sink stage
//   Stall   (RAW delta == 0, WAR, WAW, Structural)
//   Rename  (preferred for WAR / WAW when renaming is legal — emitted
//            alongside Stall so the caller can choose)
//   Flush   (Control; fixed configurable bubble count)
// ---------------------------------------------------------------------

enum class HazardType : uint8_t {
    RAW,
    WAR,
    WAW,
    Structural,
    Control
};

enum class ResolutionKind : uint8_t {
    Forward,
    Stall,
    Rename,
    Flush,
    None
};

const char* hazardTypeName(HazardType t);
const char* resolutionKindName(ResolutionKind k);

struct Hazard {
    HazardType  type;
    uint64_t    producer;         // for RAW: writer, for WAR: reader,
                                  // for WAW: earlier writer
    uint64_t    consumer;         // for RAW: reader, etc.
    std::string register_name;    // RAW/WAR/WAW; empty for structural/control
    std::string resource;         // Structural; empty otherwise
    uint32_t    stage;            // pipeline stage where the hazard lives
    std::string description;
};

struct Resolution {
    HazardType       hazard_type;
    ResolutionKind   kind;
    uint64_t         producer;
    uint64_t         consumer;
    std::string      register_name;
    std::string      resource;
    uint32_t         stall_cycles      = 0;   // for Stall / Flush / Rename-then-stall
    uint32_t         forward_from_stage = 0;  // for Forward
    uint32_t         forward_to_stage   = 0;
    std::string      description;
};

struct HazardReport {
    uint64_t clock_period_ns = 0;

    uint32_t raw_count        = 0;
    uint32_t war_count        = 0;
    uint32_t waw_count        = 0;
    uint32_t structural_count = 0;
    uint32_t control_count    = 0;
    uint32_t total_hazards    = 0;
    uint32_t total_bubbles    = 0;   // sum of stall_cycles across all resolutions

    std::vector<Hazard>     hazards;
    std::vector<Resolution> resolutions;
    std::string             diagnostic;
};

class HazardDetector {
public:
    // clock_period_ns        : T (must be > 0)
    // control_flush_bubbles  : how many stages a branch flushes (>= 1)
    // enable_renaming        : if true, WAR/WAW emit a Rename resolution
    //                          in addition to (or instead of) Stall
    explicit HazardDetector(uint64_t clock_period_ns,
                            uint32_t control_flush_bubbles = 3,
                            bool     enable_renaming      = true);

    HazardReport analyze(const std::vector<scheduling::Operation>& ops,
                         const scheduling::Schedule& schedule) const;

    nlohmann::json toJson(const HazardReport& r) const;

    uint64_t clockPeriodNs()       const { return clock_period_ns_; }
    uint32_t controlFlushBubbles() const { return control_flush_bubbles_; }
    bool     renamingEnabled()     const { return enable_renaming_; }

private:
    uint64_t clock_period_ns_;
    uint32_t control_flush_bubbles_;
    bool     enable_renaming_;
};

} // namespace chronosynth::control

#endif
