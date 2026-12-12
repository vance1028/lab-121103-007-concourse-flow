// Evidence handling: what entry splits does the observed data actually allow?
//
// Rules taken from protocol.md and applied literally here:
//  * An `interval` gives a two-sided range; both ends are valid.
//  * A `clipped` observation is a LOWER BOUND only.  Its upper end is just the
//    instrument's nominal range, so it can never exclude a candidate; a
//    candidate is rejected on a clipped reading only if it falls BELOW the
//    lower bound.
//  * An `uncalibrated` observation is a placeholder and is not used at all.
//  * Camera readings from a different door-opening phase (configuration) are a
//    different experiment.  A candidate may not be "confirmed" by matching the
//    A-cohort in one phase and the total in another: all the evidence brought
//    to bear on one admission must come from the same configuration.
//  * A `floor` (saturated) reading and a `missing` block keep a LOWER BOUND
//    only, or contribute nothing; they are never inverted into a headcount or
//    a route share.
//  * The split only fixes the entrance channels.  It says nothing about which
//    exit anyone uses; that is decided by the plan.
#include "Bench.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace bench {
namespace {

bool candidateAllowed(const std::vector<Interval>& constraints, double c) {
    for (const auto& iv : constraints) {
        if (!iv.contains(c)) return false;
    }
    return true;
}

}  // namespace

EvidenceReport evaluateEvidence(const Dataset& ds, double scenarioUpperShare) {
    EvidenceReport out;

    // ---- per-cohort split intervals from the entrance observations
    // A cohort may carry at most one usable observation; if more than one
    // agrees, intersect them.  A clipped one contributes only its lower bound.
    for (const auto& e : ds.entries) {
        if (!e.usable()) continue;
        SplitEvidence se;
        se.cohort = e.cohort;
        se.qualifier = e.qualifier;
        se.lowerOnly = e.lowerOnly();
        if (e.lowerOnly()) {
            se.share = Interval{e.lo, 1.0};  // upper end is the nominal range
        } else {
            se.share = Interval{e.lo, e.hi};
        }
        se.total = (e.cohort == "first") ? kBatchA : kBatchB;
        // Merge with an existing record for the same cohort, if any.
        bool merged = false;
        for (auto& prev : out.splits) {
            if (prev.cohort == se.cohort) {
                prev.share.lo = std::max(prev.share.lo, se.share.lo);
                prev.share.hi = std::min(prev.share.hi, se.share.hi);
                prev.lowerOnly = prev.lowerOnly || se.lowerOnly;
                merged = true;
                break;
            }
        }
        if (!merged) out.splits.push_back(se);
    }

    // ---- candidate splits: a candidate survives if EVERY cohort interval
    // admits it.  If a cohort has no usable observation, it places no
    // constraint (we cannot exclude anything on absent evidence).
    std::vector<Interval> constraints;
    for (const auto& s : out.splits) constraints.push_back(s.share);
    for (double c : kSplitCandidates) {
        if (candidateAllowed(constraints, c)) out.feasible.push_back(c);
        else out.rejected.push_back(c);
    }
    if (out.feasible.empty()) {
        out.notes.push_back("no candidate split satisfies every usable entrance observation");
    } else if (out.feasible.size() == 1) {
        out.notes.push_back("exactly one candidate split is compatible with the observations");
    }

    // ---- per-candidate entrance channel rates
    for (double c : kSplitCandidates) {
        EvidenceReport::Channel ch;
        ch.candidate = c;
        // First cohort intensity 0.09 over [0,0.35]; second 0.12 over [0.45,0.85].
        const double rA = kBatchA / (kArriveA1 - kArriveA0);
        const double rB = kBatchB / (kArriveB1 - kArriveB0);
        ch.firstUpper = rA * c;  ch.firstLower = rA * (1.0 - c);
        ch.secondUpper = rB * c; ch.secondLower = rB * (1.0 - c);
        out.channels.push_back(ch);
    }

    // ---- camera windows: what each one can and cannot prove
    // Group by configuration so a candidate is never validated across phases.
    for (const auto& cam : ds.cameras) {
        WindowSupport w;
        w.frame = cam.frame;
        w.cohort = cam.cohort;
        w.configuration = cam.configuration;
        w.start = cam.start;
        w.end = cam.end;
        const double area = (2 * kCameraHalf) * (2 * kCameraHalf);
        w.area = area;
        w.area = area;
        if (cam.flag == "missing") {
            w.unknown = true;
            w.notes.push_back("block unknown: contributes no constraint");
        } else if (cam.flag == "floor" || cam.hi >= 0.999) {
            // Saturated / floor reading: keep the LOWER bound, never invert the
            // top of the range into a density or a headcount.  Density times
            // the box area gives an instantaneous headcount interval; under
            // saturation the lower end is what is actually supported.
            w.lowerBoundOnly = true;
            w.density = Interval{cam.lo, 1.0};
            w.supportedCount = Interval{cam.lo * area, 1.0 * area};
            w.notes.push_back("saturated: lower bound retained; the top of the "
                              "range is the instrument limit, not a measurement");
        } else {
            w.density = Interval{cam.lo, cam.hi};
            w.supportedCount = Interval{cam.lo * area, cam.hi * area};
        }
        out.windows.push_back(w);
    }
    // A candidate is only usable as a positive confirmation if all the windows
    // that mention it share its configuration.
    std::set<std::string> configs;
    for (const auto& w : out.windows) configs.insert(w.configuration);
    out.configurationMatched = configs.size() <= 1;
    if (!out.configurationMatched) {
        out.notes.push_back("camera windows span more than one configuration; a "
                            "candidate may not be confirmed by mixing phases");
    }

    // The scenario's own declared share is always a legal candidate if it is in
    // the candidate set; note when the evidence narrows to exactly it.
    bool declaredFeasible = false;
    for (double c : out.feasible) if (std::abs(c - scenarioUpperShare) < 1e-12) declaredFeasible = true;
    if (declaredFeasible)
        out.notes.push_back("the declared scenario split is among the feasible candidates");

    return out;
}

}  // namespace bench
