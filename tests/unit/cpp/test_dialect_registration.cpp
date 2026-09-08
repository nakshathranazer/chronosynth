#include "chronosynth/Dialect/ChronoDialect.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Location.h"
#include <iostream>

int main() {
    mlir::MLIRContext context;
    context.loadDialect<chronosynth::ChronoDialect>();

    mlir::OpBuilder builder(&context);
    auto module = mlir::ModuleOp::create(mlir::UnknownLoc::get(&context));
    builder.setInsertionPointToStart(module.getBody());

    // Attempt to create a real chrono.prepare_x op
    auto op = builder.create<chronosynth::PrepareXOp>(mlir::UnknownLoc::get(&context));
    if (!op) {
        std::cerr << "Failed to create PrepareXOp\n";
        return 1;
    }
    std::cout << "Chrono dialect registered and can create PrepareXOp successfully.\n";
    return 0;
}
