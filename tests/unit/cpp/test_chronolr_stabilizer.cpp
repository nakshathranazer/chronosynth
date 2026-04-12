#include <iostream>
#include <cassert>
#include <string>
#include "chronosynth/phase0/chronolr_stabilizer.h"

int main() {
    std::string code = chronosynth::phase0::getChronolRStabilizerFunction();
    
    // Check for required elements
    assert(code.find("chrono.parallel") != std::string::npos);
    assert(code.find("chrono.prepare_x") != std::string::npos);
    assert(code.find("chrono.prepare_z") != std::string::npos);
    assert(code.find("%ancilla[0:11]") != std::string::npos);
    assert(code.find("%ancilla[12:23]") != std::string::npos);
    assert(code.find("deadline = 50ns") != std::string::npos);
    assert(code.find("deadline = 200ns") != std::string::npos);
    assert(code.find("deadline = 10ns") != std::string::npos);
    assert(code.find("chrono.measure") != std::string::npos);
    assert(code.find("chrono.send") != std::string::npos);
    
    std::cout << "ChronolR stabilizer function test passed.\n";
    std::cout << "Generated code:\n" << code << std::endl;
    return 0;
}
