#include <iostream>
#include <cassert>
#include "chronosynth/phase2/scheduling/qec_schedule_parser.h"

int main() {
    const std::string json_path = "hardware_models/qec/surface_code_d5.json";
    try {
        auto sched = chronosynth::phase2::parseQECSpecToSchedule(json_path);
        std::cout << "Round deadline: " << sched.round_deadline_ns << " ns\n";
        assert(sched.round_deadline_ns == 1000);
        std::cout << "All tests passed!\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "ERROR: " << e.what() << std::endl;
        return 1;
    }
}
