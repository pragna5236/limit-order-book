// Alternative book: one array slot per price tick (bounded range) instead of a std::map.
// Same interface and semantics as lob::OrderBook, so the two can be fuzz-tested against each other.
// Prices outside [lo, hi] are rejected. Best bid/ask are tracked as indices and re-scanned when a level empties.
#pragma once
#include <cstddef>
#include <stdexcept>
#include "order_book.hpp"

namespace lob {

class FlatOrderBook {
public:
    FlatOrderBook(Price lo, Price hi)
        : lo_(lo), n_(static_cast<std::ptrdiff_t>(hi - lo + 1)), bids_(checked(lo, hi)), asks_(n_),
          best_bid_(-1), best_ask_(n_) {}
    FlatOrderBook(const FlatOrderBook&) = delete;
    FlatOrderBook& operator=(const FlatOrderBook&) = delete;

    std::vector<Trade> add_limit(OrderId id, Side side, Price price, Qty qty) {
        std::vector<Trade> trades;
        if (qty == 0 || index_.count(id) || !in_range(price)) return trades;
        Order o{id, side, price, qty};
        if (side == Side::Buy) sweep_asks(o, true, price, trades); else sweep_bids(o, true, price, trades);
        if (o.qty > 0) rest(o);
        return trades;
    }

    std::vector<Trade> add_market(OrderId id, Side side, Qty qty) {
        std::vector<Trade> trades;
        Order o{id, side, 0, qty};
        if (side == Side::Buy) sweep_asks(o, false, 0, trades); else sweep_bids(o, false, 0, trades);
        return trades;
    }

    bool cancel(OrderId id) {
        auto f = index_.find(id);
        if (f == index_.end()) return false;
        Loc loc = f->second;
        index_.erase(f);
        auto& book = (loc.side == Side::Buy) ? bids_ : asks_;
        book[static_cast<std::size_t>(loc.idx)].erase(loc.it);
        if (book[static_cast<std::size_t>(loc.idx)].empty()) {
            if (loc.side == Side::Buy && loc.idx == best_bid_) retreat_bid();
            if (loc.side == Side::Sell && loc.idx == best_ask_) advance_ask();
        }
        return true;
    }

    std::optional<std::vector<Trade>> replace(OrderId id, Price new_price, Qty new_qty) {
        auto f = index_.find(id);
        if (f == index_.end()) return std::nullopt;
        Loc loc = f->second;
        if (new_qty == 0) { cancel(id); return std::vector<Trade>{}; }
        if (new_price == lo_ + loc.idx && new_qty <= loc.it->qty) { loc.it->qty = new_qty; return std::vector<Trade>{}; }
        Side side = loc.side;
        cancel(id);
        return add_limit(id, side, new_price, new_qty);
    }

    std::optional<Price> best_bid() const { return best_bid_ < 0 ? std::nullopt : std::optional<Price>(lo_ + best_bid_); }
    std::optional<Price> best_ask() const { return best_ask_ >= n_ ? std::nullopt : std::optional<Price>(lo_ + best_ask_); }
    std::optional<Price> spread() const {
        if (best_bid_ < 0 || best_ask_ >= n_) return std::nullopt;
        return best_ask_ - best_bid_;
    }
    std::size_t order_count() const { return index_.size(); }

    Qty qty_at(Side side, Price price) const {
        if (!in_range(price)) return 0;
        const auto& lvl = (side == Side::Buy ? bids_ : asks_)[static_cast<std::size_t>(price - lo_)];
        Qty total = 0;
        for (const Order& o : lvl) total += o.qty;
        return total;
    }

private:
    using Level = std::list<Order>;
    struct Loc { Side side; std::ptrdiff_t idx; Level::iterator it; };

    static std::size_t checked(Price lo, Price hi) {
        if (hi < lo) throw std::invalid_argument("FlatOrderBook: hi < lo");
        return static_cast<std::size_t>(hi - lo + 1);
    }
    bool in_range(Price p) const { return p >= lo_ && p < lo_ + n_; }

    Price lo_;
    std::ptrdiff_t n_;
    std::vector<Level> bids_, asks_;
    std::ptrdiff_t best_bid_, best_ask_;       // -1 and n_ mean "empty side"
    std::unordered_map<OrderId, Loc> index_;

    void advance_ask() { while (best_ask_ < n_ && asks_[static_cast<std::size_t>(best_ask_)].empty()) ++best_ask_; }
    void retreat_bid() { while (best_bid_ >= 0 && bids_[static_cast<std::size_t>(best_bid_)].empty()) --best_bid_; }

    void match_level(Order& o, Level& q, Price px, std::vector<Trade>& out) {
        while (o.qty > 0 && !q.empty()) {
            Order& m = q.front();
            Qty fill = std::min(o.qty, m.qty);
            out.push_back({o.id, m.id, px, fill});
            o.qty -= fill;
            m.qty -= fill;
            if (m.qty == 0) { index_.erase(m.id); q.pop_front(); }
        }
    }
    void sweep_asks(Order& o, bool limited, Price limit, std::vector<Trade>& out) {
        while (o.qty > 0 && best_ask_ < n_) {
            Price px = lo_ + best_ask_;
            if (limited && px > limit) break;
            Level& q = asks_[static_cast<std::size_t>(best_ask_)];
            match_level(o, q, px, out);
            if (q.empty()) advance_ask();
        }
    }
    void sweep_bids(Order& o, bool limited, Price limit, std::vector<Trade>& out) {
        while (o.qty > 0 && best_bid_ >= 0) {
            Price px = lo_ + best_bid_;
            if (limited && px < limit) break;
            Level& q = bids_[static_cast<std::size_t>(best_bid_)];
            match_level(o, q, px, out);
            if (q.empty()) retreat_bid();
        }
    }
    void rest(const Order& o) {
        std::ptrdiff_t idx = static_cast<std::ptrdiff_t>(o.price - lo_);
        Level& lvl = (o.side == Side::Buy ? bids_ : asks_)[static_cast<std::size_t>(idx)];
        lvl.push_back(o);
        index_[o.id] = Loc{o.side, idx, std::prev(lvl.end())};
        if (o.side == Side::Buy) { if (idx > best_bid_) best_bid_ = idx; }
        else if (idx < best_ask_) best_ask_ = idx;
    }
};

}  // namespace lob
