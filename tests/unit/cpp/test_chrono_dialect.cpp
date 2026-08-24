#include <iostream>
#include <fstream>
#include <string>
#include <cassert>

int main() {
    
    const std::string dialect_file = std::string(PROJECT_SOURCE_DIR) + "/include/chronosynth/Dialect/ChronoDialect.td";
    std::ifstream file(dialect_file);
    assert(file.is_open() && "ChronoDialect.td not found");

    std::string content;
    std::string line;
    while (std::getline(file, line)) {
        content += line + "\n";
    }

    // Check that the dialect is defined
    assert(content.find("def Chrono_Dialect") != std::string::npos);
    // Check for key operations
    assert(content.find("ExpectOp") != std::string::npos);
    assert(content.find("PrepareXOp") != std::string::npos);
    assert(content.find("PrepareZOp") != std::string::npos);
    assert(content.find("CXSweepOp") != std::string::npos);
    assert(content.find("MeasureOp") != std::string::npos);
    assert(content.find("SendOp") != std::string::npos);
    assert(content.find("XAGXorOp") != std::string::npos);
    assert(content.find("XAGAndOp") != std::string::npos);
    assert(content.find("ParallelOp") != std::string::npos);
    // Check for latency, resource, deadline attributes
    assert(content.find("LatencyAttr") != std::string::npos);
    assert(content.find("ResourceAttr") != std::string::npos);
    assert(content.find("DeadlineAttr") != std::string::npos);

    std::cout << "ChronoDialect.td validation passed.\n";
    return 0;
}
