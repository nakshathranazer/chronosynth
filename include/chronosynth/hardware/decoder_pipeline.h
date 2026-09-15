#ifndef CHRONOSYNTH_HARDWARE_DECODER_PIPELINE_H
#define CHRONOSYNTH_HARDWARE_DECODER_PIPELINE_H

#include "chronosynth/hardware/decoder_model.h"
#include "chronosynth/scheduling/scheduler.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::hardware {

enum class DecoderStageId : uint8_t {
    Threshold        = 0,
    EdgeBuilder      = 1,
    ClusterMemory    = 2,
    UnionLogic       = 3,
    Peeling          = 4,
    CorrectionFifo   = 5,
    ApplyCorrection  = 6
};

const char* decoderStageName(DecoderStageId id);

struct DecoderStageSpec {
    DecoderStageId          id;
    std::string             name;
    uint64_t                latency_cycles;
    uint64_t                latency_ns;
    std::optional<uint64_t> max_cycles;
    uint64_t                bram_blocks = 0;
    uint64_t                fifo_depth  = 0;
};

struct DecoderPipelineConfig {
    uint64_t clock_period_ns = 1;    // 1 ns = 1 GHz
    uint64_t fifo_depth      = 16;
    uint64_t deadline_ns     = 600;  // matches DecoderModel::latency_ns
};

struct DecoderPipelineMetrics {
    uint64_t total_latency_ns           = 0;
    uint64_t steady_state_throughput_ns = 0;
    uint64_t total_cycles               = 0;
    uint64_t total_bram_blocks          = 0;
    uint64_t total_fifo_depth           = 0;
    uint64_t max_clock_period_ns        = 0;   // largest period that still meets deadline
    bool     meets_deadline             = false;
    std::vector<DecoderStageSpec> stages;
};

class DecoderPipeline {
public:
    explicit DecoderPipeline(const DecoderPipelineConfig& cfg = {});

    // Stage-injection constructor: lets callers install an alternate (or
    // invalid) stage list. analyze() will throw if any max_cycles is violated.
    DecoderPipeline(const std::vector<DecoderStageSpec>& stages,
                    const DecoderPipelineConfig& cfg = {});

    static std::vector<DecoderStageSpec>
    defaultStages(uint64_t clock_period_ns, uint64_t fifo_depth);

    const DecoderPipelineConfig&         config() const { return cfg_; }
    const std::vector<DecoderStageSpec>& stages() const { return stages_; }
    const DecoderStageSpec&              stage(DecoderStageId id) const;

    // Throws std::runtime_error if any stage violates its max_cycles bound.
    DecoderPipelineMetrics analyze() const;

    uint64_t streamThroughputNs(uint64_t n_rounds) const;

    // ---- Bridges into the rest of the codebase ----
    DecoderModel toDecoderModel() const;

    // Bridge to scheduler: emits one DIGITAL op per stage, chained serially.
    std::vector<scheduling::Operation> toSchedulingOps(uint64_t first_id = 0) const;

    nlohmann::json toJson() const;
    static DecoderPipeline fromJson(const nlohmann::json& j);

private:
    DecoderPipelineConfig         cfg_;
    std::vector<DecoderStageSpec> stages_;
};

} // namespace chronosynth::hardware

#endif
