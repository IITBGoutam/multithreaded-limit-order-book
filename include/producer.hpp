// producer.hpp — deterministic, seeded random order generator.
//
// Each producer thread owns one OrderGenerator seeded from base_seed + index, so
// a run is fully reproducible given the seed (deterministic replay). The
// generator is intentionally single-threaded state: no locks, because it is
// never shared between threads.
//
// It emits a realistic mix: mostly limit orders with a Gaussian price around a
// mid, some market orders, and some cancels targeting orders it previously
// rested. Cancels reference ids the generator actually issued so they exercise
// the book's cancel path rather than always no-op'ing.
#pragma once

#include "order.hpp"

#include <random>
#include <deque>
#include <cstdint>

namespace lob {

struct GenConfig {
    Price  mid          = 10000;   // $100.00 in cents
    double price_stddev = 25.0;    // ~25 cents 1-sigma around mid
    double buy_ratio    = 0.50;    // P(buy)
    double market_prob  = 0.05;    // P(order is a market order)
    double cancel_prob  = 0.10;    // P(message is a cancel of a prior order)
    Qty    min_qty      = 1;
    Qty    max_qty      = 100;
};

class OrderGenerator {
public:
    OrderGenerator(std::uint64_t seed, GenConfig cfg)
        : rng_(seed), cfg_(cfg),
          price_dist_(static_cast<double>(cfg.mid), cfg.price_stddev),
          qty_dist_(cfg.min_qty, cfg.max_qty),
          unit_(0.0, 1.0) {}

    // Produce the next message. `id` is the unique id to stamp on a new
    // limit/market order; for a cancel it is ignored (the target is a remembered
    // id). The caller stamps `created` right before pushing to the queue.
    Order next(OrderId id) {
        Order o;

        // Cancel path: only if we have remembered ids to target.
        if (!live_ids_.empty() && unit_(rng_) < cfg_.cancel_prob) {
            o.type = MsgType::Cancel;
            std::uniform_int_distribution<std::size_t> pick(0, live_ids_.size() - 1);
            o.id = live_ids_[pick(rng_)];
            return o;
        }

        o.id   = id;
        o.side = (unit_(rng_) < cfg_.buy_ratio) ? Side::Buy : Side::Sell;
        o.qty  = qty_dist_(rng_);

        if (unit_(rng_) < cfg_.market_prob) {
            o.type = MsgType::Market;      // price unused
        } else {
            o.type = MsgType::Limit;
            double p = price_dist_(rng_);
            if (p < 1.0) p = 1.0;          // clamp to a positive tick
            o.price = static_cast<Price>(p + 0.5);
            remember(id);                  // may later be cancelled
        }
        return o;
    }

private:
    void remember(OrderId id) {
        live_ids_.push_back(id);
        if (live_ids_.size() > kMemory) live_ids_.pop_front();
    }

    static constexpr std::size_t kMemory = 1024; // sliding window of cancellable ids

    std::mt19937_64 rng_;
    GenConfig       cfg_;
    std::normal_distribution<double>       price_dist_;
    std::uniform_int_distribution<Qty>     qty_dist_;
    std::uniform_real_distribution<double> unit_;
    std::deque<OrderId>                    live_ids_;
};

} // namespace lob
