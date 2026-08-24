#include <iostream>
#include <cassert>
#include "chronosynth/control/control_ir_generator.h"
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth;

int main() {
    // Create a set of operations with different opcodes.
    std::vector<scheduling::Operation> ops = {
        {0, 10, "dsp0", 50, std::nullopt, std::nullopt, {}, "PULSE"},
        {1, 20, "dsp0", 100, std::nullopt, std::nullopt, {0}, "MEASURE"},
        {2, 5, "lut0", 30, std::nullopt, std::nullopt, {}, "DIGITAL"},
        {3, 15, "dsp1", 80, std::nullopt, std::nullopt, {2}, "FEEDBACK"}
    };

    // Create a simple schedule (manually set start times).
    scheduling::Schedule sched;
    sched.feasible = true;
    sched.makespan_ns = 50;
    sched.start_times[0] = 0;
    sched.start_times[1] = 15; // after op0 (10) + some gap
    sched.start_times[2] = 0;
    sched.start_times[3] = 10; // after op2 (5) + some gap

    // Generate instructions.
    auto instructions = control::generateInstructions(ops, sched);
    assert(instructions.size() == 4);
    // Check sorting by start time.
    assert(instructions[0].start_time_ns == 0);
    assert(instructions[1].start_time_ns == 0);
    // Check opcodes.
    assert(instructions[0].opcode == control::Opcode::PULSE);
    assert(instructions[1].opcode == control::Opcode::DIGITAL);
    assert(instructions[2].opcode == control::Opcode::FEEDBACK);
    assert(instructions[3].opcode == control::Opcode::MEASURE);

    // Serialise to JSON.
    nlohmann::json j = control::instructionsToJson(instructions);
    std::cout << "Control IR JSON:\n" << j.dump(2) << std::endl;
    assert(j.is_array());
    assert(j.size() == 4);

    std::cout << "Control IR generator test passed.\n";
    return 0;
}
