#pragma once

#include "mlir/IR/Dialect.h"
#include "mlir/IR/MLIRContext.h"
#include "llvm/ADT/StringRef.h"

namespace chronosynth {

class ChronoDialect : public mlir::Dialect {
public:
    explicit ChronoDialect(mlir::MLIRContext *context)
        : mlir::Dialect("chrono", context, mlir::TypeID::get<ChronoDialect>()) {}

    static llvm::StringRef getDialectNamespace() { return "chrono"; }
};

} // namespace chronosynth
