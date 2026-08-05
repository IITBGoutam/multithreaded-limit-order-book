# Project Requirement Doc: Multithreaded Limit Order Book (C++)

## 1. Overview
A single-symbol limit order book engine in C++ with a producer-consumer architecture: one or more producer threads generate simulated market orders, a bounded thread-safe queue passes them to a matcher thread, and the matcher maintains price-time priority and executes trades. Includes a latency benchmarking harness.

Scope is intentionally mutex/condition-variable based, not lock-free. Goal is a correct, well-understood, defensible concurrent C++ project — not a lock-free showcase.

## 2. Goals
- Demonstrate correct concurrent producer-consumer design in C++ (mutex, condition_variable, RAII locking).
- Implement a real matching algorithm (price-time priority limit order book), not a toy queue.
- Produce real latency numbers (p50/p99/p999) under load, not hand-wavy claims.
- Every design decision must be one you can explain and defend without notes.

## 3. Non-Goals (explicitly out of scope for v1)
- Lock-free / atomics-based queue (`std::atomic`, CAS, memory ordering) — deliberately deferred to a private stretch phase, not resume-claimed until independently verified.
- Multi-symbol / multi-book support.
- Networking / real exchange protocol (FIX, ITCH, etc.).
- Persistence or crash recovery.
- GUI.

## 4. Functional Requirements

### 4.1 Order types
- Limit order: buy/sell, price, quantity, order ID, timestamp.
- Cancel order: by order ID.
- (Stretch) Market order: matches immediately against best available price.

### 4.2 Order book
- Maintain separate bid and ask sides, each sorted by price-time priority (best price first, FIFO within a price level).
- Suggested structure: `std::map<Price, std::deque<Order>, Comparator>` for each side (bids descending, asks ascending).
- On new order: attempt to match against opposite side; unmatched remainder rests in the book.
- On cancel: remove order by ID in O(log n) or better (maintain an ID → location index).

### 4.3 Matching engine
- Runs on a single consumer thread (avoids needing to lock the book itself — only the queue is shared).
- Pulls orders off the queue, applies to book, records trades (price, quantity, buy order ID, sell order ID, timestamp) to an in-memory trade log.

### 4.4 Producer(s)
- One or more threads generating randomized orders (configurable order rate, price distribution around a mid-price, buy/sell ratio) and pushing to the queue.
- Support at least 2 concurrent producers to exercise real multi-producer contention on the queue.

### 4.5 Thread-safe queue
- Bounded blocking queue: `std::mutex` + `std::condition_variable` (one for not-empty, one for not-full, or a single condvar with a predicate).
- Producers block (or configurable: drop) when full; consumer blocks when empty.
- Must be implemented from scratch — do not use a library queue. This is the core piece you need to be able to explain line by line.

### 4.6 Latency benchmarking
- Timestamp each order at creation (producer) and at fully-processed (post-match, consumer).
- Compute end-to-end latency per order; report p50/p99/p999 and max over a run of at least 100k orders.
- Use `std::chrono::high_resolution_clock` (or `steady_clock`); note in writeup why `steady_clock` is more correct for interval measurement than `system_clock`.

## 5. Non-Functional Requirements
- Correctness over performance for v1: no lost orders, no double-matches, no deadlocks, no torn reads.
- Deterministic replay mode: ability to re-run the exact same sequence of orders (fixed RNG seed) for debugging and to verify identical trade output across runs.
- Clean shutdown: producers signal completion, consumer drains queue and exits without hanging.

## 6. Architecture Sketch

```
[Producer thread 1] --\
                        > [bounded blocking queue] --> [Consumer/Matcher thread] --> [Order Book] --> [Trade Log]
[Producer thread 2] --/
```

- `Order` struct: id, side, price, qty, timestamp.
- `BlockingQueue<Order>`: push()/pop(), mutex + 2 condvars, bounded capacity.
- `OrderBook`: addOrder(), cancelOrder(), internal bid/ask maps, matching logic.
- `Trade` struct + trade log vector (mutex-protected if multiple consumers ever added — not needed for v1 single consumer).
- `LatencyRecorder`: collects (creation_ts, processed_ts) pairs, computes percentiles at the end.

## 7. Milestones (suggested day-by-day)

**Day 1 (build with Claude Code):**
- Order struct, BlockingQueue implementation, single producer + single consumer wired up end to end (no matching logic yet, just pass-through).
- Verify no deadlocks/hangs with a small run (1000 orders).

**Day 2:**
- Implement OrderBook matching logic (price-time priority, partial fills).
- Unit tests: known order sequences with known expected trades.

**Day 3:**
- Add multi-producer support, latency instrumentation, percentile reporting.
- Run at 100k+ orders, capture baseline numbers.

**Days 4+ (study/understanding phase, 1-2 weeks):**
- Read every line of your own BlockingQueue and explain: why two condvars (or one + predicate)? What happens if you signal instead of broadcast? What's a spurious wakeup and does your predicate loop handle it?
- Deliberately introduce a bug (e.g., remove the predicate loop, use `if` instead of `while` on the condvar wait) and reproduce a hang or race — then fix it and explain why.
- Stress test with ThreadSanitizer (`-fsanitize=thread`) to confirm no data races; fix anything it flags.
- Vary queue capacity and producer count; explain the throughput/latency tradeoff you observe.
- (Optional stretch, only if comfortable) Prototype a lock-free SPSC version of the queue separately, compare latency, but do not put it on the resume until you can defend memory ordering choices unprompted.

## 8. Deliverables
- Source code (C++17 or later), CMake build.
- README with build/run instructions and a summary of latency results (numbers, not just claims).
- Short writeup (half page) explaining the synchronization design and one bug you found and fixed during the study phase — this becomes your interview talking point.

## 9. Resume-Safe Talking Points (only claim what's true)
- "Built a multithreaded limit order book in C++ with a mutex/condition-variable producer-consumer queue; benchmarked matching latency at p50/p99/p999 under multi-producer load."
- Be ready to explain: why a bounded queue, predicate-loop vs spurious wakeups, why matching runs single-threaded (avoids locking the book itself), and your actual latency numbers.
- Do not claim lock-free/atomics work unless the stretch phase was done and independently verified.

## 10. Tools
- Language: C++17+, CMake.
- Testing: Catch2 or plain assert-based tests.
- Debugging/verification: ThreadSanitizer, gdb.
- Optional: Google Benchmark for cleaner percentile reporting.