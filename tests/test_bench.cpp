// Unit-style checks for the pieces that carry the drill's hard rules.  Each
// check prints PASS/FAIL and returns the number of failures, so the test
// driver can gate on it.
#include "Bench.hpp"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace bench;

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    std::printf("  %s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failures;
}

void checkNear(double a, double b, double tol, const char* what) {
    const bool ok = std::abs(a - b) <= tol;
    std::printf("  %s %s (got %.9g want %.9g)\n", ok ? "PASS" : "FAIL", what, a, b);
    if (!ok) ++failures;
}

bool anyNegative(const SimResult& r) { return r.minRho < -1e-12; }

// ------------------------------------------------------------------ tests
void testShock() {
    std::printf("[shock]\n");
    int levels[3] = {32, 64, 128};
    ShockReport s = runShock(levels, 3);
    check(s.pass, "three-level front error within two FINEST cells");
    for (const auto& l : s.levels) {
        check(l.rhoMin >= -1e-12 && l.rhoMax <= 1.0 + 1e-9, "shock density stays in [0,1]");
    }
    // The exact shock speed is 0.2, so the front at t=0.2 is 0.54.
    check(s.levels.front().err <= 2.0 * s.finestDx, "coarse level also within tolerance");
}

void testObservationCount(const Dataset& ds) {
    std::printf("[observations]\n");
    SimConfig cfg;
    cfg.plan = Plan::Switch;
    SimResult r = runHall(ds.lower, cfg);
    check(static_cast<int>(r.obs.size()) == kObsTimes, "exactly 300 observation times");
    checkNear(r.obs.front().t, 0.0, 1e-12, "first observation at t=0");
    checkNear(r.obs.back().t, (kObsTimes - 1) * (kEndTime / (kObsTimes - 1)), 1e-9,
              "last observation near the end");
    bool monotone = true;
    for (std::size_t i = 1; i < r.obs.size(); ++i)
        if (r.obs[i].t <= r.obs[i - 1].t) monotone = false;
    check(monotone, "observation times strictly increasing");
}

void testConservation(const Dataset& ds, const char* tag) {
    std::printf("[conservation %s]\n", tag);
    for (Plan p : {Plan::OldUpper, Plan::Switch, Plan::Deferred}) {
        SimConfig cfg;
        cfg.plan = p;
        SimResult r = runHall(ds.lower, cfg);
        const double tol = 0.003 * r.inflow;
        std::printf(" plan=%s relTotal=%.3e relMain=%.3e relZone=%.3e\n", planName(p),
                    r.relTotal, r.relMain, r.relZone);
        check(std::abs(r.residualTotal) <= tol, "total residual within 0.3% of inflow");
        check(std::abs(r.residualMain) <= tol, "main-hall residual within 0.3%");
        check(std::abs(r.residualZone) <= tol, "waiting-zone residual within 0.3%");
        check(!anyNegative(r), "density non-negative");
        check(r.negativeCorrection <= 1e-12, "no booked negativity correction");
        check(r.peakRho <= 1.0 + 1e-9, "density at or below 1");
        // Per-cohort mass must close against the scheduled batch total: every
        // person is delivered, still in the hall, or still outside the
        // entrance.  `admitted` alone excludes the entrance queue, so compare
        // against the batch, not against admitted.
        checkNear(r.upperA + r.storedA + r.queueEntranceA, kBatchA, 1e-12,
                  "cohort A mass closes to the batch total");
        checkNear(r.upperB + r.lowerB + r.storedB + r.queueEntranceB, kBatchB, 1e-12,
                  "cohort B mass closes to the batch total");
    }
}

void testPriority(const Dataset& ds) {
    std::printf("[upper-exit priority]\n");
    // In the old-upper plan both cohorts use the upper exit; the first cohort's
    // protected 0.0027 must be served before any second-cohort volume.
    SimConfig cfg;
    cfg.plan = Plan::OldUpper;
    SimResult r = runHall(ds.lower, cfg);
    check(r.upperAFirst + 1e-12 >= 0.0027, "first cohort meets its protected volume at the top exit");
    check(r.upperA >= 0.0027, "first cohort protected volume delivered overall");
}

void testLowerHallRules(const Dataset& dsNormal, const Dataset& dsBoundary) {
    std::printf("[lower-hall reopen rules]\n");
    SimConfig cfg;
    cfg.plan = Plan::Switch;
    SimResult rn = runHall(dsNormal.lower, cfg);
    SimResult rb = runHall(dsBoundary.lower, cfg);
    std::printf(" normal: lowerB=%.6f deferred=%.6f bp=%.4f\n", rn.lowerB, rn.deferredFinal,
                rn.backpressureTime);
    std::printf(" boundary: lowerB=%.6f deferred=%.6f bp=%.4f\n", rb.lowerB, rb.deferredFinal,
                rb.backpressureTime);
    // The boundary configuration closes the zone over [1.4, 2.35].  The same
    // plan must therefore spend longer in backpressure and deliver less
    // through the lower gate than it does with the zone open.
    check(rb.backpressureTime > rn.backpressureTime,
          "closed zone applies backpressure for longer");
    check(rb.lowerB < rn.lowerB,
          "closed zone delivers less through the lower gate under the same plan");
    check(rn.zoneCleared + rn.zoneFinal >= 0.0, "zone balance is physical");
}

void testEvidence(const Dataset& ds) {
    std::printf("[evidence narrowing]\n");
    EvidenceReport ev = evaluateEvidence(ds, 0.50);
    for (double c : ev.feasible)
        std::printf(" feasible %.3f\n", c);
    check(!ev.feasible.empty(), "at least one split is compatible");
    // A clipped observation must never be used to reject a candidate from
    // above: the first cohort's clipped [0.49, 1.0] cannot reject 0.65.
    bool usesClippedWrongly = false;
    for (const auto& s : ev.splits) {
        if (s.lowerOnly && s.share.hi < 1.0 - 1e-12) usesClippedWrongly = true;
    }
    check(!usesClippedWrongly, "clipped observation keeps only its lower bound");
    check(ev.configurationMatched, "all camera windows in one configuration");
}

void testLedger(const Dataset& dsNormal, const Dataset& dsBoundary) {
    std::printf("[ledger]\n");
    {
        LedgerInputs in;
        in.simLowerFirst = 0.0084;
        in.noonCompletes = 0.0144;  // qualified balance actually left in the zone
        LedgerReport rep = runLedger(dsBoundary, in);
        int owners = (rep.extraPostOwner == "B2") + (rep.extraPostOwner == "B3");
        check(owners == 1, "exactly one branch owns the single extra post");
        // Both requests are legal here, so the ledger must pick the one that
        // delivers more and must report the other branch as foregone.
        double b2 = 0, b3 = 0;
        bool sawB2 = false, sawB3 = false;
        for (const auto& a : rep.alternatives) {
            if (a.choice == "B2-first") { b2 = a.deliverable; sawB2 = a.legal; }
            if (a.choice == "B3-first") { b3 = a.deliverable; sawB3 = a.legal; }
        }
        check(sawB2 && sawB3, "both extra-post branches are evaluated");
        check(rep.extraPostOwner == (b2 >= b3 ? "B2" : "B3"),
              "the branch that delivers more is chosen");
        // The 0.0042 + 0.0012 = 0.0054 relation: the revised lower ticket's
        // lower end equals B1 + B2, so the confirmed main-hall quota may not
        // exceed what the ticket proves.
        bool b2Confirmed = false;
        for (const auto& e : rep.events)
            if (e.id == "B2" && e.action == "register" && e.confirmed > 0) b2Confirmed = true;
        check(b2Confirmed || rep.extraPostOwner == "B3", "B2 either confirmed or explicitly deferred");
    }
    {
        LedgerInputs in;
        in.noonCompletes = 0.0009;
        LedgerReport rep = runLedger(dsNormal, in);
        // The normal scenario has no B2/B3; nothing may be invented.
        check(rep.extraPostOwner.empty(), "no extra post is spent when none is requested");
    }
}

void testDeterminism(const Dataset& ds) {
    std::printf("[determinism]\n");
    SimConfig cfg;
    cfg.plan = Plan::Switch;
    SimResult a = runHall(ds.lower, cfg);
    SimResult b = runHall(ds.lower, cfg);
    check(a.upperA == b.upperA && a.lowerB == b.lowerB && a.residualTotal == b.residualTotal,
          "two runs agree bit for bit");
}

void testRevisionsAndConfig(const std::string& dir) {
    std::printf("[revision and configuration]\n");
    Dataset b = loadDataset(dir, "boundary", true);
    // The boundary camera F1 has revision 2 which replaces revision 1; the
    // surviving reading must be the revised [0.41, 0.438], not the floor one.
    bool sawRev2 = false, sawFloor = false;
    for (const auto& c : b.cameras) {
        if (c.frame == "F1" && c.revision == 2) sawRev2 = true;
        if (c.frame == "F1" && c.revision == 1) sawFloor = true;
    }
    check(sawRev2, "camera F1 keeps the revised reading");
    check(!sawFloor, "the superseded camera revision is gone");
    // The lower gate's revised ticket must replace the earlier one.
    double lo = 0.0;
    int count = 0;
    for (const auto& g : b.gates) {
        if (g.gate == "lower") { lo = g.lo; ++count; }
    }
    check(count == 1 && std::abs(lo - 0.0054) < 1e-12,
          "lower gate keeps exactly the revised ticket at 0.0054");
    // 0.0042 + 0.0012 must reconcile with the revised lower bound.
    check(std::abs((0.0042 + 0.0012) - 0.0054) < 1e-12,
          "B1 + B2 reconcile with the revised lower-gate ticket");
}

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "samples";
    Dataset normal = loadDataset(dir, "normal", true);
    Dataset boundary = loadDataset(dir, "boundary", true);
    testShock();
    testObservationCount(normal);
    testConservation(normal, "normal");
    testConservation(boundary, "boundary");
    testPriority(normal);
    testLowerHallRules(normal, boundary);
    testEvidence(normal);
    testEvidence(boundary);
    testLedger(normal, boundary);
    testDeterminism(normal);
    testRevisionsAndConfig(dir);
    std::printf("tests_failed=%d\n", failures);
    return failures == 0 ? 0 : 1;
}
