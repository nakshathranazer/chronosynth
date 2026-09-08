#include "chronosynth/Conversion/MLIRToXAG.h"
#include "chronosynth/Dialect/ChronoDialect.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include <iostream>

int main() {
    mlir::MLIRContext context;
    context.getOrLoadDialect<mlir::func::FuncDialect>();
    context.loadDialect<chronosynth::ChronoDialect>();

    mlir::OpBuilder builder(&context);
    auto module = mlir::ModuleOp::create(mlir::UnknownLoc::get(&context));
    builder.setInsertionPointToStart(module.getBody());

    auto i1Type = builder.getI1Type();
    auto funcType = mlir::FunctionType::get(&context, {}, {i1Type});
    auto func = builder.create<mlir::func::FuncOp>(mlir::UnknownLoc::get(&context), "unsupported", funcType);
    func.setVisibility(mlir::SymbolTable::Visibility::Private);
    auto* entryBlock = func.addEntryBlock();
    builder.setInsertionPointToStart(entryBlock);

    // Create a chrono.measure op (unsupported for XAG lowering)
    mlir::OperationState measureState(mlir::UnknownLoc::get(&context), "chrono.measure");
    measureState.addTypes(i1Type);
    auto measureOp = builder.create(measureState);
    builder.create<mlir::func::ReturnOp>(mlir::UnknownLoc::get(&context), measureOp->getResult(0));

    // Run only MLIRToXAGPass; it should fail
    mlir::PassManager pm(&context);
    pm.addPass(chronosynth::conversion::createMLIRToXAGPass());
    if (mlir::succeeded(pm.run(module))) {
        std::cerr << "ERROR: MLIRToXAGPass should have failed on chrono.measure\n";
        return 1;
    }
    std::cout << "✓ Unsupported chrono op correctly rejected by lowering pass.\n";
    return 0;
}
