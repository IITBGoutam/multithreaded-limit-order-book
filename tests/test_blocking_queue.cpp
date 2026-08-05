// test_blocking_queue.cpp — concurrency and correctness tests for BlockingQueue.
#include "test_util.hpp"
#include "blocking_queue.hpp"

#include <thread>
#include <vector>
#include <atomic>
#include <numeric>
#include <set>

using lob::BlockingQueue;

// FIFO order is preserved for a single producer/consumer.
static void test_fifo_single() {
    BlockingQueue<int> q(4);
    for (int i = 0; i < 4; ++i) CHECK(q.push(i));
    int v = -1;
    for (int i = 0; i < 4; ++i) { CHECK(q.pop(v)); CHECK_EQ(v, i); }
}

// close() with an empty queue makes pop() return false (drained + closed).
static void test_close_drains_then_stops() {
    BlockingQueue<int> q(8);
    CHECK(q.push(1));
    CHECK(q.push(2));
    q.close();
    int v = -1;
    CHECK(q.pop(v)); CHECK_EQ(v, 1);   // still drains buffered items
    CHECK(q.pop(v)); CHECK_EQ(v, 2);
    CHECK(!q.pop(v));                   // now empty + closed -> false
    CHECK(!q.push(3));                  // push after close -> false
}

// try_push respects capacity and never blocks.
static void test_try_push_bounded() {
    BlockingQueue<int> q(2);
    CHECK(q.try_push(1));
    CHECK(q.try_push(2));
    CHECK(!q.try_push(3));              // full -> dropped
    CHECK_EQ((long long)q.size(), 2LL);
}

// Multi-producer / single-consumer: every produced item is consumed exactly
// once, none lost or duplicated. Exercises real contention on a small queue.
static void test_mpsc_no_loss() {
    const int kProducers = 4;
    const int kPerProducer = 25000;
    const int kTotal = kProducers * kPerProducer;

    BlockingQueue<int> q(64);           // small on purpose -> forces blocking
    std::vector<char> seen(kTotal, 0);
    std::atomic<int> consumed{0};

    std::thread consumer([&] {
        int v;
        while (q.pop(v)) {
            CHECK(v >= 0 && v < kTotal);
            seen[v] = static_cast<char>(seen[v] + 1);   // consumer is single-threaded
            consumed.fetch_add(1, std::memory_order_relaxed);
        }
    });

    std::vector<std::thread> producers;
    for (int p = 0; p < kProducers; ++p) {
        producers.emplace_back([&, p] {
            for (int i = 0; i < kPerProducer; ++i)
                CHECK(q.push(p * kPerProducer + i));
        });
    }
    for (auto& t : producers) t.join();
    q.close();
    consumer.join();

    CHECK_EQ(consumed.load(), kTotal);
    long long dupes = 0, missing = 0;
    for (char c : seen) { if (c > 1) ++dupes; if (c == 0) ++missing; }
    CHECK_EQ(dupes, 0LL);
    CHECK_EQ(missing, 0LL);
}

void run_blocking_queue_tests() {
    RUN(test_fifo_single);
    RUN(test_close_drains_then_stops);
    RUN(test_try_push_bounded);
    RUN(test_mpsc_no_loss);
}
