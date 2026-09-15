#ifndef CHRONOSYNTH_CONTROL_CONTROL_IR_GENERATOR_H
#define CHRONOSYNTH_CONTROL_CONTROL_IR_GENERATOR_H

#include "chronosynth/scheduling/scheduler.h"
#include <vector>
#include <string>
#include <cstdint>
#include <nlohmann/json.hpp>

namespace chronosynth::control {

// MERGE is appended last to preserve enum ordinals for existing binary IR dumps.
enum class Opcode {
    PULSE,
    DIGITAL,
    MEASURE,
    FEEDBACK,
    WAIT,
    MERGE
};

struct Instruction {
    uint64_t start_time_ns;
    uint64_t duration_ns;
    Opcode opcode;
    std::string resource_id;
    std::vector<std::string> parameters;
};

struct ControlIRConfig {
    std::string pulse_amplitude    = "1.0";
    std::string pulse_frequency    = "4.5e9";
    std::string measure_integration = "50ns";
    std::string feedback_destination = "decoder_fpga";
};

struct ControlIRMetadata {
    int version = 1;
    std::string target = "generic";
    uint64_t round_deadline_ns = 1000;
};

std::string opcodeToString(Opcode op);
Opcode stringToOpcode(const std::string& str);

std::vector<Instruction> generateInstructions(
    const std::vector<scheduling::Operation>& ops,
    const scheduling::Schedule& schedule,
    const ControlIRConfig& config = ControlIRConfig());

std::vector<Instruction> insertWaitInstructions(
    const std::vector<Instruction>& instructions,
    uint64_t min_gap_ns = 5);

nlohmann::json instructionsToJson(
    const std::vector<Instruction>& instructions,
    const ControlIRMetadata& meta = ControlIRMetadata());

void writeControlIRJson(
    const std::vector<Instruction>& instructions,
    const std::string& path,
    const ControlIRMetadata& meta = ControlIRMetadata());

void writeControlIRBinary(
    const std::vector<Instruction>& instructions,
    const std::string& path,
    const ControlIRMetadata& meta = ControlIRMetadata());

std::vector<Instruction> readControlIRJson(const std::string& path);
std::vector<Instruction> readControlIRBinary(const std::string& path);

} // namespace chronosynth::control

#endif
