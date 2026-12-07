#include <cassert>
#include <cstdio>
#include <string>

#include "chronosynth/hardware/basys3_config.h"
#include "chronosynth/hardware/fpga_model.h"
#include "chronosynth/hardware/resource.h"

using namespace chronosynth::hardware;

int main() {
    std::puts("=== Task 53: target-specific resource model ===");

    // 1. Resource::Type gained FF without losing existing ordinals.
    //    (Nothing depends on the numeric value today; this test locks
    //     the enum so we notice if someone reorders it.)
    assert(static_cast<int>(Resource::Type::LUT)  == 0);
    assert(static_cast<int>(Resource::Type::FF)   == 1);
    assert(static_cast<int>(Resource::Type::DSP)  == 2);
    assert(static_cast<int>(Resource::Type::BRAM) == 3);
    assert(static_cast<int>(Resource::Type::Other)== 4);
    std::puts("[OK] Resource::Type includes FF");

    // 2. Basys 3 model exposes all four resource classes.
    auto m = getBasys3FPGAModel();
    assert(m.getLutCapacity() == Basys3Config::kLutCapacity);
    assert(m.getFlipFlops()   == Basys3Config::kFlipFlops);
    assert(m.getDspSlices()   == Basys3Config::kDsp48E1);
    assert(m.getBlockRams()   == Basys3Config::kBlockRams36);
    std::puts("[OK] Basys 3 model reports LUT/FF/DSP/BRAM");

    // 3. ResourceManager from the model lists all four.
    auto rm = m.getResourceManager();
    assert(rm.available("lut")  == Basys3Config::kLutCapacity);
    assert(rm.available("ff")   == Basys3Config::kFlipFlops);
    assert(rm.available("dsp")  == Basys3Config::kDsp48E1);
    assert(rm.available("bram") == Basys3Config::kBlockRams36);
    std::puts("[OK] ResourceManager lists lut/ff/dsp/bram");

    // 4. Allocation and deallocation behave as expected.
    assert(rm.allocate("ff", 1000));
    assert(rm.available("ff") == Basys3Config::kFlipFlops - 1000);
    rm.deallocate("ff", 1000);
    assert(rm.available("ff") == Basys3Config::kFlipFlops);
    assert(!rm.allocate("ff", Basys3Config::kFlipFlops + 1));  // over capacity
    std::puts("[OK] allocate/deallocate honour capacity");

    // 5. Backwards compat: an FPGAModel constructed WITHOUT flip_flops
    //    still works and does not report an "ff" resource.
    FPGAModel legacy(63400, 220, 630, 24, 120, 300);
    auto legacy_rm = legacy.getResourceManager();
    assert(legacy.getFlipFlops() == 0);
    assert(legacy_rm.available("ff") == 0);        // not added
    assert(legacy_rm.available("lut") == 63400);
    std::puts("[OK] legacy 6-arg ctor still works, no ff resource");

    std::puts("test_resource_model: PASS");
    return 0;
}
