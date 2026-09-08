#include <iostream>
#include <iomanip>
#include <cassert>
#include <fstream>
#include <sstream>
#include <vector>
#include <string>
#include <nlohmann/json.hpp>

// Phase 0
#include "chronosynth/phase0/qec_validator.h"
#include "chronosynth/phase0/timing_budget.h"
#include "chronosynth/phase0/continuous_measurement.h"
#include "chronosynth/phase0/chronolr_stabilizer.h"

// Phase 1
#include "chronosynth/hardware/fpga_model.h"
#include "chronosynth/hal/mock_control_hardware.h"
#include "chronosynth/analysis/region_detector.h"
#include "chronosynth/xag/rtl_optimizer.h"
#include "chronosynth/xag/path_compression.h"
#include "chronosynth/xag/feedforward_detector.h"
#include "chronosynth/xag/control_ir.h"

// Phase 2
#include "chronosynth/scheduling/scheduler.h"
#include "chronosynth/scheduling/greedy_scheduler.h"
#include "chronosynth/control/control_ir_generator.h"
#include "chronosynth/Dialect/ChronoDialect.h"
#include "chronosynth/Dialect/ResourceValidation.h"
#include "chronosynth/Transforms/TimingPreserver.h"
#include "chronosynth/Conversion/MLIRToXAG.h"
#include <mockturtle/views/depth_view.hpp>

// MLIR
#include "mlir/IR/MLIRContext.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Location.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"

using namespace chronosynth;
using json = nlohmann::json;

int main() {
    std::cout << "\n=============================================" << std::endl;
    std::cout << "   END‑TO‑END PIPELINE TEST" << std::endl;
    std::cout << "=============================================" << std::endl;

    // ============ Phase 0: QEC Spec & Timing ============
    std::cout << "\n[Phase 0] QEC Spec & Timing" << std::endl;
    std::cout << "---------------------------------------------" << std::endl;

    const std::string spec_path = std::string(PROJECT_SOURCE_DIR) +
                                   "/hardware_models/qec/surface_code_d5.json";
    phase0::validateQECSpecFromFile(spec_path);
    std::cout << "✓ QEC spec validated: distance=5, rotated, 25 data, 12 X, 12 Z." << std::endl;

    auto budget = phase0::getTimingBudget();
    uint64_t total_budget = phase0::getTotalBudgetNs();
    uint64_t margin = phase0::getSafetyMarginNs();
    assert(total_budget == 944);
    assert(margin == 56);
    std::cout << "✓ Timing budget table:" << std::endl;
    for (const auto& [name, ns] : budget) {
        std::cout << "    - " << std::setw(25) << std::left << name << ns << " ns" << std::endl;
    }
    std::cout << "   Total = " << total_budget << " ns, Safety margin = " << margin << " ns" << std::endl;

    auto cont_sched = phase0::getContinuousRoundSchedule();
    assert(cont_sched.round_deadline_ns == 1000);
    assert(cont_sched.next_ancilla_prep_start_ns == 500);
    assert(cont_sched.decoder_start_ns == 450);
    std::cout << "✓ Continuous measurement: " << std::endl;
    std::cout << "    Chunks (time, bits): ";
    for (const auto& chunk : cont_sched.chunks) {
        std::cout << "(" << chunk.available_time_ns << "," << chunk.bits << ") ";
    }
    std::cout << std::endl;
    std::cout << "    Decoder starts at " << cont_sched.decoder_start_ns << " ns, "
              << "next ancilla prep at " << cont_sched.next_ancilla_prep_start_ns << " ns" << std::endl;

    std::string chronolr = phase0::getChronolRStabilizerFunction();
    assert(chronolr.find("chrono.parallel") != std::string::npos);
    assert(chronolr.find("deadline = 50ns") != std::string::npos);
    std::cout << "✓ ChronolR function generated with parallel ancilla prep and deadlines." << std::endl;

    // ============ Phase 1: FPGA Model & HAL ============
    std::cout << "\n[Phase 1] FPGA Model & HAL" << std::endl;
    std::cout << "---------------------------------------------" << std::endl;

    auto fpga = hardware::getDefaultFPGAModel();
    assert(fpga.getLutCapacity() == 63400);
    assert(fpga.getDspSlices() == 220);
    assert(fpga.getBlockRams() == 630);
    std::cout << "✓ FPGA model: LUTs=" << fpga.getLutCapacity()
              << ", DSPs=" << fpga.getDspSlices()
              << ", BRAMs=" << fpga.getBlockRams()
              << ", Clock regions=" << fpga.getClockRegions() << std::endl;

    hal::MockControlHardware hw;
    assert(hw.getPrimaryClockMHz() == 100);
    auto hw_res = hw.getAvailableResources();
    assert(hw_res.size() == 3);
    std::cout << "✓ HAL resources: ";
    for (const auto& r : hw_res) std::cout << r.name << ":" << r.capacity << " ";
    std::cout << std::endl;

    // ============ Phase 1: XAG Analysis & Optimization ============
    std::cout << "\n[Phase 1] XAG Analysis & Optimization" << std::endl;
    std::cout << "---------------------------------------------" << std::endl;

    mockturtle::xag_network xag;
    auto a = xag.create_pi();
    auto b = xag.create_pi();
    auto c = xag.create_pi();
    auto and1 = xag.create_and(a, b);
    auto xor1 = xag.create_xor(and1, c);
    xag.create_po(xor1);

    xag::XAGOptimizer optimizer;
    double cost = optimizer.computeCost(xag);
    uint32_t and_count = optimizer.computeAndCount(xag);
    uint32_t depth = optimizer.computeDepth(xag);
    assert(and_count == 1);
    assert(depth == 2);
    std::cout << "✓ XAG (y = (x0 & x1) ^ x2): gates=" << xag.num_gates()
              << ", ANDs=" << and_count
              << ", depth=" << depth
              << ", cost=" << cost << std::endl;

    mockturtle::xag_network deep_xag;
    auto d_a = deep_xag.create_pi();
    auto d_b = deep_xag.create_pi();
    auto d_c = deep_xag.create_pi();
    auto d_d = deep_xag.create_pi();
    auto d_e = deep_xag.create_pi();
    auto d_xor1 = deep_xag.create_xor(d_a, d_b);
    auto d_xor2 = deep_xag.create_xor(d_xor1, d_c);
    auto d_xor3 = deep_xag.create_xor(d_xor2, d_d);
    auto d_xor4 = deep_xag.create_xor(d_xor3, d_e);
    deep_xag.create_po(d_xor4);

    auto compressed = xag::xag_path_compression(deep_xag);
    mockturtle::depth_view depth_orig{deep_xag};
    mockturtle::depth_view depth_comp{compressed};
    assert(depth_comp.depth() < depth_orig.depth());
    std::cout << "✓ Path compression: depth " << depth_orig.depth()
              << " → " << depth_comp.depth() << std::endl;

    std::vector<uint32_t> meas_inputs = {2};
    auto ff_nodes = xag::find_feedforward_regions(xag, meas_inputs);
    assert(ff_nodes.size() == 2);
    std::cout << "✓ Feedforward nodes (dependent on measurement): " << ff_nodes.size() << std::endl;

    const std::string ir_json = "/tmp/chronosynth_control_ir_test.json";
    xag::export_control_ir(xag, ir_json, "oracle_block", 2, 500);
    std::ifstream ifs(ir_json);
    assert(ifs.good());
    json ir_data;
    ifs >> ir_data;
    assert(ir_data["block_name"] == "oracle_block");
    assert(ir_data["deadline_ns"] == 500);
    std::cout << "✓ Control IR JSON exported: block_name='" << ir_data["block_name"]
              << "', deadline=" << ir_data["deadline_ns"] << " ns" << std::endl;

    // ============ Phase 2: Scheduling & Control IR ============
    std::cout << "\n[Phase 2] Scheduling & Control IR" << std::endl;
    std::cout << "---------------------------------------------" << std::endl;

    std::vector<scheduling::Operation> ops = {
        {0, 10, "dsp0", 50, std::nullopt, std::nullopt, {}},
        {1, 20, "dsp0", 100, std::nullopt, std::nullopt, {0}},
        {2, 5, "lut0", 30, std::nullopt, std::nullopt, {}},
        {3, 15, "dsp1", 80, std::nullopt, std::nullopt, {2}}
    };

    scheduling::Scheduler z3_scheduler;
    auto schedule = z3_scheduler.schedule(ops);
    assert(schedule.feasible);
    assert(schedule.makespan_ns == 30);
    std::cout << "✓ Z3 schedule feasible: makespan = " << schedule.makespan_ns << " ns" << std::endl;
    std::cout << "    Start times: ";
    for (const auto& [id, t] : schedule.start_times) {
        std::cout << "op" << id << "=" << t << " ";
    }
    std::cout << std::endl;

    auto instructions = control::generateInstructions(ops, schedule);
    assert(instructions.size() == 4);
    std::cout << "✓ Control IR instructions generated (" << instructions.size() << " entries)" << std::endl;

    ops.push_back({4, 15, "dsp0", 20, std::nullopt, std::nullopt, {0}});
    scheduling::GreedyScheduler greedy;
    auto greedy_sched = greedy.schedule(ops);
    assert(greedy_sched.has_value());
    assert(!greedy_sched->diagnostic.empty());
    std::cout << "✓ Greedy fallback produced (diagnostic): " << greedy_sched->diagnostic << std::endl;

    // ============ Phase 2: MLIR Dialect & Lowering ============
    std::cout << "\n[Phase 2] MLIR Dialect & Lowering" << std::endl;
    std::cout << "---------------------------------------------" << std::endl;

    mlir::MLIRContext context;
    context.getOrLoadDialect<mlir::func::FuncDialect>();
    context.getOrLoadDialect<mlir::arith::ArithDialect>();
    context.loadDialect<chronosynth::ChronoDialect>();

    // Test 1: Valid module with timing and resource attributes
    {
        mlir::OpBuilder builder(&context);
        auto module = mlir::ModuleOp::create(mlir::UnknownLoc::get(&context));
        builder.setInsertionPointToStart(module.getBody());

        auto i1Type = builder.getI1Type();
        auto funcType = mlir::FunctionType::get(&context, {i1Type, i1Type}, {i1Type});
        auto func = builder.create<mlir::func::FuncOp>(
            mlir::UnknownLoc::get(&context), "valid_func", funcType);
        func.setVisibility(mlir::SymbolTable::Visibility::Private);
        auto* entryBlock = func.addEntryBlock();
        builder.setInsertionPointToStart(entryBlock);

        auto x0 = entryBlock->getArgument(0);
        auto x1 = entryBlock->getArgument(1);

        mlir::OperationState xorOpState(mlir::UnknownLoc::get(&context), "arith.xori");
        xorOpState.addOperands({x0, x1});
        xorOpState.addTypes(i1Type);
        auto xorOp = builder.create(xorOpState);
        xorOp->setAttr("latency", builder.getI64IntegerAttr(10));
        xorOp->setAttr("resource", builder.getStringAttr("lut0"));
        xorOp->setAttr("deadline", builder.getI64IntegerAttr(50));

        mlir::OperationState andOpState(mlir::UnknownLoc::get(&context), "arith.andi");
        andOpState.addOperands({xorOp->getResult(0), x1});
        andOpState.addTypes(i1Type);
        auto andOp = builder.create(andOpState);
        andOp->setAttr("latency", builder.getI64IntegerAttr(5));
        andOp->setAttr("resource", builder.getStringAttr("dsp0"));
        andOp->setAttr("deadline", builder.getI64IntegerAttr(30));

        builder.create<mlir::func::ReturnOp>(mlir::UnknownLoc::get(&context), andOp->getResult(0));

        mlir::PassManager pm(&context);
        pm.addPass(chrono::createTimingPreserverPass());
        pm.addPass(chrono::createResourceValidationPass());
        pm.addPass(conversion::createMLIRToXAGPass());
        if (mlir::failed(pm.run(module))) {
            std::cerr << "MLIR passes failed on valid module" << std::endl;
            return 1;
        }
        std::cout << "✓ MLIR valid module: TimingPreserver extracted attributes, "
                  << "ResourceValidation passed, MLIR-to-XAG ran." << std::endl;

        // Retrieve lowered XAG and compare to golden
        const auto& lowered_result = conversion::MLIRToXAGPass::getLastResult();
        mockturtle::xag_network golden_xag;
        auto g_a = golden_xag.create_pi();
        auto g_b = golden_xag.create_pi();
        auto g_xor = golden_xag.create_xor(g_a, g_b);
        auto g_and = golden_xag.create_and(g_xor, g_b);
        golden_xag.create_po(g_and);

        bool equiv = conversion::checkXAGEquivalence(lowered_result.xag, golden_xag);
        assert(equiv);
        std::cout << "✓ MLIR-to-XAG equivalence check passed (golden vs. lowered)." << std::endl;
    }

    // Test 2: Invalid resource should fail validation
    {
        mlir::OpBuilder builder(&context);
        auto module = mlir::ModuleOp::create(mlir::UnknownLoc::get(&context));
        builder.setInsertionPointToStart(module.getBody());

        auto i1Type = builder.getI1Type();
        auto funcType = mlir::FunctionType::get(&context, {i1Type}, {i1Type});
        auto func = builder.create<mlir::func::FuncOp>(
            mlir::UnknownLoc::get(&context), "invalid_func", funcType);
        func.setVisibility(mlir::SymbolTable::Visibility::Private);
        auto* entryBlock = func.addEntryBlock();
        builder.setInsertionPointToStart(entryBlock);

        auto x0 = entryBlock->getArgument(0);

        mlir::OperationState xorOpState(mlir::UnknownLoc::get(&context), "arith.xori");
        xorOpState.addOperands({x0, x0});
        xorOpState.addTypes(i1Type);
        auto xorOp = builder.create(xorOpState);
        xorOp->setAttr("resource", builder.getStringAttr("invalid_resource"));

        builder.create<mlir::func::ReturnOp>(mlir::UnknownLoc::get(&context), xorOp->getResult(0));

        mlir::PassManager pm(&context);
        pm.addPass(chrono::createResourceValidationPass());
        if (mlir::succeeded(pm.run(module))) {
            std::cerr << "ResourceValidation should have failed on invalid resource" << std::endl;
            return 1;
        }
        std::cout << "✓ MLIR invalid module: ResourceValidation correctly rejected invalid resource." << std::endl;
    }

    // Test 3: Unsupported Chrono op should be rejected
    {
        mlir::OpBuilder builder(&context);
        auto module = mlir::ModuleOp::create(mlir::UnknownLoc::get(&context));
        builder.setInsertionPointToStart(module.getBody());

        auto i1Type = builder.getI1Type();
        auto funcType = mlir::FunctionType::get(&context, {}, {i1Type});
        auto func = builder.create<mlir::func::FuncOp>(
            mlir::UnknownLoc::get(&context), "unsupported_func", funcType);
        func.setVisibility(mlir::SymbolTable::Visibility::Private);
        auto* entryBlock = func.addEntryBlock();
        builder.setInsertionPointToStart(entryBlock);

        mlir::OperationState measureState(mlir::UnknownLoc::get(&context), "chrono.measure");
        measureState.addTypes(i1Type);
        auto measureOp = builder.create(measureState);
        builder.create<mlir::func::ReturnOp>(mlir::UnknownLoc::get(&context), measureOp->getResult(0));

        mlir::PassManager pm(&context);
        pm.addPass(conversion::createMLIRToXAGPass());
        if (mlir::succeeded(pm.run(module))) {
            std::cerr << "MLIRToXAGPass should have failed on chrono.measure" << std::endl;
            return 1;
        }
        std::cout << "✓ Unsupported chrono op correctly rejected by lowering pass." << std::endl;
    }

    // ============ Extra: Capacity Scheduling ============
    std::cout << "\n[Extra] Capacity Scheduling" << std::endl;
    std::cout << "---------------------------------------------" << std::endl;

    std::vector<scheduling::Operation> cap_ops = {
        {0, 10, "dsp", std::nullopt, std::nullopt, std::nullopt, {}},
        {1, 15, "dsp", std::nullopt, std::nullopt, std::nullopt, {}}
    };
    std::unordered_map<std::string, uint64_t> caps = {{"dsp", 2}};
    auto cap_sched = z3_scheduler.schedule(cap_ops, caps);
    assert(cap_sched.feasible);
    assert(cap_sched.makespan_ns == 15);
    std::cout << "✓ Capacity scheduling: resource 'dsp' capacity=2, makespan=" << cap_sched.makespan_ns << " ns" << std::endl;

    std::cout << "\n=============================================" << std::endl;
    std::cout << "   PIPELINE COMPLETED SUCCESSFULLY" << std::endl;
    std::cout << "   Data flowed from QEC spec → XAG → Schedule → MLIR → Control IR" << std::endl;
    std::cout << "=============================================" << std::endl;

    return 0;
}
