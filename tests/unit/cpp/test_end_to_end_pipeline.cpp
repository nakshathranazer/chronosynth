#include <iostream>
#include <iomanip>
#include <cassert>
#include <fstream>
#include <sstream>
#include <vector>
#include <string>
#include <unordered_map>
#include <optional>
#include <cstdlib>
#include <stdexcept>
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

#include <mockturtle/networks/xag.hpp>
#include <mockturtle/views/depth_view.hpp>
#include <mockturtle/views/topo_view.hpp>
#include <mockturtle/io/verilog_reader.hpp>
#include <lorina/verilog.hpp>

#include "mlir/IR/MLIRContext.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Location.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"

using namespace chronosynth;
using json = nlohmann::json;

static std::string envOr(const char* var, const std::string& fallback) {
    const char* v = std::getenv(var);
    return v ? std::string(v) : fallback;
}
#ifndef SCRIPT_DIR_ENV_DEFAULT
#define SCRIPT_DIR_ENV_DEFAULT "."
#endif

struct GateCost { uint64_t latency_ns; std::string resource; uint64_t deadline_ns; };
static GateCost costForAnd()  { return {50, "dsp0", 500}; }
static GateCost costForXor()  { return {10, "lut0", 200}; }

static void runGroverFixture(const std::string& buildDir, const std::string& scriptDir) {
    std::string cmd =
        "MOCKTURTLE_BUILD=" + envOr("MOCKTURTLE_BUILD", "/home/msi/Combination/mockturtle-master/build") +
        " BUILD_DIR=" + buildDir +
        " bash " + scriptDir + "/test_grover_chronosynth.sh";
    int rc = std::system(cmd.c_str());
    if (rc != 0) { std::cerr << "Grover fixture generation failed\n"; std::exit(1); }
}

// ---------------------------------------------------------------------
// QEC -> MLIR bridge: builds a function with chrono.* ops, attaching
// realistic timing attributes so the schedule is feasible and meaningful.
// ---------------------------------------------------------------------
static mlir::ModuleOp buildQECChronoModule(mlir::MLIRContext &ctx, mlir::OpBuilder &builder) {
    auto module = mlir::ModuleOp::create(mlir::UnknownLoc::get(&ctx));
    builder.setInsertionPointToStart(module.getBody());

    auto i1Type = builder.getI1Type();
    auto funcType = mlir::FunctionType::get(&ctx, {}, {});
    auto func = builder.create<mlir::func::FuncOp>(
        mlir::UnknownLoc::get(&ctx), "qec_round", funcType);
    func.setVisibility(mlir::SymbolTable::Visibility::Private);
    auto *entry = func.addEntryBlock();
    builder.setInsertionPointToStart(entry);

    auto constTrue = builder.create<mlir::arith::ConstantOp>(
        mlir::UnknownLoc::get(&ctx), builder.getBoolAttr(true));
    mlir::Value dummyQubit = constTrue.getResult();

    auto attachTiming = [&](mlir::Operation *op, uint64_t lat, llvm::StringRef res, uint64_t dl) {
        op->setAttr("latency", builder.getI64IntegerAttr(lat));
        op->setAttr("resource", builder.getStringAttr(res));
        op->setAttr("deadline", builder.getI64IntegerAttr(dl));
    };

    // prepare_x (lat 50, deadline 50, resource ancilla_x)
    {
        mlir::OperationState pxState(mlir::UnknownLoc::get(&ctx), "chrono.prepare_x");
        pxState.addOperands(dummyQubit);
        pxState.addTypes(i1Type);
        mlir::Operation *op = builder.create(pxState);
        attachTiming(op, 50, "ancilla_x", 50);
    }

    // prepare_z (lat 50, deadline 50, resource ancilla_z)
    {
        mlir::OperationState pzState(mlir::UnknownLoc::get(&ctx), "chrono.prepare_z");
        pzState.addOperands(dummyQubit);
        pzState.addTypes(i1Type);
        mlir::Operation *op = builder.create(pzState);
        attachTiming(op, 50, "ancilla_z", 50);
    }

    // cx_sweep (lat 200, deadline 250, resource lut0)
    {
        mlir::OperationState sweepX(mlir::UnknownLoc::get(&ctx), "chrono.cx_sweep");
        sweepX.addOperands({dummyQubit, dummyQubit});
        sweepX.addAttribute("basis", builder.getStringAttr("X"));
        mlir::Operation *op = builder.create(sweepX);
        attachTiming(op, 200, "lut0", 250);
    }

    // measure (lat 50, deadline 250, resource dsp0)
    mlir::Value syndrome;
    {
        mlir::OperationState measureState(mlir::UnknownLoc::get(&ctx), "chrono.measure");
        measureState.addOperands(dummyQubit);
        measureState.addTypes(i1Type);
        mlir::Operation *op = builder.create(measureState);
        attachTiming(op, 50, "dsp0", 250);
        syndrome = op->getResult(0);
    }

    // send (lat 10, deadline 260, resource dsp1) – depends on measure
    {
        mlir::OperationState sendState(mlir::UnknownLoc::get(&ctx), "chrono.send");
        sendState.addOperands(syndrome);
        sendState.addAttribute("target", mlir::SymbolRefAttr::get(&ctx, "decoder_fpga"));
        mlir::Operation *op = builder.create(sendState);
        attachTiming(op, 10, "dsp1", 260);
    }

    builder.create<mlir::func::ReturnOp>(mlir::UnknownLoc::get(&ctx));
    builder.setInsertionPointToEnd(module.getBody());

    return module;
}

// ---------------------------------------------------------------------
// XAG -> MLIR bridge: emits chrono.xag_xor / chrono.xag_and
// ---------------------------------------------------------------------
static mlir::func::FuncOp xagToChronoModule(mlir::ModuleOp module,
                                             mlir::OpBuilder& builder,
                                             const mockturtle::xag_network& oracle_xag,
                                             const std::string& funcName) {
    auto i1Type = builder.getI1Type();
    std::vector<mlir::Type> argTypes(oracle_xag.num_pis(), i1Type);
    auto funcType = mlir::FunctionType::get(builder.getContext(), argTypes, {i1Type});
    auto func = builder.create<mlir::func::FuncOp>(
        mlir::UnknownLoc::get(builder.getContext()), funcName, funcType);
    func.setVisibility(mlir::SymbolTable::Visibility::Private);
    auto* entryBlock = func.addEntryBlock();
    builder.setInsertionPointToStart(entryBlock);

    std::unordered_map<mockturtle::xag_network::node, mlir::Value> nodeValue;
    uint32_t piIdx = 0;
    oracle_xag.foreach_pi([&](auto n) { nodeValue[n] = entryBlock->getArgument(piIdx++); });
    nodeValue[oracle_xag.get_node(oracle_xag.get_constant(false))] =
        builder.create<mlir::arith::ConstantOp>(
            mlir::UnknownLoc::get(builder.getContext()), builder.getBoolAttr(false));

    mockturtle::topo_view topo{oracle_xag};
    topo.foreach_gate([&](auto n) {
        std::vector<mockturtle::xag_network::signal> fanins;
        oracle_xag.foreach_fanin(n, [&](auto s) { fanins.push_back(s); });
        assert(fanins.size() == 2 && "expected binary XAG gate");

        auto getVal = [&](auto s) -> mlir::Value {
            mlir::Value v = nodeValue.at(oracle_xag.get_node(s));
            if (oracle_xag.is_complemented(s)) {
                mlir::Value trueC = builder.create<mlir::arith::ConstantOp>(
                    mlir::UnknownLoc::get(builder.getContext()), builder.getBoolAttr(true));
                mlir::OperationState notState(mlir::UnknownLoc::get(builder.getContext()), "arith.xori");
                notState.addOperands({v, trueC});
                notState.addTypes(i1Type);
                v = builder.create(notState)->getResult(0);
            }
            return v;
        };
        mlir::Value lhs = getVal(fanins[0]);
        mlir::Value rhs = getVal(fanins[1]);

        bool isAnd = oracle_xag.is_and(n);
        GateCost cost = isAnd ? costForAnd() : costForXor();
        const char* opName = isAnd ? "chrono.xag_and" : "chrono.xag_xor";

        mlir::OperationState state(mlir::UnknownLoc::get(builder.getContext()), opName);
        state.addOperands({lhs, rhs});
        state.addTypes(i1Type);
        mlir::Operation* op = builder.create(state);
        op->setAttr("latency", builder.getI64IntegerAttr(cost.latency_ns));
        op->setAttr("resource", builder.getStringAttr(cost.resource));
        op->setAttr("deadline", builder.getI64IntegerAttr(cost.deadline_ns));

        nodeValue[n] = op->getResult(0);
    });

    std::vector<mlir::Value> poVals;
    oracle_xag.foreach_po([&](auto s) {
        mlir::Value v = nodeValue.at(oracle_xag.get_node(s));
        if (oracle_xag.is_complemented(s)) {
            // The Grover pipeline is randomised; the PO may be inverted.
            // Mirror the fanin-complement handling: XOR with true.
            mlir::Value trueC = builder.create<mlir::arith::ConstantOp>(
                mlir::UnknownLoc::get(builder.getContext()),
                builder.getBoolAttr(true));
            mlir::OperationState notState(
                mlir::UnknownLoc::get(builder.getContext()), "arith.xori");
            notState.addOperands({v, trueC});
            notState.addTypes(i1Type);
            v = builder.create(notState)->getResult(0);
        }
        poVals.push_back(v);
    });
    assert(poVals.size() == 1 && "expected single-output oracle");
    builder.create<mlir::func::ReturnOp>(mlir::UnknownLoc::get(builder.getContext()), poVals[0]);
    return func;
}

// ---------------------------------------------------------------------
// Extract scheduling ops from a ModuleOp (walks all functions) and assign
// opcodes based on op name.
// ---------------------------------------------------------------------
static std::vector<scheduling::Operation> extractScheduleOpsFromModule(mlir::ModuleOp module) {
    std::unordered_map<mlir::Operation*, uint64_t> opId;
    std::vector<scheduling::Operation> ops;
    uint64_t nextId = 0;
    module.walk([&](mlir::Operation* op) { if (op->hasAttr("latency")) opId[op] = nextId++; });
    module.walk([&](mlir::Operation* op) {
        if (!op->hasAttr("latency")) return;
        uint64_t id = opId[op];
        uint64_t latency = op->getAttrOfType<mlir::IntegerAttr>("latency").getInt();
        std::string resource = op->getAttrOfType<mlir::StringAttr>("resource").str();
        uint64_t deadline = op->getAttrOfType<mlir::IntegerAttr>("deadline").getInt();

        // Determine opcode based on operation name. Fail loudly on unknown
        // ops -- a silent DIGITAL default would let new Chrono ops mis-lower
        // without any indication.
        std::string opcode;
        llvm::StringRef name = op->getName().getStringRef();
        if (name == "chrono.prepare_x" || name == "chrono.prepare_z") opcode = "PULSE";
        else if (name == "chrono.cx_sweep") opcode = "DIGITAL";
        else if (name == "chrono.measure") opcode = "MEASURE";
        else if (name == "chrono.send") opcode = "FEEDBACK";
        else if (name == "chrono.xag_xor" || name == "chrono.xag_and") opcode = "DIGITAL";
        else throw std::runtime_error(
            "extractScheduleOpsFromModule: unsupported Chrono op '" + name.str() + "'");

        std::vector<uint64_t> deps;
        for (mlir::Value operand : op->getOperands())
            if (auto* defOp = operand.getDefiningOp())
                if (auto it = opId.find(defOp); it != opId.end()) deps.push_back(it->second);
        ops.push_back(scheduling::Operation{id, latency, resource, deadline, std::nullopt, std::nullopt, deps, opcode});
    });
    return ops;
}

// ---------------------------------------------------------------------
// Simulate XAG for amplification check (unchanged)
// ---------------------------------------------------------------------
static bool simulateXAG(const mockturtle::xag_network& oracle_xag, uint64_t inputBits) {
    std::unordered_map<mockturtle::xag_network::node, bool> val;
    val[oracle_xag.get_node(oracle_xag.get_constant(false))] = false;
    uint32_t piIdx = 0;
    oracle_xag.foreach_pi([&](auto n) { val[n] = ((inputBits >> piIdx) & 1ULL) != 0; ++piIdx; });
    mockturtle::topo_view topo{oracle_xag};
    topo.foreach_gate([&](auto n) {
        std::vector<mockturtle::xag_network::signal> fanins;
        oracle_xag.foreach_fanin(n, [&](auto s) { fanins.push_back(s); });
        auto getv = [&](auto s) { bool v = val.at(oracle_xag.get_node(s)); return oracle_xag.is_complemented(s) ? !v : v; };
        bool a = getv(fanins[0]), b = getv(fanins[1]);
        val[n] = oracle_xag.is_and(n) ? (a && b) : (a != b);
    });
    bool out = false;
    oracle_xag.foreach_po([&](auto s) { bool v = val.at(oracle_xag.get_node(s)); out = oracle_xag.is_complemented(s) ? !v : v; });
    return out;
}

int main() {
    std::cout << "\n=============================================\n";
    std::cout << "   TRUE END-TO-END PIPELINE TEST\n";
    std::cout << "   (Verilog -> XAG -> Chrono MLIR -> passes -> lowered XAG\n";
    std::cout << "    -> derived schedule -> Control IR)\n";
    std::cout << "=============================================\n";

    const std::string scriptDir = envOr("SCRIPT_DIR", SCRIPT_DIR_ENV_DEFAULT);
    const std::string buildDir = envOr("BUILD_DIR", scriptDir + "/build");

    // Phase 0: QEC Spec & Timing
    std::cout << "\n[Phase 0] QEC Spec & Timing\n---------------------------------------------\n";
    const std::string spec_path = std::string(PROJECT_SOURCE_DIR) + "/hardware_models/qec/surface_code_d5.json";
    phase0::validateQECSpecFromFile(spec_path);
    // The budget's structural invariants, not hard-coded literals.
    const auto& rb = phase0::defaultRoundBudget();
    assert(phase0::getTotalBudgetNs() == rb.totalAllocatedNs());
    assert(phase0::getSafetyMarginNs() == rb.marginNs());
    assert(rb.totalAllocatedNs() + rb.marginNs() == rb.round_deadline_ns);
    assert(rb.marginNs() > 0);
    assert(rb.quantumPhaseNs() >= 510);
    std::cout << "✓ QEC spec + timing budget validated.\n";

    // Fixture: generate Verilog via Grover pipeline
    std::cout << "\n[Fixture] Generating oracle Verilog via grover_fixed.py\n---------------------------------------------\n";
    runGroverFixture(buildDir, scriptDir);
    const std::string verilogFile = buildDir + "/test_oracle.v";
    const std::string metricsFile = buildDir + "/grover_metrics.json";

    std::ifstream metricsIfs(metricsFile);
    assert(metricsIfs.good());
    json metrics; metricsIfs >> metrics;
    std::cout << "✓ Oracle Verilog + grover_metrics.json produced. Top Grover solution: "
              << metrics["grover"]["top_solution"] << "\n";

    // Phase 1: Verilog -> XAG
    std::cout << "\n[Phase 1] Loading real XAG from Verilog\n---------------------------------------------\n";
    mockturtle::xag_network oracle_xag;
    auto result = lorina::read_verilog(verilogFile,
                                       mockturtle::verilog_reader<mockturtle::xag_network>(oracle_xag));
    assert(result == lorina::return_code::success);
    std::cout << "✓ XAG loaded: pis=" << oracle_xag.num_pis()
              << ", pos=" << oracle_xag.num_pos()
              << ", gates=" << oracle_xag.num_gates() << "\n";

    xag::XAGOptimizer optimizer;
    std::cout << "  cost=" << optimizer.computeCost(oracle_xag)
              << ", ANDs=" << optimizer.computeAndCount(oracle_xag)
              << ", depth=" << optimizer.computeDepth(oracle_xag) << "\n";

    // Amplification check
    {
        uint32_t n = oracle_xag.num_pis();
        uint64_t totalStates = 1ULL << n, satisfyingCount = 0;
        for (uint64_t i = 0; i < totalStates; ++i) if (simulateXAG(oracle_xag, i)) ++satisfyingCount;
        double baseline = static_cast<double>(satisfyingCount) / totalStates;
        uint64_t matchedShots = 0, totalShots = 0;
        for (auto& [key, cnt] : metrics["grover"]["counts"].items()) {
            uint64_t shots = cnt.get<uint64_t>(); totalShots += shots;
            uint64_t idx = std::stoull(key, nullptr, 2);
            if (simulateXAG(oracle_xag, idx)) matchedShots += shots;
        }
        double observed = totalShots ? static_cast<double>(matchedShots) / totalShots : 0.0;
        std::cout << "  Grover amplification check: " << satisfyingCount << "/" << totalStates
                  << " states satisfy (baseline=" << baseline
                  << "), observed=" << observed << "\n";
        assert(observed >= 0.5 * baseline);
    }

    // MLIR context and builder
    mlir::MLIRContext context;
    context.getOrLoadDialect<mlir::func::FuncDialect>();
    context.getOrLoadDialect<mlir::arith::ArithDialect>();
    context.loadDialect<chronosynth::ChronoDialect>();
    mlir::OpBuilder builder(&context);

    // Phase 0 -> MLIR bridge (QEC)
    std::cout << "\n[Bridge] Building QEC-derived MLIR module\n---------------------------------------------\n";
    auto qecModule = buildQECChronoModule(context, builder);
    std::cout << "✓ QEC MLIR module built with chrono.prepare_x/prepare_z/cx_sweep/measure/send.\n";

    // Run TimingPreserver on QEC module
    {
        mlir::PassManager qpm(&context);
        qpm.addPass(chrono::createTimingPreserverPass());
        if (mlir::failed(qpm.run(qecModule))) {
            std::cerr << "TimingPreserver failed on QEC module\n";
            return 1;
        }
        std::cout << "✓ TimingPreserver ran on QEC MLIR module.\n";
    }

    // Schedule QEC ops extracted from the QEC module
    std::cout << "\n[Phase 2] Scheduling QEC ops from MLIR\n---------------------------------------------\n";
    auto qecOps = extractScheduleOpsFromModule(qecModule);
    std::cout << "✓ Extracted " << qecOps.size() << " QEC scheduling ops.\n";
    assert(qecOps.size() == 5);
    {
        scheduling::Scheduler qec_scheduler;
        auto qec_schedule = qec_scheduler.schedule(qecOps);
        assert(qec_schedule.feasible);
        // QEC round deadline is 1000 ns; our ops should finish well below that.
        assert(qec_schedule.makespan_ns <= 1000 && "QEC schedule exceeds 1us deadline");
        std::cout << "✓ Z3 schedule for QEC ops feasible: makespan = " << qec_schedule.makespan_ns << " ns\n";
        auto qec_instr = control::generateInstructions(qecOps, qec_schedule);
        assert(qec_instr.size() == qecOps.size() && "QEC instruction count mismatch");
        std::cout << "✓ Control IR instructions generated for QEC ops (" << qec_instr.size() << " entries).\n";

        // Serialize to JSON + binary, inserting WAIT ops for scheduling gaps.
        auto qec_instr_waits = control::insertWaitInstructions(qec_instr, 5);
        control::ControlIRMetadata qec_meta;
        qec_meta.target = "qec_round";
        qec_meta.round_deadline_ns = 1000;
        control::writeControlIRJson(qec_instr_waits, "/tmp/qec_control_ir.json", qec_meta);
        control::writeControlIRBinary(qec_instr_waits, "/tmp/qec_control_ir.bin", qec_meta);
        std::cout << "✓ QEC Control IR artifacts written to /tmp/qec_control_ir.{json,bin} ("
                  << qec_instr_waits.size() << " instructions after WAIT insertion).\n";
        assert(control::readControlIRJson("/tmp/qec_control_ir.json").size()
               == qec_instr_waits.size());
        assert(control::readControlIRBinary("/tmp/qec_control_ir.bin").size()
               == qec_instr_waits.size());
    }

    // XAG -> MLIR bridge
    std::cout << "\n[Bridge] Auto-generating Chrono MLIR from loaded XAG\n---------------------------------------------\n";
    auto module = mlir::ModuleOp::create(mlir::UnknownLoc::get(&context));
    builder.setInsertionPointToStart(module.getBody());
    auto func = xagToChronoModule(module, builder, oracle_xag, "oracle_from_verilog");
    std::cout << "✓ MLIR func generated with " << oracle_xag.num_gates()
              << " chrono.xag_* ops, attributes attached.\n";

    // MLIR passes on XAG module
    std::cout << "\n[Phase 2] MLIR passes on auto-generated module\n---------------------------------------------\n";
    mlir::PassManager pm(&context);
    pm.addPass(chrono::createTimingPreserverPass());
    pm.addPass(chrono::createResourceValidationPass());
    pm.addPass(conversion::createMLIRToXAGPass());
    if (mlir::failed(pm.run(module))) { std::cerr << "MLIR passes failed on XAG module\n"; return 1; }
    std::cout << "✓ TimingPreserver + ResourceValidation + MLIRToXAG all passed.\n";

    const auto& lowered_result = conversion::MLIRToXAGPass::getLastResult();
    bool equiv = conversion::checkXAGEquivalence(lowered_result.xag, oracle_xag);
    assert(equiv && "lowered XAG does not match original");
    std::cout << "✓ Round-trip equivalence: lowered XAG == original oracle XAG.\n";

    // Schedule XAG ops from the XAG module
    std::cout << "\n[Phase 2] Scheduling XAG ops from MLIR\n---------------------------------------------\n";
    auto ops = extractScheduleOpsFromModule(module);
    std::cout << "✓ Extracted " << ops.size() << " XAG scheduling ops.\n";
    assert(ops.size() == 5);
    {
        scheduling::Scheduler z3_scheduler;
        auto schedule = z3_scheduler.schedule(ops);
        assert(schedule.feasible);
        std::cout << "✓ Z3 schedule feasible: makespan = " << schedule.makespan_ns << " ns\n";
        auto instructions = control::generateInstructions(ops, schedule);
        assert(instructions.size() == ops.size());
        std::cout << "✓ Control IR instructions generated (" << instructions.size() << " entries).\n";

        auto instr_waits = control::insertWaitInstructions(instructions, 5);
        control::ControlIRMetadata xag_meta;
        xag_meta.target = "xag_oracle";
        xag_meta.round_deadline_ns = 1000;
        control::writeControlIRJson(instr_waits, "/tmp/xag_control_ir.json", xag_meta);
        control::writeControlIRBinary(instr_waits, "/tmp/xag_control_ir.bin", xag_meta);
        std::cout << "✓ XAG Control IR artifacts written to /tmp/xag_control_ir.{json,bin} ("
                  << instr_waits.size() << " instructions after WAIT insertion).\n";
        assert(control::readControlIRJson("/tmp/xag_control_ir.json").size()
               == instr_waits.size());
        assert(control::readControlIRBinary("/tmp/xag_control_ir.bin").size()
               == instr_waits.size());

        scheduling::GreedyScheduler greedy;
        auto greedy_sched = greedy.schedule(ops);
        assert(greedy_sched.has_value());
        std::cout << "✓ Greedy fallback available.\n";
    }

    // Feedforward + path compression on real XAG
    std::cout << "\n[Phase 1] Feedforward + path compression on real oracle XAG\n---------------------------------------------\n";
    std::vector<uint32_t> meas_inputs;
    oracle_xag.foreach_pi([&](auto n, auto i) { if (i == 0) meas_inputs.push_back(n); });
    auto ff_nodes = xag::find_feedforward_regions(oracle_xag, meas_inputs);
    std::cout << "✓ Feedforward-dependent nodes: " << ff_nodes.size() << "\n";
    auto compressed = xag::xag_path_compression(oracle_xag);
    mockturtle::depth_view depth_orig{oracle_xag};
    mockturtle::depth_view depth_comp{compressed};
    std::cout << "✓ Path compression: depth " << depth_orig.depth() << " -> " << depth_comp.depth() << "\n";

    std::cout << "\n=============================================\n";
    std::cout << "   TRUE PIPELINE COMPLETED SUCCESSFULLY\n";
    std::cout << "   Verilog -> XAG -> Chrono MLIR -> passes -> lowered XAG (equiv-checked)\n";
    std::cout << "   -> derived schedule -> Control IR\n";
    std::cout << "   QEC ops are scheduled with realistic deadlines and opcodes.\n";
    std::cout << "=============================================\n";

    return 0;
}
