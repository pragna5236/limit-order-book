# Limit Order Book (C++17)

Two matching engines with **price-time priority**, the same interface and the same semantics:

| | `OrderBook` (`order_book.hpp`) | `FlatOrderBook` (`flat_order_book.hpp`) |
|---|---|---|
| Levels | `std::map` keyed by tick price | one array slot per tick in a bounded range |
| Per level | `std::list` FIFO queue | `std::list` FIFO queue |
| Cancel | O(1) lookup + O(1) erase (+ O(log L) if the level empties) | O(1) lookup + O(1) erase (+ rescan for the best price if the best level empties) |
| Limits | none | prices outside `[lo, hi]` are rejected |

Operations: `add_limit`, `add_market` (immediate-or-cancel), `cancel`, `replace`. Reducing the quantity of a resting order at the same price keeps its queue position; any other replace loses priority and may cross the book. Trades execute at the resting (maker) order's price.

```bash
make test    # unit tests + differential fuzz test, built with -Werror, AddressSanitizer and UBSan
make bench   # 1M mixed operations, median of 5 runs: throughput and p50/p99/p99.9 latency, writes bench_results.csv
```

**How correctness is checked.** Beyond unit tests, `tests.cpp` applies 3 x 200,000 random operations (limit, market, cancel, replace) to both books and requires identical trades and identical best bid, best ask, spread, order count and per-level quantities after every operation. Two independently written implementations agreeing is strong evidence that neither has a matching bug.

**Benchmark caveats.** One machine, synthetic order flow concentrated near the mid-price, single-threaded, no networking. Results move by 20% or more between runs on a shared machine, which is why `make bench` reports the median and range of 5 runs; rerun it on your hardware before quoting numbers. Isolated multi-millisecond maximum latencies are not reported because they are most likely operating-system noise (not profiled).

**Ideas to extend:** a pooled allocator instead of per-order list nodes, a contiguous ring buffer per level, fill-or-kill and stop orders, and replaying real exchange data.
