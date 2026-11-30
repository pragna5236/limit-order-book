// Unit tests for both books plus a differential fuzz test (random operations applied to both, results compared).
#include <cstdlib>
#include <iostream>
#include <random>
#include "flat_order_book.hpp"

using namespace lob;
#define CHECK(cond) do { if (!(cond)) { std::cerr << "FAILED " << __FILE__ << ":" << __LINE__ << ": " #cond "\n"; std::exit(1); } } while (0)

template <class Book> void test_matching(Book& b) {
    b.add_limit(1, Side::Sell, 101, 10);
    b.add_limit(2, Side::Sell, 101, 5);           // same price, later => lower priority
    b.add_limit(3, Side::Sell, 102, 10);
    CHECK(*b.best_ask() == 101);
    auto t = b.add_limit(4, Side::Buy, 101, 12);  // eats order 1 fully, then 2 of order 2
    CHECK(t.size() == 2);
    CHECK(t[0].maker == 1 && t[0].qty == 10 && t[0].price == 101);
    CHECK(t[1].maker == 2 && t[1].qty == 2);
    CHECK(b.qty_at(Side::Sell, 101) == 3);
    CHECK(!b.best_bid());                         // fully filled, nothing rests
    t = b.add_limit(5, Side::Buy, 103, 20);       // crosses 101 and 102 and trades at maker prices
    CHECK(t.size() == 2 && t[0].price == 101 && t[1].price == 102);
    CHECK(*b.best_bid() == 103 && b.qty_at(Side::Buy, 103) == 7);   // 20 - 3 - 10 rests
    CHECK(!b.best_ask() && !b.spread());                          // both ask levels were consumed
}

template <class Book> void test_cancel_market_and_edges(Book& b) {
    b.add_limit(1, Side::Buy, 99, 10);
    b.add_limit(2, Side::Buy, 99, 10);
    b.add_limit(3, Side::Buy, 98, 10);
    CHECK(b.cancel(1) && !b.cancel(1));
    CHECK(b.qty_at(Side::Buy, 99) == 10 && b.order_count() == 2);
    auto t = b.add_market(4, Side::Sell, 25);     // sweeps 99 then 98, drops the unfilled 5
    CHECK(t.size() == 2 && t[0].price == 99 && t[1].price == 98);
    CHECK(b.order_count() == 0 && !b.best_bid());
    CHECK(b.add_limit(7, Side::Buy, 50, 1).empty());
    CHECK(b.add_limit(7, Side::Buy, 50, 5).empty());          // duplicate id ignored
    CHECK(b.qty_at(Side::Buy, 50) == 1 && b.order_count() == 1);
    CHECK(b.add_limit(8, Side::Buy, 50, 0).empty() && b.order_count() == 1);   // zero quantity ignored
    CHECK(b.add_market(9, Side::Buy, 5).empty());             // empty opposite side
    CHECK(b.cancel(7) && b.order_count() == 0 && !b.best_bid());
}

template <class Book> void test_replace(Book& b) {
    b.add_limit(1, Side::Buy, 99, 10);
    b.add_limit(2, Side::Buy, 99, 10);
    CHECK(!b.replace(404, 99, 5));                            // unknown id
    CHECK(b.replace(1, 99, 5) && b.replace(1, 99, 5)->empty());   // reducing keeps priority
    auto t = b.add_market(10, Side::Sell, 12);
    CHECK(t.size() == 2 && t[0].maker == 1 && t[0].qty == 5 && t[1].maker == 2 && t[1].qty == 7);
    b.add_limit(3, Side::Buy, 99, 10);                        // order 2 has 3 left, then 3 behind it
    CHECK(b.replace(2, 99, 20)->empty());                     // increasing loses priority
    t = b.add_market(11, Side::Sell, 5);
    CHECK(t.size() == 1 && t[0].maker == 3 && t[0].qty == 5);
    b.add_limit(20, Side::Sell, 102, 10);
    b.add_limit(21, Side::Buy, 100, 5);
    auto cross = b.replace(21, 102, 5);                       // re-pricing through the book trades
    CHECK(cross && cross->size() == 1 && (*cross)[0].taker == 21 && (*cross)[0].maker == 20 && (*cross)[0].price == 102);
    CHECK(b.replace(2, 99, 0)->empty() && !b.cancel(2));      // zero quantity cancels
}

template <class Make> void run_suite(const char* name, Make make) {
    { auto b = make(); test_matching(b); }
    { auto b = make(); test_cancel_market_and_edges(b); }
    { auto b = make(); test_replace(b); }
    std::cout << name << ": unit tests passed\n";
}

static bool same(const std::vector<Trade>& a, const std::vector<Trade>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].taker != b[i].taker || a[i].maker != b[i].maker || a[i].price != b[i].price || a[i].qty != b[i].qty) return false;
    return true;
}

static void fuzz(unsigned seed, int ops) {
    OrderBook a;
    FlatOrderBook f(9900, 10100);
    std::mt19937_64 rng(seed);
    std::uniform_int_distribution<int> kind(0, 99), off(-12, 12), qty(1, 50);
    std::vector<OrderId> issued;
    OrderId next = 1;
    auto px = [&] { return static_cast<Price>(10000 + off(rng) + (kind(rng) < 3 ? 60 * (kind(rng) < 50 ? -1 : 1) : 0)); };
    for (int i = 0; i < ops; ++i) {
        int k = kind(rng);
        Side s = (rng() & 1) ? Side::Buy : Side::Sell;
        if (k < 45) {
            Price p = px(); Qty q = static_cast<Qty>(qty(rng));
            CHECK(same(a.add_limit(next, s, p, q), f.add_limit(next, s, p, q)));
            issued.push_back(next++);
        } else if (k < 60) {
            Qty q = static_cast<Qty>(qty(rng) * 3);
            CHECK(same(a.add_market(next, s, q), f.add_market(next, s, q)));
            ++next;
        } else if (k < 80 && !issued.empty()) {
            OrderId id = issued[rng() % issued.size()];
            CHECK(a.cancel(id) == f.cancel(id));
        } else if (!issued.empty()) {
            OrderId id = issued[rng() % issued.size()];
            Price p = px(); int d = qty(rng) - 10; Qty q = static_cast<Qty>(d > 0 ? d : 0);
            auto ra = a.replace(id, p, q), rf = f.replace(id, p, q);
            CHECK(ra.has_value() == rf.has_value());
            if (ra) CHECK(same(*ra, *rf));
        }
        CHECK(a.best_bid() == f.best_bid() && a.best_ask() == f.best_ask() && a.order_count() == f.order_count());
        CHECK(a.spread() == f.spread());
        if (i % 5000 == 0)
            for (Price p = 9930; p <= 10070; ++p)
                CHECK(a.qty_at(Side::Buy, p) == f.qty_at(Side::Buy, p) && a.qty_at(Side::Sell, p) == f.qty_at(Side::Sell, p));
    }
    for (Price p = 9900; p <= 10100; ++p)
        CHECK(a.qty_at(Side::Buy, p) == f.qty_at(Side::Buy, p) && a.qty_at(Side::Sell, p) == f.qty_at(Side::Sell, p));
}

int main() {
    run_suite("map book ", [] { return OrderBook(); });
    run_suite("flat book", [] { return FlatOrderBook(1, 20000); });
    CHECK(FlatOrderBook(5, 10).add_limit(1, Side::Buy, 11, 1).empty());   // out-of-range price rejected
    bool threw = false;
    try { FlatOrderBook bad(10, 5); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
    for (unsigned seed : {1u, 2u, 3u}) fuzz(seed, 200000);
    std::cout << "differential fuzz: 3 x 200000 random operations, both books agree on every trade and quote\n";
}
