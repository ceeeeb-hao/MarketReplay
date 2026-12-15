cmake_minimum_required(VERSION 3.20)
project(MarketReplay VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)
add_library(market_replay src/reference/order_book.cpp)
target_compile_features(market_replay PUBLIC cxx_std_20)
target_include_directories(market_replay PUBLIC include)

include(CTest)
if(BUILD_TESTING)
    add_executable(book_tests tests/book_tests.cpp)
    target_link_libraries(book_tests PRIVATE market_replay)
    add_test(NAME reference_book COMMAND book_tests)
endif()
