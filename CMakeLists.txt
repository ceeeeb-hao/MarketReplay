cmake_minimum_required(VERSION 3.20)
project(MarketReplay VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)
add_library(market_replay src/reference/order_book.cpp)
target_compile_features(market_replay PUBLIC cxx_std_20)
target_include_directories(market_replay PUBLIC include)

add_executable(fifo_demo examples/fifo.cpp)
target_link_libraries(fifo_demo PRIVATE market_replay)

include(CTest)
if(BUILD_TESTING)
    add_executable(book_tests tests/book_tests.cpp)
    target_link_libraries(book_tests PRIVATE market_replay)
    foreach(case IN ITEMS fifo non_crossing sweep invalid invariants)
        add_test(NAME reference.${case} COMMAND book_tests ${case})
    endforeach()
endif()
