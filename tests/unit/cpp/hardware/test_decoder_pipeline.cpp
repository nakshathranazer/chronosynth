#include <cassert>
#include <iostream>
#include <stdexcept>

#include "chronosynth/hardware/decoder_pipeline.h"
#include "chronosynth/hardware/decoder_model.h"
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth::hardware;

static void test_stage_order_and_cycle_counts() {
    DecoderPipeline p;
    const auto& s = p.stages();
    assert(s.size() == 7);

    struct Expect { DecoderStageId id; const char* name; uint64_t cycles; };
    const Expect expected[] = {
        {DecoderStageId::Threshold,       "Threshold",        1},
        {DecoderStageId::EdgeBuilder,     "EdgeBuilder",      4},
        {DecoderStageId::ClusterMemory,   "ClusterMemory",    2},
        {DecoderStageId::UnionLogic,      "UnionLogic",     200},
        {DecoderStageId::Peeling,         "Peeling",         50},
        {DecoderStageId::CorrectionFifo,  "CorrectionFIFO",   1},
        {DecoderStageId::ApplyCorrection, "ApplyCorrection", 50},
    };
    for (size_t i = 0; i < s.size(); ++i) {
        assert(s[i].id             == expected[i].id);
        assert(s[i].name           == expected[i].name);
        assert(s[i].latency_cycles == expected[i].cycles);
    }
    std::cout << "[OK] 7 stages, correct order and cycle counts.\n";
}

static void test_bram_and_bound_metadata() {
    DecoderPipeline p;
    assert(p.stage(DecoderStageId::ClusterMemory).bram_blocks == 2);
    assert(p.stage(DecoderStageId::ClusterMemory).fifo_depth  == 0);
    assert(p.stage(DecoderStageId::UnionLogic).max_cycles.value() == 200);
    assert(p.stage(DecoderStageId::CorrectionFifo).fifo_depth == 16);
    std::cout << "[OK] ClusterMemory 2 BRAM, Union max=200, FIFO depth=16.\n";
}

static void test_aggregate_metrics_1GHz() {
    DecoderPipeline p;
    auto m = p.analyze();
    assert(m.total_cycles == 308);
    assert(m.total_latency_ns == 308);
    assert(m.steady_state_throughput_ns == 200);
    assert(m.total_bram_blocks == 2);
    assert(m.total_fifo_depth  == 16);
    assert(m.meets_deadline);
    std::cout << "[OK] 1 GHz: latency=" << m.total_latency_ns
              << " ns, throughput=" << m.steady_state_throughput_ns
              << " ns.\n";
}

static void test_clock_retargeting() {
    DecoderPipelineConfig cfg2;
    cfg2.clock_period_ns = 2;
    DecoderPipeline p_slow(cfg2);
    auto m = p_slow.analyze();
    assert(m.total_latency_ns == 616);
    assert(!m.meets_deadline);
    assert(m.max_clock_period_ns == 1);
    std::cout << "[OK] 2 ns/cycle: latency=616 ns (misses 600), "
              << "max_clock_period_ns=1.\n";
}

static void test_streaming_throughput() {
    DecoderPipeline p;
    assert(p.streamThroughputNs(1)  == 308);
    assert(p.streamThroughputNs(3)  == 708);
    assert(p.streamThroughputNs(10) == 2108);
    assert(p.streamThroughputNs(0)  == 0);
    std::cout << "[OK] streaming: 1->308, 3->708, 10->2108 ns.\n";
}

static void test_union_bound_enforced() {
    auto bad = DecoderPipeline::defaultStages(/*clk_ns*/1, /*fifo*/16);
    for (auto& s : bad) {
        if (s.id == DecoderStageId::UnionLogic)
            s.latency_cycles = 201;
    }
    DecoderPipeline p_bad(bad);

    bool threw = false;
    try { (void)p_bad.analyze(); }
    catch (const std::runtime_error& e) {
        threw = true;
        assert(std::string(e.what()).find("UnionLogic") != std::string::npos);
        assert(std::string(e.what()).find("exceeds max_cycles") != std::string::npos);
    }
    assert(threw && "analyze() must throw when UnionLogic > 200");

    for (auto& s : bad)
        if (s.id == DecoderStageId::UnionLogic) s.latency_cycles = 200;
    DecoderPipeline p_ok(bad);
    (void)p_ok.analyze();
    std::cout << "[OK] Union bound enforced: 201 throws, 200 passes.\n";
}

static void test_json_round_trip() {
    DecoderPipeline p;
    auto j = p.toJson();
    assert(j["clock_period_ns"]     == 1);
    assert(j["total_latency_ns"]    == 308);
    assert(j["total_bram_blocks"]   == 2);
    assert(j["meets_deadline"]      == true);
    assert(j["max_clock_period_ns"] == 1);
    assert(j["stages"].size()       == 7);
    assert(j["stages"][3]["name"]       == "UnionLogic");
    assert(j["stages"][3]["max_cycles"] == 200);

    DecoderPipeline p2 = DecoderPipeline::fromJson(j);
    auto m2 = p2.analyze();
    assert(m2.total_latency_ns == 308);
    assert(m2.total_bram_blocks == 2);
    std::cout << "[OK] JSON round-trip preserves metrics (max_clock_period_ns).\n";
}

static void test_fits_decoder_model_budget() {
    DecoderPipeline p;
    auto m = p.analyze();
    assert(m.total_latency_ns <= 600);
    std::cout << "[OK] pipeline latency " << m.total_latency_ns
              << " ns <= 600 ns budget.\n";
}

static void test_bridges() {
    DecoderPipeline p;

    DecoderModel dm = p.toDecoderModel();
    assert(dm.latency_ns  == 308);
    assert(dm.deadline_ns == 600);
    assert(dm.send_latency_ns    == 10);
    assert(dm.receive_latency_ns == 10);
    std::cout << "[OK] toDecoderModel(): latency_ns=308, deadline_ns=600.\n";

    auto ops = p.toSchedulingOps(/*first_id=*/100);
    assert(ops.size() == 7);
    assert(ops[0].id == 100);
    assert(ops[0].resource == "decoder_Threshold");
    assert(ops[0].predecessors.empty());
    assert(ops[3].id == 103);
    assert(ops[3].resource == "decoder_UnionLogic");
    assert(ops[3].latency_ns == 200);
    assert(ops[3].predecessors.size() == 1 && ops[3].predecessors[0] == 102);
    assert(ops[6].resource == "decoder_ApplyCorrection");
    std::cout << "[OK] toSchedulingOps(): 7 chained ops, ids 100..106.\n";
}

int main() {
    std::cout << "=== Task 26: decoder streaming pipeline tests ===\n";
    test_stage_order_and_cycle_counts();
    test_bram_and_bound_metadata();
    test_aggregate_metrics_1GHz();
    test_clock_retargeting();
    test_streaming_throughput();
    test_union_bound_enforced();
    test_json_round_trip();
    test_fits_decoder_model_budget();
    test_bridges();
    std::cout << "\nAll decoder-pipeline tests passed.\n";
    return 0;
}
