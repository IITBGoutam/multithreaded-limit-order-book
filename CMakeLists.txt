cmake_minimum_required(VERSION 3.10)
project(limit_order_book CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Threads REQUIRED)

include_directories(${CMAKE_CURRENT_SOURCE_DIR}/include)

# --- library: the order book (the rest is header-only) -----------------------
add_library(orderbook STATIC src/order_book.cpp)
target_link_libraries(orderbook PUBLIC Threads::Threads)

# --- main benchmark driver ---------------------------------------------------
add_executable(lob src/main.cpp)
target_link_libraries(lob PRIVATE orderbook Threads::Threads)

# --- tests -------------------------------------------------------------------
enable_testing()
add_executable(lob_tests
    tests/test_main.cpp
    tests/test_blocking_queue.cpp
    tests/test_order_book.cpp)
target_link_libraries(lob_tests PRIVATE orderbook Threads::Threads)
add_test(NAME lob_tests COMMAND lob_tests)

# Optional ThreadSanitizer build:  cmake -DENABLE_TSAN=ON ..
option(ENABLE_TSAN "Build with ThreadSanitizer" OFF)
if(ENABLE_TSAN)
    add_compile_options(-fsanitize=thread -g -O1)
    add_link_options(-fsanitize=thread)
endif()
