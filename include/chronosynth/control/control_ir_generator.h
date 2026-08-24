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

// Convert an opcode to a string.
std::string opcodeToString(Opcode op);

// Convert a string to an opcode.
Opcode stringToOpcode(const std::string& str);

// Generate a time-indexed instruction list from a schedule and the original operations.
std::vector<Instruction> generateInstructions(const std::vector<scheduling::Operation>& ops,
                                              const scheduling::Schedule& schedule);

// Serialise instructions to JSON.
nlohmann::json instructionsToJson(const std::vector<Instruction>& instructions);

} // namespace chronosynth::control

#endif
