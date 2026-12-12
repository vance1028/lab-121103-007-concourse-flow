// Command-line driver for the synthetic concourse drill bench.
//
//   bench simulate <dir> <scenario> [--split s] [--plan old|switch|deferred]
//   bench evidence <dir> <scenario>
//   bench ledger   <dir> <scenario>
//   bench compare  <dir>
//   bench shock
//   bench selfcheck <dir>
//
// Every mode prints machine-readable `key=value` lines; `selfcheck` also runs
// the hard acceptance gates (conservation, non-negativity, shock error,
// resources) and exits non-zero if any fails.
#include "Bench.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace bench;

namespace {

SimResult runOne(const Dataset& ds, Plan plan, double split) {
    SimConfig cfg;
    cfg.plan = plan;
    cfg.upperShare = split;
    cfg.switchTime = (plan == Plan::Deferred) ? 0.98 : 0.62;
    cfg.label = std::string(planName(plan)) + "@" + fmt(split, 3);
    return runHall(ds.lower, cfg);
}

void printScenarioHeader(const char* name) {
    std::printf("scenario=%s\n", name);
}

int cmdSimulate(const std::string& dir, const std::string& scenario, double split, Plan plan,
                bool all) {
    Dataset ds = loadDataset(dir, scenario, true);
    std::vector<Plan> which;
    if (all) which = {Plan::OldUpper, Plan::Switch, Plan::Deferred};
    else which = {plan};
    printScenarioHeader(scenario.c_str());
    std::printf("split=%.3f\n", split);
    for (Plan p : which) {
        SimResult r = runOne(ds, p, split);
        std::printf("plan=%s\n", planName(p));
        std::printf("  upperA=%.9f upperB=%.9f lowerB=%.9f\n", r.upperA, r.upperB, r.lowerB);
        std::printf("  undeliveredA=%.9f undeliveredB=%.9f deferred=%.9f\n", r.undeliveredA,
                    r.undeliveredB, r.deferredFinal);
        std::printf("  waitEntrance=%.9f waitHall=%.9f waitZone=%.9f\n", r.waitEntrance,
                    r.waitHall, r.waitZone);
        std::printf("  congestedTime=%.5f backpressureTime=%.5f\n", r.congestedTime,
                    r.backpressureTime);
        std::printf("  rhoMin=%.9f rhoMax=%.9f saturatedSamples=%.0f\n", r.minRho, r.peakRho,
                    r.saturatedCellSamples);
        std::printf("  relMain=%.3e relInput=%.3e relZone=%.3e relTotal=%.3e\n", r.relMain,
                    r.relInput, r.relZone, r.relTotal);
        // The census the drill asks for at the end of the released state: how
        // many are still outside the entrance, how many have passed each
        // counting gate, and how many are in the deferred set.
        std::printf("  census: entrance_queue A=%.6f B=%.6f | upper_gate A=%.6f B=%.6f | "
                    "lower_gate B=%.6f | in_zone=%.6f cleared_zone=%.6f deferred=%.6f\n",
                    r.queueEntranceA, r.queueEntranceB, r.upperA, r.upperB, r.lowerB,
                    r.zoneFinal, r.zoneCleared, r.deferredFinal);
        std::printf("  wallSeconds=%.4f peakRssMiB=%.2f steps=%d obs=%.0f\n", r.wallSeconds,
                    r.peakRssMiB, r.steps, static_cast<double>(r.obs.size()));
    }
    return 0;
}

int cmdEvidence(const std::string& dir, const std::string& scenario) {
    Dataset ds = loadDataset(dir, scenario, true);
    EvidenceReport ev = evaluateEvidence(ds, 0.50);
    std::printf("scenario=%s\n", scenario.c_str());
    std::printf("feasible_splits=");
    for (std::size_t i = 0; i < ev.feasible.size(); ++i)
        std::printf("%s%.3f", i ? "," : "", ev.feasible[i]);
    std::printf("\nrejected_splits=");
    for (std::size_t i = 0; i < ev.rejected.size(); ++i)
        std::printf("%s%.3f", i ? "," : "", ev.rejected[i]);
    std::printf("\n");
    for (const auto& s : ev.splits)
        std::printf("cohort=%s share=[%.4f,%.4f] %s\n", s.cohort.c_str(), s.share.lo, s.share.hi,
                    s.lowerOnly ? "lower-bound-only" : "two-sided");
    for (const auto& c : ev.channels)
        std::printf("candidate=%.3f first=%.4f/%.4f second=%.4f/%.4f (upper/lower rate)\n",
                    c.candidate, c.firstUpper, c.firstLower, c.secondUpper, c.secondLower);
    for (const auto& w : ev.windows)
        std::printf("window=%s cohort=%s config=%s density=[%.4f,%.4f]%s%s\n", w.frame.c_str(),
                    w.cohort.c_str(), w.configuration.c_str(), w.density.lo, w.density.hi,
                    w.lowerBoundOnly ? " lower-bound-only" : "", w.unknown ? " unknown" : "");
    std::printf("configuration_matched=%d\n", ev.configurationMatched ? 1 : 0);
    for (const auto& n : ev.notes) std::printf("note=%s\n", n.c_str());
    return 0;
}

int cmdLedger(const std::string& dir, const std::string& scenario) {
    Dataset ds = loadDataset(dir, scenario, true);
    // Use the switch plan's simulation to supply the physical facts the ledger
    // needs: lower-gate passes in the first window and qualified zone mass.
    SimResult r = runOne(ds, Plan::Switch, 0.50);
    EvidenceReport ev = evaluateEvidence(ds, 0.50);
    LedgerInputs in;
    in.simLowerFirst = r.lowerBFirst;
    in.noonCompletes = r.zoneCleared;
    in.feasibleSplits = ev.feasible;
    LedgerReport rep = runLedger(ds, in);
    std::printf("scenario=%s\n", scenario.c_str());
    std::printf("extra_post_owner=%s\n", rep.extraPostOwner.c_str());
    std::printf("recommendation=%s\n", rep.recommendation.c_str());
    for (const auto& e : rep.events)
        std::printf("event arrival=%.3f id=%s action=%s req=%.6f conf=%.6f remaining=[%.6f->%.6f] outcome=%s reason=%s\n",
                    e.arrival, e.id.c_str(), e.action.c_str(), e.requested, e.confirmed,
                    e.remainingBefore, e.remainingAfter, e.outcome.c_str(), e.reason.c_str());
    for (const auto& a : rep.alternatives)
        std::printf("alternative=%s legal=%d deliverable=%.6f consequence=%s\n", a.choice.c_str(),
                    a.legal ? 1 : 0, a.deliverable, a.consequence.c_str());
    for (const auto& n : rep.notes) std::printf("note=%s\n", n.c_str());
    return 0;
}

int cmdCompare(const std::string& dir) {
    // The two-batch split comparison required by the drill.  For each scenario
    // and each still-feasible entrance split, run the three guidance plans on
    // the 256x192 grid with 300 observation times apiece.  Per plan we report
    // each cohort's delivered volume, congestion duration, waiting, and the
    // reason any mass was not delivered -- never a single blended number.
    for (const char* sc : {"normal", "boundary"}) {
        Dataset ds = loadDataset(dir, sc, true);
        EvidenceReport ev = evaluateEvidence(ds, 0.50);
        std::printf("=== scenario=%s feasible_splits=", sc);
        for (std::size_t i = 0; i < ev.feasible.size(); ++i)
            std::printf("%s%.2f", i ? "," : "", ev.feasible[i]);
        std::printf("\n");
        for (double split : ev.feasible) {
            std::printf("-- split=%.2f\n", split);
            for (Plan p : {Plan::OldUpper, Plan::Switch, Plan::Deferred}) {
                SimResult r = runOne(ds, p, split);
                std::printf(
                    "plan=%-9s A_delivered=%.6f B_delivered=%.6f B_deferred=%.6f "
                    "congested=%.4f waitEntrance=%.6f waitHall=%.6f waitZone=%.6f "
                    "rhoMax=%.4f rel=%.2e wall=%.3f rss=%.1f\n",
                    planName(p), r.upperA, r.upperB + r.lowerB, r.deferredFinal,
                    r.congestedTime, r.waitEntrance, r.waitHall, r.waitZone, r.peakRho,
                    r.relTotal, r.wallSeconds, r.peakRssMiB);
                std::printf(
                    "           A_not_delivered=%.6f (entrance_queue=%.6f hall=%.6f) "
                    "B_not_delivered=%.6f (entrance_queue=%.6f hall=%.6f; %.6f of the hall "
                    "part is refused-at-lower-gate)\n",
                    r.undeliveredA, r.queueEntranceA, r.storedA, r.undeliveredB,
                    r.queueEntranceB, r.storedB, r.deferredFinal);
            }
        }
    }
    return 0;
}

int cmdShock() {
    int levels[3] = {64, 128, 256};
    ShockReport rep = runShock(levels, 3);
    for (const auto& l : rep.levels)
        std::printf("level n=%d dx=%.6f err=%.6e err_finest_cells=%.4f rho=[%.4f,%.4f]\n", l.n,
                    l.dx, l.err, l.errFinestCells, l.rhoMin, l.rhoMax);
    std::printf("worst_finest_cells=%.4f pass=%d\n", rep.worstFinestCells, rep.pass ? 1 : 0);
    return rep.pass ? 0 : 1;
}

int cmdSelfcheck(const std::string& dir) {
    int failures = 0;
    // --- 1-D shock gate
    {
        int levels[3] = {64, 128, 256};
        ShockReport s = runShock(levels, 3);
        std::printf("check=shock worst_finest_cells=%.4f pass=%d\n", s.worstFinestCells,
                    s.pass ? 1 : 0);
        if (!s.pass) ++failures;
        for (const auto& l : s.levels) {
            std::printf("  shock_level n=%d err=%.3e rho=[%.4f,%.4f]\n", l.n, l.err, l.rhoMin,
                        l.rhoMax);
            if (l.rhoMin < -1e-12 || l.rhoMax > 1.0 + 1e-9) {
                std::printf("  check=density_bounds FAIL at n=%d\n", l.n);
                ++failures;
            }
        }
    }
    // --- per-scenario physics gates
    for (const char* sc : {"normal", "boundary"}) {
        Dataset ds = loadDataset(dir, sc, true);
        for (Plan p : {Plan::OldUpper, Plan::Switch, Plan::Deferred}) {
            SimResult r = runOne(ds, p, 0.50);
            const double tol = 0.003 * r.inflow;  // 0.3% of inflow
            const char* tag = planName(p);
            std::printf("check=%s/%s relMain=%.3e relInput=%.3e relZone=%.3e relTotal=%.3e\n", sc,
                        tag, r.relMain, r.relInput, r.relZone, r.relTotal);
            if (std::abs(r.residualMain) > tol || std::abs(r.residualInput) > tol ||
                std::abs(r.residualZone) > tol || std::abs(r.residualTotal) > tol) {
                std::printf("  check=conservation FAIL %s/%s\n", sc, tag);
                ++failures;
            }
            if (r.minRho < -1e-12) {
                std::printf("  check=nonneg FAIL %s/%s rhoMin=%.3e\n", sc, tag, r.minRho);
                ++failures;
            }
            if (r.negativeCorrection > 1e-12) {
                std::printf("  check=negfix FAIL %s/%s fix=%.3e\n", sc, tag, r.negativeCorrection);
                ++failures;
            }
            if (r.wallSeconds > 50.0) {
                std::printf("  check=time FAIL %s/%s wall=%.2f\n", sc, tag, r.wallSeconds);
                ++failures;
            }
#if defined(__SANITIZE_ADDRESS__) || (defined(__has_feature) && __has_feature(address_sanitizer))
            // AddressSanitizer reserves large shadow regions, so its reported
            // peak RSS reflects the tool, not the program.  The 256 MiB budget
            // is a property of the normal build, checked there; here we only
            // report the number so the ASan run stays informative.
            if (r.peakRssMiB > 256.0) {
                std::printf("  note=rss_under_asan %s/%s rss=%.1f (shadow memory; budget "
                            "applies to the normal build)\n", sc, tag, r.peakRssMiB);
            }
#else
            if (r.peakRssMiB > 256.0) {
                std::printf("  check=rss FAIL %s/%s rss=%.1f\n", sc, tag, r.peakRssMiB);
                ++failures;
            }
#endif
            if (static_cast<int>(r.obs.size()) != kObsTimes) {
                std::printf("  check=obs FAIL %s/%s obs=%.0f\n", sc, tag,
                            static_cast<double>(r.obs.size()));
                ++failures;
            }
        }
    }
    // --- evidence must narrow to a non-empty set and only use same-config data
    for (const char* sc : {"normal", "boundary"}) {
        Dataset ds = loadDataset(dir, sc, true);
        EvidenceReport ev = evaluateEvidence(ds, 0.50);
        std::printf("check=evidence/%s feasible=%zu\n", sc, ev.feasible.size());
        if (ev.feasible.empty()) ++failures;
    }
    // --- ledger must not spend the one extra post twice
    for (const char* sc : {"normal", "boundary"}) {
        Dataset ds = loadDataset(dir, sc, true);
        SimResult r = runOne(ds, Plan::Switch, 0.50);
        LedgerInputs in;
        in.simLowerFirst = r.lowerBFirst;
        in.noonCompletes = r.zoneCleared;
        LedgerReport rep = runLedger(ds, in);
        int owners = 0;
        if (rep.extraPostOwner == "B2") ++owners;
        if (rep.extraPostOwner == "B3") ++owners;
        std::printf("check=ledger/%s extraPost=%s\n", sc, rep.extraPostOwner.c_str());
        if (owners > 1) {
            std::printf("  check=ledger_single_post FAIL %s\n", sc);
            ++failures;
        }
    }
    std::printf("selfcheck_failures=%d\n", failures);
    return failures == 0 ? 0 : 1;
}

void usage() {
    std::fprintf(stderr,
                 "usage:\n"
                 "  bench simulate <dir> <scenario> [--split S] [--plan old|switch|deferred|all]\n"
                 "  bench evidence <dir> <scenario>\n"
                 "  bench ledger   <dir> <scenario>\n"
                 "  bench compare  <dir>\n"
                 "  bench shock\n"
                 "  bench selfcheck <dir>\n");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { usage(); return 2; }
    const std::string cmd = argv[1];
    try {
        if (cmd == "shock") return cmdShock();
        if (cmd == "selfcheck") {
            if (argc < 3) { usage(); return 2; }
            return cmdSelfcheck(argv[2]);
        }
        if (cmd == "compare") {
            if (argc < 3) { usage(); return 2; }
            return cmdCompare(argv[2]);
        }
        if (cmd == "simulate" || cmd == "evidence" || cmd == "ledger") {
            if (argc < 4) { usage(); return 2; }
            const std::string dir = argv[2], scenario = argv[3];
            if (scenario != "normal" && scenario != "boundary") {
                std::fprintf(stderr, "unknown scenario %s\n", scenario.c_str());
                return 2;
            }
            if (cmd == "evidence") return cmdEvidence(dir, scenario);
            if (cmd == "ledger") return cmdLedger(dir, scenario);
            double split = 0.50;
            Plan plan = Plan::Switch;
            bool all = false;
            for (int i = 4; i < argc; ++i) {
                if (std::strcmp(argv[i], "--split") == 0 && i + 1 < argc) split = std::atof(argv[++i]);
                else if (std::strcmp(argv[i], "--plan") == 0 && i + 1 < argc) {
                    const std::string v = argv[++i];
                    if (v == "old") plan = Plan::OldUpper;
                    else if (v == "switch") plan = Plan::Switch;
                    else if (v == "deferred") plan = Plan::Deferred;
                    else if (v == "all") all = true;
                    else { std::fprintf(stderr, "unknown plan %s\n", v.c_str()); return 2; }
                }
            }
            return cmdSimulate(dir, scenario, split, plan, all);
        }
        usage();
        return 2;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
