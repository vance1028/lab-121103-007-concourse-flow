#pragma once
// Shared types for the synthetic concourse drill bench.
//
// SCOPE AND SAFETY
// ----------------
// This program models a FICTIONAL training-room concourse.  Every number it
// consumes or produces belongs to a tabletop exercise with synthetic inputs.
// It is NOT a calibrated model of any real station, and nothing it prints may
// be used to direct people, size barriers, or control doors in a real
// concourse.  Real crowd management requires validated models, live
// measurement and competent staff; this tool has none of those.
#include <cmath>
#include <cstddef>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace bench {

// ------------------------------------------------------------- constants
inline constexpr int kNx = 256;
inline constexpr int kNy = 192;
inline constexpr int kObsTimes = 300;
inline constexpr double kEndTime = 3.2;
inline constexpr double kFirstWindowEnd = 2.7;

inline constexpr double kGuideK = 0.26;        // fixed horizontal guide component
inline constexpr double kUpperCentre = 0.775;  // upper exit centre  y in [0.65,0.90]
inline constexpr double kLowerCentre = 0.225;  // lower exit centre  y in [0.10,0.35]
inline constexpr double kUpperFloor = 0.65, kUpperCeil = 0.90;
inline constexpr double kLowerFloor = 0.10, kLowerCeil = 0.35;
inline constexpr double kRunInX = 0.75, kRunInBand = 0.105;

inline constexpr double kEntryLow = 0.15, kEntryHigh = 0.85, kEntryMid = 0.50;
inline constexpr double kCameraHalf = 0.02;

inline constexpr double kObstacleX0 = 0.70, kObstacleX1 = 0.85;
inline constexpr double kObstacleY0 = 0.43, kObstacleY1 = 0.57;
inline constexpr double kVestibuleX0 = 0.42, kVestibuleX1 = 0.60;

inline constexpr double kUpperCap = 0.035;
inline constexpr double kLowerCap = 0.050;
inline constexpr double kUpperRestrictedCap = 0.018;
inline constexpr double kUpperRestrictStart = 1.57, kUpperRestrictEnd = 1.74;

// Time step safety for the explicit finite-volume sweep.
inline constexpr double kCfl = 0.40;

inline constexpr double kSplitCandidates[3] = {0.35, 0.50, 0.65};
inline constexpr double kBatchA = 0.09;   // first cohort total (bench units)
inline constexpr double kBatchB = 0.12;   // second cohort total
inline constexpr double kArriveA0 = 0.00, kArriveA1 = 0.35;
inline constexpr double kArriveB0 = 0.45, kArriveB1 = 0.85;

// Minimum time a person must spend inside the lower waiting zone before the
// hand-over can count as complete (reopen + connection time).  A declared
// drill parameter, not a measured station property.
inline constexpr double kZoneDwell = 0.05;

// A box reading at or above this is treated as saturated: keep the lower
// bound, never invert the top reading into a headcount.
inline constexpr double kSaturation = 0.999;

struct Interval {
    double lo = 0.0, hi = 1.0;
    bool empty() const { return lo > hi; }
    bool contains(double v) const { return v >= lo - 1e-12 && v <= hi + 1e-12; }
    double width() const { return hi - lo; }
};

// ---------------------------------------------------------------- inputs
struct CameraObs {
    std::string scenario, frame, cohort, flag, configuration;
    int revision = 1;
    double x = 0, y = 0, start = 0, end = 0, lo = 0, hi = 0;
};

struct GateObs {
    std::string scenario, id, cohort, gate, configuration;
    int revision = 1;
    double t0 = 0, t1 = 0, lo = 0, hi = 0, arrival = 0;
};

struct LowerRow {
    double first = 0, last = 0, initial = 0, capacity = 0, clearance = 0;
};

struct ReceiptEvent {
    double arrival = 0;
    std::string action, id, cohort;
    double count = 0, physicalStart = 0, physicalEnd = 0;
    int revision = 1;
};

struct EntryObs {
    std::string cohort, qualifier;
    double time = 0, lo = 0, hi = 0;
    bool usable() const { return qualifier != "uncalibrated"; }
    bool lowerOnly() const { return qualifier == "clipped"; }
};

struct RequestObs {
    std::string cohort, qualifier;
    double time = 0, count = 0;
};

struct Dataset {
    std::string scenario;
    std::vector<CameraObs> cameras;
    std::vector<GateObs> gates;
    std::vector<LowerRow> lower;
    std::vector<ReceiptEvent> receipts;
    std::vector<EntryObs> entries;
    std::vector<RequestObs> requests;
};

Dataset loadDataset(const std::string& dir, const std::string& scenario, bool observations = true);

// ---------------------------------------------------------- plan / physics
enum class Plan { OldUpper, Switch, Deferred };
const char* planName(Plan p);

struct SimConfig {
    int nx = kNx, ny = kNy;
    double upperShare = 0.50;   // entry split, upper-half fraction (both cohorts)
    Plan plan = Plan::Switch;
    double switchTime = 0.62;   // if the plan switches, when the second cohort turns down
    bool record = true;
    std::string label;
};

struct ObsPoint {
    double t = 0.0;
    double upperA = 0.0, upperB = 0.0, lowerA = 0.0, lowerB = 0.0;  // cumulative passes
    double zone = 0.0, cleared = 0.0;                                // lower waiting zone
    double deferredB = 0.0;                                          // refused at lower gate (main hall)
    double queueEntrance = 0.0;                                      // scheduled but not yet in
    double rhoMin = 0.0, rhoMax = 0.0, rhoMean = 0.0;
};

struct SimResult {
    SimConfig cfg;
    std::vector<ObsPoint> obs;

    // --- conservation: main hall
    double inflow = 0.0;        // mass scheduled to arrive
    double admitted = 0.0;      // mass that crossed the entrance
    double admittedA = 0.0, admittedB = 0.0;
    double queueEntrance = 0.0; // still outside at the end
    double storedHall = 0.0;    // still inside the main hall at the end
    double upperA = 0.0, upperB = 0.0;  // main-hall passes through the two gates
    double lowerA = 0.0, lowerB = 0.0;
    double residualMain = 0.0, relMain = 0.0;    // admitted = gate passes + grid mass
    double residualInput = 0.0, relInput = 0.0;  // scheduled = admitted + outside queue

    // --- conservation: lower waiting zone
    double zoneInitial = 0.0, zoneAdmitted = 0.0, zoneCleared = 0.0, zoneFinal = 0.0;
    double residualZone = 0.0, relZone = 0.0;

    // --- combined
    double residualTotal = 0.0, relTotal = 0.0;

    // --- waiting accounts (person * time)
    double waitEntrance = 0.0;
    double waitEntranceA = 0.0, waitEntranceB = 0.0;
    double waitHall = 0.0;
    double waitHallA = 0.0, waitHallB = 0.0;
    double waitZone = 0.0;

    // --- congestion
    double congestedTime = 0.0;   // time with any cell at/above 0.8 total density
    double backpressureTime = 0.0;// time the lower gate refused mass downstream-full
    double peakRho = 0.0;
    double minRho = 0.0;
    double negativeCorrection = 0.0;  // must stay 0: booked positivity guard
    double saturatedCellSamples = 0.0;  // cell-samples reported as a lower bound

    // --- windows
    double upperAFirst = 0, upperBFirst = 0, lowerAFirst = 0, lowerBFirst = 0;
    double upperALate = 0, upperBLate = 0, lowerALate = 0, lowerBLate = 0;

    // --- outcomes
    double deferredFinal = 0.0;   // refused at the lower gate, still in hall at end
    double undeliveredA = 0.0, undeliveredB = 0.0;
    double queueEntranceA = 0.0, queueEntranceB = 0.0;  // still outside per cohort
    double storedA = 0.0, storedB = 0.0;                // still in the hall per cohort
    double zoneQualified = 0.0;   // in the zone long enough to be eligible to clear

    // resources
    double gridCells = 0.0;
    int steps = 0;
    double wallSeconds = 0.0;
    double peakRssMiB = 0.0;
};

SimResult runHall(const std::vector<LowerRow>& lower, const SimConfig& cfg);

// ------------------------------------------------------------- 1-D shock
struct ShockLevel {
    int n = 0;
    double dx = 0.0;
    double err = 0.0;             // absolute front-position error
    double errFinestCells = 0.0;  // err / finest dx
    double rhoMin = 0.0, rhoMax = 0.0;
};
struct ShockReport {
    std::vector<ShockLevel> levels;
    double finestDx = 0.0;
    double worstFinestCells = 0.0;
    bool pass = false;  // <= 2 finest cells at every level
};
ShockReport runShock(const int* levels, int nlevels);

// ------------------------------------------------------------- evidence
struct SplitEvidence {
    std::string cohort;
    Interval share{0.0, 1.0};
    bool lowerOnly = false;
    std::string qualifier;
    double total = 0.0;
};

struct WindowSupport {
    std::string frame, cohort, configuration;
    double start = 0.0, end = 0.0;
    double area = 0.0;
    Interval density{0.0, 1.0};
    bool lowerBoundOnly = false;   // floor / saturated: lower bound retained
    bool unknown = false;          // missing block
    Interval supportedCount{0.0, 0.0};
    std::vector<std::string> notes;
};

struct EvidenceReport {
    std::vector<SplitEvidence> splits;
    std::vector<double> feasible;
    std::vector<double> rejected;
    std::vector<std::string> notes;
    std::vector<WindowSupport> windows;
    // per-candidate split of each cohort into upper/lower channels (rates)
    struct Channel {
        double candidate = 0.0;
        double firstUpper = 0, firstLower = 0, secondUpper = 0, secondLower = 0;
    };
    std::vector<Channel> channels;
    bool configurationMatched = true;
};

EvidenceReport evaluateEvidence(const Dataset& ds, double scenarioUpperShare);

// --------------------------------------------------------------- ledger
enum class Credential { MainHallPass, TransferComplete };

struct RightKey {
    std::string gate;         // "upper" | "lower"
    double windowStart = 0, windowEnd = 0;
    Credential kind = Credential::MainHallPass;
    bool operator<(const RightKey& o) const {
        if (gate != o.gate) return gate < o.gate;
        if (windowStart != o.windowStart) return windowStart < o.windowStart;
        if (windowEnd != o.windowEnd) return windowEnd < o.windowEnd;
        return static_cast<int>(kind) < static_cast<int>(o.kind);
    }
};

struct Right {
    std::string id, cohort;
    RightKey key;
    Credential kind = Credential::MainHallPass;
    double requested = 0.0;
    double confirmed = 0.0;    // proven common to every compatible split
    double used = 0.0;         // consumed
    double provisional = 0.0;  // granted from simulation before a late ticket
    bool lateTicket = false;
    bool denied = false;
    std::string reason;
};

struct LedgerEvent {
    double arrival = 0.0;
    std::string id, action, cohort, outcome, reason;
    double requested = 0.0, confirmed = 0.0;
    double remainingBefore = 0.0, remainingAfter = 0.0;
    double newQuota = 0.0;
};

struct LedgerReport {
    std::vector<LedgerEvent> events;
    std::vector<Right> rights;
    std::string extraPostOwner;  // "" | "B2" | "B3"
    std::string recommendation;
    std::vector<std::string> notes;
    struct Alternative {
        std::string choice;
        bool legal = false;
        double deliverable = 0.0;
        std::string consequence;
    };
    std::vector<Alternative> alternatives;
};

struct LedgerInputs {
    double firstProtected = 0.0027;   // first cohort upper pass, protected
    double firstWindowEnd = kFirstWindowEnd;
    double noonCompletes = 0.0;        // sim: qualified mass in zone after reopen
    double simLowerFirst = 0.0;        // sim: lower-gate passes in the first window
    std::vector<double> feasibleSplits;  // splits still compatible with the evidence
};

LedgerReport runLedger(const Dataset& ds, const LedgerInputs& in);

// ------------------------------------------------------------ utilities
std::string fmt(double v, int prec = 6);
double nowSeconds();
double peakRssMiB();

}  // namespace bench
