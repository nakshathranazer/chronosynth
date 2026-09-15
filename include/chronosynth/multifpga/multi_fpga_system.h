#ifndef CHRONOSYNTH_MULTIFPGA_MULTI_FPGA_SYSTEM_H
#define CHRONOSYNTH_MULTIFPGA_MULTI_FPGA_SYSTEM_H

#include "chronosynth/multifpga/inter_fpga_link.h"
#include "chronosynth/scheduling/scheduler.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace chronosynth::multifpga {

enum class FPGAId : uint32_t {
    Controller = 0,
    Decoder    = 1,
    Extra0     = 2,
    Extra1     = 3,
    Extra2     = 4,
    Extra3     = 5
};

struct FPGA {
    FPGAId id;
    std::string name;
};

struct InterFPGAConnection {
    FPGAId src;
    FPGAId dst;
    std::string link_id;
    std::shared_ptr<InterFPGALink> link;
};

class MultiFPGASystem {
public:
    explicit MultiFPGASystem(uint64_t clock_period_ns = 1)
        : clock_period_ns_(clock_period_ns) {
        if (clock_period_ns_ == 0)
            throw std::invalid_argument("MultiFPGASystem: clock_period_ns must be > 0");
    }

    void addFPGA(FPGAId id, const std::string& name);

    // latency_cycles is in *link* clock cycles; ns = cycles * clock_period_ns_.
    std::shared_ptr<InterFPGALink>
    addLink(FPGAId src, FPGAId dst, uint32_t latency_cycles = 10,
            uint32_t capacity = 1);

    static std::string linkResourceName(FPGAId src, FPGAId dst);
    static std::string fpgaName(FPGAId id);

    std::shared_ptr<InterFPGALink> getLink(FPGAId src, FPGAId dst) const;
    std::vector<std::string> allLinkIds() const;

    uint64_t clockPeriodNs() const { return clock_period_ns_; }

    // Build a scheduling op for a link transfer. `payload` defaults to
    // packSyndromePacket({syndrome_bits, (uint32_t)timestamp_ns}).
    scheduling::Operation makeTransferOp(
        uint64_t id,
        FPGAId src,
        FPGAId dst,
        uint64_t timestamp_ns,
        uint32_t syndrome_bits,
        std::optional<uint64_t> deadline_ns = std::nullopt,
        const std::vector<uint64_t>& predecessors = {}) const;

private:
    uint64_t clock_period_ns_;
    std::unordered_map<uint32_t, FPGA> fpgas_;
    std::unordered_map<std::string, InterFPGAConnection> links_;
};

} // namespace chronosynth::multifpga

#endif
