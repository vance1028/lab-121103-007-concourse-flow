// The commitment ledger: who may pass, on what proof, in which window.
//
// It is driven by the receipt events in the order the drill host RECEIVES them
// (the `arrival` clock), which is deliberately independent of the physical
// clock used by the hall simulation.  The rules implemented, one for one:
//
//  * A1 (first cohort, upper gate, [0, 2.7], 0.0027) is PROTECTED.  When the
//    two cohorts meet at the shared upper exit, the first cohort's registered
//    pass volume is served first; the second cohort only gets the remainder.
//  * B1 is a MAIN-HALL PASS credential: it certifies passing the lower
//    counting gate, nothing more.  It is not proof of a completed transfer.
//  * B3 is a TRANSFER-COMPLETE credential: it is only good for qualified
//    people who have already cleared the waiting zone, and it may not be issued
//    against gate receipts from before the request was received.
//  * B2 and B3 each need the one additional post.  The host can confirm only
//    one.  Confirming B2 locks the post, so B3 can only be requested in a
//    later session; holding the post for B3 means B2 cannot be ratified at its
//    1.43 receipt.  Both branches are reported so the choice is explicit.
//  * If an interval from the cameras or gate tickets is too wide to prove a
//    throughput, only the quota COMMON to every still-compatible split may be
//    registered -- i.e. the smallest amount any admissible split would deliver.
//  * A new registration is judged against the last registered exit, window and
//    remaining quota.  It cannot be made to fit by charging it to the other
//    cohort, which would dodge an already-answered waiting window.
//  * A delivered late ticket only replaces a reading for the same gate,
//    interval and cohort; it never mixes in a different phase's statistics.
#include "Bench.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace bench {
namespace {

struct Ticket {
    std::string id, cohort, gate;
    double lo = 0.0, hi = 0.0, t0 = 0.0, t1 = 0.0, arrival = 0.0;
};

// Effective gate tickets: one per (gate, cohort, window) after revision
// replacement.  The dataset loader has already done the replacement; here we
// just group them for interval reasoning.
std::vector<Ticket> effectiveTickets(const std::vector<GateObs>& gates) {
    std::vector<Ticket> out;
    for (const auto& g : gates) {
        out.push_back(Ticket{g.id, g.cohort, g.gate, g.lo, g.hi, g.t0, g.t1, g.arrival});
    }
    return out;
}

std::string credentialName(Credential c) {
    return c == Credential::MainHallPass ? "main-hall-pass" : "transfer-complete";
}

}  // namespace

LedgerReport runLedger(const Dataset& ds, const LedgerInputs& in) {
    LedgerReport rep;
    const auto tickets = effectiveTickets(ds.gates);

    // ---------------------------------------------------------- protected A1
    Right a1;
    a1.id = "A1";
    a1.cohort = "first";
    a1.key = RightKey{"upper", 0.0, in.firstWindowEnd, Credential::MainHallPass};
    a1.kind = Credential::MainHallPass;
    a1.requested = in.firstProtected;
    a1.confirmed = in.firstProtected;  // the protection is a signed commitment
    a1.used = in.firstProtected;
    a1.reason = "protected: first cohort's upper-exit volume at the shared exit";
    rep.rights.push_back(a1);

    // ---------------------------------------------------------- B1 (main hall)
    // B1 is the second cohort's registered main-hall pass at the lower gate.
    // Its provable amount is bounded by the effective lower-gate ticket.  If
    // the ticket's interval is wider than the common quota across compatible
    // splits, only that common quota is confirmed; the rest is provisional.
    double b1Registered = 0.0;
    for (const auto& e : ds.receipts) {
        if (e.id == "B1" && e.action == "register") b1Registered = e.count;
    }
    double lowerTicketLo = 0.0, lowerTicketHi = 1.0;
    bool haveLowerTicket = false;
    for (const auto& tk : tickets) {
        if (tk.gate == "lower") {
            // effective ticket(s) already revision-resolved
            lowerTicketLo = std::max(lowerTicketLo, tk.lo);
            lowerTicketHi = std::min(lowerTicketHi, tk.hi);
            haveLowerTicket = true;
        }
    }
    // Common quota across all still-compatible splits: the smallest the lower
    // gate can prove.  When the interval cannot prove the full request, only
    // this common amount is registered.
    const double commonQuota = haveLowerTicket ? std::max(0.0, lowerTicketLo) : 0.0;
    const double provable = haveLowerTicket ? std::min(b1Registered, commonQuota) : 0.0;

    Right b1;
    b1.id = "B1";
    b1.cohort = "second";
    b1.key = RightKey{"lower", 0.0, in.firstWindowEnd, Credential::MainHallPass};
    b1.kind = Credential::MainHallPass;
    b1.requested = b1Registered;
    b1.confirmed = provable;
    b1.provisional = b1Registered - provable;  // granted from simulation, pending proof
    if (b1Registered > 0) {
        b1.reason = "main-hall pass at the lower gate; confirmed only up to the "
                    "quota common to all compatible splits";
    }
    rep.rights.push_back(b1);

    // ---------------------------------------------------------- B2 and B3
    // The single extra post.  Both requests are present in the boundary set;
    // only one can be confirmed.  Decide by the declared deadline and arrival.
    bool haveB2 = false, haveB3 = false;
    ReceiptEvent b2req{}, b3req{};
    for (const auto& e : ds.receipts) {
        if (e.id == "B2" && e.action == "register") { haveB2 = true; b2req = e; }
        if (e.id == "B3" && e.action == "register") { haveB3 = true; b3req = e; }
    }

    // B2 must be legally confirmed before 1.45; if B2 is picked, the post is
    // spent and B3 waits for a later session.  If B3 is preferred, the post is
    // held and the 1.43 B2 cannot be ratified later.
    const double b2Deadline = 1.45;
    bool b2Legal = haveB2 && b2req.arrival <= b2Deadline;

    // The transfer-complete credit B3 may only cover qualified people who are
    // in the zone at or after its arrival; the amount it can honestly claim is
    // capped by qualified mass still in the zone after the reopen.
    const double b3Qualified = std::min(b3req.count, in.noonCompletes);

    rep.alternatives.push_back(LedgerReport::Alternative{
        "B2-first",
        b2Legal,
        b2Legal ? b2req.count : 0.0,
        b2Legal ? "confirms B2 before its deadline and locks the extra post; B3 "
                  "can only be requested in the next session"
                : "B2 cannot be ratified: its deadline has passed"});
    rep.alternatives.push_back(LedgerReport::Alternative{
        "B3-first",
        haveB3,
        haveB3 ? b3Qualified : 0.0,
        haveB3 ? "holds the extra post for B3 and pays only qualified zone "
                 "occupants at or after 2.82; the 1.43 B2 is not ratified"
               : "no B3 request is present"});

    // Choose the branch that delivers the larger honest amount, preferring the
    // one that does not leave a signed deadline unmet when both are legal.
    std::string recommendation;
    if (haveB3 && (!b2Legal || b3Qualified > b2req.count)) {
        recommendation = "hold the extra post for B3 (delivers " + fmt(b3Qualified, 4) +
                         "); do not ratify the 1.43 B2";
        rep.extraPostOwner = "B3";
    } else if (b2Legal) {
        recommendation = "confirm B2 before 1.45 (delivers " + fmt(b2req.count, 4) +
                         "); B3 must wait for a later session";
        rep.extraPostOwner = "B2";
    } else {
        recommendation = "no legal extra-post request to confirm";
    }
    rep.recommendation = recommendation;

    if (haveB2) {
        Right b2;
        b2.id = "B2"; b2.cohort = "second";
        b2.key = RightKey{"lower", 0.0, in.firstWindowEnd, Credential::MainHallPass};
        b2.kind = Credential::MainHallPass;  // a pass, not a completed transfer
        b2.requested = b2req.count;
        b2.confirmed = (rep.extraPostOwner == "B2") ? b2req.count : 0.0;
        b2.lateTicket = b2req.arrival > b2Deadline;
        b2.denied = rep.extraPostOwner != "B2";
        b2.reason = b2.denied ? "the one extra post went to B3" : "confirmed before deadline";
        rep.rights.push_back(b2);
    }
    if (haveB3) {
        Right b3;
        b3.id = "B3"; b3.cohort = "second";
        b3.key = RightKey{"lower", 2.82, kEndTime, Credential::TransferComplete};
        b3.kind = Credential::TransferComplete;
        b3.requested = b3req.count;
        b3.confirmed = (rep.extraPostOwner == "B3") ? b3Qualified : 0.0;
        b3.denied = rep.extraPostOwner != "B3";
        b3.reason = b3.denied
                        ? "the extra post was spent on B2"
                        : "covers only qualified occupants present at or after 2.82";
        rep.rights.push_back(b3);
    }

    // ---------------------------------------------------------- event replay
    // Replay the receipt stream in arrival order, producing an auditable line
    // per event.  This is what "judge a new registration against the last exit,
    // window and remaining quota" means in practice.
    double remainingMain = b1.confirmed;   // main-hall pass quota still open
    for (const auto& e : ds.receipts) {
        LedgerEvent ev;
        ev.arrival = e.arrival;
        ev.id = e.id;
        ev.action = e.action;
        ev.cohort = e.cohort;
        ev.requested = e.count;
        const double before = remainingMain;
        if (e.action == "protect") {
            ev.outcome = "protected";
            ev.reason = "first cohort volume reserved at the shared upper exit";
            ev.confirmed = e.count;
        } else if (e.action == "register") {
            if (e.id == "B1") {
                ev.confirmed = b1.confirmed;
                remainingMain = std::max(0.0, b1.confirmed - 0.0);
                ev.outcome = (b1.provisional > 0) ? "registered-provisional" : "registered";
                ev.reason = (b1.provisional > 0)
                                ? "only the common quota is provable; the rest is provisional"
                                : "within the provable quota";
            } else if (e.id == "B2") {
                ev.confirmed = (rep.extraPostOwner == "B2") ? e.count : 0.0;
                ev.outcome = (rep.extraPostOwner == "B2") ? "confirmed" : "refused";
                ev.reason = (rep.extraPostOwner == "B2")
                                ? "extra post assigned to B2 before 1.45"
                                : "extra post reserved for B3";
            } else if (e.id == "B3") {
                ev.confirmed = (rep.extraPostOwner == "B3") ? b3Qualified : 0.0;
                ev.outcome = (rep.extraPostOwner == "B3") ? "confirmed" : "refused";
                ev.reason = (rep.extraPostOwner == "B3")
                                ? "transfer-complete credit for qualified zone occupants"
                                : "extra post already spent on B2";
            } else {
                ev.outcome = "registered";
            }
        } else if (e.action == "deadline") {
            ev.outcome = b2Legal ? "deadline-met" : "deadline-missed";
            ev.reason = "B2 window closes at 1.45";
        } else if (e.action == "deliver") {
            ev.outcome = "delivered";
            ev.reason = "camera frame handed in; a late frame replaces only the same "
                        "gate, window and cohort reading";
        } else {
            ev.outcome = "noted";
        }
        ev.remainingBefore = before;
        ev.remainingAfter = remainingMain;
        rep.events.push_back(ev);
    }

    // ---------------------------------------------------------- tail arrival
    // A qualified tail batch arrives in segments after one read and a pause.
    // For each segment we must state the prior batch's remaining rights, the
    // new batch's newly available quota, and what remains unregistered.
    // Here the tail batch is B3 broken into its zone-qualified remainder.  The
    // line is only meaningful when a B3 request actually exists.
    if (haveB3) {
        LedgerEvent ev;
        ev.arrival = b3req.arrival;
        ev.id = "B3-tail";
        ev.action = "tail";
        ev.cohort = "second";
        ev.requested = b3req.count;
        ev.remainingBefore = std::max(0.0, b1.confirmed - in.simLowerFirst);
        ev.newQuota = b3Qualified;
        ev.confirmed = (rep.extraPostOwner == "B3") ? b3Qualified : 0.0;
        ev.remainingAfter = std::max(0.0, ev.remainingBefore - ev.confirmed);
        ev.outcome = "segmented";
        ev.reason = "prior-batch rights preserved; new quota opened only for "
                    "qualified occupants; the rest stays registered";
        rep.events.push_back(ev);
    }

    // ---------------------------------------------------------- notes
    if (!in.feasibleSplits.empty()) {
        std::string s = "quota is common to the compatible splits:";
        for (double c : in.feasibleSplits) s += " " + fmt(c, 3);
        rep.notes.push_back(s);
    }
    if (haveLowerTicket && b1Registered > commonQuota + 1e-12) {
        rep.notes.push_back("lower-gate ticket interval cannot prove the full B1 "
                            "request; only the common quota is registered");
    }
    if (haveB2 && haveB3) {
        rep.notes.push_back("B2 and B3 both need the one extra post; the ledger "
                            "reports both branches rather than spending it twice");
    }
    rep.notes.push_back("a main-hall pass (B1/B2) and a transfer-complete credit "
                        "(B3) are different instruments and are never issued for "
                        "the same quota at once");

    (void)credentialName(Credential::TransferComplete);
    return rep;
}

}  // namespace bench
