#ifndef CHRONOSYNTH_PHYSICAL_PHYSICAL_SCHEDULER_H
#define CHRONOSYNTH_PHYSICAL_PHYSICAL_SCHEDULER_H

#include "chronosynth/hardware/fpga_model.h"
#include "chronosynth/scheduling/scheduler.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::physical {

// ---------------------------------------------------------------------
// Task 31 – Physical-aware scheduling.
//
// Model: the FPGA's clock_regions form a (width x height) grid.  Any
// dependency edge between two ops costs:
//     intra_region_delay_ps  (default 120 ps)  if both endpoints sit in
//                                               the same region
//     inter_region_delay_ps  (default 300 ps)  otherwise
//
// Algorithm:
//   1. Build a communication graph from Operation::predecessors.
//   2. Form placement groups: greedily merge op pairs in decreasing
//      edge-weight order, respecting max_ops_per_group.
//   3. Place groups onto the grid using a greedy nearest-neighbour rule
//      minimising total weighted Manhattan distance to already-placed
//      groups, subject to a soft region-occupancy cap.
//   4. Report baseline (round-robin placement) vs optimized wire delay.
// ---------------------------------------------------------------------

struct RegionCoord {
    uint16_t x = 0;
    uint16_t y = 0;
    bool operator==(const RegionCoord& o) const { return x == o.x && y == o.y; }
    bool operator!=(const RegionCoord& o) const { return !(*this == o); }
};

class RegionGrid {
public:
    RegionGrid(uint16_t width, uint16_t height,
               uint64_t intra_delay_ps, uint64_t inter_delay_ps);

    // Derives a near-square grid from FPGAModel::getClockRegions().
    static RegionGrid fromFPGAModel(const hardware::FPGAModel& m);

    uint16_t width()  const { return width_; }
    uint16_t height() const { return height_; }
    uint32_t numRegions() const {
        return static_cast<uint32_t>(width_) * height_;
    }
    uint64_t intraDelayPs() const { return intra_delay_ps_; }
    uint64_t interDelayPs() const { return inter_delay_ps_; }

    RegionCoord indexToCoord(uint32_t idx) const;
    uint32_t    coordToIndex(RegionCoord c) const;

    uint32_t manhattan(RegionCoord a, RegionCoord b) const;
    uint64_t wireDelayPs(RegionCoord a, RegionCoord b) const;

private:
    uint16_t width_, height_;
    uint64_t intra_delay_ps_, inter_delay_ps_;
};

struct PlacementGroup {
    uint32_t id = 0;
    std::vector<uint64_t> op_ids;
    RegionCoord region{0, 0};
    uint32_t intra_group_edges = 0;
    uint32_t cross_group_edges = 0;
};

struct PhysicalSchedule {
    RegionGrid grid{1, 1, 120, 300};
    std::vector<PlacementGroup> groups;
    std::unordered_map<uint64_t, RegionCoord> op_to_region;

    uint64_t baseline_wire_delay_ps  = 0;
    uint64_t optimized_wire_delay_ps = 0;

    uint32_t edges_intra_before = 0;
    uint32_t edges_inter_before = 0;
    uint32_t edges_intra_after  = 0;
    uint32_t edges_inter_after  = 0;

    double avg_wire_delay_before_ps = 0.0;
    double avg_wire_delay_after_ps  = 0.0;

    std::string diagnostic;
};

class PhysicalScheduler {
public:
    explicit PhysicalScheduler(const hardware::FPGAModel& fpga,
                               uint32_t max_ops_per_group = 4);

    PhysicalSchedule schedule(
        const std::vector<scheduling::Operation>& ops,
        const scheduling::Schedule& sched) const;

    nlohmann::json toJson(const PhysicalSchedule& ps) const;

    const RegionGrid& grid() const { return grid_; }
    uint32_t maxOpsPerGroup() const { return max_ops_per_group_; }

private:
    RegionGrid grid_;
    uint32_t   max_ops_per_group_;
};

} // namespace chronosynth::physical

#endif
