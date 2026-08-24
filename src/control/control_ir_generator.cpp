#include "chronosynth/control/control_ir_generator.h"
#include <algorithm>
#include <map>

namespace chronosynth::control {

std::string opcodeToString(Opcode op) {
    switch (op) {
        case Opcode::PULSE: return "PULSE";
        case Opcode::DIGITAL: return "DIGITAL";
        case Opcode::MEASURE: return "MEASURE";
        case Opcode::FEEDBACK: return "FEEDBACK";
        case Opcode::WAIT: return "WAIT";
        default: return "UNKNOWN";
    }
}

Opcode stringToOpcode(const std::string& str) {
    if (str == "PULSE") return Opcode::PULSE;
    if (str == "DIGITAL") return Opcode::DIGITAL;
    if (str == "MEASURE") return Opcode::MEASURE;
    if (str == "FEEDBACK") return Opcode::FEEDBACK;
    if (str == "WAIT") return Opcode::WAIT;
    return Opcode::DIGITAL;
}

std::vector<Instruction> generateInstructions(const std::vector<scheduling::Operation>& ops,
                                              const scheduling::Schedule& schedule) {
    std::vector<Instruction> instructions;
    for (const auto& op : ops) {
        auto it = schedule.start_times.find(op.id);
        if (it == schedule.start_times.end()) continue; // should not happen
        uint64_t start = it->second;
        // Determine opcode from the opcode field, default to DIGITAL.
        Opcode opcode = stringToOpcode(op.opcode);
        Instruction inst;
        inst.start_time_ns = start;
        inst.duration_ns = op.latency_ns;
        inst.opcode = opcode;
        inst.resource_id = op.resource;
        // Parameters: we can add some default parameters based on opcode.
        if (opcode == Opcode::PULSE) {
            inst.parameters = {"amplitude=1.0", "frequency=4.5e9"};
        } else if (opcode == Opcode::MEASURE) {
            inst.parameters = {"integration_time=50ns"};
        } else if (opcode == Opcode::FEEDBACK) {
            inst.parameters = {"destination=decoder_fpga"};
        } else {
            inst.parameters = {};
        }
        instructions.push_back(inst);
    }
    // Sort by start time.
    std::sort(instructions.begin(), instructions.end(),
              [](const Instruction& a, const Instruction& b) {
                  return a.start_time_ns < b.start_time_ns;
              });
    return instructions;
}

nlohmann::json instructionsToJson(const std::vector<Instruction>& instructions) {
    nlohmann::json j = nlohmann::json::array();
    for (const auto& inst : instructions) {
        nlohmann::json obj;
        obj["start_time_ns"] = inst.start_time_ns;
        obj["duration_ns"] = inst.duration_ns;
        obj["opcode"] = opcodeToString(inst.opcode);
        obj["resource_id"] = inst.resource_id;
        obj["parameters"] = inst.parameters;
        j.push_back(obj);
    }
    return j;
}

} // namespace chronosynth::control
