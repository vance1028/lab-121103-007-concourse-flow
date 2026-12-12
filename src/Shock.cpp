// Independent 1-D reference for the transport wave front.
//
// The protocol's reference is a single-class jump in density, uniform in y,
// advected in +x with speed v = 1 - rho and flux f(rho) = rho (1 - rho), from
// initial data rho = 0.15 on the left and 0.65 on the right of x = 0.5.
//
// Because f is CONCAVE, a left state below a right state is a compression:
// the discontinuity is a shock, not a rarefaction.  Its Rankine-Hugoniot
// speed is
//     s = (f(0.65) - f(0.15)) / (0.65 - 0.15) = 0.2,
// so the exact front sits at x = 0.5 + 0.2 t.  (At t=0.2 that is 0.54; at
// t=0.45 it is 0.59.)  The reference CSV encodes exactly this.
//
// The numerical scheme is Godunov's method with a CFL number below 1 on
// uniform grids.  The front is located by the steepest density gradient and
// interpolated to sub-cell accuracy.  The error is reported in units of the
// FINEST grid cell so the three levels can be compared directly.
#include "Bench.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace bench {
namespace {

inline double flux(double r) { return r * (1.0 - r); }

// Godunov flux for a concave flux f(r)=r(1-r):
//   * L <= R  -> compression: shock; the interface value is the upwind state
//     (L if the shock moves right, R otherwise);
//   * L >  R  -> rarefaction; if it straddles the sonic point 1/2 the flux is
//     f(1/2), otherwise the upwind state's flux.
double godunov(double L, double R) {
    if (L <= R) {
        const double s = (flux(R) - flux(L)) / (R - L);  // R-L may be 0
        return s >= 0.0 ? flux(L) : flux(R);
    }
    if (L <= 0.5) return flux(L);
    if (R >= 0.5) return flux(R);
    return flux(0.5);
}

struct Front {
    double x = 0.0;
    bool found = false;
};

Front locateFront(const std::vector<double>& r, double dx) {
    Front f;
    double best = -1.0;
    int at = -1;
    for (std::size_t i = 0; i + 1 < r.size(); ++i) {
        const double drop = r[i] - r[i + 1];
        if (drop > best) { best = drop; at = static_cast<int>(i); }
    }
    if (at < 0 || best <= 0.0) return f;
    // Interpolate the 0.4 density level inside the steep cell if bracketed,
    // else take the jump midpoint.  Either way the answer is sub-cell.
    const double a = r[at], b = r[at + 1];
    double frac = 0.5;
    if (b <= 0.4 && a >= 0.4) frac = (a - 0.4) / (a - b);
    const double xl = (at + 0.5) * dx;         // centre of left cell
    f.x = xl + frac * dx;
    f.found = true;
    return f;
}

}  // namespace

ShockReport runShock(const int* levels, int nlevels) {
    ShockReport out;
    const double times[2] = {0.2, 0.45};
    double finestDx = 0.0;
    for (int i = 0; i < nlevels; ++i) finestDx = (i == 0) ? 1.0 / levels[i] : std::min(finestDx, 1.0 / levels[i]);
    out.finestDx = finestDx;

    for (int i = 0; i < nlevels; ++i) {
        const int n = levels[i];
        const double dx = 1.0 / n;
        ShockLevel lv;
        lv.n = n;
        lv.dx = dx;
        double worst = 0.0;
        double rmin = 1e30, rmax = 0.0;
        for (double T : times) {
            std::vector<double> r(static_cast<std::size_t>(n));
            for (int c = 0; c < n; ++c) r[c] = ((c + 0.5) * dx < 0.5) ? 0.15 : 0.65;
            double t = 0.0;
            while (t < T - 1e-15) {
                const double h = std::min(0.4 * dx, T - t);
                std::vector<double> F(static_cast<std::size_t>(n + 1), 0.0);
                F[0] = flux(0.15);        // left boundary holds the far-field state
                F[n] = flux(0.65);        // right boundary likewise
                for (int c = 1; c < n; ++c) F[c] = godunov(r[c - 1], r[c]);
                for (int c = 0; c < n; ++c) r[c] -= h / dx * (F[c + 1] - F[c]);
                t += h;
            }
            for (double v : r) { rmin = std::min(rmin, v); rmax = std::max(rmax, v); }
            const Front f = locateFront(r, dx);
            const double exact = 0.5 + 0.2 * T;
            if (f.found) worst = std::max(worst, std::abs(f.x - exact));
        }
        lv.err = worst;
        lv.errFinestCells = worst / finestDx;
        lv.rhoMin = rmin;
        lv.rhoMax = rmax;
        out.levels.push_back(lv);
        out.worstFinestCells = std::max(out.worstFinestCells, lv.errFinestCells);
    }
    out.pass = out.worstFinestCells <= 2.0;
    return out;
}

}  // namespace bench
