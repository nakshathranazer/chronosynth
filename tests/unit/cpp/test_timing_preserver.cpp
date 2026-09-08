#include <chronosynth/Dialect/ChronoDialect.h>
#include <iostream>
#include <cassert>
#include <mlir/IR/Builders.h>
#include <mlir/IR/MLIRContext.h>
#include <mlir/IR/BuiltinOps.h>      // for ModuleOp
#include <mlir/IR/Location.h>        // for UnknownLoc
#include <mlir/Pass/PassManager.h>
#include <mlir/Dialect/Func/IR/FuncOps.h>
#include <chronosynth/Dialect/ResourceValidation.h>
#include <chronosynth/Transforms/TimingPreserver.h>

using namespace mlir;

int main() {
    MLIRContext context;
    context.getOrLoadDialect<mlir::func::FuncDialect>();
    context.loadDialect<chronosynth::ChronoDialect>();

    ModuleOp module = ModuleOp::create(UnknownLoc::get(&context));
    OpBuilder builder(&context);
    builder.setInsertionPointToStart(module.getBody());

    auto op = builder.create<mlir::func::FuncOp>(UnknownLoc::get(&context), "test",
                                                 FunctionType::get(&context, TypeRange{}, TypeRange{}));
    op.setVisibility(mlir::SymbolTable::Visibility::Private);
    op->setAttr("latency", builder.getI64IntegerAttr(100));
    op->setAttr("resource", builder.getStringAttr("dsp0"));
    op->setAttr("deadline", builder.getI64IntegerAttr(500));

    PassManager pm(&context);
    pm.addPass(chrono::createTimingPreserverPass());
    if (failed(pm.run(module))) {
        std::cerr << "TimingPreserverPass failed\n";
        return 1;
    }
    std::cout << "TimingPreserver test passed (real pass).\n";
    return 0;
}
