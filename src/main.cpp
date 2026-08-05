// main.cpp — wires producers -> bounded blocking queue -> matcher, runs the
// benchmark, and reports latency percentiles. Also supports a deterministic
// replay mode for verifying identical trade output across runs.
//
//   [Producer 1] --.
//                    --> [BlockingQueue<Order>] --> [Matcher -> OrderBook -> Trades]
//   [Producer N] --'
#include "blocking_queue.hpp"
#include "order_book.hpp"
#include "producer.hpp"
#include "latency.hpp"

#include <atomic>
#include <thread>
#include <vector>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>

using namespace lob;

namespace {

struct Options {
    std::uint64_t orders    = 100000;
    unsigned      producers = 2;
    std::size_t   capacity  = 1024;
    std::uint64_t seed      = 42;
    bool          replay    = false;   // 1 producer, deterministic order
    bool          drop      = false;   // drop-on-full instead of block
    GenConfig     gen;
};

void usage(const char* prog) {
    std::printf(
        "Multithreaded Limit Order Book\n"
        "Usage: %s [options]\n"
        "  --orders N        total messages to generate (default 100000)\n"
        "  --producers P     number of producer threads (default 2)\n"
        "  --capacity C      bounded queue capacity (default 1024)\n"
        "  --seed S          RNG seed (default 42)\n"
        "  --replay          deterministic mode: 1 producer, fixed order\n"
        "  --drop            drop messages when the queue is full (default: block)\n"
        "  --mid M           mid price in cents (default 10000)\n"
        "  --stddev D        price stddev in cents (default 25)\n"
        "  --buy-ratio R     P(buy) in [0,1] (default 0.5)\n"
        "  --cancel-prob R   P(cancel) in [0,1] (default 0.10)\n"
        "  --market-prob R   P(market) in [0,1] (default 0.05)\n"
        "  --help            show this help\n", prog);
}

// Minimal argv parser. Returns false on a parse error.
bool parse(int argc, char** argv, Options& o) {
    auto next = [&](int& i) -> const char* {
        if (i + 1 >= argc) { std::fprintf(stderr, "missing value for %s\n", argv[i]); return nullptr; }
        return argv[++i];
    };
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        if      (!std::strcmp(a, "--help"))      { usage(argv[0]); std::exit(0); }
        else if (!std::strcmp(a, "--replay"))    o.replay = true;
        else if (!std::strcmp(a, "--drop"))      o.drop = true;
        else if (!std::strcmp(a, "--orders"))    { const char* v = next(i); if (!v) return false; o.orders = std::strtoull(v, nullptr, 10); }
        else if (!std::strcmp(a, "--producers")) { const char* v = next(i); if (!v) return false; o.producers = static_cast<unsigned>(std::strtoul(v, nullptr, 10)); }
        else if (!std::strcmp(a, "--capacity"))  { const char* v = next(i); if (!v) return false; o.capacity = static_cast<std::size_t>(std::strtoull(v, nullptr, 10)); }
        else if (!std::strcmp(a, "--seed"))      { const char* v = next(i); if (!v) return false; o.seed = std::strtoull(v, nullptr, 10); }
        else if (!std::strcmp(a, "--mid"))       { const char* v = next(i); if (!v) return false; o.gen.mid = std::strtoll(v, nullptr, 10); }
        else if (!std::strcmp(a, "--stddev"))    { const char* v = next(i); if (!v) return false; o.gen.price_stddev = std::strtod(v, nullptr); }
        else if (!std::strcmp(a, "--buy-ratio")) { const char* v = next(i); if (!v) return false; o.gen.buy_ratio = std::strtod(v, nullptr); }
        else if (!std::strcmp(a, "--cancel-prob")){ const char* v = next(i); if (!v) return false; o.gen.cancel_prob = std::strtod(v, nullptr); }
        else if (!std::strcmp(a, "--market-prob")){ const char* v = next(i); if (!v) return false; o.gen.market_prob = std::strtod(v, nullptr); }
        else { std::fprintf(stderr, "unknown option: %s\n", a); usage(argv[0]); return false; }
    }
    if (o.producers < 1) o.producers = 1;
    if (o.replay) o.producers = 1;   // determinism requires a single ordering
    return true;
}

// FNV-1a 64-bit, folded over the trade log. Two runs that produce the same
// trades in the same order hash identically -> a cheap replay-verification key.
std::uint64_t hashTrades(const std::vector<Trade>& trades) {
    std::uint64_t h = 1469598103934665603ULL;
    auto mix = [&](std::uint64_t v) {
        for (int b = 0; b < 8; ++b) {
            h ^= (v & 0xff);
            h *= 1099511628211ULL;
            v >>= 8;
        }
    };
    for (const Trade& t : trades) {
        mix(static_cast<std::uint64_t>(t.price));
        mix(static_cast<std::uint64_t>(t.qty));
        mix(t.buy_id);
        mix(t.sell_id);
    }
    return h;
}

} // namespace

int main(int argc, char** argv) {
    Options opt;
    if (!parse(argc, argv, opt)) return 1;

    BlockingQueue<Order> queue(opt.capacity);
    OrderBook book;
    LatencyRecorder latency;
    latency.reserve(opt.orders);

    std::atomic<std::uint64_t> produced{0};
    std::atomic<std::uint64_t> dropped{0};

    // ---- Consumer / matcher thread ------------------------------------------
    // The ONLY thread that touches the book and the latency recorder, so neither
    // needs a lock. It stops when the queue is closed and fully drained.
    std::thread matcher([&] {
        Order msg;
        while (queue.pop(msg)) {
            const TimePoint done = Clock::now();
            book.apply(msg, done);
            const std::int64_t ns =
                std::chrono::duration_cast<std::chrono::nanoseconds>(done - msg.created).count();
            latency.record(ns);
        }
    });

    // ---- Producer threads ---------------------------------------------------
    const auto t_start = Clock::now();

    auto push = [&](Order& o) {
        o.created = Clock::now();                 // stamp at hand-off for e2e latency
        if (opt.drop) {
            if (!queue.try_push(o)) dropped.fetch_add(1, std::memory_order_relaxed);
        } else {
            queue.push(o);                        // blocks under back-pressure
        }
    };

    std::vector<std::thread> producers;
    producers.reserve(opt.producers);

    for (unsigned p = 0; p < opt.producers; ++p) {
        // Disjoint order counts; last producer absorbs the remainder.
        const std::uint64_t base  = opt.orders / opt.producers;
        const std::uint64_t count = (p == opt.producers - 1)
                                        ? opt.orders - base * (opt.producers - 1)
                                        : base;
        producers.emplace_back([&, p, count] {
            OrderGenerator gen(opt.seed + p, opt.gen);
            for (std::uint64_t i = 0; i < count; ++i) {
                const OrderId id = i * opt.producers + p + 1;   // globally unique
                Order o = gen.next(id);
                push(o);
                produced.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    for (auto& t : producers) t.join();
    queue.close();          // no more input; consumer drains remaining and exits
    matcher.join();

    const auto t_end = Clock::now();
    const double wall_s =
        std::chrono::duration<double>(t_end - t_start).count();

    // ---- Report -------------------------------------------------------------
    LatencyStats s = latency.compute();
    const std::uint64_t processed = s.count;
    const std::uint64_t drop_n    = dropped.load();
    const double throughput = wall_s > 0 ? processed / wall_s : 0.0;

    std::printf("\n=== Run configuration ===\n");
    std::printf("mode            : %s\n", opt.replay ? "replay (deterministic)" : "benchmark");
    std::printf("producers       : %u\n", opt.producers);
    std::printf("queue capacity  : %zu\n", opt.capacity);
    std::printf("full-queue policy: %s\n", opt.drop ? "drop" : "block");
    std::printf("seed            : %llu\n", (unsigned long long)opt.seed);
    std::printf("messages issued : %llu\n", (unsigned long long)produced.load());

    std::printf("\n=== Throughput ===\n");
    std::printf("processed       : %llu messages\n", (unsigned long long)processed);
    if (opt.drop) std::printf("dropped (full)  : %llu\n", (unsigned long long)drop_n);
    std::printf("wall time       : %.3f s\n", wall_s);
    std::printf("throughput      : %.0f msg/s\n", throughput);

    std::printf("\n=== Order book ===\n");
    std::printf("trades executed : %zu\n", book.trades().size());
    std::printf("resting orders  : %zu\n", book.restingCount());
    std::printf("trade-log hash  : 0x%016llx\n", (unsigned long long)hashTrades(book.trades()));

    std::printf("\n=== End-to-end latency (ns) ===\n");
    std::printf("samples         : %zu\n", s.count);
    std::printf("min             : %lld\n", (long long)s.min);
    std::printf("mean            : %.0f\n", s.mean_ns);
    std::printf("p50             : %lld\n", (long long)s.p50);
    std::printf("p90             : %lld\n", (long long)s.p90);
    std::printf("p99             : %lld\n", (long long)s.p99);
    std::printf("p999            : %lld\n", (long long)s.p999);
    std::printf("max             : %lld\n", (long long)s.max);

    if (opt.replay) {
        std::printf("\n(replay mode: re-run with the same --seed/--orders to confirm an\n"
                    " identical trade-log hash.)\n");
    }
    return 0;
}
