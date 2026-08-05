# Simple Makefile alternative to CMake (works with GNU make + a threads-capable
# g++). On this MinGW-w64 box:  mingw32-make
#
# Targets:
#   make            build lob + tests
#   make run        build then run a 100k benchmark
#   make test       build then run the unit tests
#   make tsan       ThreadSanitizer build of the tests (needs a TSan-capable gcc/clang)
#   make clean

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -pthread -Iinclude
LDFLAGS  ?= -pthread

BUILD    := build

APP_SRC   := src/main.cpp src/order_book.cpp
TEST_SRC  := tests/test_main.cpp tests/test_blocking_queue.cpp tests/test_order_book.cpp src/order_book.cpp

APP      := $(BUILD)/lob
TESTS    := $(BUILD)/lob_tests

.PHONY: all run test tsan clean

all: $(APP) $(TESTS)

$(BUILD):
	@mkdir -p $(BUILD)

$(APP): $(APP_SRC) | $(BUILD)
	$(CXX) $(CXXFLAGS) $(APP_SRC) -o $(APP) $(LDFLAGS)

$(TESTS): $(TEST_SRC) | $(BUILD)
	$(CXX) $(CXXFLAGS) -Itests $(TEST_SRC) -o $(TESTS) $(LDFLAGS)

run: $(APP)
	$(APP) --orders 100000 --producers 2

test: $(TESTS)
	$(TESTS)

# ThreadSanitizer is not available on MinGW; use a Linux/clang toolchain.
tsan: CXXFLAGS := -std=c++17 -g -O1 -fsanitize=thread -Wall -Wextra -pthread -Iinclude -Itests
tsan: LDFLAGS  := -pthread -fsanitize=thread
tsan: | $(BUILD)
	$(CXX) $(CXXFLAGS) $(TEST_SRC) -o $(BUILD)/lob_tests_tsan $(LDFLAGS)
	$(BUILD)/lob_tests_tsan

clean:
	rm -rf $(BUILD)
