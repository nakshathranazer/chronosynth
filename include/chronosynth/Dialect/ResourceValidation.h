#ifndef CHRONOSYNTH_DIALECT_RESOURCE_VALIDATION_H
#define CHRONOSYNTH_DIALECT_RESOURCE_VALIDATION_H

#include "mlir/Pass/Pass.h"

namespace chrono {
std::unique_ptr<mlir::Pass> createResourceValidationPass();
} // namespace chrono

#endif
