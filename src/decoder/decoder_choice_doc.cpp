#include "chronosynth/decoder/decoder_choice_doc.h"

#include <fstream>
#include <sstream>
#include <stdexcept>

namespace chronosynth::decoder {

nlohmann::json DecoderChoiceDoc::toJson() const {
    nlohmann::json j;
    j["name"]                     = name;
    j["algorithm_id"]             = algorithm_id;
    j["scaling"]                  = scaling;
    j["deterministic_latency_ns"] = deterministic_latency_ns;
    j["bram_budget_blocks"]       = bram_budget_blocks;
    j["max_cluster_size"]         = max_cluster_size;
    j["ler_vs_mwpm"]              = ler_vs_mwpm;
    j["streaming_verdict"]        = streaming_verdict;

    j["trade_offs"] = nlohmann::json::array();
    for (const auto& t : trade_offs) {
        j["trade_offs"].push_back({
            {"dimension",         t.dimension},
            {"union_find_bounded", t.union_find_bounded},
            {"mwpm",              t.mwpm},
            {"verdict",           t.verdict}
        });
    }

    j["justifications"] = justifications;
    j["limitations"]    = limitations;
    return j;
}

std::string DecoderChoiceDoc::toMarkdown() const {
    std::ostringstream os;
    os << "# Decoder choice: " << name << "\n\n";

    os << "**Algorithm ID**: `" << algorithm_id << "`  \n";
    os << "**Scaling**: " << scaling << "  \n";
    os << "**Deterministic latency (UnionLogic)**: "
       << deterministic_latency_ns << " ns  \n";
    os << "**BRAM budget**: " << bram_budget_blocks << " blocks  \n";
    os << "**Max cluster size**: " << max_cluster_size << "  \n";
    os << "**LER vs MWPM**: " << ler_vs_mwpm << "  \n";
    os << "**Streaming verdict**: " << streaming_verdict << "\n\n";

    os << "## Trade-offs\n\n";
    os << "| Dimension | Union-Find (bounded) | MWPM | Verdict |\n";
    os << "| --- | --- | --- | --- |\n";
    for (const auto& t : trade_offs) {
        os << "| " << t.dimension
           << " | " << t.union_find_bounded
           << " | " << t.mwpm
           << " | " << t.verdict
           << " |\n";
    }
    os << "\n";

    os << "## Justifications\n\n";
    for (const auto& s : justifications) os << "- " << s << "\n";
    os << "\n";

    os << "## Limitations\n\n";
    for (const auto& s : limitations) os << "- " << s << "\n";
    return os.str();
}

void DecoderChoiceDoc::writeJson(const std::string& path) const {
    std::ofstream os(path);
    if (!os.is_open())
        throw std::runtime_error("DecoderChoiceDoc::writeJson: cannot open " + path);
    os << toJson().dump(2) << std::endl;
}

void DecoderChoiceDoc::writeMarkdown(const std::string& path) const {
    std::ofstream os(path);
    if (!os.is_open())
        throw std::runtime_error("DecoderChoiceDoc::writeMarkdown: cannot open " + path);
    os << toMarkdown();
}

DecoderChoiceDoc DecoderChoiceDoc::defaultDoc(uint64_t union_latency_ns,
                                              uint32_t bram_blocks,
                                              uint16_t max_cluster_size) {
    DecoderChoiceDoc d;
    d.name                   = "Union-Find with bounded cluster growth";
    d.algorithm_id           = "union_find_bounded";
    d.scaling                = "O(N alpha(N))";
    d.deterministic_latency_ns = union_latency_ns;
    d.bram_budget_blocks     = bram_blocks;
    d.max_cluster_size       = max_cluster_size;
    d.ler_vs_mwpm            =
        "Slightly higher than MWPM near threshold; the gap closes with code distance. "
        "Accepted because the pipeline deadline is hard and MWPM is inherently batch.";
    d.streaming_verdict      = "superior";

    d.trade_offs = {
        {
            "scaling",
            "O(N alpha(N)) — near-linear in syndrome length",
            "O(N^2)–O(N^3) with Blossom; O(N^2 log N) with sparse variant",
            "uf"
        },
        {
            "latency",
            "Deterministic; bounded by max_cluster_size (<= 200 cycles)",
            "Input-size dependent; wide variance near threshold",
            "uf"
        },
        {
            "memory",
            "6 B / node + 6 B / edge; fixed and BRAM-friendly",
            "Requires a global graph and dense distance weights; grows with N",
            "uf"
        },
        {
            "ler",
            "Slightly higher near threshold",
            "Optimal (up to matching approximation)",
            "mwpm"
        },
        {
            "streaming",
            "Single pass over edges; no global synchronisation needed",
            "Batch — needs the full syndrome window before decoding",
            "uf"
        }
    };

    d.justifications = {
        "Streaming decoder: the FPGA must produce a correction every 1 us; "
        "MWPM requires the full syndrome window, UF does not.",
        "Fixed worst-case latency: with cluster-size cap M, path length is "
        "O(log M); the UnionLogic stage is bounded by the Task 26 budget.",
        "BRAM-friendly: nodes and edges fit the 2-block ClusterMemory allocation "
        "from the decoder pipeline model.",
        "Deterministic behaviour simplifies timing sign-off: every round takes "
        "the same number of cycles regardless of syndrome content.",
        "Near-linear scaling keeps growth with code distance tractable."
    };

    d.limitations = {
        "Higher logical error rate than MWPM near threshold; accepted for the "
        "hard real-time deadline.",
        "Bounded cluster growth means some physically adjacent defects stay in "
        "separate clusters; requires a follow-up peeling pass (Task 26 stage 4).",
        "Correctness under adversarial syndrome patterns is not proven — only "
        "empirically validated on the fixture set."
    };

    return d;
}

} // namespace chronosynth::decoder
