#include <cassert>
#include <iostream>
#include <stdexcept>
#include <string>

#include "chronosynth/phase0/chronolr_stabilizer.h"

using namespace chronosynth::phase0;

int main() {
    // 1. Build a round.
    auto round = buildStabilizerRound(5);
    assert(round.distance           == 5);
    assert(round.num_x_stabilizers  == 12);
    assert(round.num_z_stabilizers  == 12);
    assert(round.syndrome_bits      == 24);
    assert(round.round_deadline_ns  == 1000);
    assert(round.ops.size()         == 6);
    assert(round.total_latency_ns   == 510);

    // 2. Parallel ancilla prep.
    assert(round.ops[0].kind == "prepare_x");
    assert(round.ops[1].kind == "prepare_z");
    assert(round.ops[0].parallel_group == 0);
    assert(round.ops[1].parallel_group == 0);
    assert(round.ops[0].deadline_ns == 50);
    assert(round.ops[1].deadline_ns == 50);

    // 3. Sequential CX sweeps.
    assert(round.ops[2].kind == "cx_sweep" && round.ops[2].basis == "X");
    assert(round.ops[3].kind == "cx_sweep" && round.ops[3].basis == "Z");
    assert(round.ops[2].deadline_ns == 200);
    assert(round.ops[3].deadline_ns == 200);
    assert(round.ops[2].start_ns == 50);
    assert(round.ops[3].start_ns == 250);

    // 4. Measure + send.
    assert(round.ops[4].kind == "measure");
    assert(round.ops[4].deadline_ns == 50);
    assert(round.ops[5].kind == "send");
    assert(round.ops[5].target == "decoder_fpga");
    assert(round.ops[5].deadline_ns == 10);

    // 5. Validator accepts a well-formed round.
    validateStabilizerRound(round);

    // 6. Emitter produces ChronolR.
    auto code = emitChronolR(round);
    assert(code.find("chrono.parallel")   != std::string::npos);
    assert(code.find("chrono.prepare_x")  != std::string::npos);
    assert(code.find("chrono.prepare_z")  != std::string::npos);
    assert(code.find("%ancilla[0:11]")    != std::string::npos);
    assert(code.find("%ancilla[12:23]")   != std::string::npos);
    assert(code.find("deadline = 50ns")   != std::string::npos);
    assert(code.find("deadline = 200ns")  != std::string::npos);
    assert(code.find("deadline = 10ns")   != std::string::npos);
    assert(code.find("chrono.measure")    != std::string::npos);
    assert(code.find("chrono.send")       != std::string::npos);

    // 7. Wrapper identical to direct call.
    assert(getChronolRStabilizerFunction() == code);

    // 8. Invalid distance rejected.
    bool threw = false;
    try { (void)buildStabilizerRound(3); }
    catch (const std::invalid_argument&) { threw = true; }
    assert(threw);

    // 9. Corrupted rounds rejected by validator.
    {
        auto bad = round;
        bad.ops[4].duration_ns = 0;
        threw = false;
        try { validateStabilizerRound(bad); }
        catch (const std::runtime_error&) { threw = true; }
        assert(threw);
    }
    {
        auto bad = round;
        bad.syndrome_bits = 25;
        threw = false;
        try { validateStabilizerRound(bad); }
        catch (const std::runtime_error&) { threw = true; }
        assert(threw);
    }

    std::cout << "ChronolR stabilizer function test passed.\n";
    std::cout << "--- Generated ChronolR ---\n" << code << std::endl;
    return 0;
}
