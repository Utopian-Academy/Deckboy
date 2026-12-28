// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/render_budget.hpp"
#include "engine/gpu_timing.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string_view>

using namespace deckboy::gpu::timing;
using namespace deckboy::budget;

namespace {
int fails = 0, checks = 0;
void check(bool ok, const char* name) {
  ++checks;
  std::printf("%s %s\n", ok ? "ok" : "FAIL", name);
  if (!ok) ++fails;
}
bool close(double a, double b) { return std::abs(a - b) < 1e-9; }

// The same generic ring used with the real D3D11 adapter. Backend records
// whether a pending or still-active query was ever overwritten.
struct Mock {
  struct Q { bool active = false, pending = false; QueryResult result; };
  std::array<Q, 2> q {};
  int begins = 0, ends = 0, polls = 0, overwrites = 0;
  bool failBegin = false;
  bool begin(std::size_t i) {
    if (q[i].active || q[i].pending) ++overwrites;
    if (failBegin) return false;
    ++begins;
    q[i] = {true, false, {}};
    return true;
  }
  void end(std::size_t i) {
    if (!q[i].active || q[i].pending) ++overwrites;
    ++ends;
    q[i].active = false;
    q[i].pending = true;
  }
  QueryResult poll(std::size_t i) {
    ++polls;
    if (!q[i].pending) ++overwrites;
    const auto r = q[i].result;
    if (r.state != QueryState::Pending) q[i].pending = false;
    return r;
  }
  void ready(std::size_t i, double ms) {
    q[i].result = {QueryState::Ready, 10000, 10000+static_cast<std::uint64_t>(ms*1000), 1000000, false};
  }
  void reset() { q = {}; }
};

void budgets() {
  Window<5> w;
  check(w.summarize().samples == 0, "empty history is unknown, no invented sample");
  for (double n : {1,2,3,4,100}) w.push(n);
  auto v = w.summarize();
  check(v.samples == 5 && v.p50Ms == 3 && v.p95Ms == 100 && v.p99Ms == 100 && v.maxMs == 100,
        "nearest-rank tails preserve rare over-budget frame");
  w.push(6);
  check(w.summarize().p50Ms == 4 && w.summarize().samples == 5, "history bounded with oldest eviction");
  check(!w.push(-1) && !w.push(std::numeric_limits<double>::quiet_NaN()) &&
        !w.push(std::numeric_limits<double>::infinity()) && w.summarize().samples == 5,
        "invalid timings rejected");
  w.clear();
  check(w.summarize().samples == 0, "reset removes old configuration");
  CapacityInput in;
  in.targetHz = 60;
  in.cpuCritical = {30, 2, 3, 4, 4};
  in.gpuCritical = {30, 4, 6, 8, 9};
  check(capacity(in).verdict == Verdict::Unknown && !capacity(in).headroom, "partial GPU coverage cannot become green headroom");
  in.wholeScenario = in.freshProfile = in.presentationMeasured = true;
  auto cap = capacity(in);
  check(cap.verdict == Verdict::Green && cap.headroom && close(*cap.headroom, 0.52),
        "overlapping CPU/GPU critical times use max, not sum");
  in.gpuCritical.p99Ms = 14;
  check(capacity(in).verdict == Verdict::Amber, "measured low margin amber");
  in.gpuCritical.p99Ms = 18;
  check(capacity(in).verdict == Verdict::Red, "measured overdue red");
  in.gpuCritical.p99Ms = 8;
  in.missed = 1;
  check(capacity(in).verdict == Verdict::Red, "actual missed frame is hard red regardless of apparent budget");
  in.missed = 0;
  in.freshProfile = false;
  check(capacity(in).verdict == Verdict::Unknown, "stale profile cannot be green");
  in.freshProfile = true;
  in.gpuCritical.samples = 29;
  check(capacity(in).verdict == Verdict::Unknown, "insufficient warm samples cannot be green");
  in.gpuCritical.samples = 30;
  in.targetHz = 59.94;
  check(capacity(in).headroom && close(*capacity(in).headroom, 1.0-8.0*59.94/1000.0),
        "fractional refresh budget uses actual period");
  in.targetHz = std::numeric_limits<double>::infinity();
  check(capacity(in).verdict == Verdict::Unknown, "invalid refresh unknown");
}

void ring() {
  Ring<Mock,2> r;
  auto& m = r.backend();
  using Scope = Ring<Mock,2>::Scope;
  const Tag effect {PassKind::Effects, 3, 1920, 1080};
  const Tag source {PassKind::Source, 7, 3840, 2160};
  { Scope s(r,effect); s.complete(); }
  check(m.begins == 0 && m.polls == 0, "disabled mode performs no queries");
  r.setEnabled(true);
  { Scope s(r,effect); s.complete(); }
  { Scope s(r,source); s.complete(); }
  { Scope s(r,effect); s.complete(); }
  check(m.begins == 2 && m.ends == 2 && r.snapshot().dropped == 1 && m.overwrites == 0,
        "all slots pending skips measurement without overwriting or waiting");
  m.ready(1, 7.5);
  auto a = r.snapshot();
  check(a.accepted == 1 && a.passes[1].ms.samples == 1 && close(a.passes[1].ms.p99Ms,7.5) &&
        a.passes[1].latest.slot == 7 && a.passes[1].latest.width == 3840,
        "late results keep original pass tag, real tick conversion");
  m.ready(0,2.25);
  a = r.snapshot();
  check(a.accepted == 2 && close(a.passes[0].ms.maxMs,2.25), "independent late results attributed correctly");
  { Scope s(r,effect); { Scope nested(r,source); nested.complete(); } s.complete(); }
  check(r.snapshot().dropped == 2 && m.overwrites == 0, "nested disjoint query is never opened");
  m.q[0].result = {QueryState::Ready,1,20,1000,true};
  a = r.snapshot();
  check(a.invalid == 1 && a.accepted == 2, "disjoint GPU clock rejected");
  { Scope s(r,source); }   // early return / CPU fallback
  m.ready(1,3.0);
  a = r.snapshot();
  check(a.invalid == 2 && a.accepted == 2, "scope always closes, failed draw isn't a valid measurement");
  { Scope s(r,source,false); s.complete(); }
  check(m.begins == 4, "caller can exclude nested upscale path");
  m.failBegin = true;
  { Scope s(r,effect); s.complete(); }
  check(r.snapshot().invalid == 3, "query allocation failure does not stop draw");
  m.failBegin = false;
  { Scope s(r,source); s.complete(); }
  m.q[0].result = {QueryState::Ready,20,19,1000,false};
  check(r.snapshot().invalid == 4, "reversed GPU timestamps rejected");
  { Scope s(r,source); s.complete(); }
  m.q[1].result = {QueryState::Ready,20,40,0,false};
  check(r.snapshot().invalid == 5, "zero timestamp frequency rejected");
  { Scope s(r,source); s.complete(); }
  m.q[0].result = {QueryState::Invalid};
  check(r.snapshot().invalid == 6 && m.overwrites == 0, "backend invalid result is retired without reuse while pending");
  r.reset();
  check(r.snapshot().accepted == 0 && r.snapshot().invalid == 0 && r.snapshot().passes[0].ms.samples == 0,
        "context teardown clears all old measurements");
  check(!r.snapshot(false).supported, "unsupported backend explicitly reported");
}
}  // namespace

int main(int argc, char** argv) {
  if (argc == 2) {
    const std::string_view flag(argv[1]);
    if (flag == "--telemetry-enabled" || flag == "--telemetry-disabled") {
      check(telemetryEnabled() == (flag == "--telemetry-enabled"), "startup diagnostic environment value");
      return fails ? 1 : 0;
    }
    return 2;
  }
  if (argc != 1) return 2;
  budgets();
  ring();
  std::printf("render-budget: %d/%d passed\n", checks-fails, checks);
  return fails ? 1 : 0;
}
