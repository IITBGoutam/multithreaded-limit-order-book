// bug_single_condvar.cpp — study-phase experiment.
//
// Reproduces the bug that motivated the two-condvar design in blocking_queue.hpp.
//
// BUGGY queue below uses ONE condition variable for both the "not full" and
// "not empty" conditions, woken with notify_one(). The predicate while-loops are
// correct, so this is NOT a spurious-wakeup bug — it is a *lost wakeup* bug:
// when a slot changes state we wake exactly one waiter, but with a single condvar
// that waiter may be the "wrong kind". A producer can wake another producer
// (which re-checks "full", finds it still full, and goes back to sleep) while the
// consumer that actually needed the wakeup is never notified -> deadlock.
//
// Fix (in the real queue): either notify_all() on the single condvar (correct but
// wakes threads that can't proceed), or — better — two separate condvars so a
// push only ever wakes a consumer and a pop only ever wakes a producer.
//
// Build:
//   g++ -std=c++17 -O2 -pthread experiments/bug_single_condvar.cpp -o build/bug.exe
// Run (watchdog aborts after 3s if it deadlocks):
//   ./build/bug.exe buggy      # expected: HANG DETECTED
//   ./build/bug.exe fixed      # expected: completes
#include <mutex>
#include <condition_variable>
#include <deque>
#include <thread>
#include <vector>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>

// One condvar, notify_one -> the lost-wakeup bug.
template <class T>
class BuggyQueue {
public:
    explicit BuggyQueue(std::size_t cap) : cap_(cap) {}
    void push(T v) {
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait(lk, [this]{ return q_.size() < cap_; });
        q_.push_back(std::move(v));
        cv_.notify_one();                 // BUG: may wake a producer, not the consumer
    }
    bool pop(T& out) {
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait(lk, [this]{ return !q_.empty() || closed_; });
        if (q_.empty()) return false;
        out = std::move(q_.front()); q_.pop_front();
        cv_.notify_one();                 // BUG: may wake the consumer, not a producer
        return true;
    }
    void close(){ { std::lock_guard<std::mutex> lk(m_); closed_=true; } cv_.notify_all(); }
private:
    std::mutex m_; std::condition_variable cv_;
    std::deque<T> q_; std::size_t cap_; bool closed_=false;
};

// Same shape, but notify_all -> correct (wakes everyone; the wrong kind
// re-sleeps). Correct, but every state change wakes ALL waiters (thundering
// herd), so it is slow under contention.
template <class T>
class FixedQueue {
public:
    explicit FixedQueue(std::size_t cap) : cap_(cap) {}
    void push(T v) {
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait(lk, [this]{ return q_.size() < cap_; });
        q_.push_back(std::move(v));
        cv_.notify_all();
    }
    bool pop(T& out) {
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait(lk, [this]{ return !q_.empty() || closed_; });
        if (q_.empty()) return false;
        out = std::move(q_.front()); q_.pop_front();
        cv_.notify_all();
        return true;
    }
    void close(){ { std::lock_guard<std::mutex> lk(m_); closed_=true; } cv_.notify_all(); }
private:
    std::mutex m_; std::condition_variable cv_;
    std::deque<T> q_; std::size_t cap_; bool closed_=false;
};

// The real design: two condvars + notify_one. A push only ever wakes a consumer;
// a pop only ever wakes a producer. Correct AND no thundering herd.
template <class T>
class RealQueue {
public:
    explicit RealQueue(std::size_t cap) : cap_(cap) {}
    void push(T v) {
        std::unique_lock<std::mutex> lk(m_);
        notFull_.wait(lk, [this]{ return q_.size() < cap_; });
        q_.push_back(std::move(v));
        notEmpty_.notify_one();
    }
    bool pop(T& out) {
        std::unique_lock<std::mutex> lk(m_);
        notEmpty_.wait(lk, [this]{ return !q_.empty() || closed_; });
        if (q_.empty()) return false;
        out = std::move(q_.front()); q_.pop_front();
        notFull_.notify_one();
        return true;
    }
    void close(){ { std::lock_guard<std::mutex> lk(m_); closed_=true; } notEmpty_.notify_all(); }
private:
    std::mutex m_; std::condition_variable notFull_, notEmpty_;
    std::deque<T> q_; std::size_t cap_; bool closed_=false;
};

template <class Q>
int run() {
    const int kProducers = 4, kPer = 5000, kTotal = kProducers * kPer;
    Q q(1);                                   // capacity 1 maximizes wakeup pressure
    std::atomic<int> consumed{0};
    std::atomic<bool> done{false};

    std::thread consumer([&]{
        int v; while (q.pop(v)) consumed.fetch_add(1, std::memory_order_relaxed);
    });
    std::vector<std::thread> prods;
    for (int p = 0; p < kProducers; ++p)
        prods.emplace_back([&]{ for (int i=0;i<kPer;++i) q.push(i); });

    std::thread watchdog([&]{
        for (int i = 0; i < 100 && !done.load(); ++i)   // ~10s budget
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!done.load()) {
            std::printf("HANG DETECTED (consumed %d / %d) -> deadlock\n",
                        consumed.load(), kTotal);
            std::fflush(stdout);
            std::_Exit(2);                     // hard exit; threads are wedged
        }
    });

    for (auto& t : prods) t.join();
    q.close();
    consumer.join();
    done.store(true);
    watchdog.join();
    std::printf("completed OK: consumed %d / %d\n", consumed.load(), kTotal);
    return 0;
}

int main(int argc, char** argv) {
    const char* mode = argc > 1 ? argv[1] : "buggy";
    if (!std::strcmp(mode, "buggy")) return run<BuggyQueue<int>>();
    if (!std::strcmp(mode, "fixed")) return run<FixedQueue<int>>();
    if (!std::strcmp(mode, "real"))  return run<RealQueue<int>>();
    std::fprintf(stderr, "usage: %s [buggy|fixed|real]\n", argv[0]);
    return 1;
}
