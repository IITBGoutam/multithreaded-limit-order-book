# Synchronization design & one bug found during the study phase

## The synchronization design (and why)

**One shared resource, one lock domain.** The only state shared between threads
is the bounded queue. The order book, the trade log, and the latency recorder are
touched by exactly one thread — the matcher — so they need no locking at all.
This is the central design decision: by making matching single-threaded, I trade
a small amount of parallelism for the elimination of every lock around the book's
`std::map`/`std::list` structures, and with it a whole class of data races. It is
also why the project is honestly describable as concurrent without being
lock-free.

**Bounded blocking queue, mutex + two condition variables.** Producers and the
consumer wait on two *different* conditions — "not full" and "not empty" — so I
use two condition variables. A `push` that adds an item calls
`not_empty_.notify_one()`; a `pop` that frees a slot calls
`not_full_.notify_one()`. Because each condvar has exactly one class of waiter,
`notify_one` always wakes a thread that can make progress — no thundering herd,
minimal wakeups.

**Predicate while-loops, always.** Every wait is
`cv.wait(lock, [&]{ return predicate; })`, which is a `while (!predicate)
cv.wait(lock);`. This is mandatory for two independent reasons: (1) `wait` may
return *spuriously* with no matching notify; (2) even after a real notify, a
different thread may reacquire the mutex first and invalidate the condition
(a "stolen wakeup"). An `if` would let a thread proceed on a false predicate and,
for example, pop from an empty queue. The loop re-checks under the lock and is
the only correct pattern.

**Back-pressure over unbounded buffering.** A bounded queue makes fast producers
block when the consumer falls behind, so the system self-throttles to the
matcher's real throughput instead of growing memory without limit. The
consequence — measured — is that end-to-end latency is dominated by queue dwell
time, and queue *capacity is a latency knob, not a throughput knob* once the
consumer is saturated (README sweep: `cap=64` → 0.56 ms p50, `cap=16384` →
129 ms p50, at similar throughput).

**Clean shutdown, no lost orders.** Producers finish and join; then main calls
`queue.close()`, which sets a flag and broadcasts on both condvars. `pop` is
written to return `false` only when the queue is *both closed and empty*, so the
consumer drains every remaining order before exiting — shutdown never drops work
and never hangs.

**Deterministic replay.** `--replay` feeds a single producer over a seeded order
stream and prints an FNV-1a hash of the full trade log; identical seed ⇒
identical hash (verified). Multi-producer *live* runs are deliberately not
reproducible: interleaving on the shared queue is nondeterministic, so
determinism is provided by the single-ordering path rather than pretended for the
concurrent one.

**`steady_clock`, not `system_clock`.** Latency is an interval, `processed −
created`. `steady_clock` is monotonic; `system_clock` can jump backward (NTP
correction, manual clock change), which would produce negative or absurd
intervals. Monotonicity is exactly the property an interval measurement needs.

## One bug I found and fixed

My first queue used a **single** condition variable for both conditions, woken
with `notify_one()`. It passed casual single-producer testing and then
**deadlocked** under multi-producer load with a small capacity.

**Reproduced** (`experiments/bug_single_condvar.cpp`, 4 producers, capacity 1,
watchdog abort): the buggy version consistently wedges almost immediately —

```
buggy (1 condvar + notify_one):  HANG DETECTED (consumed 2 / 20000)
fixed (1 condvar + notify_all):  completed OK: consumed 20000 / 20000
real  (2 condvars + notify_one): completed OK: consumed 20000 / 20000
```

**Root cause — a lost wakeup.** With one condvar, `notify_one` wakes *some* one
waiter, not necessarily one that can proceed. A producer finishing a `push`
freed... nothing for another producer, but its single `notify_one` could wake a
second *producer*, which re-checks "is there space?", finds the queue still full,
and goes back to sleep. The wakeup that the *consumer* needed was consumed by the
wrong kind of waiter and lost. All threads end up asleep — deadlock. The
predicate loop is correct here and does not save you; the defect is *which*
condvar/notify is used, not the wait pattern.

**Fix and why the final one is better.** `notify_all` on the single condvar fixes
correctness (everyone wakes, the wrong kind re-sleeps) — the experiment confirms
it completes — but it wakes threads that cannot make progress on every state
change, a thundering herd that is measurably slow at high contention. The real
queue instead uses **two condvars**, so a `push` only ever targets a consumer and
a `pop` only ever targets a producer: `notify_one` is now always correct *and*
wakes no one who has to go back to sleep. Correct and efficient.

**What I can now explain unprompted:** why two condvars beat one; why the fix is
about wakeup targeting, not the (already-correct) predicate loop; what a spurious
vs. stolen wakeup is and why the `while` handles both; and why a bigger buffer
made latency worse instead of better.
