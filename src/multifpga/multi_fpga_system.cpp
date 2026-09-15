#include "chronosynth/multifpga/multi_fpga_system.h"
#include <stdexcept>

namespace chronosynth::multifpga {

void MultiFPGASystem::addFPGA(FPGAId id, const std::string& name) {
    fpgas_[static_cast<uint32_t>(id)] = FPGA{id, name};
}

std::string MultiFPGASystem::fpgaName(FPGAId id) {
    switch (id) {
        case FPGAId::Controller: return "controller";
        case FPGAId::Decoder:    return "decoder";
        case FPGAId::Extra0:     return "extra0";
        case FPGAId::Extra1:     return "extra1";
        case FPGAId::Extra2:     return "extra2";
        case FPGAId::Extra3:     return "extra3";
    }
    return "unknown";
}

std::string MultiFPGASystem::linkResourceName(FPGAId src, FPGAId dst) {
    return "link:" + fpgaName(src) + "->" + fpgaName(dst);
}

std::shared_ptr<InterFPGALink>
MultiFPGASystem::addLink(FPGAId src, FPGAId dst, uint32_t latency_cycles,
                         uint32_t capacity) {
    auto link = std::make_shared<InterFPGALink>(latency_cycles, clock_period_ns_, capacity);
    const std::string id = linkResourceName(src, dst);
    links_[id] = InterFPGAConnection{src, dst, id, link};
    return link;
}

std::shared_ptr<InterFPGALink>
MultiFPGASystem::getLink(FPGAId src, FPGAId dst) const {
    const std::string id = linkResourceName(src, dst);
    auto it = links_.find(id);
    if (it == links_.end())
        throw std::out_of_range("MultiFPGASystem: no link registered for " + id);
    return it->second.link;
}

std::vector<std::string> MultiFPGASystem::allLinkIds() const {
    std::vector<std::string> out;
    out.reserve(links_.size());
    for (const auto& [id, _] : links_) out.push_back(id);
    return out;
}

scheduling::Operation MultiFPGASystem::makeTransferOp(
    uint64_t id,
    FPGAId src,
    FPGAId dst,
    uint64_t timestamp_ns,
    uint32_t syndrome_bits,
    std::optional<uint64_t> deadline_ns,
    const std::vector<uint64_t>& predecessors) const
{
    auto link = getLink(src, dst);

    scheduling::Operation op;
    op.id           = id;
    op.latency_ns   = link->latencyNs();                 // cycles * clock_period_ns
    op.resource     = linkResourceName(src, dst);
    op.deadline_ns  = deadline_ns;
    op.predecessors = predecessors;
    op.opcode       = "FEEDBACK";
    op.payload      = packSyndromePacket(
        { syndrome_bits, static_cast<uint32_t>(timestamp_ns) });
    return op;
}

} // namespace chronosynth::multifpga
