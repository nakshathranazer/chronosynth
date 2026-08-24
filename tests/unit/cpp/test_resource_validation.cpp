#include <iostream>
#include <cassert>
#include <string>

// Simple validation logic (same as in ChronoDialect.cpp)
static bool isResourceNameValid(const std::string& name) {
    return !name.empty() && name.find(' ') == std::string::npos;
}

int main() {
    // Valid resource names
    assert(isResourceNameValid("lut0"));
    assert(isResourceNameValid("dsp_slice_1"));
    assert(isResourceNameValid("bram_2"));

    // Invalid resource names
    assert(!isResourceNameValid(""));
    assert(!isResourceNameValid("lut 0"));
    assert(!isResourceNameValid("dsp slice"));

    std::cout << "All resource validation tests passed.\n";
    return 0;
}
