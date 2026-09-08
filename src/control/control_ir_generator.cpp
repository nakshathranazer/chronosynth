#include "chronosynth/control/control_ir_generator.h"
#include "chronosynth/hardware/decoder_model.h"
#include <algorithm>
#include <map>

namespace chronosynth::control {

// Default parameter sets (can be overridden)
static std::string default_pulse_amplitude = "1.0";
static std::string default_pulse_frequency = "4.5e9";
static std::string default_measure_integration = "50ns";
static std::string default_feedback_destination = "decoder_fpga";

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
        if (it == schedule.start_times.end()) continue;
        uint64_t start = it->second;
        Opcode opcode = stringToOpcode(op.opcode);
        Instruction inst;
        inst.start_time_ns = start;
        inst.duration_ns = op.latency_ns;
        inst.opcode = opcode;
        inst.resource_id = op.resource;

        // Parameters from defaults (could be made configurable)
        switch (opcode) {
            case Opcode::PULSE:
                inst.parameters = {"amplitude=" + default_pulse_amplitude,
                                   "frequency=" + default_pulse_frequency};
                break;
            case Opcode::MEASURE:
                inst.parameters = {"integration_time=" + default_measure_integration};
                break;
            case Opcode::FEEDBACK:
                inst.parameters = {"destination=" + default_feedback_destination};
                // Use decoder send latency if op has none?
                if (op.latency_ns == 0) {
                    chronosynth::hardware::DecoderModel decoder;
                    inst.duration_ns = decoder.send_latency_ns;
                }
                break;
            default:
                inst.parameters = {};
        }
        instructions.push_back(inst);
    }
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
