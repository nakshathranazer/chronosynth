#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/OpDefinition.h"
#include "mlir/Support/LogicalResult.h"
#include <unordered_set>

using namespace mlir;

namespace chrono {

// Dummy hardware resource list – replace with FPGAModel later
static const std::unordered_set<std::string> VALID_RESOURCES = {
    "lut0", "lut1", "lut2",
    "dsp_slice_0", "dsp_slice_1",
    "bram_0", "bram_1"
};

LogicalResult verifyResource(Operation* op, StringRef resourceName) {
    if (resourceName.empty()) {
        return op->emitError("resource name must be non‑empty");
    }
    if (resourceName.contains(' ')) {
        return op->emitError("resource name must not contain spaces");
    }
    // Check existence
    std::string nameStr = resourceName.str();
    if (VALID_RESOURCES.find(nameStr) == VALID_RESOURCES.end()) {
        return op->emitError("unknown resource: " + nameStr);
    }
    // (Capacity checking would go here – e.g., track usage)
    return success();
}

} // namespace chrono
