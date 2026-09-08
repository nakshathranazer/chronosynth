#include <iostream>
#include <cstdlib>
#include <string>
#include <cassert>

int main() {
    // Check if mlir-tblgen is available
    int ret = std::system("which mlir-tblgen > /dev/null 2>&1");
    if (ret != 0) {
        std::cout << "mlir-tblgen not found; skipping test (pass).\n";
        return 0;
    }
    const std::string td_file =
        std::string(PROJECT_SOURCE_DIR) + "/include/chronosynth/Dialect/ChronoDialect.td";

    // Hardcode the include path (adjust if different)
    std::string include_path = "/home/msi/llvm-20/include";

    std::string cmd = "mlir-tblgen --gen-dialect-decls -I " + include_path + " " + td_file + " > /dev/null 2>&1";
    std::cout << "Running: " << cmd << std::endl;  // debug
    ret = std::system(cmd.c_str());
    if (ret != 0) {
        std::cerr << "mlir-tblgen validation failed for ChronoDialect.td\n";
        return 1;
    }

    // Also check for ExpectOp
    cmd = "mlir-tblgen --gen-op-defs -I " + include_path + " " + td_file + " | grep -q 'ExpectOp'";
    ret = std::system(cmd.c_str());
    if (ret != 0) {
        std::cerr << "ExpectOp not found in generated op definitions\n";
        return 1;
    }
    std::cout << "ChronoDialect.td validation passed.\n";
    return 0;
}
