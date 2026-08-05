// blocking_queue.hpp — bounded, thread-safe, blocking queue built from scratch
// with std::mutex + std::condition_variable. This is the one piece you must be
// able to explain line by line, so the reasoning is spelled out in comments.
//
// Why bounded?
//   An unbounded queue lets fast producers race ahead of a slower consumer and
//   grow memory without limit; latency then measures queue backlog, not the
//   matcher. A bounded queue applies back-pressure: producers block when it is
//   full, so the system self-throttles to the consumer's real throughput.
//
// Why two condition variables?
//   Two distinct wait conditions exist: "not full" (producers wait on it) and
//   "not empty" (the consumer waits on it). Using one condvar for both works but
//   forces notify_all and wakes threads that cannot make progress. Two condvars
//   let us notify_one precisely: a pop frees a slot -> wake exactly one producer;
//   a push adds an item -> wake exactly one consumer. Fewer spurious wakeups,
//   less contention.
//
// Why the while-loop predicate (not an if)?
//   condition_variable::wait can return spuriously (no notify happened) and can
//   also return when the condition is no longer true because another thread got
//   the lock first. Re-checking the predicate in a while-loop is the only correct
//   pattern; an `if` would let a thread proceed on a false predicate and corrupt
//   the queue. The predicate-taking overload of wait() is exactly this loop.
#pragma once

#include <mutex>
#include <condition_variable>
#include <deque>
#include <cstddef>

namespace lob {

template <class T>
class BlockingQueue {
public:
    explicit BlockingQueue(std::size_t capacity)
        : capacity_(capacity == 0 ? 1 : capacity) {}

    BlockingQueue(const BlockingQueue&)            = delete;
    BlockingQueue& operator=(const BlockingQueue&) = delete;

    // Blocking push. Waits until a slot is free or the queue is closed.
    // Returns false if the queue was closed before the item could be enqueued.
    bool push(T item) {
        std::unique_lock<std::mutex> lock(mtx_);
        not_full_.wait(lock, [this] { return q_.size() < capacity_ || closed_; });
        if (closed_) return false;
        q_.push_back(std::move(item));
        // Wake one waiting consumer; the lock is still held here, but the woken
        // thread simply re-blocks on the mutex until we release it — correct,
        // and notifying under the lock avoids a lost-wakeup window.
        not_empty_.notify_one();
        return true;
    }

    // Non-blocking push used by the "drop when full" policy. Returns false
    // immediately if the queue is full or closed (the item is dropped).
    bool try_push(T item) {
        std::unique_lock<std::mutex> lock(mtx_);
        if (closed_ || q_.size() >= capacity_) return false;
        q_.push_back(std::move(item));
        not_empty_.notify_one();
        return true;
    }

    // Blocking pop. Waits until an item is available. Returns false only when the
    // queue is both closed AND drained — that is the consumer's signal to stop.
    // This ordering (drain then stop) guarantees no enqueued order is lost on
    // shutdown.
    bool pop(T& out) {
        std::unique_lock<std::mutex> lock(mtx_);
        not_empty_.wait(lock, [this] { return !q_.empty() || closed_; });
        if (q_.empty()) return false;           // implies closed_ -> fully drained
        out = std::move(q_.front());
        q_.pop_front();
        not_full_.notify_one();                 // a slot opened up
        return true;
    }

    // Closing wakes everyone so no thread waits forever. Producers blocked in
    // push() return false; the consumer drains remaining items then gets false.
    void close() {
        {
            std::lock_guard<std::mutex> lock(mtx_);
            closed_ = true;
        }
        not_empty_.notify_all();
        not_full_.notify_all();
    }

    std::size_t size() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return q_.size();
    }

    std::size_t capacity() const { return capacity_; }

private:
    mutable std::mutex      mtx_;
    std::condition_variable not_full_;   // producers wait here
    std::condition_variable not_empty_;  // consumer waits here
    std::deque<T>           q_;
    std::size_t             capacity_;
    bool                    closed_ = false;
};

} // namespace lob
