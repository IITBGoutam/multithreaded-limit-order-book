// test_order_book.cpp — matching-engine correctness against known sequences.
#include "test_util.hpp"
#include "order_book.hpp"

using namespace lob;

static TimePoint NOW() { return Clock::now(); }

static Order limit(OrderId id, Side s, Price p, Qty q) {
    Order o; o.id = id; o.side = s; o.type = MsgType::Limit; o.price = p; o.qty = q;
    return o;
}
static Order market(OrderId id, Side s, Qty q) {
    Order o; o.id = id; o.side = s; o.type = MsgType::Market; o.qty = q;
    return o;
}

// Non-crossing orders simply rest; best bid/ask reflect them.
static void test_no_cross_rests() {
    OrderBook b;
    b.addLimit(limit(1, Side::Buy, 100, 10), NOW());
    b.addLimit(limit(2, Side::Sell, 101, 10), NOW());
    CHECK_EQ((long long)b.trades().size(), 0LL);
    CHECK_EQ((long long)b.restingCount(), 2LL);
    Price bb, ba;
    CHECK(b.bestBid(bb)); CHECK_EQ(bb, (Price)100);
    CHECK(b.bestAsk(ba)); CHECK_EQ(ba, (Price)101);
}

// Exact full match: one trade, nothing rests.
static void test_exact_full_match() {
    OrderBook b;
    b.addLimit(limit(1, Side::Sell, 100, 10), NOW());
    b.addLimit(limit(2, Side::Buy, 100, 10), NOW());
    CHECK_EQ((long long)b.trades().size(), 1LL);
    const Trade& t = b.trades()[0];
    CHECK_EQ(t.price, (Price)100);
    CHECK_EQ(t.qty, (Qty)10);
    CHECK_EQ(t.buy_id, (OrderId)2);
    CHECK_EQ(t.sell_id, (OrderId)1);
    CHECK_EQ((long long)b.restingCount(), 0LL);
}

// Aggressor larger than resting -> partial fill, remainder of aggressor rests.
static void test_partial_aggressor_larger() {
    OrderBook b;
    b.addLimit(limit(1, Side::Sell, 100, 5), NOW());
    b.addLimit(limit(2, Side::Buy, 100, 8), NOW());
    CHECK_EQ((long long)b.trades().size(), 1LL);
    CHECK_EQ(b.trades()[0].qty, (Qty)5);
    CHECK_EQ((long long)b.restingCount(), 1LL);   // buy remainder of 3
    Price bb; CHECK(b.bestBid(bb)); CHECK_EQ(bb, (Price)100);
}

// Resting larger than aggressor -> partial fill, resting remainder stays.
static void test_partial_resting_larger() {
    OrderBook b;
    b.addLimit(limit(1, Side::Sell, 100, 10), NOW());
    b.addLimit(limit(2, Side::Buy, 100, 4), NOW());
    CHECK_EQ((long long)b.trades().size(), 1LL);
    CHECK_EQ(b.trades()[0].qty, (Qty)4);
    CHECK_EQ((long long)b.restingCount(), 1LL);
    Price ba; CHECK(b.bestAsk(ba)); CHECK_EQ(ba, (Price)100);   // 6 remain at 100
}

// FIFO time priority within a price level: oldest resting order fills first.
static void test_time_priority_fifo() {
    OrderBook b;
    b.addLimit(limit(1, Side::Sell, 100, 5), NOW());   // rests first
    b.addLimit(limit(2, Side::Sell, 100, 5), NOW());   // rests second (same price)
    b.addLimit(limit(3, Side::Buy, 100, 8), NOW());    // takes 5 from id1, 3 from id2
    CHECK_EQ((long long)b.trades().size(), 2LL);
    CHECK_EQ(b.trades()[0].sell_id, (OrderId)1);
    CHECK_EQ(b.trades()[0].qty, (Qty)5);
    CHECK_EQ(b.trades()[1].sell_id, (OrderId)2);
    CHECK_EQ(b.trades()[1].qty, (Qty)3);
    CHECK_EQ((long long)b.restingCount(), 1LL);        // id2 remainder of 2
}

// Best-price priority across levels: cheapest ask fills before a pricier one.
static void test_price_priority_across_levels() {
    OrderBook b;
    b.addLimit(limit(1, Side::Sell, 101, 5), NOW());
    b.addLimit(limit(2, Side::Sell, 100, 5), NOW());   // better ask
    b.addLimit(limit(3, Side::Buy, 101, 5), NOW());    // crosses, should hit 100
    CHECK_EQ((long long)b.trades().size(), 1LL);
    CHECK_EQ(b.trades()[0].price, (Price)100);
    CHECK_EQ(b.trades()[0].sell_id, (OrderId)2);
    Price ba; CHECK(b.bestAsk(ba)); CHECK_EQ(ba, (Price)101);   // id1 still resting
}

// Cancel removes a resting order; double-cancel / unknown id are no-ops.
static void test_cancel() {
    OrderBook b;
    b.addLimit(limit(1, Side::Buy, 100, 5), NOW());
    CHECK_EQ((long long)b.restingCount(), 1LL);
    CHECK(b.cancel(1));
    CHECK_EQ((long long)b.restingCount(), 0LL);
    CHECK(!b.cancel(1));        // already gone
    CHECK(!b.cancel(999));      // never existed
}

// A cancelled order does not match a later aggressor.
static void test_cancel_prevents_match() {
    OrderBook b;
    b.addLimit(limit(1, Side::Sell, 100, 5), NOW());
    CHECK(b.cancel(1));
    b.addLimit(limit(2, Side::Buy, 100, 5), NOW());
    CHECK_EQ((long long)b.trades().size(), 0LL);
    CHECK_EQ((long long)b.restingCount(), 1LL);   // the buy rests, unmatched
    Price bb; CHECK(b.bestBid(bb)); CHECK_EQ(bb, (Price)100);
    Price ba; CHECK(!b.bestAsk(ba));
}

// Market order sweeps multiple levels and never rests.
static void test_market_sweeps() {
    OrderBook b;
    b.addLimit(limit(1, Side::Sell, 100, 5), NOW());
    b.addLimit(limit(2, Side::Sell, 101, 5), NOW());
    b.addMarket(market(3, Side::Buy, 7), NOW());     // 5@100 then 2@101
    CHECK_EQ((long long)b.trades().size(), 2LL);
    CHECK_EQ(b.trades()[0].price, (Price)100);
    CHECK_EQ(b.trades()[0].qty, (Qty)5);
    CHECK_EQ(b.trades()[1].price, (Price)101);
    CHECK_EQ(b.trades()[1].qty, (Qty)2);
    CHECK_EQ((long long)b.restingCount(), 1LL);      // 3 left at 101
}

// Market order against an empty side does nothing and does not rest.
static void test_market_empty_book() {
    OrderBook b;
    b.addMarket(market(1, Side::Buy, 10), NOW());
    CHECK_EQ((long long)b.trades().size(), 0LL);
    CHECK_EQ((long long)b.restingCount(), 0LL);
}

void run_order_book_tests() {
    RUN(test_no_cross_rests);
    RUN(test_exact_full_match);
    RUN(test_partial_aggressor_larger);
    RUN(test_partial_resting_larger);
    RUN(test_time_priority_fifo);
    RUN(test_price_priority_across_levels);
    RUN(test_cancel);
    RUN(test_cancel_prevents_match);
    RUN(test_market_sweeps);
    RUN(test_market_empty_book);
}
