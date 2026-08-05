#include "order_book.hpp"

#include <limits>

namespace lob {

void OrderBook::apply(const Order& msg, TimePoint now) {
    switch (msg.type) {
        case MsgType::Limit:  addLimit(msg, now);  break;
        case MsgType::Market: addMarket(msg, now); break;
        case MsgType::Cancel: cancel(msg.id);      break;
    }
}

// Cross an aggressor against the opposite book, filling FIFO within each price
// level, best level first. Returns the aggressor's unfilled remainder.
//
// `hasLimit == true`  -> stop once the best opposite level is beyond limitPrice.
// `hasLimit == false` -> market order: keep going until qty is gone or the book
//                        is empty (no price bound).
template <class Levels>
Qty OrderBook::matchAgainst(Levels& book, Side aggressorSide, OrderId aggressorId,
                            Price limitPrice, Qty qty, bool hasLimit, TimePoint now) {
    while (qty > 0 && !book.empty()) {
        auto levelIt = book.begin();          // best matchable price level
        const Price levelPrice = levelIt->first;

        if (hasLimit) {
            // Buy aggressor crosses asks priced <= limit; sell aggressor crosses
            // bids priced >= limit. Anything past that is not marketable.
            const bool crosses = (aggressorSide == Side::Buy)
                                     ? (levelPrice <= limitPrice)
                                     : (levelPrice >= limitPrice);
            if (!crosses) break;
        }

        Level& level = levelIt->second;
        while (qty > 0 && !level.empty()) {
            Resting& resting = level.front();     // oldest order at this price
            const Qty fill = qty < resting.qty ? qty : resting.qty;

            Trade t;
            t.price   = levelPrice;               // resting order sets the price
            t.qty     = fill;
            t.ts      = now;
            if (aggressorSide == Side::Buy) {
                t.buy_id  = aggressorId;
                t.sell_id = resting.id;
            } else {
                t.buy_id  = resting.id;
                t.sell_id = aggressorId;
            }
            trades_.push_back(t);

            qty          -= fill;
            resting.qty  -= fill;
            if (resting.qty == 0) {
                index_.erase(resting.id);         // fully filled -> no longer resting
                level.pop_front();
            }
        }

        if (level.empty()) book.erase(levelIt);   // drop empty price level
    }
    return qty;
}

void OrderBook::addLimit(const Order& o, TimePoint now) {
    Qty remaining;
    if (o.side == Side::Buy) {
        remaining = matchAgainst(asks_, Side::Buy, o.id, o.price, o.qty,
                                 /*hasLimit=*/true, now);
    } else {
        remaining = matchAgainst(bids_, Side::Sell, o.id, o.price, o.qty,
                                 /*hasLimit=*/true, now);
    }
    if (remaining > 0) rest(o, remaining);        // unmatched remainder rests
}

void OrderBook::addMarket(const Order& o, TimePoint now) {
    // Price bound is irrelevant for a market order; pass hasLimit=false. Any
    // unfilled remainder is discarded (a market order never rests).
    const Price unused = 0;
    if (o.side == Side::Buy) {
        matchAgainst(asks_, Side::Buy, o.id, unused, o.qty, /*hasLimit=*/false, now);
    } else {
        matchAgainst(bids_, Side::Sell, o.id, unused, o.qty, /*hasLimit=*/false, now);
    }
}

void OrderBook::rest(const Order& o, Qty remaining) {
    if (o.side == Side::Buy) {
        Level& level = bids_[o.price];            // creates the level if absent
        level.push_back(Resting{o.id, remaining});
        index_[o.id] = Location{Side::Buy, o.price, std::prev(level.end())};
    } else {
        Level& level = asks_[o.price];
        level.push_back(Resting{o.id, remaining});
        index_[o.id] = Location{Side::Sell, o.price, std::prev(level.end())};
    }
}

bool OrderBook::cancel(OrderId id) {
    auto it = index_.find(id);
    if (it == index_.end()) return false;         // unknown or already gone/filled

    const Location& loc = it->second;
    if (loc.side == Side::Buy) {
        auto lvl = bids_.find(loc.price);
        lvl->second.erase(loc.it);                // O(1), no other iterators harmed
        if (lvl->second.empty()) bids_.erase(lvl);
    } else {
        auto lvl = asks_.find(loc.price);
        lvl->second.erase(loc.it);
        if (lvl->second.empty()) asks_.erase(lvl);
    }
    index_.erase(it);
    return true;
}

bool OrderBook::bestBid(Price& out) const {
    if (bids_.empty()) return false;
    out = bids_.begin()->first;
    return true;
}

bool OrderBook::bestAsk(Price& out) const {
    if (asks_.empty()) return false;
    out = asks_.begin()->first;
    return true;
}

} // namespace lob
