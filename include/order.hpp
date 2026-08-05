// order.hpp — the message that producers put on the queue, and the trade the
// matcher emits.
#pragma once

#include "types.hpp"

namespace lob {

// A single message from a producer to the matcher.
//
// One struct covers Limit, Market and Cancel so the queue only carries one type.
//  * Limit : uses side, price, qty. Remainder rests in the book.
//  * Market: uses side, qty. price is ignored (matches best available).
//  * Cancel: uses `id` to identify the resting order to remove. Other fields
//            are unused.
//
// `id` is the message's own id for Limit/Market, and the *target* id for Cancel.
// `created` is stamped by the producer immediately before push() so end-to-end
// latency can be measured when the matcher finishes processing it.
struct Order {
    OrderId   id{0};
    Side      side{Side::Buy};
    MsgType   type{MsgType::Limit};
    Price     price{0};
    Qty       qty{0};
    TimePoint created{};
};

// A completed match. buy_id/sell_id are the two orders that traded; the price is
// the resting order's price (standard price-time priority: the order that was in
// the book first sets the price).
struct Trade {
    Price     price{0};
    Qty       qty{0};
    OrderId   buy_id{0};
    OrderId   sell_id{0};
    TimePoint ts{};
};

} // namespace lob
