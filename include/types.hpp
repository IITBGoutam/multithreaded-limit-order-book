// types.hpp — fundamental value types shared across the engine.
//
// Design notes:
//  * Prices are integer "ticks", never floating point. Floating-point prices
//    make equality/ordering comparisons in the book fragile (0.1 + 0.2 != 0.3),
//    and a real exchange quotes in a fixed minimum tick anyway. One tick here
//    is one cent; a price of 10000 means $100.00.
//  * We measure time with steady_clock. It is a monotonic clock: it never jumps
//    backwards due to NTP adjustments or a user changing the wall clock, so a
//    (t_end - t_start) interval is always non-negative and meaningful. system_clock
//    can move backwards and would corrupt latency measurements.
#pragma once

#include <cstdint>
#include <chrono>

namespace lob {

using Price   = std::int64_t;   // price in ticks (cents)
using Qty     = std::int64_t;   // share/contract quantity
using OrderId = std::uint64_t;  // monotonically increasing order identifier

using Clock     = std::chrono::steady_clock;
using TimePoint = Clock::time_point;

enum class Side : std::uint8_t { Buy, Sell };

// The kind of message flowing through the queue. Cancel and Market are handled
// by the same matcher thread as ordinary limit orders.
enum class MsgType : std::uint8_t { Limit, Cancel, Market };

inline const char* to_string(Side s) {
    return s == Side::Buy ? "BUY" : "SELL";
}

} // namespace lob
