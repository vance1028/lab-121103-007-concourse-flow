// CSV fixture loading with the revision and configuration rules.
#include "Bench.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace bench {
namespace {

std::vector<std::string> split(const std::string& line) {
    std::vector<std::string> out;
    std::string cell;
    std::istringstream in(line);
    while (std::getline(in, cell, ',')) out.push_back(cell);
    if (!line.empty() && line.back() == ',') out.emplace_back();
    return out;
}

double number(const std::string& s, const char* what) {
    if (s.empty()) throw std::runtime_error(std::string("empty numeric field: ") + what);
    std::size_t used = 0;
    double v = 0.0;
    try {
        v = std::stod(s, &used);
    } catch (const std::exception&) {
        throw std::runtime_error(std::string("bad number in ") + what + ": " + s);
    }
    if (used != s.size() || !std::isfinite(v))
        throw std::runtime_error(std::string("bad number in ") + what + ": " + s);
    return v;
}

int integer(const std::string& s, const char* what) {
    const double v = number(s, what);
    const int i = static_cast<int>(v);
    if (static_cast<double>(i) != v)
        throw std::runtime_error(std::string("expected integer in ") + what + ": " + s);
    return i;
}

std::size_t column(const std::vector<std::string>& header, const std::string& name,
                   const std::string& file) {
    const auto it = std::find(header.begin(), header.end(), name);
    if (it == header.end()) throw std::runtime_error(file + ": missing column '" + name + "'");
    return static_cast<std::size_t>(it - header.begin());
}

std::vector<std::vector<std::string>> readCsv(const std::string& path,
                                              std::vector<std::string>* header) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path);
    std::string line;
    if (!std::getline(in, line)) throw std::runtime_error(path + ": empty file");
    if (!line.empty() && line.back() == '\r') line.pop_back();
    *header = split(line);
    std::vector<std::vector<std::string>> rows;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        auto row = split(line);
        if (row.size() != header->size())
            throw std::runtime_error(path + ": ragged row: " + line);
        rows.push_back(std::move(row));
    }
    return rows;
}

}  // namespace

Dataset loadDataset(const std::string& dir, const std::string& scenario, bool observations) {
    Dataset ds;
    ds.scenario = scenario;
    std::vector<std::string> h;

    // ---------------------------------------------------------- lower hall
    {
        auto rows = readCsv(dir + "/lower-hall.csv", &h);
        const std::size_t sc = column(h, "scenario", "lower-hall.csv");
        for (const auto& r : rows) {
            if (r[sc] != scenario) continue;
            LowerRow lr;
            lr.first = number(r[column(h, "first", "lower")], "first");
            lr.last = number(r[column(h, "last", "lower")], "last");
            lr.initial = number(r[column(h, "initial_B", "lower")], "initial_B");
            lr.capacity = number(r[column(h, "capacity", "lower")], "capacity");
            lr.clearance = number(r[column(h, "clearance", "lower")], "clearance");
            ds.lower.push_back(lr);
        }
        std::sort(ds.lower.begin(), ds.lower.end(),
                  [](const LowerRow& a, const LowerRow& b) { return a.first < b.first; });
        if (ds.lower.empty()) throw std::runtime_error("no lower-hall rows for " + scenario);
    }

    // ------------------------------------------------------ entrance/request
    {
        auto rows = readCsv(dir + "/inputs-" + scenario + ".csv", &h);
        for (const auto& r : rows) {
            const std::string kind = r[column(h, "kind", "inputs")];
            if (kind == "entry_upper_share") {
                EntryObs e;
                e.cohort = r[column(h, "cohort", "inputs")];
                e.time = number(r[column(h, "time", "inputs")], "time");
                e.lo = number(r[column(h, "lower", "inputs")], "lower");
                e.hi = number(r[column(h, "upper", "inputs")], "upper");
                e.qualifier = r[column(h, "qualifier", "inputs")];
                ds.entries.push_back(e);
            } else if (kind == "request") {
                RequestObs q;
                q.cohort = r[column(h, "cohort", "inputs")];
                q.time = number(r[column(h, "time", "inputs")], "time");
                q.count = number(r[column(h, "lower", "inputs")], "lower");
                q.qualifier = r[column(h, "qualifier", "inputs")];
                ds.requests.push_back(q);
            }
        }
    }

    if (!observations) return ds;

    // ------------------------------------------------------------- cameras
    {
        auto rows = readCsv(dir + "/cameras.csv", &h);
        struct Key {
            std::string frame, configuration;
            double start, end;
            bool operator<(const Key& o) const {
                if (frame != o.frame) return frame < o.frame;
                if (configuration != o.configuration) return configuration < o.configuration;
                if (start != o.start) return start < o.start;
                return end < o.end;
            }
        };
        std::map<Key, CameraObs> best;
        const std::size_t sc = column(h, "scenario", "cameras");
        for (const auto& r : rows) {
            if (r[sc] != scenario) continue;
            CameraObs c;
            c.scenario = scenario;
            c.frame = r[column(h, "frame", "cameras")];
            c.revision = integer(r[column(h, "revision", "cameras")], "revision");
            c.cohort = r[column(h, "cohort", "cameras")];
            c.x = number(r[column(h, "x", "cameras")], "x");
            c.y = number(r[column(h, "y", "cameras")], "y");
            c.start = number(r[column(h, "start", "cameras")], "start");
            c.end = number(r[column(h, "end", "cameras")], "end");
            c.lo = number(r[column(h, "lower", "cameras")], "lower");
            c.hi = number(r[column(h, "upper", "cameras")], "upper");
            c.flag = r[column(h, "flag", "cameras")];
            c.configuration = r[column(h, "configuration", "cameras")];
            Key key{c.frame, c.configuration, c.start, c.end};
            auto it = best.find(key);
            if (it == best.end() || c.revision > it->second.revision) best[key] = c;
        }
        for (const auto& kv : best) {
            if (kv.second.flag == "missing") continue;  // block unknown, contributes nothing
            ds.cameras.push_back(kv.second);
        }
    }

    // --------------------------------------------------------------- gates
    {
        auto rows = readCsv(dir + "/gate-counts.csv", &h);
        struct Key {
            std::string gate, cohort;
            double t0, t1;
            bool operator<(const Key& o) const {
                if (gate != o.gate) return gate < o.gate;
                if (cohort != o.cohort) return cohort < o.cohort;
                if (t0 != o.t0) return t0 < o.t0;
                return t1 < o.t1;
            }
        };
        std::map<Key, GateObs> best;
        const std::size_t sc = column(h, "scenario", "gates");
        for (const auto& r : rows) {
            if (r[sc] != scenario) continue;
            GateObs g;
            g.scenario = scenario;
            g.id = r[column(h, "id", "gates")];
            g.cohort = r[column(h, "cohort", "gates")];
            g.gate = r[column(h, "gate", "gates")];
            g.t0 = number(r[column(h, "t_start", "gates")], "t_start");
            g.t1 = number(r[column(h, "t_end", "gates")], "t_end");
            g.lo = number(r[column(h, "lower", "gates")], "lower");
            g.hi = number(r[column(h, "upper", "gates")], "upper");
            g.revision = integer(r[column(h, "revision", "gates")], "revision");
            g.arrival = number(r[column(h, "arrival", "gates")], "arrival");
            g.configuration = r[column(h, "configuration", "gates")];
            Key key{g.gate, g.cohort, g.t0, g.t1};
            auto it = best.find(key);
            if (it == best.end() || g.revision > it->second.revision) best[key] = g;
        }
        for (const auto& kv : best) ds.gates.push_back(kv.second);
        std::sort(ds.gates.begin(), ds.gates.end(), [](const GateObs& a, const GateObs& b) {
            if (a.t0 != b.t0) return a.t0 < b.t0;
            return a.id < b.id;
        });
    }

    // ------------------------------------------------------------ receipts
    {
        auto rows = readCsv(dir + "/receipt.csv", &h);
        std::map<std::pair<std::string, std::string>, ReceiptEvent> best;  // (id,action)
        const std::size_t sc = column(h, "scenario", "receipt");
        for (const auto& r : rows) {
            if (r[sc] != scenario) continue;
            ReceiptEvent e;
            e.arrival = number(r[column(h, "arrival", "receipt")], "arrival");
            e.action = r[column(h, "action", "receipt")];
            e.id = r[column(h, "id", "receipt")];
            e.cohort = r[column(h, "cohort", "receipt")];
            e.count = number(r[column(h, "count", "receipt")], "count");
            e.physicalStart = number(r[column(h, "physical_start", "receipt")], "physical_start");
            e.physicalEnd = number(r[column(h, "physical_end", "receipt")], "physical_end");
            e.revision = integer(r[column(h, "revision", "receipt")], "revision");
            auto key = std::make_pair(e.id, e.action);
            auto it = best.find(key);
            if (it == best.end() || e.revision > it->second.revision) best[key] = e;
        }
        for (const auto& kv : best) ds.receipts.push_back(kv.second);
        std::sort(ds.receipts.begin(), ds.receipts.end(),
                  [](const ReceiptEvent& a, const ReceiptEvent& b) {
                      if (a.arrival != b.arrival) return a.arrival < b.arrival;
                      return a.id < b.id;
                  });
    }

    return ds;
}

}  // namespace bench
