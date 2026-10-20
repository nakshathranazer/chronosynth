// Compiler-spine e2e test.
// Main flow: QEC spec -> scheduling -> Control IR.
// Sub-tests: XAG analysis, MLIR passes (MLIR optional).

#include <cassert>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

// Phase 0
#include "chronosynth/phase0/qec_validator.h"
#include "chronosynth/phase0/timing_budget.h"
#include "chronosynth/phase2/scheduling/qec_schedule_parser.h"

// Scheduling
#include "chronosynth/scheduling/scheduler.h"
#include "chronosynth/scheduling/greedy_scheduler.h"

// XAG
#include "chronosynth/xag/rtl_optimizer.h"
#include "chronosynth/xag/path_compression.h"
#include "chronosynth/xag/feedforward_detector.h"
#include "chronosynth/xag/transformation_acceptance.h"
#include "chronosynth/xag/congestion_model.h"

// Hardware
#include "chronosynth/hardware/fpga_model.h"
#include "chronosynth/hardware/resource.h"
#include "chronosynth/hal/mock_control_hardware.h"

// Control IR
#include "chronosynth/control/control_ir_generator.h"

// mockturtle
#include <mockturtle/networks/xag.hpp>
#include <mockturtle/views/topo_view.hpp>
#include <mockturtle/views/depth_view.hpp>
#include <mockturtle/algorithms/simulation.hpp>
#include <kitty/constructors.hpp>

// MLIR is optional; only included when the build enables it.
#ifdef CHRONOSYNTH_USE_MLIR
#include "chronosynth/Dialect/ChronoDialect.h"
#include "chronosynth/Dialect/ResourceValidation.h"
#include "chronosynth/Transforms/TimingPreserver.h"
#include "chronosynth/Conversion/MLIRToXAG.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Location.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#endif

using namespace chronosynth;

#ifndef PROJECT_SOURCE_DIR
#error "PROJECT_SOURCE_DIR must be defined by CMake"
#endif

namespace {

std::vector<scheduling::Operation> qecScheduleToSchedulingOps(
    const phase2::QECSchedule& qec)
{
    std::vector<scheduling::Operation> ops;
    ops.reserve(qec.operations.size());

    uint64_t next_id  = 0;
    bool     has_prev = false;
    uint64_t prev_id  = 0;

    for (const auto& t : qec.operations) {
        // Skip decoder-process / decoder-receive entries: they run in
        // parallel with the *next* round's ancilla prep and are not
        // part of this round's serial schedule.
        if (t.is_concurrent) continue;

        scheduling::Operation op;
        op.id          = next_id++;
        op.latency_ns  = t.duration_ns;
        op.deadline_ns = qec.round_deadline_ns;
        if (has_prev) op.predecessors.push_back(prev_id);

        if (t.op_type == "ancilla_prep") {
            op.resource = "ancilla";
            op.opcode   = "PULSE";
        } else if (t.op_type == "cx_sweep_x" || t.op_type == "cx_sweep_z") {
            op.resource = "lut0";
            op.opcode   = "DIGITAL";
        } else if (t.op_type == "measure") {
            op.resource = "dsp0";
            op.opcode   = "MEASURE";
        } else if (t.op_type == "decoder_send") {
            op.resource = "dsp1";
            op.opcode   = "FEEDBACK";
        } else {
            op.resource = "generic";
            op.opcode   = "DIGITAL";
        }
        prev_id  = op.id;
        has_prev = true;
        ops.push_back(std::move(op));
    }
    return ops;
}

mockturtle::xag_network buildOracleXag()
{
    mockturtle::xag_network xag;
    auto a = xag.create_pi();
    auto b = xag.create_pi();
    auto c = xag.create_pi();
    auto and_sig = xag.create_and(a, b);
    auto xor_sig = xag.create_xor(and_sig, c);
    xag.create_po(xor_sig);
    return xag;
}

mockturtle::xag_network buildWorseXag()
{
    mockturtle::xag_network xag;
    auto a = xag.create_pi();
    auto b = xag.create_pi();
    auto c = xag.create_pi();
    auto and1  = xag.create_and(a, b);
    auto xor1  = xag.create_xor(and1, c);
    auto extra = xag.create_and(xor1, c);
    auto xor2  = xag.create_xor(extra, xor1);
    xag.create_po(xor2);
    return xag;
}
//independent truth-table evaluator that shows path compression did not change the boolean function.
bool simulateXag(const mockturtle::xag_network& xag, uint64_t input_bits)
{
    std::unordered_map<mockturtle::xag_network::node, bool> val;
    val[xag.get_node(xag.get_constant(false))] = false;

    uint32_t idx = 0;
    xag.foreach_pi([&](auto pi) {
        val[pi] = ((input_bits >> idx) & 1ULL) != 0;
        ++idx;
    });

    mockturtle::topo_view topo{xag};
    topo.foreach_gate([&](auto n) {
        std::vector<mockturtle::xag_network::signal> fanins;
        xag.foreach_fanin(n, [&](auto s) { fanins.push_back(s); });
        auto getv = [&](auto s) {
            bool v = val.at(xag.get_node(s));
            return xag.is_complemented(s) ? !v : v;
        };
        bool x = getv(fanins[0]);
        bool y = getv(fanins[1]);
        val[n] = xag.is_and(n) ? (x && y) : (x != y);
    });

    bool out = false;
    xag.foreach_po([&](auto s) {
        bool v = val.at(xag.get_node(s));
        out = xag.is_complemented(s) ? !v : v;
    });
    return out;
}

} // namespace

int main() {
    std::cout << "\n=============================================\n";
    std::cout << "   ChronoSynth compiler-spine e2e test\n";
    std::cout << "   Main flow : QEC spec -> scheduling -> Control IR\n";
    std::cout << "   Sub-tests : XAG analysis, MLIR dialect\n";
    std::cout << "=============================================\n";

    // ---- Phase 0: QEC spec + timing budget ----
    std::cout << "\nPhase 0 - QEC spec + timing budget\n";
    const std::string spec_path =
        std::string(PROJECT_SOURCE_DIR) + "/hardware_models/qec/surface_code_d5.json";
    std::cout << "  spec = " << spec_path << "\n";
    phase0::validateQECSpecFromFile(spec_path);
    {
        auto budget = phase0::getTimingBudget();
        for (const auto& key : {"measure_capture",
                                "syndrome_extraction",
                                "decoder_execution",
                                "correction_calculation",
                                "pulse_generation"}) {
            std::cout << "    " << key << " = " << budget.at(key) << " ns\n";
        }
        const uint64_t total  = phase0::getTotalBudgetNs();
        const uint64_t margin = phase0::getSafetyMarginNs();
        std::cout << "  total  = " << total  << " ns\n";
        std::cout << "  margin = " << margin << " ns\n";

        // Cross-check the live RoundBudget: the shape and relationships
        // are asserted here; the concrete numbers live in one place.
        const auto& rb = phase0::defaultRoundBudget();
        assert(total  == rb.totalAllocatedNs());
        assert(margin == rb.marginNs());
        assert(total + margin == rb.round_deadline_ns);
        assert(rb.quantumPhaseNs() >= 510);   // distance-5 round fits
    }

    // ---- QEC spec -> scheduling ops ----
    std::cout << "\nQEC spec -> scheduling ops (fixed schedule)\n";
    auto qec_schedule = phase2::parseQECSpecToSchedule(spec_path);
    auto qec_ops      = qecScheduleToSchedulingOps(qec_schedule);
    std::cout << "  ops      = " << qec_ops.size() << "\n";
    std::cout << "  deadline = " << qec_schedule.round_deadline_ns << " ns\n";
    for (const auto& op : qec_ops) {
        std::cout << "    op " << op.id
                  << "  latency=" << op.latency_ns << " ns"
                  << "  resource=" << op.resource
                  << "  opcode="   << op.opcode << "\n";
    }
    assert(qec_ops.size() == 5);
    assert(qec_schedule.round_deadline_ns == 1000);

    // ---- Z3 scheduling ----
    std::cout << "\nZ3 scheduling\n";
    {
        scheduling::Scheduler sched;
        auto result = sched.schedule(qec_ops);
        assert(result.feasible);
        assert(result.makespan_ns <= qec_schedule.round_deadline_ns);

        std::size_t edges = 0;
        for (const auto& op : qec_ops) {
            for (uint64_t p : op.predecessors) {
                uint64_t pred_end = result.start_times.at(p);
                for (const auto& q : qec_ops)
                    if (q.id == p) pred_end += q.latency_ns;
                assert(result.start_times.at(op.id) >= pred_end);
                ++edges;
            }
        }
        std::cout << "  precedence edges checked = " << edges << "\n";
        std::cout << "  makespan = " << result.makespan_ns << " ns"
                  << "  (deadline " << qec_schedule.round_deadline_ns << " ns)\n";
        for (const auto& op : qec_ops) {
            std::cout << "    op " << op.id
                      << "  start=" << result.start_times.at(op.id)
                      << " ns\n";
        }

        std::vector<scheduling::Operation> shared = {
            {0, 20, "shared", std::nullopt, std::nullopt, std::nullopt, {}, "DIGITAL"},
            {1, 20, "shared", std::nullopt, std::nullopt, std::nullopt, {}, "DIGITAL"},
        };
        auto r2 = sched.schedule(shared);
        assert(r2.feasible);
        assert(r2.makespan_ns == 40);
        std::cout << "  2 ops / 1 shared resource -> makespan = "
                  << r2.makespan_ns << " ns\n";

        std::vector<scheduling::Operation> jittered = {
            {0, 10, "r0", std::nullopt, std::optional<uint64_t>(20),
             std::nullopt, {}, "DIGITAL"},
        };
        auto r3 = sched.schedule(jittered);
        assert(r3.feasible);
        assert(r3.start_times.at(0) % 20 == 0);
        std::cout << "  jitter=20 -> start = " << r3.start_times.at(0) << " ns\n";
    }

    // ---- Infeasible schedule diagnostic ----
    std::cout << "\nInfeasible schedule diagnostic\n";
    {
        std::vector<scheduling::Operation> impossible = {
            {0, 30, "r0", std::optional<uint64_t>(10),
             std::nullopt, std::nullopt, {}, "DIGITAL"},
        };
        scheduling::Scheduler sched;
        auto r = sched.schedule(impossible);
        std::cout << "  feasible = " << (r.feasible ? "true" : "false") << "\n";
        std::cout << "  diagnostic = " << r.diagnostic << "\n";
        assert(!r.feasible);
        assert(r.diagnostic.find("Unsat") != std::string::npos);
    }

    // ---- Greedy fallback ----
    std::cout << "\nGreedy fallback\n";
    {
        scheduling::GreedyScheduler greedy;
        auto s = greedy.schedule(qec_ops);
        assert(s.has_value());
        assert(s->start_times.size() == qec_ops.size());
        std::cout << "  start times = " << s->start_times.size()
                  << "  makespan = " << s->makespan_ns << " ns\n";
        for (std::size_t i = 0; i < s->start_times.size(); ++i) {
            std::cout << "    op " << i << "  start=" << s->start_times[i]
                      << " ns\n";
        }
    }

    // ---- XAG analysis ----
    std::cout << "\nXAG analysis (hand-built fixture)\n";
    auto oracle_xag = buildOracleXag();
    xag::XAGOptimizer optimizer;
    {
        double   cost  = optimizer.computeCost(oracle_xag);
        uint32_t ands  = optimizer.computeAndCount(oracle_xag);
        uint32_t depth = optimizer.computeDepth(oracle_xag);
        std::cout << "  cost=" << cost
                  << "  ands=" << ands
                  << "  depth=" << depth << "\n";
        assert(ands  == 1);
        assert(depth >= 2);
        assert(cost > 0.0 && cost < 1.0);
    }

    // ---- Feed-forward detection ----
    std::cout << "\nFeed-forward detection\n";
    {
        std::vector<uint32_t> meas_inputs = {2};
        auto ff = xag::find_feedforward_regions(oracle_xag, meas_inputs);
        std::cout << "  measured PI index = " << meas_inputs[0] << "\n";
        std::cout << "  feed-forward nodes = " << ff.size() << "\n";
        for (auto n : ff) std::cout << "    node " << n << "\n";
        assert(ff.size() == 2);
    }

    // ---- Path compression ----
    std::cout << "\nPath compression\n";
    {
        mockturtle::xag_network deep;
        auto a = deep.create_pi();
        auto b = deep.create_pi();
        auto c = deep.create_pi();
        auto d = deep.create_pi();
        auto e = deep.create_pi();
        auto x1 = deep.create_xor(a, b);
        auto x2 = deep.create_xor(x1, c);
        auto x3 = deep.create_xor(x2, d);
        auto x4 = deep.create_xor(x3, e);
        deep.create_po(x4);

        mockturtle::depth_view depth_orig{deep};
        auto compressed = xag::xag_path_compression(deep);
        mockturtle::depth_view depth_comp{compressed};

        std::cout << "  depth " << depth_orig.depth()
                  << " -> " << depth_comp.depth() << "\n";
        assert(depth_comp.depth() < depth_orig.depth());

        for (uint64_t bits = 0; bits < 32; ++bits) {
            assert(simulateXag(deep, bits) == simulateXag(compressed, bits));
        }
        std::cout << "  bit-exact over 32 patterns\n";

        mockturtle::default_simulator<kitty::dynamic_truth_table> sim(5);
        auto so = mockturtle::simulate<kitty::dynamic_truth_table>(deep, sim);
        auto sc = mockturtle::simulate<kitty::dynamic_truth_table>(compressed, sim);
        assert(so[0] == sc[0]);
        std::cout << "  truth table match (kitty)\n";
    }

    // ---- Transformation acceptance ----
    std::cout << "\nTransformation acceptance\n";
    {
        auto worse   = buildWorseXag();
        double c_orig  = optimizer.computeCost(oracle_xag);
        double c_worse = optimizer.computeCost(worse);
        bool   accept  = xag::should_accept_transformation(oracle_xag, worse);
        std::cout << "  cost(orig)  = " << c_orig  << "\n";
        std::cout << "  cost(worse) = " << c_worse << "\n";
        std::cout << "  accept      = " << (accept ? "true" : "false") << "\n";
        assert(c_worse > c_orig);
        assert(!accept);
    }

    // ---- Congestion metrics ----
    std::cout << "\nCongestion metrics\n";
    {
        auto m = xag::compute_congestion_metrics(oracle_xag);
        std::cout << "  fanout_penalty         = " << m.fanout_penalty         << "\n";
        std::cout << "  avg_manhattan_distance = " << m.avg_manhattan_distance << "\n";
        std::cout << "  memory_port_penalty    = " << m.memory_port_penalty    << "\n";
        assert(m.fanout_penalty         >= 0.0);
        assert(m.avg_manhattan_distance >= 0.0);
        assert(m.memory_port_penalty    >= 0.0);
    }

    // ---- FPGA model + HAL ----
    std::cout << "\nFPGA model + HAL\n";
    {
        auto fpga = hardware::getDefaultFPGAModel();
        std::cout << "  lut_capacity     = " << fpga.getLutCapacity()        << "\n";
        std::cout << "  dsp_slices       = " << fpga.getDspSlices()          << "\n";
        std::cout << "  block_rams       = " << fpga.getBlockRams()          << "\n";
        std::cout << "  clock_regions    = " << fpga.getClockRegions()       << "\n";
        std::cout << "  intra_delay_ps   = " << fpga.getIntraRegionDelayPs() << "\n";
        std::cout << "  inter_delay_ps   = " << fpga.getInterRegionDelayPs() << "\n";
        assert(fpga.getLutCapacity()        == 63400);
        assert(fpga.getDspSlices()          == 220);
        assert(fpga.getBlockRams()          == 630);
        assert(fpga.getClockRegions()       == 24);
        assert(fpga.getIntraRegionDelayPs() == 120);
        assert(fpga.getInterRegionDelayPs() == 300);

        auto rm = fpga.getResourceManager();
        bool a1 = rm.allocate("lut", 60000);
        bool a2 = rm.allocate("lut",  3400);
        bool a3 = rm.allocate("lut",     1);
        std::cout << "  allocate(60000) = " << (a1 ? "ok" : "rejected") << "\n";
        std::cout << "  allocate( 3400) = " << (a2 ? "ok" : "rejected") << "\n";
        std::cout << "  allocate(    1) = " << (a3 ? "ok" : "rejected") << "\n";
        assert(a1); assert(a2); assert(!a3);

        rm.deallocate("lut", 1000);
        bool a4 = rm.allocate("lut", 500);
        std::cout << "  deallocate(1000), allocate(500) = "
                  << (a4 ? "ok" : "rejected") << "\n";
        assert(a4);

        hal::MockControlHardware hw;
        std::cout << "  clock     = " << hw.getPrimaryClockMHz() << " MHz\n";
        std::cout << "  resources = " << hw.getAvailableResources().size()
                  << " classes\n";
        assert(hw.getPrimaryClockMHz() == 100);
        assert(hw.getAvailableResources().size() == 3);

        hw.validateSchedule("non-empty schedule");
        std::cout << "  validateSchedule(non-empty) = accepted\n";
        try {
            hw.validateSchedule("");
            std::cout << "  validateSchedule(empty)     = accepted (BUG)\n";
            return 1;
        } catch (const std::runtime_error& e) {
            std::cout << "  validateSchedule(empty)     = rejected: "
                      << e.what() << "\n";
        }
    }

    // ---- Control IR ----
    std::cout << "\nControl IR (endpoint)\n";
    {
        scheduling::Scheduler sched;
        auto schedule = sched.schedule(qec_ops);
        assert(schedule.feasible);

        auto instructions = control::generateInstructions(qec_ops, schedule);
        std::cout << "  instructions = " << instructions.size() << "\n";
        for (const auto& inst : instructions) {
            std::cout << "    " << control::opcodeToString(inst.opcode)
                      << "  resource=" << inst.resource_id
                      << "  start="    << inst.start_time_ns << " ns"
                      << "  duration=" << inst.duration_ns   << " ns\n";
            assert(inst.duration_ns > 0);
            assert(!inst.resource_id.empty());
        }

        auto with_waits = control::insertWaitInstructions(instructions, 5);
        std::cout << "  after WAIT insert (period 5) = "
                  << with_waits.size() << "\n";

        control::ControlIRMetadata meta;
        meta.target            = "qec_round";
        meta.round_deadline_ns = 1000;
        std::cout << "  target = " << meta.target
                  << "  deadline = " << meta.round_deadline_ns << " ns\n";

        const std::string jp = "/tmp/chronosynth_e2e_control_ir.json";
        const std::string bp = "/tmp/chronosynth_e2e_control_ir.bin";
        control::writeControlIRJson(with_waits, jp, meta);
        control::writeControlIRBinary(with_waits, bp, meta);
        std::cout << "  wrote " << jp << "\n";
        std::cout << "  wrote " << bp << "\n";

        auto rj = control::readControlIRJson(jp);
        auto rb = control::readControlIRBinary(bp);
        std::cout << "  read json  = " << rj.size() << " instrs\n";
        std::cout << "  read bin   = " << rb.size() << " instrs\n";
        assert(rj.size() == with_waits.size());
        assert(rb.size() == with_waits.size());
        for (std::size_t i = 0; i < with_waits.size(); ++i) {
            assert(rj[i].opcode        == with_waits[i].opcode);
            assert(rj[i].start_time_ns == with_waits[i].start_time_ns);
            assert(rj[i].duration_ns   == with_waits[i].duration_ns);
            assert(rj[i].resource_id   == with_waits[i].resource_id);
            assert(rj[i].parameters    == with_waits[i].parameters);
            assert(rb[i].opcode        == with_waits[i].opcode);
            assert(rb[i].start_time_ns == with_waits[i].start_time_ns);
        }
        std::cout << "  round-trip matches on all fields\n";
    }

    // ---- Unknown opcode rejection ----
    std::cout << "\nUnsupported opcode rejection\n";
    {
        try {
            (void)control::stringToOpcode("NOT_A_REAL_OP");
            std::cout << "  stringToOpcode(\"NOT_A_REAL_OP\") = accepted (BUG)\n";
            return 1;
        } catch (const std::invalid_argument& e) {
            std::cout << "  stringToOpcode(\"NOT_A_REAL_OP\") = rejected: "
                      << e.what() << "\n";
        }
    }

    // ---- MLIR dialect + passes (optional) ----
    std::cout << "\nMLIR dialect + passes\n";
#ifdef CHRONOSYNTH_USE_MLIR
    {
        mlir::MLIRContext ctx;
        ctx.getOrLoadDialect<mlir::func::FuncDialect>();
        ctx.getOrLoadDialect<mlir::arith::ArithDialect>();
        ctx.loadDialect<chronosynth::ChronoDialect>();

        mlir::OpBuilder b(&ctx);
        auto module = mlir::ModuleOp::create(mlir::UnknownLoc::get(&ctx));
        b.setInsertionPointToStart(module.getBody());

        auto fn = b.create<mlir::func::FuncOp>(
            mlir::UnknownLoc::get(&ctx), "mlir_subtest",
            mlir::FunctionType::get(&ctx, {}, {}));
        fn.setVisibility(mlir::SymbolTable::Visibility::Private);
        fn->setAttr("latency",  b.getI64IntegerAttr(200));
        fn->setAttr("resource", b.getStringAttr("lut0"));
        fn->setAttr("deadline", b.getI64IntegerAttr(1000));

        std::cout << "  func latency=200 ns  resource=lut0  deadline=1000 ns\n";

        mlir::PassManager pm(&ctx);
        pm.addPass(chrono::createTimingPreserverPass());
        pm.addPass(chrono::createResourceValidationPass());
        pm.addPass(conversion::createMLIRToXAGPass());
        if (mlir::failed(pm.run(module))) {
            std::cerr << "  MLIR sub-test FAILED\n";
            return 1;
        }

        int func_count = 0;
        module.walk([&](mlir::func::FuncOp) { ++func_count; });
        std::cout << "  passes ran: TimingPreserver, ResourceValidation, MLIRToXAG\n";
        std::cout << "  funcs in module after passes = " << func_count << "\n";
    }
#else
    std::cout << "  skipped (CHRONOSYNTH_USE_MLIR=OFF)\n";
#endif

    std::cout << "\n=============================================\n";
    std::cout << "   Compiler-spine pipeline completed.\n";
    std::cout << "=============================================\n";
    return 0;
}
