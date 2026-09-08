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

using namespace mlir;

int main() {
    MLIRContext context;
    context.getOrLoadDialect<mlir::func::FuncDialect>();
    context.loadDialect<chronosynth::ChronoDialect>();

    ModuleOp module = ModuleOp::create(UnknownLoc::get(&context));
    OpBuilder builder(&context);
    builder.setInsertionPointToStart(module.getBody());

    auto op = builder.create<mlir::func::FuncOp>(UnknownLoc::get(&context), "dummy",
                                                 FunctionType::get(&context, TypeRange{}, TypeRange{}));
    op.setVisibility(mlir::SymbolTable::Visibility::Private);
    op->setAttr("resource", builder.getStringAttr("lut0"));

    PassManager pm(&context);
    pm.addPass(chrono::createResourceValidationPass());
    if (failed(pm.run(module))) {
        std::cerr << "ResourceValidationPass failed on valid resource\n";
        return 1;
    }

    // Test invalid resource
    ModuleOp module2 = ModuleOp::create(UnknownLoc::get(&context));
    OpBuilder builder2(&context);
    builder2.setInsertionPointToStart(module2.getBody());
    auto op2 = builder2.create<mlir::func::FuncOp>(UnknownLoc::get(&context), "dummy2",
                                                   FunctionType::get(&context, TypeRange{}, TypeRange{}));
    op2->setAttr("resource", builder2.getStringAttr("invalid_resource"));

    PassManager pm2(&context);
    pm2.addPass(chrono::createResourceValidationPass());
    if (succeeded(pm2.run(module2))) {
        std::cerr << "ResourceValidationPass should have failed on invalid resource\n";
        return 1;
    }

    std::cout << "All resource validation tests passed (real MLIR pass).\n";
    return 0;
}
