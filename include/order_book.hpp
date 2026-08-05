// order_book.hpp — single-symbol limit order book with price-time priority.
//
// Data structure choice:
//   Each side is a std::map keyed by price. Bids use std::greater so the best
//   (highest) bid is begin(); asks use std::less so the best (lowest) ask is
//   begin(). map gives O(log n) insert/find/erase of a price level and keeps
//   levels ordered for "walk the book from the top" matching.
//
//   Within a price level, orders live in a std::list (a FIFO: push_back to add,
//   front is the oldest -> time priority). We deliberately use std::list, not
//   the deque the spec suggested, because cancel must be cheap: we store a
//   std::list::iterator in an ID->location index, and list::erase(iterator) is
//   O(1) and does not invalidate any other iterator. deque::erase in the middle
//   invalidates all iterators/references, so stored locations would rot after
//   the first cancel. Trade-off: list has worse cache locality than deque, but
//   correctness of O(1) cancel wins here and is easy to defend.
//
// Threading:
//   The book itself is NOT synchronized. By design only one thread — the
//   matcher/consumer — ever touches it. Sharing is confined to the queue. This
//   is the core reason the project needs no lock around the book: single-writer,
//   single-reader-of-its-own-data.
#pragma once

#include "order.hpp"

#include <map>
#include <list>
#include <vector>
#include <functional>
#include <unordered_map>

namespace lob {

class OrderBook {
public:
    // Apply one message. Limit/Market match against the opposite side and rest
    // any remainder (Limit only); Cancel removes a resting order by id.
    // `now` is the completion timestamp stamped into any resulting trades.
    void apply(const Order& msg, TimePoint now);

    // Direct entry points (also used by unit tests).
    void addLimit(const Order& o, TimePoint now);
    void addMarket(const Order& o, TimePoint now);
    bool cancel(OrderId id);                        // false if id not resting

    const std::vector<Trade>& trades() const { return trades_; }
    std::size_t restingCount() const { return index_.size(); }

    // Best bid / best ask price. Returns false via the out-param sentinel if the
    // side is empty (used by tests / diagnostics).
    bool bestBid(Price& out) const;
    bool bestAsk(Price& out) const;

private:
    // A resting order. qty is the *remaining* quantity after partial fills.
    struct Resting {
        OrderId id;
        Qty     qty;
    };

    using Level     = std::list<Resting>;
    using BidLevels = std::map<Price, Level, std::greater<Price>>; // best bid first
    using AskLevels = std::map<Price, Level, std::less<Price>>;    // best ask first

    // Where a resting order lives, for O(1) cancel.
    struct Location {
        Side           side;
        Price          price;
        Level::iterator it;
    };

    // Match an incoming aggressor against the opposite side. `limitPrice` bounds
    // how far we cross (Market passes an unbounded price). Returns leftover qty.
    template <class Levels>
    Qty matchAgainst(Levels& book, Side aggressorSide, OrderId aggressorId,
                     Price limitPrice, Qty qty, bool hasLimit, TimePoint now);

    void rest(const Order& o, Qty remaining);

    BidLevels bids_;
    AskLevels asks_;
    std::unordered_map<OrderId, Location> index_;   // id -> resting location
    std::vector<Trade> trades_;
};

} // namespace lob
