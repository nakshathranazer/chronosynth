#ifndef CHRONOSYNTH_CONTROL_CONTROL_IR_GENERATOR_H
#define CHRONOSYNTH_CONTROL_CONTROL_IR_GENERATOR_H

#include "chronosynth/scheduling/scheduler.h"
#include <vector>
#include <string>
#include <cstdint>
#include <nlohmann/json.hpp>

namespace chronosynth::control {

enum class Opcode {
    PULSE,
    DIGITAL,
    MEASURE,
    FEEDBACK,
    WAIT
};

struct Instruction {
    uint64_t start_time_ns;
    uint64_t duration_ns;
    Opcode opcode;
    std::string resource_id;
    std::vector<std::string> parameters; // e.g., {"amplitude=0.5", "frequency=4.5e9"}
};

// Per-opcode default parameters. Centralised here so callers can override
// them (per target / hardware model) without editing the generator itself.
struct ControlIRConfig {
    std::string pulse_amplitude    = "1.0";
    std::string pulse_frequency    = "4.5e9";
    std::string measure_integration = "50ns";
    std::string feedback_destination = "decoder_fpga";
};

// Top-level metadata attached to a serialized Control IR document.
struct ControlIRMetadata {
    int version = 1;
    std::string target = "generic";
    uint64_t round_deadline_ns = 1000;
};

std::string opcodeToString(Opcode op);

// Throws std::invalid_argument on unknown opcode string. A silent default
// here would let new ops quietly mis-lower to DIGITAL, which is a
// correctness hazard for a compiler frontend.
Opcode stringToOpcode(const std::string& str);

std::vector<Instruction> generateInstructions(
    const std::vector<scheduling::Operation>& ops,
    const scheduling::Schedule& schedule,
    const ControlIRConfig& config = ControlIRConfig());

// Insert WAIT instructions to explicitly represent scheduling gaps larger
// than min_gap_ns. Input is assumed sorted by start_time_ns (which
// generateInstructions already guarantees). Returns a new vector.
std::vector<Instruction> insertWaitInstructions(
    const std::vector<Instruction>& instructions,
    uint64_t min_gap_ns = 5);

// JSON document layout:
//   { version, target, round_deadline_ns, instructions: [ ... ] }
nlohmann::json instructionsToJson(
    const std::vector<Instruction>& instructions,
    const ControlIRMetadata& meta = ControlIRMetadata());

void writeControlIRJson(
    const std::vector<Instruction>& instructions,
    const std::string& path,
    const ControlIRMetadata& meta = ControlIRMetadata());

// Binary layout:
//   magic  "CHIR" (4 bytes)
//   version           uint32
//   target            length-prefixed string (uint32 len + bytes)
//   round_deadline    uint64
//   num_instructions  uint64
//   per instruction:
//     start_time_ns   uint64
//     duration_ns     uint64
//     opcode          uint8
//     resource_id     length-prefixed string
//     num_params      uint32
//     each param      length-prefixed string
void writeControlIRBinary(
    const std::vector<Instruction>& instructions,
    const std::string& path,
    const ControlIRMetadata& meta = ControlIRMetadata());

// Round-trip readers, primarily for tests and downstream tooling.
std::vector<Instruction> readControlIRJson(const std::string& path);
std::vector<Instruction> readControlIRBinary(const std::string& path);

} // namespace chronosynth::control

#endif
