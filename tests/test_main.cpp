// test_main.cpp — runs all test suites and reports a summary.
#include "test_util.hpp"

void run_blocking_queue_tests();
void run_order_book_tests();

int main() {
    std::printf("== BlockingQueue ==\n");
    run_blocking_queue_tests();
    std::printf("\n== OrderBook ==\n");
    run_order_book_tests();

    std::printf("\n----------------------------------------\n");
    std::printf("checks: %d   failures: %d\n", ::test::checks(), ::test::failures());
    if (::test::failures() == 0) {
        std::printf("ALL TESTS PASSED\n");
        return 0;
    }
    std::printf("SOME TESTS FAILED\n");
    return 1;
}
