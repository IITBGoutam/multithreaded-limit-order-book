# Multithreaded Limit Order Book (C++17)

A single-symbol limit order book matching engine with a **producer–consumer**
architecture: one or more producer threads generate simulated orders, a
**bounded blocking queue** (built from scratch with `std::mutex` +
`std::condition_variable`) hands them to a single **matcher thread** that
maintains **price-time priority** and executes trades. Includes a latency
benchmarking harness reporting p50/p99/p999.

This is deliberately **mutex/condition-variable based, not lock-free** — the goal
is a correct, well-understood concurrent design you can explain line by line.

```
   [Producer 1] ..\
                    >-- [BlockingQueue<Order>] --> [Matcher -> OrderBook -> Trades]
   [Producer N] ../
```

## Layout

| Path | What it is |
|------|-----------|
| `include/types.hpp`         | Price/Qty/OrderId, `Side`, `MsgType`, `steady_clock` aliases |
| `include/order.hpp`         | `Order` (queue message) and `Trade` structs |
| `include/blocking_queue.hpp`| **The core piece** — bounded blocking queue, mutex + 2 condvars |
| `include/order_book.hpp` / `src/order_book.cpp` | Price-time-priority matching engine, O(1) cancel |
| `include/latency.hpp`       | Per-order latency samples → percentiles |
| `include/producer.hpp`      | Seeded, deterministic random order generator |
| `src/main.cpp`              | CLI driver: wires threads, runs benchmark, reports |
| `tests/`                    | Assert-based unit tests (queue + book) |
| `docs/WRITEUP.md`           | Half-page synchronization design + the bug study |

## Build

### Option A — CMake (portable)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure   # run unit tests
./build/lob --orders 100000 --producers 2     # run benchmark
```

### Option B — Make

```bash
make            # builds build/lob and build/lob_tests
make test       # run unit tests
make run        # 100k-order benchmark
```

### Option C — Windows without CMake

`.\build.ps1` (or `.\build.ps1 -Run`). It auto-selects a threads-capable
compiler.

> **Toolchain note.** You need a g++ with the **posix** thread model (MinGW-w64),
> or clang/MSVC. The classic *MinGW.org* g++ (`C:\MinGW`, win32 thread model)
> does **not** provide `std::thread`/`std::mutex` and will not compile this. On
> the dev machine the working compiler is `C:\mingw64\bin\g++.exe`
> (MinGW-w64 GCC 7.3.0, posix threads).

## Run options

```
--orders N        total messages to generate      (default 100000)
--producers P     number of producer threads       (default 2)
--capacity C      bounded queue capacity           (default 1024)
--seed S          RNG seed                          (default 42)
--replay          deterministic mode: 1 producer, fixed order
--drop            drop messages when queue is full  (default: block)
--mid / --stddev / --buy-ratio / --cancel-prob / --market-prob
```

## Correctness

`make test` (14 cases, ~200k assertions):

- **BlockingQueue**: FIFO; close drains-then-stops; bounded `try_push`; and a
  **4-producer / 1-consumer stress test asserting every one of 100k items is
  consumed exactly once** — no loss, no duplication.
- **OrderBook**: no-cross resting, exact match, partial fills (both directions),
  **FIFO time priority within a level**, **best-price priority across levels**,
  cancel / double-cancel / unknown-id, cancel-prevents-match, market-order
  sweep, market on empty book.

### Deterministic replay

`--replay` runs a single producer over a seeded order stream and prints an
FNV-1a hash of the whole trade log. Same `--seed`/`--orders` ⇒ identical hash,
verified:

```
$ ./build/lob --replay --orders 100000 --seed 7   # -> 0x53f29efb03f7aca4
$ ./build/lob --replay --orders 100000 --seed 7   # -> 0x53f29efb03f7aca4
```

(Multi-producer *live* mode is intentionally non-deterministic: thread
interleaving on the shared queue is not reproducible. Determinism is provided by
the single-ordering replay path — see the writeup.)

## Latency results

Measured **end-to-end**: each order is timestamped at producer hand-off
(`created`) and again when the matcher finishes processing it; latency =
`processed − created`, so it **includes queue dwell time** (honest back-pressure,
not just match cost). Clock is `steady_clock` (monotonic — see writeup for why
that beats `system_clock` for intervals).

Machine: Windows 11, MinGW-w64 GCC 7.3.0, `-O2`. Your numbers will differ.

**Headline — 1,000,000 orders, 2 producers, queue capacity 256:**

| metric | value |
|--------|-------|
| throughput | ~276k msg/s |
| trades executed | 734,999 |
| p50 | 0.78 ms |
| p99 | 3.15 ms |
| p999 | 12.9 ms |
| max | 35.9 ms |

**Capacity / producer sweep (200k orders) — the tradeoff:**

| producers | capacity | throughput | p50 | p99 | p999 |
|:---:|:---:|:---:|:---:|:---:|:---:|
| 1 | 1024  | **707k/s** | 1.34 ms | 3.55 ms | 7.97 ms |
| 2 | 1024  | 340k/s | 2.98 ms | 4.55 ms | 8.81 ms |
| 4 | 64    | 107k/s | 0.56 ms | 1.11 ms | 2.14 ms |
| 4 | 16384 | 132k/s | **129 ms** | 142 ms | 143 ms |

Two effects worth being able to explain:

1. **Bigger queue ⇒ *worse* latency, not better throughput** (classic
   "bufferbloat"). Once the single matcher is saturated, a larger buffer just
   lets a deeper backlog accumulate; each order then waits longer. `cap=64`
   gives sub-millisecond p50; `cap=16384` gives a 129 ms p50 at essentially the
   same throughput. **Queue capacity is a latency knob, not a throughput knob**,
   as long as the consumer is the bottleneck.
2. **More producers ⇒ lower throughput here.** The consumer is the bottleneck;
   extra producers only add contention on the single queue mutex and more
   context switching, so 1 producer (707k/s, near-SPSC) beats 2 (340k/s).

## Deliverables map (per requirement doc)

- ✅ C++17, CMake build (+ Make + PowerShell script)
- ✅ From-scratch bounded blocking queue (mutex + 2 condvars, predicate loops)
- ✅ Price-time-priority matching, partial fills, cancel via ID→location index
- ✅ ≥2 producers, single matcher, clean shutdown (drain-then-exit)
- ✅ Latency p50/p99/p999/max over ≥100k orders (shown: up to 1M)
- ✅ Deterministic replay (seeded, hash-verified)
- ✅ Unit tests with known sequences → known trades
- ✅ Writeup: `docs/WRITEUP.md`

Out of scope for v1 (per doc): lock-free queue, multi-symbol, networking,
persistence, GUI.
