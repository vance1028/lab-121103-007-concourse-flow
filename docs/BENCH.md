# The synthetic concourse drill bench

This directory holds the numerical tool the tabletop exercise uses to compare
guidance plans for two synthetic passenger batches. It is **training-room
material only**.

> **Do not use this tool to control a real concourse.** It runs on a fictional
> [0,1]² hall with invented arrival rates, invented door caps and an invented
> waiting-zone schedule. Nothing here is calibrated to a real station, and the
> numbers it prints must never size barriers, open or close doors, or direct
> people. Real crowd management needs validated models, live measurement and
> competent staff on the floor; this program has none of those.

## What it models

Two passenger batches share one synthetic hall:

* The **first batch** (0.09 bench units) arrives over `t ∈ [0, 0.35]` and is
  always guided to the **upper** exit.
* The **second batch** (0.12 units) arrives over `t ∈ [0.45, 0.85]`. It is
  guided to the upper exit until the plan says otherwise, then to the lower
  exit.
* Each batch splits between the two halves of the entrance. The **split**
  (0.35 / 0.50 / 0.65, as the upper-half fraction) is what the observed data
  is used to narrow. The split sets **entrance channels only**; it never picks
  an exit.

The hall has a service obstruction with no flux through it, a shared exit
vestibule, and two exits with throughput caps. The upper exit is temporarily
restricted while the door gear is changed. When both batches want the shared
upper exit, the first batch is served first.

Below the lower exit is a **waiting zone**. People only count as having
completed their transfer once they have spent a dwell time inside it *and* the
zone has reopened; a gate ticket only proves someone left the main hall. If the
zone is closed or full, the lower gate refuses the excess and that mass stays in
the main hall (backpressure). People already inside and people refused at the
gate are treated differently on the next reopen.

## Three guidance plans

* `old-upper` — the second batch stays on the upper exit.
* `switch` — the second batch turns for the lower exit at `t = 0.62`.
* `deferred` — the second batch turns at `t = 0.98`, after the shared exit has
  begun to recover.

Each is run in two configurations:

* `normal` — the waiting zone stays open.
* `boundary` — the waiting zone is closed over `[1.4, 2.35]`, then reopens.

## How the numbers are produced

Transport is carried by a **corridor**: a one-dimensional tube as wide as the
target exit, with an exact path length. Inside it the batch densities follow a
conservative supply/demand (GFT) update, which is monotone, so:

* mass is conserved to round-off (the check is against inflow, and the residual
  is about `1e-14`, far inside the 0.3 % gate);
* density stays in `[0, 1]` and is never negative.

The 2-D picture is a **projection**: at each of the 300 observation times the
corridors are deposited onto a 256×192 lattice along their paths. Two corridors
can overlap where their paths cross; a cell pushed above 1 is reported as
**saturated** and held at 1, so the map is a *lower bound* there while the
corridor ledger keeps the exact mass. A saturated box is never inverted into a
headcount or a route share.

## What the evidence does and does not prove

`inputs-*.csv` and `cameras.csv` carry observations of the entrance split.
The tool applies these rules literally:

* a two-sided `interval` constrains both directions;
* a `clipped` reading is a **lower bound only** — its upper end is the
  instrument's nominal range, so it can never exclude a candidate from above;
* an `uncalibrated` reading is ignored;
* a `floor` or `missing` camera block keeps a lower bound only, or contributes
  nothing;
* readings from a different door-opening phase (`configuration`) are a
  different experiment and are never combined to validate one candidate.

With the shipped samples these rules narrow the feasible split to exactly
`0.50` in both scenarios.

## The commitment ledger

`receipt.csv` is replayed on the drill host's clock. The ledger distinguishes a
**main-hall pass** (a counting-gate ticket) from a **transfer-complete credit**
(proof that someone cleared the waiting zone). It protects the first batch's
registered volume at the shared exit, and it honours the rule that the one
extra post can be spent on **either** B2 **or** B3, never both. When a ticket's
interval cannot prove a throughput, only the quota **common to every still
compatible split** is registered; the rest is marked provisional.

## Building and running

Requires Clang C++17 (tested with Clang 14.0.6) and the address-sanitizer
runtime.

```
sh run.sh reference normal     # 201-point analytic reference (original fixture)
sh run.sh inputs boundary      # input-interval check (original fixture)
sh run.sh shock                # 1-D wave-front error at three resolutions
sh run.sh evidence boundary    # feasible entrance splits
sh run.sh simulate normal      # per-plan ledger and end-of-run census
sh run.sh ledger boundary      # commitment ledger replay
sh run.sh compare              # two-batch split comparison, both scenarios
sh run.sh test                 # unit-style rule checks
sh run.sh selfcheck            # hard acceptance gates (exit non-zero on failure)
sh run.sh asan                 # the whole bench plus both fixtures under ASan
```

`selfcheck` enforces: conservation residual within 0.3 % of inflow for each of
the three balances (main hall, waiting zone, and combined); non-negative
density with no booked correction; the 1-D front within two *finest* cells at
every level; 300 observation times; at most one branch owning the extra post;
and, for the normal build, peak RSS under 256 MiB and wall time under 50 s.

## Files

```
src/Bench.hpp      shared types and constants
src/Hall.cpp       corridor transport, exit caps, waiting-zone rules, 2-D map
src/Shock.cpp      1-D Godunov reference and front-position error
src/Evidence.cpp   entrance-split narrowing and camera-window rules
src/Ledger.cpp     commitment ledger (credentials, quotas, extra post)
src/Dataset.cpp    CSV loading with revision and configuration rules
src/main.cpp       command-line driver
tests/test_bench.cpp  rule checks
```
