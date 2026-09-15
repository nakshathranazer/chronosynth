#ifndef CHRONOSYNTH_DECODER_DECODER_CHOICE_DOC_H
#define CHRONOSYNTH_DECODER_DECODER_CHOICE_DOC_H

#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::decoder {

// ---------------------------------------------------------------------
// Task 28 – Machine-readable record of the decoder design choice.
//
// The point of a structured doc is that tests can check that the numbers
// it advertises still match the numbers the implementation actually
// produces (see test_decoder_choice_doc.cpp, which cross-checks against
// DecoderPipeline from Task 26).
// ---------------------------------------------------------------------

struct TradeOff {
    std::string dimension;          // "scaling", "latency", "memory", "ler", "streaming"
    std::string union_find_bounded; // what the chosen algorithm gives
    std::string mwpm;               // what the rejected alternative gives
    std::string verdict;            // "uf", "mwpm", "tie"
};

struct DecoderChoiceDoc {
    std::string  name;                       // human title
    std::string  algorithm_id;               // "union_find_bounded"
    std::string  scaling;                    // "O(N alpha(N))"
    uint64_t     deterministic_latency_ns;   // worst-case UnionLogic bound
    uint32_t     bram_budget_blocks;         // ClusterMemory allocation
    uint16_t     max_cluster_size;           // cap enforced by BoundedUnionFind
    std::string  ler_vs_mwpm;                // qualitative statement
    std::string  streaming_verdict;          // "superior" | "comparable" | "inferior"
    std::vector<TradeOff>     trade_offs;
    std::vector<std::string>  justifications;
    std::vector<std::string>  limitations;

    nlohmann::json toJson() const;
    std::string    toMarkdown() const;

    void writeJson(const std::string& path) const;
    void writeMarkdown(const std::string& path) const;

    // Defaults match DecoderPipeline (Task 26) + a reasonable cluster cap.
    static DecoderChoiceDoc defaultDoc(uint64_t union_latency_ns  = 200,
                                       uint32_t bram_blocks       = 2,
                                       uint16_t max_cluster_size  = 32);
};

} // namespace chronosynth::decoder

#endif
