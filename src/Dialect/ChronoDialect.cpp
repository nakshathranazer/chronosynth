#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/OpDefinition.h"
#include "mlir/Support/LogicalResult.h"

using namespace mlir;

namespace chrono {

LogicalResult verifyResource(Operation* op, StringRef resourceName) {
    if (resourceName.empty()) {
        return op->emitError("resource name must be non‑empty");
    }
    if (resourceName.contains(' ')) {
        return op->emitError("resource name must not contain spaces");
    }
    // Future: check against a hardware model (LUTs, DSPs, etc.)
    return success();
}

} // namespace chrono
