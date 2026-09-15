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
    std::string link_id;             // e.g. "link:ctrl->dec"
    std::shared_ptr<InterFPGALink> link;
};

// ---------------------------------------------------------------------
// MultiFPGASystem: a registry of FPGAs and inter-FPGA links, with helpers
// to translate transfers across a link into scheduling::Operation instances
// so the existing Z3 scheduler can serialize them as a shared resource.
// ---------------------------------------------------------------------
class MultiFPGASystem {
public:
    MultiFPGASystem() = default;

    void addFPGA(FPGAId id, const std::string& name);

    // Registers a link; latency defaults to 10 cycles (Task 24 spec).
    std::shared_ptr<InterFPGALink>
    addLink(FPGAId src, FPGAId dst, uint32_t latency_cycles = 10);

    // Canonical resource name for a link, e.g. "link:controller->decoder".
    static std::string linkResourceName(FPGAId src, FPGAId dst);

    // Lookup; throws std::out_of_range if not found.
    std::shared_ptr<InterFPGALink> getLink(FPGAId src, FPGAId dst) const;

    // Enumerate every registered link_id (used for diagnostics and tests).
    std::vector<std::string> allLinkIds() const;

    // Convenience: build a scheduling::Operation that represents a transfer
    // across the given link. The opcode is FEEDBACK because it corresponds
    // to "send syndrome to decoder" in Control IR.
    scheduling::Operation makeTransferOp(
        uint64_t id,
        FPGAId src,
        FPGAId dst,
        uint64_t timestamp_ns,
        uint32_t syndrome_bits,
        std::optional<uint64_t> deadline_ns = std::nullopt,
        const std::vector<uint64_t>& predecessors = {}) const;

private:
    std::unordered_map<uint32_t, FPGA> fpgas_;
    std::unordered_map<std::string, InterFPGAConnection> links_;
};

} // namespace chronosynth::multifpga

#endif
