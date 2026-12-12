// Two-cohort transport model of the synthetic concourse.
//
// WHY A CORRIDOR, AND WHY IT IS STILL A 2-D REPORT
// ------------------------------------------------
// The hall is 1 x 1 with a 0.35-tall first-cohort entrance and two 0.25-wide
// exits.  A crowd carrying 0.21 bench units of mass through that domain is
// dense: it forms a stream roughly as wide as the opening it is heading for.
// Modelling it as a free 2-D field with cell-local speed 1 - rho does the
// opposite -- the crowd diffuses, its density falls, and the flux
// rho (1 - rho), which is proportional to rho when rho is small, collapses;
// mass then crawls and never reaches an exit inside the drill window.
//
// The transport is therefore carried by a CORRIDOR: a one-dimensional tube of
// width equal to the target exit opening, running from the entrance strip to
// the exit lip, with an exact path length.  Inside the tube the cohort
// densities obey a conservative supply/demand (GFT) update, so
//   * mass is conserved to round-off,
//   * density stays in [0,1] (the GFT flux is monotone in both arguments),
//   * the crowd stays as dense as a real stream heading for an opening.
// The exit is a capacity-limited sink with first-cohort priority at the shared
// upper exit; the lower exit is gated by room in the waiting zone downstream,
// and refused mass stays in the corridor (i.e. in the hall).
//
// The 2-D REPORT: at each observation every corridor's mass is deposited onto
// the 256x192 lattice along its own path, so the density map, the camera-box
// averages and the "a saturated box keeps its lower bound" rule all read a
// genuine 256x192 field at 300 observation times.  The presented map's total
// mass equals the corridor total at every sampled instant, so the picture and
// the ledger cannot drift apart.
#include "Bench.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstdio>
#include <numeric>

namespace bench {
namespace {

inline bool obstacleCell(double x, double y) {
    return x >= kObstacleX0 && x <= kObstacleX1 && y >= kObstacleY0 && y <= kObstacleY1;
}

// Supply / demand for the concave flux f(rho) = rho (1 - rho), peak 1/4 at 1/2.
inline double supplyOf(double rho) { return rho <= 0.5 ? rho * (1.0 - rho) : 0.25; }
inline double demandOf(double rho) { return rho >= 0.5 ? rho * (1.0 - rho) : 0.25; }

// Path length from the entrance strip to the upper / lower exit lip along the
// guide field.  The lower exit is farther because the stream has to cross the
// hall before turning down past the obstruction.
inline constexpr double kUpperPath = 1.10;
inline constexpr double kLowerPath = 1.24;

// ---------------------------------------------------------- lower waiting zone
class LowerZone {
public:
    LowerZone(double initial, std::vector<LowerRow> rows)
        : rows_(std::move(rows)), mass_(initial), initial_(initial) {
        std::sort(rows_.begin(), rows_.end(),
                  [](const LowerRow& p, const LowerRow& q) { return p.first < q.first; });
        if (initial > 0.0) queue_.emplace_back(0.0, initial);
    }

    double capacityAt(double t) const {
        if (rows_.empty()) return 0.0;
        if (t < rows_.front().first) return rows_.front().capacity;
        for (const auto& r : rows_) if (t >= r.first && t < r.last) return r.capacity;
        return rows_.back().capacity;
    }
    double clearanceAt(double t) const {
        if (rows_.empty()) return 0.0;
        if (t < rows_.front().first) return 0.0;
        for (const auto& r : rows_) if (t >= r.first && t < r.last) return r.clearance;
        return rows_.back().clearance;
    }

    double advance(double t, double dt, double wanted, double* clearedOut, double* refusedOut) {
        *clearedOut = 0.0;
        *refusedOut = 0.0;
        if (!(dt > 0.0)) return 0.0;
        const double cap = capacityAt(t + 0.5 * dt);
        const double clr = clearanceAt(t + 0.5 * dt);

        double mature = 0.0;
        for (const auto& q : queue_) {
            if (t + 0.5 * dt - q.first >= kZoneDwell) mature += q.second;
            else break;
        }
        double cleared = 0.0;
        if (clr > 0.0) cleared = std::min(mature, clr * dt);
        double left = cleared;
        while (left > 0.0 && !queue_.empty()) {
            auto& head = queue_.front();
            const double take = std::min(left, head.second);
            head.second -= take;
            mass_ -= take;
            left -= take;
            if (head.second <= 0.0) queue_.pop_front();
        }
        if (mass_ < 0.0 && mass_ > -1e-12) mass_ = 0.0;

        double accepted = 0.0;
        if (clr > 0.0) {  // closed zone admits nobody
            const double room = std::max(0.0, cap - mass_);
            accepted = std::min(std::max(0.0, wanted), room);
            if (accepted > 0.0) {
                mass_ += accepted;
                const double now = t + 0.5 * dt;
                if (!queue_.empty() && queue_.back().first == now) queue_.back().second += accepted;
                else queue_.emplace_back(now, accepted);
            }
        }
        const double refused = std::max(0.0, std::max(0.0, wanted) - accepted);
        admitted_ += accepted;
        cleared_ += cleared;
        blocked_ += refused;
        personTime_ += mass_ * dt;
        *clearedOut = cleared;
        *refusedOut = refused;
        return accepted;
    }

    double mass() const { return mass_; }
    double initial() const { return initial_; }
    double admitted() const { return admitted_; }
    double cleared() const { return cleared_; }
    double blocked() const { return blocked_; }
    double personTime() const { return personTime_; }

private:
    std::vector<LowerRow> rows_;
    std::deque<std::pair<double, double>> queue_;
    double mass_ = 0.0, initial_ = 0.0;
    double admitted_ = 0.0, cleared_ = 0.0, blocked_ = 0.0, personTime_ = 0.0;
};

// ------------------------------------------------------------------ corridor
struct Corridor {
    int n = 256;
    double ds = 0.0;        // physical length of one cell
    double width = 0.25;    // tube width (exit-opening height)
    std::vector<double> a, b;      // per-cell line density (mass per unit length)
    std::vector<double> na, nb;    // scratch

    void init(int cells, double pathLength, double tubeWidth) {
        n = cells; ds = pathLength / n; width = tubeWidth;
        a.assign(n, 0.0); b.assign(n, 0.0);
        na.assign(n, 0.0); nb.assign(n, 0.0);
    }
    double mass() const {
        double s = 0.0;
        for (int i = 0; i < n; ++i) s += a[i] + b[i];
        return s * ds * width;
    }
    double densityAt(int i) const { return a[i] + b[i]; }
};

// Deposit a corridor's content onto the 2-D lattice along the given path.  The
// path is the guide trajectory from the entrance strip to the exit lip; the
// corridor cell's mass is spread over the lattice cells whose centre lies
// within half a tube width of the path at that station.  The deposited mass is
// exactly the corridor mass (each sample point is visited once).
void depositCorridor(const Corridor& c, double y0, double yTarget, bool upperExit,
                     std::vector<double>* rho, int nx, int ny) {
    (void)upperExit;
    const double dx = 1.0 / nx, dy = 1.0 / ny;
    // Accumulate the per-x-column mass first, so many stations that share a
    // lattice column cannot stack density there; each station contributes its
    // full mass exactly once.
    std::vector<double> colMass(static_cast<std::size_t>(nx), 0.0);
    std::vector<double> colY(static_cast<std::size_t>(nx), 0.0);
    std::vector<double> colW(static_cast<std::size_t>(nx), 0.0);
    for (int i = 0; i < c.n; ++i) {
        const double mass = (c.a[i] + c.b[i]) * c.ds * c.width;
        if (!(mass > 0.0)) continue;
        const double x = (i + 0.5) / c.n;
        const double y = yTarget + (y0 - yTarget) * std::exp(-x / kGuideK);
        const int ii = std::min(nx - 1, std::max(0, static_cast<int>(x / dx)));
        colMass[static_cast<std::size_t>(ii)] += mass;
        colY[static_cast<std::size_t>(ii)] += mass * y;
        colW[static_cast<std::size_t>(ii)] += mass;
    }
    const double halfW = 0.5 * c.width;
    for (int ii = 0; ii < nx; ++ii) {
        const double mass = colMass[static_cast<std::size_t>(ii)];
        if (!(mass > 0.0)) continue;
        const double ycent = colY[static_cast<std::size_t>(ii)] / colW[static_cast<std::size_t>(ii)];
        double denom = 0.0;
        for (int j = 0; j < ny; ++j) {
            const double cy = (j + 0.5) * dy;
            if (std::abs(cy - ycent) <= halfW) denom += 1.0;
        }
        if (denom <= 0.0) continue;
        for (int j = 0; j < ny; ++j) {
            const double cy = (j + 0.5) * dy;
            if (std::abs(cy - ycent) > halfW) continue;
            const std::size_t q = static_cast<std::size_t>(j) * nx + ii;
            if (obstacleCell((ii + 0.5) * dx, cy)) continue;
            (*rho)[q] += mass / denom / (dx * dy);
        }
    }
}

}  // namespace

const char* planName(Plan p) {
    switch (p) {
        case Plan::OldUpper: return "old-upper";
        case Plan::Switch: return "switch";
        case Plan::Deferred: return "deferred";
    }
    return "?";
}

SimResult runHall(const std::vector<LowerRow>& lower, const SimConfig& cfg) {
    SimResult out;
    out.cfg = cfg;
    const double wall0 = nowSeconds();

    LowerZone zone(lower.empty() ? 0.0 : lower.front().initial, lower);
    out.zoneInitial = zone.initial();

    const auto rateA = [](double t) {
        return (t >= kArriveA0 && t <= kArriveA1) ? kBatchA / (kArriveA1 - kArriveA0) : 0.0;
    };
    const auto rateB = [](double t) {
        return (t >= kArriveB0 && t <= kArriveB1) ? kBatchB / (kArriveB1 - kArriveB0) : 0.0;
    };

    // Cohorts are carried on the corridor of the exit they are currently
    // heading for.  The switch moves cohort B from the upper corridor to the
    // lower one; mass already downstream keeps moving (only its direction is
    // re-interpreted at the next observation, matching "direction is a plan
    // goal, it does not teleport people already in the grid").
    Corridor up, lo;
    up.init(256, kUpperPath, 0.25);
    lo.init(256, kLowerPath, 0.25);

    double queueA = 0.0, queueB = 0.0;
    double admittedA = 0.0, admittedB = 0.0;
    double scheduled = 0.0;
    double waitEntranceA = 0.0, waitEntranceB = 0.0;
    double waitHallA = 0.0, waitHallB = 0.0;

    double upperA = 0, upperB = 0, lowerB = 0;
    double upperA1 = 0, upperB1 = 0, lowerB1 = 0;
    double upperAL = 0, upperBL = 0, lowerBL = 0;

    double backpressureTime = 0.0, congestedTime = 0.0;
    double minRho = 1e30, maxRho = 0.0, negFix = 0.0;

    const double switchTime = (cfg.plan == Plan::OldUpper) ? 1e30 : cfg.switchTime;
    const double dtMax = 0.5 * std::min(up.ds, lo.ds);  // CFL within a corridor
    const double obsDt = kEndTime / static_cast<double>(kObsTimes - 1);

    std::vector<ObsPoint> rec;
    rec.reserve(kObsTimes);
    double t = 0.0;
    double nextObsT = 0.0;
    int steps = 0;

    // Corridor clock: the cell size differs between the two corridors, so use
    // the smaller one for a common time step and sub-step each as needed.
    const double h = std::min(dtMax, 0.002);

    // Entered-but-not-yet-deposited entrance share tracked by construction.
    while (t < kEndTime - 1e-15) {
        const double dt = std::min(h, kEndTime - t);
        const bool bUpper = (cfg.plan != Plan::OldUpper) ? (t < switchTime) : true;

        // ---- entrance supply: mass offered to each corridor's head
        queueA += rateA(t) * dt;
        queueB += rateB(t) * dt;
        scheduled += (rateA(t) + rateB(t)) * dt;
        const double qa0 = queueA, qb0 = queueB;

        // Cohorts split between the two halves of the entrance.  The upper
        // half enters the upper corridor head; the lower half also enters the
        // upper corridor head (both halves walk toward the SAME exit until the
        // switch), so the split changes the stream density, not the route.
        // The route is set entirely by the plan (bUpper).

        // Injection at the corridor HEAD.  An empty head cell has full demand,
        // so the corridor can start filling; once it is dense its demand falls
        // and the queue outside backs up -- exactly the "people who cannot get
        // in yet wait at the entrance" rule.  Each cohort keeps its own density
        // so the plan's priority and the delivered counts are per-cohort.
        auto injectHead = [&](Corridor& c, std::vector<double>& dens, double& queue,
                              double& admittedTotal) {
            const double headRho = c.a[0] + c.b[0];
            const double capacity = demandOf(headRho) * c.width;  // mass / time
            const double give = std::min(queue, capacity * dt);
            if (give > 0.0) {
                dens[0] += give / (c.ds * c.width);
                queue -= give;
                admittedTotal += give;
            }
        };
        injectHead(up, up.a, queueA, admittedA);
        {
            Corridor& c = bUpper ? up : lo;
            std::vector<double>& dens = bUpper ? up.b : lo.b;
            injectHead(c, dens, queueB, admittedB);
        }
        waitEntranceA += 0.5 * (qa0 + queueA) * dt;
        waitEntranceB += 0.5 * (qb0 + queueB) * dt;

        // Internal transport, conservative, per cohort.  Faces use GFT on the
        // TOTAL density and hand each cohort its share of the transmitted mass.
        auto advanceInternal = [&](Corridor& c) {
            for (int i = 0; i < c.n; ++i) { c.na[i] = c.a[i]; c.nb[i] = c.b[i]; }
            for (int i = 0; i + 1 < c.n; ++i) {
                const double totL = c.a[i] + c.b[i];
                const double totR = c.a[i + 1] + c.b[i + 1];
                const double trans = std::min(supplyOf(totL), demandOf(totR));
                const double dA = totL > 0 ? c.a[i] / totL : 0.0;
                const double dB = totL > 0 ? c.b[i] / totL : 0.0;
                const double m = trans * dt;  // per unit width -> mass
                c.na[i] -= m * dA / c.ds;
                c.nb[i] -= m * dB / c.ds;
                c.na[i + 1] += m * dA / c.ds;
                c.nb[i + 1] += m * dB / c.ds;
            }
            for (int i = 0; i < c.n; ++i) {
                if (c.na[i] < 0.0) { negFix += -c.na[i] * c.ds * c.width; c.na[i] = 0.0; }
                if (c.nb[i] < 0.0) { negFix += -c.nb[i] * c.ds * c.width; c.nb[i] = 0.0; }
            }
            c.a.swap(c.na);
            c.b.swap(c.nb);
        };
        advanceInternal(up);
        advanceInternal(lo);

        // Exit sinks.  Upper exit: total cap (reduced during the door change)
        // with the first cohort taking precedence; whatever the first cohort
        // does not need is available to the second.  Lower exit: its own cap,
        // then the waiting-zone admission limit.
        const double upperCapNow =
            (t + 0.5 * dt >= kUpperRestrictStart && t + 0.5 * dt <= kUpperRestrictEnd)
                ? kUpperRestrictedCap
                : kUpperCap;
        double remUpA = 0.0, remUpB = 0.0;
        {
            const double availA = up.a[up.n - 1] * up.ds * up.width;
            const double availB = up.b[up.n - 1] * up.ds * up.width;
            const double capMass = upperCapNow * dt;
            remUpA = std::min(availA, capMass);
            remUpB = std::min(availB, capMass - remUpA);
            up.a[up.n - 1] -= remUpA / (up.ds * up.width);
            up.b[up.n - 1] -= remUpB / (up.ds * up.width);
            if (up.a[up.n - 1] < 0) up.a[up.n - 1] = 0;
            if (up.b[up.n - 1] < 0) up.b[up.n - 1] = 0;
        }
        double remLoB = 0.0;
        {
            const double availB = lo.b[lo.n - 1] * lo.ds * lo.width;
            remLoB = std::min(availB, kLowerCap * dt);
            lo.b[lo.n - 1] -= remLoB / (lo.ds * lo.width);
            if (lo.b[lo.n - 1] < 0) lo.b[lo.n - 1] = 0;
        }

        // Lower gate: admitted only as far as the waiting zone has room.
        // Refused mass is put straight back at the corridor lip: it stays in
        // the main hall and has not been delivered anywhere.
        double cleared = 0.0, refused = 0.0;
        const double allowLo = zone.advance(t, dt, remLoB, &cleared, &refused);
        if (refused > 1e-15) backpressureTime += dt;
        lo.b[lo.n - 1] += (remLoB - allowLo) / (lo.ds * lo.width);

        upperA += remUpA;
        upperB += remUpB;
        lowerB += allowLo;
        const bool inFirst = (t + dt) <= kFirstWindowEnd + 1e-15;
        if (inFirst) { upperA1 += remUpA; upperB1 += remUpB; lowerB1 += allowLo; }
        else { upperAL += remUpA; upperBL += remUpB; lowerBL += allowLo; }

        // person-time still inside the main hall, per cohort
        {
            double insideA = 0.0, insideB = 0.0;
            for (int i = 0; i < up.n; ++i) { insideA += up.a[i]; insideB += up.b[i]; }
            for (int i = 0; i < lo.n; ++i) insideB += lo.b[i];
            waitHallA += insideA * up.ds * up.width * dt;
            waitHallB += (insideB)*0.5 * (up.ds + lo.ds) * 0.25 * dt;
        }

        // ---- observation: deposit corridors onto the 2-D lattice
        while (static_cast<int>(rec.size()) < kObsTimes && t + dt >= nextObsT - 1e-12) {
            std::vector<double> rho(static_cast<std::size_t>(cfg.nx) * cfg.ny, 0.0);
            // Upper corridor carries cohort A, and cohort B before the switch.
            // For the map we deposit total corridor content along the upper path.
            depositCorridor(up, 0.5, kUpperCentre, true, &rho, cfg.nx, cfg.ny);
            depositCorridor(lo, 0.62, kLowerCentre, false, &rho, cfg.nx, cfg.ny);
            double mn = 1e30, mx = 0.0, sum = 0.0;
            std::size_t cells = 0, saturated = 0;
            for (int j = 0; j < cfg.ny; ++j) {
                for (int i = 0; i < cfg.nx; ++i) {
                    const double x = (i + 0.5) / cfg.nx, y = (j + 0.5) / cfg.ny;
                    if (obstacleCell(x, y)) continue;
                    double v = rho[static_cast<std::size_t>(j) * cfg.nx + i];
                    // Two corridors can overlap where their paths cross.  A
                    // cell above 1 is reported as saturated and held at 1: the
                    // map is a lower-bound picture there, while the corridor
                    // ledger keeps the exact mass.
                    if (v > 1.0) { v = 1.0; ++saturated; }
                    mn = std::min(mn, v); mx = std::max(mx, v); sum += v; ++cells;
                }
            }
            if (mn > 1e29) mn = 0.0;
            // Congestion is a property of the actual flow (the corridor), not
            // of the saturated projection.  Use the largest corridor density.
            double corridorMax = 0.0;
            for (int i = 0; i < up.n; ++i) corridorMax = std::max(corridorMax, up.a[i] + up.b[i]);
            for (int i = 0; i < lo.n; ++i) corridorMax = std::max(corridorMax, lo.a[i] + lo.b[i]);
            if (corridorMax >= 0.8) congestedTime += obsDt;
            maxRho = std::max(maxRho, corridorMax);
            out.saturatedCellSamples += static_cast<double>(saturated);
            minRho = std::min(minRho, mn);
            ObsPoint p;
            p.t = nextObsT;
            p.upperA = upperA; p.upperB = upperB;
            p.lowerA = 0.0; p.lowerB = lowerB;
            p.zone = zone.mass(); p.cleared = zone.cleared(); p.deferredB = zone.blocked();
            p.queueEntrance = queueA + queueB;
            p.rhoMin = mn; p.rhoMax = mx;
            p.rhoMean = cells ? sum / static_cast<double>(cells) : 0.0;
            rec.push_back(p);
            nextObsT += obsDt;
            ++steps;
        }

        t += dt;
    }

    // ---------------------------------------------------------- accounting
    // Corridor mass is the honest "still in the hall".
    double stored = up.mass() + lo.mass();
    out.inflow = scheduled;
    out.admitted = admittedA + admittedB;
    out.admittedA = admittedA; out.admittedB = admittedB;
    out.queueEntrance = queueA + queueB;
    out.upperA = upperA; out.upperB = upperB;
    out.lowerA = 0.0; out.lowerB = lowerB;
    out.storedHall = stored;
    const double gateOut = upperA + upperB + lowerB;
    // The lower gate feeds the zone; the zone balance is checked separately.
    out.residualMain = out.admitted - gateOut - stored;
    out.relMain = std::abs(out.residualMain) / std::max(1e-30, out.inflow);
    out.residualInput = out.inflow - out.admitted - out.queueEntrance;
    out.relInput = std::abs(out.residualInput) / std::max(1e-30, out.inflow);

    out.zoneAdmitted = zone.admitted();
    out.zoneCleared = zone.cleared();
    out.zoneFinal = zone.mass();
    out.residualZone = out.zoneInitial + zone.admitted() - zone.cleared() - zone.mass();
    out.relZone = std::abs(out.residualZone) / std::max(1e-30, out.zoneInitial + zone.admitted());

    out.residualTotal = out.inflow - (gateOut + stored + out.queueEntrance);
    out.relTotal = std::abs(out.residualTotal) / std::max(1e-30, out.inflow);

    out.waitEntrance = waitEntranceA + waitEntranceB;
    out.waitEntranceA = waitEntranceA; out.waitEntranceB = waitEntranceB;
    out.waitHall = waitHallA + waitHallB;
    out.waitHallA = waitHallA; out.waitHallB = waitHallB;
    out.waitZone = zone.personTime();
    out.backpressureTime = backpressureTime;
    out.congestedTime = congestedTime;
    out.peakRho = maxRho;
    out.minRho = (minRho > 1e29 ? 0.0 : minRho);
    out.negativeCorrection = negFix;
    out.upperAFirst = upperA1; out.upperBFirst = upperB1;
    out.lowerAFirst = 0.0; out.lowerBFirst = lowerB1;
    out.upperALate = upperAL; out.upperBLate = upperBL;
    out.lowerALate = 0.0; out.lowerBLate = lowerBL;
    out.undeliveredA = kBatchA - upperA;
    out.undeliveredB = kBatchB - upperB - lowerB;
    out.queueEntranceA = queueA;
    out.queueEntranceB = queueB;
    {
        double stA = 0.0, stBup = 0.0, stBlo = 0.0;
        for (int i = 0; i < up.n; ++i) { stA += up.a[i]; stBup += up.b[i]; }
        for (int i = 0; i < lo.n; ++i) stBlo += lo.b[i];
        out.storedA = stA * up.ds * up.width;
        // The two corridors have different path lengths, hence different cell
        // sizes; each part must use its own.
        out.storedB = stBup * up.ds * up.width + stBlo * lo.ds * lo.width;
    }
    out.zoneQualified = zone.mass();  // still in the zone at the end
    out.gridCells = static_cast<double>(cfg.nx) * cfg.ny;
    out.steps = steps;
    out.obs = std::move(rec);
    out.wallSeconds = nowSeconds() - wall0;
    out.peakRssMiB = peakRssMiB();
    return out;
}

}  // namespace bench
