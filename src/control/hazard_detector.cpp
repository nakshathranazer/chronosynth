#include "chronosynth/control/hazard_detector.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace chronosynth::control {

const char* hazardTypeName(HazardType t) {
    switch (t) {
        case HazardType::RAW:        return "RAW";
        case HazardType::WAR:        return "WAR";
        case HazardType::WAW:        return "WAW";
        case HazardType::Structural: return "Structural";
        case HazardType::Control:    return "Control";
    }
    throw std::runtime_error("hazardTypeName: unhandled enum");
}

const char* resolutionKindName(ResolutionKind k) {
    switch (k) {
        case ResolutionKind::Forward: return "Forward";
        case ResolutionKind::Stall:   return "Stall";
        case ResolutionKind::Rename:  return "Rename";
        case ResolutionKind::Flush:   return "Flush";
        case ResolutionKind::None:    return "None";
    }
    throw std::runtime_error("resolutionKindName: unhandled enum");
}

HazardDetector::HazardDetector(uint64_t clock_period_ns,
                               uint32_t control_flush_bubbles,
                               bool     enable_renaming)
    : clock_period_ns_(clock_period_ns),
      control_flush_bubbles_(control_flush_bubbles),
      enable_renaming_(enable_renaming)
{
    if (clock_period_ns_ == 0)
        throw std::invalid_argument("HazardDetector: clock_period_ns must be > 0");
    if (control_flush_bubbles_ == 0)
        throw std::invalid_argument("HazardDetector: control_flush_bubbles must be > 0");
}

namespace {

struct OpView {
    const scheduling::Operation* op;
    uint32_t issue_stage = 0;
    uint32_t wb_stage    = 0;
    bool     scheduled   = false;
};

uint32_t stages_of(uint64_t latency_ns, uint64_t T) {
    if (latency_ns == 0) return 1;
    return static_cast<uint32_t>((latency_ns + T - 1) / T);
}

} // namespace

HazardReport HazardDetector::analyze(
    const std::vector<scheduling::Operation>& ops,
    const scheduling::Schedule& schedule) const
{
    HazardReport rep;
    rep.clock_period_ns = clock_period_ns_;

    if (ops.empty()) {
        rep.diagnostic = "No operations; nothing to analyze.";
        return rep;
    }

    // ---- Build per-op stage views ----------------------------------
    std::vector<OpView> views;
    views.reserve(ops.size());
    std::unordered_map<uint64_t, std::size_t> index_of;
    for (std::size_t i = 0; i < ops.size(); ++i) {
        OpView v;
        v.op = &ops[i];
        auto it = schedule.start_times.find(ops[i].id);
        if (it != schedule.start_times.end()) {
            v.scheduled   = true;
            v.issue_stage = static_cast<uint32_t>(it->second / clock_period_ns_);
            v.wb_stage    = v.issue_stage
                          + stages_of(ops[i].latency_ns, clock_period_ns_) - 1;
        }
        views.push_back(v);
        index_of[ops[i].id] = i;
    }

    // ---- RAW --------------------------------------------------------
    // For each register r a reader R consumes, find the CLOSEST writer W
    // in program order (highest id).  Then:
    //   gap = issue(R) - wb(W)
    //     gap >= 1  -> value is latched before R reads -> Forward
    //     gap == 0  -> same stage                       -> Stall 1
    //     gap <= -1 -> W produces after R reads         -> Stall (1 - gap)
    // If gap >= 2 the register file has been written in a prior cycle
    // and R reads correctly; skip.
    for (const auto& rv : views) {
        if (!rv.scheduled) continue;
        for (const std::string& r : rv.op->reads) {
            const scheduling::Operation* nearest = nullptr;
            for (const auto& wv : views) {
                if (!wv.scheduled || wv.op == rv.op) continue;
                if (std::find(wv.op->writes.begin(), wv.op->writes.end(), r)
                        == wv.op->writes.end()) continue;
                if (!nearest || wv.op->id > nearest->id)
                    nearest = wv.op;
            }
            if (!nearest) continue;

            const auto& w_issue = index_of.at(nearest->id);
            const auto& w_view  = views[w_issue];
            if (!w_view.scheduled) continue;

            const int32_t gap = static_cast<int32_t>(rv.issue_stage)
                              - static_cast<int32_t>(w_view.wb_stage);

            // No hazard: writer produced early enough that the register
            // file has been written for at least one full cycle.
            if (gap >= 2) continue;

            Hazard h;
            h.type          = HazardType::RAW;
            h.producer      = w_view.op->id;
            h.consumer      = rv.op->id;
            h.register_name = r;
            h.stage         = rv.issue_stage;
            h.description   = "RAW on '" + r + "': op "
                            + std::to_string(w_view.op->id)
                            + " writes back at stage "
                            + std::to_string(w_view.wb_stage)
                            + ", op " + std::to_string(rv.op->id)
                            + " reads at stage "
                            + std::to_string(rv.issue_stage)
                            + " (gap=" + std::to_string(gap) + ")";
            rep.hazards.push_back(h);
            ++rep.raw_count;

            Resolution res;
            res.hazard_type        = HazardType::RAW;
            res.producer           = w_view.op->id;
            res.consumer           = rv.op->id;
            res.register_name      = r;
            res.forward_from_stage = w_view.wb_stage;
            res.forward_to_stage   = rv.issue_stage;

            if (gap >= 1) {
                res.kind        = ResolutionKind::Forward;
                res.description = "Forward '" + r + "' from stage "
                                + std::to_string(w_view.wb_stage)
                                + " to stage "
                                + std::to_string(rv.issue_stage)
                                + " (gap=" + std::to_string(gap) + ").";
            } else {
                const uint32_t bubbles = static_cast<uint32_t>(1 - gap);
                res.kind         = ResolutionKind::Stall;
                res.stall_cycles = bubbles;
                res.description  = "Stall consumer op "
                                 + std::to_string(rv.op->id) + " by "
                                 + std::to_string(bubbles)
                                 + " bubble(s) for RAW on '" + r + "'.";
                rep.total_bubbles += bubbles;
            }
            rep.resolutions.push_back(res);
        }
    }

    // ---- WAR --------------------------------------------------------
    // Reader A reads r, writer B writes r.  B's issue stage is not
    // strictly after A's read window → the writer can clobber r before
    // the reader has finished using it.
    for (const auto& av : views) {
        if (!av.scheduled) continue;
        for (const std::string& r : av.op->reads) {
            for (const auto& bv : views) {
                if (!bv.scheduled || bv.op == av.op) continue;
                if (std::find(bv.op->writes.begin(), bv.op->writes.end(), r)
                        == bv.op->writes.end()) continue;
                if (bv.op->id <= av.op->id) continue;   // require B later by id

                // Writer commits before the reader's read completes
                // (otherwise there is no WAR, just program order).
                if (bv.wb_stage > av.issue_stage) continue;

                Hazard h;
                h.type          = HazardType::WAR;
                h.producer      = av.op->id;   // reader
                h.consumer      = bv.op->id;   // writer
                h.register_name = r;
                h.stage         = av.issue_stage;
                h.description   = "WAR on '" + r + "': writer op "
                                + std::to_string(bv.op->id)
                                + " issues at stage "
                                + std::to_string(bv.issue_stage)
                                + " before reader op "
                                + std::to_string(av.op->id)
                                + " finishes at stage "
                                + std::to_string(av.issue_stage);
                rep.hazards.push_back(h);
                ++rep.war_count;

                Resolution res;
                res.hazard_type   = HazardType::WAR;
                res.producer      = av.op->id;
                res.consumer      = bv.op->id;
                res.register_name = r;

                if (enable_renaming_) {
                    res.kind         = ResolutionKind::Rename;
                    res.stall_cycles = 0;
                    res.description  = "Rename destination of op "
                                     + std::to_string(bv.op->id)
                                     + " to avoid WAR on '" + r + "'.";
                } else {
                    res.kind         = ResolutionKind::Stall;
                    res.stall_cycles = 1;
                    res.description  = "Stall writer op "
                                     + std::to_string(bv.op->id)
                                     + " by 1 bubble to preserve WAR order on '"
                                     + r + "'.";
                    rep.total_bubbles += 1;
                }
                rep.resolutions.push_back(res);
            }
        }
    }

    // ---- WAW --------------------------------------------------------
    // Two writers of r.  If the program-later writer finishes first, the
    // program-earlier writer's value will be the one left in the register
    // file — wrong per source order.
    for (const auto& av : views) {
        if (!av.scheduled) continue;
        for (const std::string& r : av.op->writes) {
            for (const auto& bv : views) {
                if (!bv.scheduled || bv.op == av.op) continue;
                if (std::find(bv.op->writes.begin(), bv.op->writes.end(), r)
                        == bv.op->writes.end()) continue;
                if (bv.op->id <= av.op->id) continue;
                if (bv.wb_stage > av.wb_stage) continue;   // B finishes later: OK

                Hazard h;
                h.type          = HazardType::WAW;
                h.producer      = av.op->id;
                h.consumer      = bv.op->id;
                h.register_name = r;
                h.stage         = av.wb_stage;
                h.description   = "WAW on '" + r + "': op "
                                + std::to_string(av.op->id)
                                + " writes back at stage "
                                + std::to_string(av.wb_stage)
                                + ", op " + std::to_string(bv.op->id)
                                + " writes back at stage "
                                + std::to_string(bv.wb_stage);
                rep.hazards.push_back(h);
                ++rep.waw_count;

                Resolution res;
                res.hazard_type   = HazardType::WAW;
                res.producer      = av.op->id;
                res.consumer      = bv.op->id;
                res.register_name = r;

                if (enable_renaming_) {
                    res.kind        = ResolutionKind::Rename;
                    res.description = "Rename destination of op "
                                    + std::to_string(bv.op->id)
                                    + " to give it its own copy of '" + r + "'.";
                } else {
                    res.kind         = ResolutionKind::Stall;
                    res.stall_cycles = 1;
                    res.description  = "Stall writer op "
                                     + std::to_string(bv.op->id)
                                     + " by 1 bubble to enforce WAW order on '"
                                     + r + "'.";
                    rep.total_bubbles += 1;
                }
                rep.resolutions.push_back(res);
            }
        }
    }

    // ---- Structural -------------------------------------------------
    // Two ops sharing the same resource in the same pipeline stage.
    for (std::size_t i = 0; i < views.size(); ++i) {
        if (!views[i].scheduled) continue;
        for (std::size_t j = i + 1; j < views.size(); ++j) {
            if (!views[j].scheduled) continue;
            if (views[i].op->resource != views[j].op->resource) continue;
            if (views[i].op->resource.empty()) continue;

            // Same resource conflicts only if the stage windows overlap.
            const uint32_t a_lo = views[i].issue_stage;
            const uint32_t a_hi = views[i].wb_stage;
            const uint32_t b_lo = views[j].issue_stage;
            const uint32_t b_hi = views[j].wb_stage;
            if (a_hi < b_lo || b_hi < a_lo) continue;

            const uint32_t overlap_stage = std::max(a_lo, b_lo);

            Hazard h;
            h.type        = HazardType::Structural;
            h.producer    = views[i].op->id;
            h.consumer    = views[j].op->id;
            h.resource    = views[i].op->resource;
            h.stage       = overlap_stage;
            h.description = "Structural: ops "
                          + std::to_string(views[i].op->id) + " and "
                          + std::to_string(views[j].op->id)
                          + " both need '" + views[i].op->resource
                          + "' in the same stage window";
            rep.hazards.push_back(h);
            ++rep.structural_count;

            Resolution res;
            res.hazard_type  = HazardType::Structural;
            res.producer     = views[i].op->id;
            res.consumer     = views[j].op->id;
            res.resource     = views[i].op->resource;
            res.kind         = ResolutionKind::Stall;
            res.stall_cycles = 1;
            res.description  = "Insert 1 bubble to serialize '"
                             + views[i].op->resource + "'.";
            rep.resolutions.push_back(res);
            rep.total_bubbles += 1;
        }
    }

    // ---- Control ----------------------------------------------------
    // Each branch op forces a flush of the pipeline's speculative stages.
    // Resolution always emits `control_flush_bubbles_` bubbles.
    for (const auto& v : views) {
        if (!v.scheduled || !v.op->is_control) continue;

        Hazard h;
        h.type        = HazardType::Control;
        h.producer    = v.op->id;
        h.consumer    = 0;
        h.stage       = v.issue_stage;
        h.description = "Control op " + std::to_string(v.op->id)
                      + " at stage " + std::to_string(v.issue_stage)
                      + " requires a pipeline flush.";
        rep.hazards.push_back(h);
        ++rep.control_count;

        Resolution res;
        res.hazard_type  = HazardType::Control;
        res.producer     = v.op->id;
        res.consumer     = 0;
        res.kind         = ResolutionKind::Flush;
        res.stall_cycles = control_flush_bubbles_;
        res.description  = "Flush " + std::to_string(control_flush_bubbles_)
                         + " speculative stages after branch op "
                         + std::to_string(v.op->id) + ".";
        rep.resolutions.push_back(res);
        rep.total_bubbles += control_flush_bubbles_;
    }

    rep.total_hazards = static_cast<uint32_t>(rep.hazards.size());
    if (rep.total_hazards == 0)
        rep.diagnostic = "No hazards detected.";
    return rep;
}

nlohmann::json HazardDetector::toJson(const HazardReport& r) const {
    nlohmann::json j;
    j["clock_period_ns"]  = r.clock_period_ns;
    j["raw_count"]        = r.raw_count;
    j["war_count"]        = r.war_count;
    j["waw_count"]        = r.waw_count;
    j["structural_count"] = r.structural_count;
    j["control_count"]    = r.control_count;
    j["total_hazards"]    = r.total_hazards;
    j["total_bubbles"]    = r.total_bubbles;
    j["diagnostic"]       = r.diagnostic;

    j["hazards"] = nlohmann::json::array();
    for (const auto& h : r.hazards) {
        nlohmann::json jh;
        jh["type"]        = hazardTypeName(h.type);
        jh["producer"]    = h.producer;
        jh["consumer"]    = h.consumer;
        jh["register"]    = h.register_name;
        jh["resource"]    = h.resource;
        jh["stage"]       = h.stage;
        jh["description"] = h.description;
        j["hazards"].push_back(std::move(jh));
    }

    j["resolutions"] = nlohmann::json::array();
    for (const auto& r2 : r.resolutions) {
        nlohmann::json jr;
        jr["hazard_type"] = hazardTypeName(r2.hazard_type);
        jr["kind"]        = resolutionKindName(r2.kind);
        jr["producer"]    = r2.producer;
        jr["consumer"]    = r2.consumer;
        jr["register"]    = r2.register_name;
        jr["resource"]    = r2.resource;
        jr["stall_cycles"]= r2.stall_cycles;
        jr["from_stage"]  = r2.forward_from_stage;
        jr["to_stage"]    = r2.forward_to_stage;
        jr["description"] = r2.description;
        j["resolutions"].push_back(std::move(jr));
    }
    return j;
}

} // namespace chronosynth::control
