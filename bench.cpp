// Throughput and per-operation latency of both books on an identical pre-generated random order flow.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>
#include <vector>
#include "flat_order_book.hpp"

using namespace lob;
using Clock = std::chrono::steady_clock;

struct Op { int kind; OrderId id; Side side; Price price; Qty qty; };   // kind: 0 limit, 1 market, 2 cancel, 3 replace

static std::vector<Op> make_ops(std::size_t n) {
    std::mt19937_64 rng(42);
    std::uniform_int_distribution<int> kind(0, 99), off(-5, 45), qty(1, 100);
    std::vector<OrderId> issued;
    std::vector<Op> ops;
    ops.reserve(n);
    OrderId next = 1;
    for (std::size_t i = 0; i < n; ++i) {
        int k = kind(rng);
        Side s = (rng() & 1) ? Side::Buy : Side::Sell;
        Price p = s == Side::Buy ? 10000 - off(rng) : 10000 + off(rng);
        if (k < 55 || issued.empty()) { ops.push_back({0, next, s, p, static_cast<Qty>(qty(rng))}); issued.push_back(next++); }
        else if (k < 70) ops.push_back({1, next++, s, 0, static_cast<Qty>(qty(rng))});
        else if (k < 90) ops.push_back({2, issued[rng() % issued.size()], s, 0, 0});
        else ops.push_back({3, issued[rng() % issued.size()], s, p, static_cast<Qty>(qty(rng))});
    }
    return ops;
}

template <class Book> std::size_t apply(Book& b, const Op& o) {
    switch (o.kind) {
        case 0: return b.add_limit(o.id, o.side, o.price, o.qty).size();
        case 1: return b.add_market(o.id, o.side, o.qty).size();
        case 2: b.cancel(o.id); return 0;
        default: { auto r = b.replace(o.id, o.price, o.qty); return r ? r->size() : 0; }
    }
}

struct Run { double mops; std::uint32_t p50, p99, p999; std::size_t trades; };

template <class Make> Run run_once(Make make, const std::vector<Op>& ops) {
    std::size_t trades = 0;
    double sec;
    {   auto b = make();                                    // pass 1: throughput, no per-op timers
        auto t0 = Clock::now();
        for (const Op& o : ops) trades += apply(b, o);
        sec = std::chrono::duration<double>(Clock::now() - t0).count();
    }
    std::vector<std::uint32_t> ns;                          // pass 2: per-operation latency
    ns.reserve(ops.size());
    {   auto b = make();
        for (const Op& o : ops) {
            auto t0 = Clock::now();
            apply(b, o);
            ns.push_back(static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count()));
        }
    }
    auto pct = [&](double p) { std::size_t i = static_cast<std::size_t>(p * static_cast<double>(ns.size() - 1)); std::nth_element(ns.begin(), ns.begin() + static_cast<std::ptrdiff_t>(i), ns.end()); return ns[i]; };
    return {static_cast<double>(ops.size()) / sec / 1e6, pct(0.5), pct(0.99), pct(0.999), trades};
}

template <class T> T median(std::vector<T> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; }

static void report(const char* name, const std::vector<Run>& runs, std::FILE* csv) {
    std::vector<double> m; std::vector<std::uint32_t> a, b, c;
    for (const Run& r : runs) { m.push_back(r.mops); a.push_back(r.p50); b.push_back(r.p99); c.push_back(r.p999); }
    double mid = median(m), lo = *std::min_element(m.begin(), m.end()), hi = *std::max_element(m.begin(), m.end());
    std::printf("%-10s %5.2f M ops/s (range %.2f-%.2f) | latency ns (median of runs): p50 %u, p99 %u, p99.9 %u | trades %zu\n",
                name, mid, lo, hi, median(a), median(b), median(c), runs[0].trades);
    std::fprintf(csv, "%s,%zu,%.3f,%.3f,%.3f,%u,%u,%u,%zu\n", name, runs.size(), mid, lo, hi, median(a), median(b), median(c), runs[0].trades);
}

int main() {
    const int reps = 5;
    auto ops = make_ops(1'000'000);
    std::FILE* csv = std::fopen("bench_results.csv", "w");
    if (!csv) { std::perror("bench_results.csv"); return 1; }
    std::fprintf(csv, "book,runs,mops_median,mops_min,mops_max,p50_ns,p99_ns,p999_ns,trades\n");
    std::printf("1,000,000 mixed operations (55%% limit, 15%% market, 20%% cancel, 10%% replace); median of %d runs after one warm-up\n", reps);
    auto make_map = [] { return OrderBook(); };
    auto make_flat = [] { return FlatOrderBook(9900, 10100); };
    std::vector<Run> rm, rf;
    for (int i = 0; i <= reps; ++i) {                       // the books alternate so drift in machine speed hits both equally
        Run a = run_once(make_map, ops), b = run_once(make_flat, ops);
        if (i > 0) { rm.push_back(a); rf.push_back(b); }    // the first pair is a warm-up
    }
    report("std::map", rm, csv);
    report("flat array", rf, csv);
    std::fclose(csv);
}
