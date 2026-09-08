#include "chronosynth/Conversion/MLIRToXAG.h"
#include "chronosynth/Dialect/ChronoDialect.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Location.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include <iostream>

using namespace mlir;
using namespace chronosynth::conversion;

int main() {
    MLIRContext context;
    context.getOrLoadDialect<func::FuncDialect>();
    context.getOrLoadDialect<arith::ArithDialect>();
    context.loadDialect<chronosynth::ChronoDialect>();

    OpBuilder builder(&context);
    auto module = ModuleOp::create(UnknownLoc::get(&context));
    builder.setInsertionPointToStart(module.getBody());

    auto i1Type = builder.getI1Type();
    auto funcType = FunctionType::get(&context, {i1Type, i1Type}, {i1Type});
    auto func = builder.create<func::FuncOp>(UnknownLoc::get(&context), "test_func", funcType);
    func.setVisibility(SymbolTable::Visibility::Private);
    auto* entryBlock = func.addEntryBlock();
    builder.setInsertionPointToStart(entryBlock);

    auto x0 = entryBlock->getArgument(0);
    auto x1 = entryBlock->getArgument(1);

    // Create arith.xori op
    OperationState xorOpState(UnknownLoc::get(&context), "arith.xori");
    xorOpState.addOperands({x0, x1});
    xorOpState.addTypes(i1Type);
    Operation* xorOp = builder.create(xorOpState);

    builder.create<func::ReturnOp>(UnknownLoc::get(&context), xorOp->getResult(0));

    PassManager pm(&context);
    pm.addPass(createMLIRToXAGPass());
    if (failed(pm.run(module))) {
        std::cerr << "MLIR-to-XAG lowering pass failed\n";
        return 1;
    }

    std::cout << "MLIR-to-XAG lowering pass completed successfully.\n";
    return 0;
}
