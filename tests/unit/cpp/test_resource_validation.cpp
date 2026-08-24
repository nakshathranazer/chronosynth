#include <iostream>
#include <cassert>
#include <unordered_set>
#include <string>

static const std::unordered_set<std::string> VALID_RESOURCES = {
    "lut0", "lut1", "lut2",
    "dsp_slice_0", "dsp_slice_1",
    "bram_0", "bram_1"
};

static bool isResourceValid(const std::string& name) {
    return !name.empty() && name.find(' ') == std::string::npos &&
           VALID_RESOURCES.find(name) != VALID_RESOURCES.end();
}

int main() {
    // Valid resources
    assert(isResourceValid("lut0"));
    assert(isResourceValid("dsp_slice_1"));
    // Invalid (does not exist)
    assert(!isResourceValid("lut5"));
    assert(!isResourceValid("dsp_2"));
    // Invalid (empty or spaces)
    assert(!isResourceValid(""));
    assert(!isResourceValid("lut 0"));
    std::cout << "All resource validation tests passed (including existence).\n";
    return 0;
}
