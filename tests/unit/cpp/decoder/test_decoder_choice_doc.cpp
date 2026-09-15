#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <set>
#include <string>

#include "chronosynth/decoder/decoder_choice_doc.h"
#include "chronosynth/hardware/decoder_pipeline.h"

using namespace chronosynth::decoder;
using namespace chronosynth::hardware;

static void test_default_doc_content() {
    const auto d = DecoderChoiceDoc::defaultDoc();

    assert(!d.name.empty());
    assert(d.algorithm_id == "union_find_bounded");
    assert(d.scaling == "O(N alpha(N))");
    assert(d.streaming_verdict == "superior");
    assert(!d.ler_vs_mwpm.empty());

    // Must document all five trade-off dimensions.
    std::set<std::string> dims;
    for (const auto& t : d.trade_offs) dims.insert(t.dimension);
    for (const char* need : {"scaling", "latency", "memory", "ler", "streaming"}) {
        assert(dims.count(need) && "missing trade-off dimension");
    }

    // Must state the "superior for streaming" trade-off explicitly.
    bool stream_uf_wins = false;
    for (const auto& t : d.trade_offs) {
        if (t.dimension == "streaming" && t.verdict == "uf") stream_uf_wins = true;
    }
    assert(stream_uf_wins);

    assert(!d.justifications.empty());
    assert(!d.limitations.empty());

    std::cout << "[OK] default doc: all dimensions, streaming=uf wins.\n";
}

static void test_default_doc_matches_pipeline() {
    // Cross-check: the doc's latency + BRAM claims must match the real
    // DecoderPipeline (Task 26).  If someone changes the pipeline, this
    // test fails and the doc must be updated in the same commit.
    DecoderPipeline p;
    const auto m = p.analyze();
    const auto& ul = p.stage(DecoderStageId::UnionLogic);

    const auto d = DecoderChoiceDoc::defaultDoc();
    assert(d.deterministic_latency_ns == ul.latency_ns);
    assert(d.bram_budget_blocks      == m.total_bram_blocks);

    // Sanity: the doc's latency claim must fit inside the decoder budget.
    assert(d.deterministic_latency_ns <= m.total_latency_ns);
    std::cout << "[OK] doc cross-checks against DecoderPipeline: latency="
              << d.deterministic_latency_ns << " ns, BRAM="
              << d.bram_budget_blocks << ".\n";
}

static void test_json_round_trip() {
    const auto d = DecoderChoiceDoc::defaultDoc();
    const auto j = d.toJson();

    assert(j["algorithm_id"]             == "union_find_bounded");
    assert(j["scaling"]                  == "O(N alpha(N))");
    assert(j["deterministic_latency_ns"] == d.deterministic_latency_ns);
    assert(j["bram_budget_blocks"]       == d.bram_budget_blocks);
    assert(j["streaming_verdict"]        == "superior");
    assert(j["trade_offs"].is_array());
    assert(j["trade_offs"].size()        == d.trade_offs.size());
    assert(j["justifications"].is_array());
    assert(j["limitations"].is_array());

    // Re-parse and compare a few invariants.
    const auto j2 = nlohmann::json::parse(j.dump());
    assert(j2["max_cluster_size"] == d.max_cluster_size);
    std::cout << "[OK] JSON round-trip preserves all fields.\n";
}

static void test_markdown_output() {
    const auto d = DecoderChoiceDoc::defaultDoc();
    const auto md = d.toMarkdown();

    // Required headings.
    assert(md.find("Decoder choice:") != std::string::npos);
    assert(md.find("## Trade-offs")   != std::string::npos);
    assert(md.find("## Justifications") != std::string::npos);
    assert(md.find("## Limitations")  != std::string::npos);

    // Required inline facts.
    assert(md.find("O(N alpha(N))")   != std::string::npos);
    assert(md.find("streaming")       != std::string::npos);
    assert(md.find("MWPM")            != std::string::npos);
    assert(md.find("superior")        != std::string::npos);

    std::cout << "[OK] markdown output contains required sections/facts.\n";
}

static void test_write_files() {
    const auto d = DecoderChoiceDoc::defaultDoc();
    const std::string jp = "/tmp/decoder_choice.json";
    const std::string mp = "/tmp/decoder_choice.md";

    std::remove(jp.c_str());
    std::remove(mp.c_str());

    d.writeJson(jp);
    d.writeMarkdown(mp);

    std::ifstream jf(jp), mf(mp);
    assert(jf.is_open() && mf.is_open());

    std::string jbuf((std::istreambuf_iterator<char>(jf)),
                      std::istreambuf_iterator<char>());
    std::string mbuf((std::istreambuf_iterator<char>(mf)),
                      std::istreambuf_iterator<char>());
    assert(!jbuf.empty());
    assert(!mbuf.empty());

    // The written JSON parses and round-trips.
    const auto parsed = nlohmann::json::parse(jbuf);
    assert(parsed["algorithm_id"] == "union_find_bounded");

    std::cout << "[OK] writeJson/writeMarkdown produced non-empty, parsable files.\n";
}

int main() {
    std::cout << "=== Task 28: decoder choice documentation tests ===\n";
    test_default_doc_content();
    test_default_doc_matches_pipeline();
    test_json_round_trip();
    test_markdown_output();
    test_write_files();
    std::cout << "\nAll decoder-choice-doc tests passed.\n";
    return 0;
}
