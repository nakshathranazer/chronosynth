#pragma once

#include "mlir/IR/Dialect.h"
#include "mlir/IR/MLIRContext.h"
#include "llvm/ADT/StringRef.h"
#include "chronosynth/Dialect/ChronoOps.h"

namespace chronosynth {

class ChronoDialect : public mlir::Dialect {
public:
    explicit ChronoDialect(mlir::MLIRContext *context);
    static llvm::StringRef getDialectNamespace() { return "chrono"; }
};

} // namespace chronosynth
