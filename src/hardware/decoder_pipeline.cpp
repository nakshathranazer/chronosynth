#include "chronosynth/hardware/decoder_pipeline.h"

#include <algorithm>
#include <stdexcept>

namespace chronosynth::hardware {

const char* decoderStageName(DecoderStageId id) {
    switch (id) {
        case DecoderStageId::Threshold:        return "Threshold";
        case DecoderStageId::EdgeBuilder:      return "EdgeBuilder";
        case DecoderStageId::ClusterMemory:    return "ClusterMemory";
        case DecoderStageId::UnionLogic:       return "UnionLogic";
        case DecoderStageId::Peeling:          return "Peeling";
        case DecoderStageId::CorrectionFifo:   return "CorrectionFIFO";
        case DecoderStageId::ApplyCorrection:  return "ApplyCorrection";
    }
    throw std::runtime_error("decoderStageName: unknown DecoderStageId");
}

namespace {
void validateConfig(const DecoderPipelineConfig& cfg) {
    if (cfg.clock_period_ns == 0)
        throw std::invalid_argument("DecoderPipeline: clock_period_ns must be > 0");
    if (cfg.fifo_depth == 0)
        throw std::invalid_argument("DecoderPipeline: fifo_depth must be > 0");
    if (cfg.deadline_ns == 0)
        throw std::invalid_argument("DecoderPipeline: deadline_ns must be > 0");
}
} // namespace

DecoderPipeline::DecoderPipeline(const DecoderPipelineConfig& cfg)
    : cfg_(cfg),
      stages_(defaultStages(cfg.clock_period_ns, cfg.fifo_depth))
{
    validateConfig(cfg_);
}

DecoderPipeline::DecoderPipeline(const std::vector<DecoderStageSpec>& stages,
                                 const DecoderPipelineConfig& cfg)
    : cfg_(cfg), stages_(stages)
{
    validateConfig(cfg_);
    for (auto& s : stages_) {
        s.latency_ns = s.latency_cycles * cfg_.clock_period_ns;
        if (s.name.empty()) s.name = decoderStageName(s.id);
    }
}

std::vector<DecoderStageSpec>
DecoderPipeline::defaultStages(uint64_t clk_ns, uint64_t fifo_depth) {
    auto mk = [&](DecoderStageId id,
                  uint64_t cycles,
                  uint64_t bram = 0,
                  uint64_t fifo = 0,
                  std::optional<uint64_t> max_cyc = std::nullopt) {
        DecoderStageSpec s;
        s.id             = id;
        s.name           = decoderStageName(id);
        s.latency_cycles = cycles;
        s.latency_ns     = cycles * clk_ns;
        s.bram_blocks    = bram;
        s.fifo_depth     = fifo;
        s.max_cycles     = max_cyc;
        return s;
    };

    return {
        mk(DecoderStageId::Threshold,              1,    0,    0),
        mk(DecoderStageId::EdgeBuilder,            4,    0,    0),
        mk(DecoderStageId::ClusterMemory,          2,    2,    0),
        mk(DecoderStageId::UnionLogic,           200,    0,    0,  std::optional<uint64_t>(200)),
        mk(DecoderStageId::Peeling,               50,    0,    0),
        mk(DecoderStageId::CorrectionFifo,         1,    0,  fifo_depth),
        mk(DecoderStageId::ApplyCorrection,       50,    0,    0),
    };
}

const DecoderStageSpec& DecoderPipeline::stage(DecoderStageId id) const {
    for (const auto& s : stages_)
        if (s.id == id) return s;
    throw std::out_of_range("DecoderPipeline::stage: id not found");
}

DecoderPipelineMetrics DecoderPipeline::analyze() const {
    DecoderPipelineMetrics m;
    m.stages = stages_;

    uint64_t total_cycles     = 0;
    uint64_t max_stage_cycles = 0;

    for (const auto& s : stages_) {
        total_cycles += s.latency_cycles;
        max_stage_cycles = std::max(max_stage_cycles, s.latency_cycles);
        m.total_bram_blocks += s.bram_blocks;
        m.total_fifo_depth  += s.fifo_depth;

        if (s.max_cycles.has_value() && s.latency_cycles > s.max_cycles.value()) {
            throw std::runtime_error(
                "DecoderPipeline: stage '" + s.name + "' exceeds max_cycles ("
                + std::to_string(s.latency_cycles) + " > "
                + std::to_string(s.max_cycles.value()) + ")");
        }
    }

    m.total_cycles               = total_cycles;
    m.total_latency_ns           = total_cycles * cfg_.clock_period_ns;
    m.steady_state_throughput_ns = max_stage_cycles * cfg_.clock_period_ns;

    m.max_clock_period_ns = (total_cycles == 0) ? 1
                          : (cfg_.deadline_ns / total_cycles);

    m.meets_deadline = (m.total_latency_ns <= cfg_.deadline_ns);
    return m;
}

uint64_t DecoderPipeline::streamThroughputNs(uint64_t n_rounds) const {
    if (n_rounds == 0) return 0;
    auto m = analyze();
    return m.total_latency_ns + (n_rounds - 1) * m.steady_state_throughput_ns;
}

DecoderModel DecoderPipeline::toDecoderModel() const {
    auto m = analyze();
    DecoderModel dm;
    dm.latency_ns  = m.total_latency_ns;
    dm.deadline_ns = cfg_.deadline_ns;
    return dm;
}

std::vector<scheduling::Operation>
DecoderPipeline::toSchedulingOps(uint64_t first_id) const {
    std::vector<scheduling::Operation> ops;
    ops.reserve(stages_.size());
    uint64_t id = first_id;
    bool has_prev = false;
    uint64_t prev_id = 0;
    for (const auto& s : stages_) {
        scheduling::Operation op;
        op.id          = id;
        op.latency_ns  = s.latency_ns;
        op.resource    = "decoder_" + s.name;
        op.deadline_ns = cfg_.deadline_ns;
        op.opcode      = "DIGITAL";
        if (has_prev) op.predecessors.push_back(prev_id);
        ops.push_back(op);
        prev_id = id;
        has_prev = true;
        ++id;
    }
    return ops;
}

nlohmann::json DecoderPipeline::toJson() const {
    auto m = analyze();

    nlohmann::json j;
    j["clock_period_ns"]            = cfg_.clock_period_ns;
    j["fifo_depth"]                 = cfg_.fifo_depth;
    j["deadline_ns"]                = cfg_.deadline_ns;
    j["total_cycles"]               = m.total_cycles;
    j["total_latency_ns"]           = m.total_latency_ns;
    j["steady_state_throughput_ns"] = m.steady_state_throughput_ns;
    j["total_bram_blocks"]          = m.total_bram_blocks;
    j["total_fifo_depth"]           = m.total_fifo_depth;
    j["max_clock_period_ns"]        = m.max_clock_period_ns;
    j["meets_deadline"]             = m.meets_deadline;

    j["stages"] = nlohmann::json::array();
    for (const auto& s : stages_) {
        nlohmann::json js;
        js["id"]             = static_cast<uint8_t>(s.id);
        js["name"]           = s.name;
        js["latency_cycles"] = s.latency_cycles;
        js["latency_ns"]     = s.latency_ns;
        js["bram_blocks"]    = s.bram_blocks;
        js["fifo_depth"]     = s.fifo_depth;
        if (s.max_cycles.has_value()) js["max_cycles"] = s.max_cycles.value();
        j["stages"].push_back(js);
    }
    return j;
}

DecoderPipeline DecoderPipeline::fromJson(const nlohmann::json& j) {
    DecoderPipelineConfig cfg;
    cfg.clock_period_ns = j.value("clock_period_ns", 1ULL);
    cfg.fifo_depth      = j.value("fifo_depth",      16ULL);
    cfg.deadline_ns     = j.value("deadline_ns",     600ULL);
    return DecoderPipeline(cfg);
}

} // namespace chronosynth::hardware
