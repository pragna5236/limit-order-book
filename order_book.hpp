// Limit order book with price-time priority (header-only, C++17).
//  - bids: highest price first; asks: lowest price first; FIFO within a price level
//  - add_limit / add_market / cancel / replace; every call returns the trades it generated
//  - std::map for sorted levels (O(log L)), std::list for FIFO queues, hash index for O(1) order lookup
//  - Prices are integer ticks to avoid floating-point comparison bugs
#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <iterator>
#include <list>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

namespace lob {

using OrderId = std::uint64_t;
using Price   = std::int64_t;   // ticks
using Qty     = std::uint32_t;

enum class Side : std::uint8_t { Buy, Sell };

struct Order { OrderId id; Side side; Price price; Qty qty; };
struct Trade { OrderId taker; OrderId maker; Price price; Qty qty; };  // executes at the maker's price

class OrderBook {
public:
    OrderBook() = default;
    OrderBook(const OrderBook&) = delete;             // index_ stores list iterators, so copying would dangle
    OrderBook& operator=(const OrderBook&) = delete;
    OrderBook(OrderBook&&) = default;
    OrderBook& operator=(OrderBook&&) = default;

    // Match against the opposite side, rest any remainder. Duplicate ids are rejected.
    std::vector<Trade> add_limit(OrderId id, Side side, Price price, Qty qty) {
        std::vector<Trade> trades;
        if (qty == 0 || index_.count(id)) return trades;
        Order o{id, side, price, qty};
        if (side == Side::Buy) sweep(o, asks_, [&](Price p) { return p <= price; }, trades);
        else                   sweep(o, bids_, [&](Price p) { return p >= price; }, trades);
        if (o.qty > 0) {
            if (side == Side::Buy) rest(bids_, o); else rest(asks_, o);
        }
        return trades;
    }

    // Immediate-or-cancel: fills what it can at any price, unfilled remainder is dropped.
    std::vector<Trade> add_market(OrderId id, Side side, Qty qty) {
        std::vector<Trade> trades;
        Order o{id, side, 0, qty};
        auto any = [](Price) { return true; };
        if (side == Side::Buy) sweep(o, asks_, any, trades); else sweep(o, bids_, any, trades);
        return trades;
    }

    bool cancel(OrderId id) {
        auto f = index_.find(id);
        if (f == index_.end()) return false;
        Loc loc = f->second;
        index_.erase(f);
        if (loc.side == Side::Buy) erase_from(bids_, loc); else erase_from(asks_, loc);
        return true;
    }

    // Cancel/replace. Reducing quantity at the same price keeps queue priority; any other change loses it
    // and may cross the book. Returns nullopt if the order does not exist.
    std::optional<std::vector<Trade>> replace(OrderId id, Price new_price, Qty new_qty) {
        auto f = index_.find(id);
        if (f == index_.end()) return std::nullopt;
        Loc loc = f->second;
        if (new_qty == 0) { cancel(id); return std::vector<Trade>{}; }
        if (new_price == loc.price && new_qty <= loc.it->qty) { loc.it->qty = new_qty; return std::vector<Trade>{}; }
        Side side = loc.side;
        cancel(id);
        return add_limit(id, side, new_price, new_qty);
    }

    std::optional<Price> best_bid() const { return bids_.empty() ? std::nullopt : std::optional<Price>(bids_.begin()->first); }
    std::optional<Price> best_ask() const { return asks_.empty() ? std::nullopt : std::optional<Price>(asks_.begin()->first); }
    std::optional<Price> spread() const {
        if (bids_.empty() || asks_.empty()) return std::nullopt;
        return asks_.begin()->first - bids_.begin()->first;
    }
    std::size_t order_count() const { return index_.size(); }

    Qty qty_at(Side side, Price price) const {
        Qty total = 0;
        auto sum = [&](const auto& book) {
            auto it = book.find(price);
            if (it != book.end()) for (const Order& o : it->second) total += o.qty;
        };
        if (side == Side::Buy) sum(bids_); else sum(asks_);
        return total;
    }

private:
    using Level = std::list<Order>;
    struct Loc { Side side; Price price; Level::iterator it; };

    std::map<Price, Level, std::greater<Price>> bids_;
    std::map<Price, Level>                      asks_;
    std::unordered_map<OrderId, Loc>            index_;

    template <class Book, class Crosses>
    void sweep(Order& o, Book& opp, Crosses crosses, std::vector<Trade>& out) {
        while (o.qty > 0 && !opp.empty()) {
            auto lvl = opp.begin();                 // best price on the opposite side
            if (!crosses(lvl->first)) break;
            Level& q = lvl->second;
            while (o.qty > 0 && !q.empty()) {
                Order& m = q.front();               // oldest order first (time priority)
                Qty fill = std::min(o.qty, m.qty);
                out.push_back({o.id, m.id, lvl->first, fill});
                o.qty -= fill;
                m.qty -= fill;
                if (m.qty == 0) { index_.erase(m.id); q.pop_front(); }
            }
            if (q.empty()) opp.erase(lvl);
        }
    }

    template <class Book>
    void rest(Book& book, const Order& o) {
        Level& lvl = book[o.price];
        lvl.push_back(o);
        index_[o.id] = Loc{o.side, o.price, std::prev(lvl.end())};
    }

    template <class Book>
    void erase_from(Book& book, const Loc& loc) {
        auto lvl = book.find(loc.price);
        lvl->second.erase(loc.it);
        if (lvl->second.empty()) book.erase(lvl);
    }
};

}  // namespace lob
