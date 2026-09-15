#include <iostream>
#include <cassert>
#include <stdexcept>
#include "chronosynth/control/control_ir_generator.h"
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth;

int main() {
    // ---- build a small ops + schedule fixture ----
    std::vector<scheduling::Operation> ops = {
        {0, 10, "dsp0", 50,  std::nullopt, std::nullopt, {},      "PULSE"},
        {1, 20, "dsp0", 100, std::nullopt, std::nullopt, {0},     "MEASURE"},
        {2, 5,  "lut0", 30,  std::nullopt, std::nullopt, {},      "DIGITAL"},
        {3, 15, "dsp1", 80,  std::nullopt, std::nullopt, {2},     "FEEDBACK"}
    };

    scheduling::Schedule sched;
    sched.feasible = true;
    sched.makespan_ns = 50;
    sched.start_times[0] = 0;
    sched.start_times[1] = 15;
    sched.start_times[2] = 0;
    sched.start_times[3] = 10;

    // ---- generate ----
    auto instructions = control::generateInstructions(ops, sched);
    assert(instructions.size() == 4);

    // Sorted by start_time_ns
    assert(instructions[0].start_time_ns == 0);
    assert(instructions[1].start_time_ns == 0);
    assert(instructions[2].start_time_ns == 10);
    assert(instructions[3].start_time_ns == 15);

    // Helpers to look up by opcode
    auto findOp = [&](control::Opcode op) -> const control::Instruction& {
        for (const auto& i : instructions) if (i.opcode == op) return i;
        assert(false && "opcode not found");
        return instructions[0];
    };

    // ---- assert on actual field contents, not only on opcode ----
    const auto& pulse = findOp(control::Opcode::PULSE);
    assert(pulse.resource_id == "dsp0");
    assert(pulse.duration_ns == 10);
    assert(pulse.parameters.size() == 2);
    assert(pulse.parameters[0].rfind("amplitude=", 0) == 0);
    assert(pulse.parameters[1].rfind("frequency=", 0) == 0);

    const auto& measure = findOp(control::Opcode::MEASURE);
    assert(measure.resource_id == "dsp0");
    assert(measure.duration_ns == 20);
    assert(measure.parameters.size() == 1);
    assert(measure.parameters[0].rfind("integration_time=", 0) == 0);

    const auto& feedback = findOp(control::Opcode::FEEDBACK);
    assert(feedback.resource_id == "dsp1");
    assert(feedback.duration_ns == 15);
    assert(feedback.parameters.size() == 1);
    assert(feedback.parameters[0].rfind("destination=", 0) == 0);

    const auto& digital = findOp(control::Opcode::DIGITAL);
    assert(digital.resource_id == "lut0");
    assert(digital.duration_ns == 5);
    assert(digital.parameters.empty());

    // ---- unknown opcode must throw, not silently become DIGITAL ----
    {
        bool threw = false;
        try { control::stringToOpcode("NOT_AN_OP"); }
        catch (const std::invalid_argument&) { threw = true; }
        assert(threw && "stringToOpcode should throw on unknown input");
        std::cout << "Unknown-opcode rejection OK.\n";
    }

    // ---- WAIT insertion on a synthetic sparse schedule ----
    {
        std::vector<control::Instruction> sparse = {
            {0,   10, control::Opcode::PULSE,   "dsp0", {}},
            {100,  5, control::Opcode::DIGITAL, "lut0", {}}  // gap of 90 ns
        };
        auto withWaits = control::insertWaitInstructions(sparse, 5);
        assert(withWaits.size() == 3);
        assert(withWaits[0].opcode == control::Opcode::PULSE);
        assert(withWaits[1].opcode == control::Opcode::WAIT);
        assert(withWaits[1].start_time_ns == 10);
        assert(withWaits[1].duration_ns   == 90);
        assert(withWaits[1].resource_id   == "idle");
        assert(withWaits[2].opcode == control::Opcode::DIGITAL);
        std::cout << "WAIT insertion OK (gap=90ns).\n";
    }

    // ---- JSON serialization + round-trip ----
    control::ControlIRMetadata meta;
    meta.target = "unit_test";
    meta.round_deadline_ns = 1000;

    nlohmann::json j = control::instructionsToJson(instructions, meta);
    assert(j.is_object());
    assert(j["version"] == 1);
    assert(j["target"] == "unit_test");
    assert(j["round_deadline_ns"] == 1000);
    assert(j["instructions"].is_array());
    assert(j["instructions"].size() == 4);

    const std::string jsonPath = "/tmp/test_control_ir.json";
    control::writeControlIRJson(instructions, jsonPath, meta);
    auto rtJson = control::readControlIRJson(jsonPath);
    assert(rtJson.size() == instructions.size());
    for (size_t i = 0; i < rtJson.size(); ++i) {
        assert(rtJson[i].opcode        == instructions[i].opcode);
        assert(rtJson[i].resource_id   == instructions[i].resource_id);
        assert(rtJson[i].duration_ns   == instructions[i].duration_ns);
        assert(rtJson[i].start_time_ns == instructions[i].start_time_ns);
        assert(rtJson[i].parameters    == instructions[i].parameters);
    }
    std::cout << "JSON round-trip OK.\n";

    // ---- binary serialization + round-trip ----
    const std::string binPath = "/tmp/test_control_ir.bin";
    control::writeControlIRBinary(instructions, binPath, meta);
    auto rtBin = control::readControlIRBinary(binPath);
    assert(rtBin.size() == instructions.size());
    for (size_t i = 0; i < rtBin.size(); ++i) {
        assert(rtBin[i].opcode        == instructions[i].opcode);
        assert(rtBin[i].resource_id   == instructions[i].resource_id);
        assert(rtBin[i].duration_ns   == instructions[i].duration_ns);
        assert(rtBin[i].start_time_ns == instructions[i].start_time_ns);
        assert(rtBin[i].parameters    == instructions[i].parameters);
    }
    std::cout << "Binary round-trip OK.\n";

    std::cout << "Control IR generator test passed.\n";
    return 0;
}
