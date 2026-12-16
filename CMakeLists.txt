cmake_minimum_required(VERSION 3.20)
project(MarketReplay VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)
add_library(market_replay src/reference/order_book.cpp src/session/session.cpp)
target_compile_features(market_replay PUBLIC cxx_std_20)
target_include_directories(market_replay PUBLIC include)

add_executable(fifo_demo examples/fifo.cpp)
target_link_libraries(fifo_demo PRIVATE market_replay)

add_executable(session_demo examples/session.cpp)
target_link_libraries(session_demo PRIVATE market_replay)

option(MARKETREPLAY_BUILD_CLI "Build the JSONL command line tool" ON)
if(MARKETREPLAY_BUILD_CLI)
    find_package(nlohmann_json 3.11 QUIET)
    add_executable(marketreplay src/cli/main.cpp src/cli/log.cpp)
    target_link_libraries(marketreplay PRIVATE market_replay)
    if(nlohmann_json_FOUND)
        target_link_libraries(marketreplay PRIVATE nlohmann_json::nlohmann_json)
    else()
        set(json_dir "${CMAKE_CURRENT_BINARY_DIR}/deps")
        file(DOWNLOAD
            https://raw.githubusercontent.com/nlohmann/json/v3.11.3/single_include/nlohmann/json.hpp
            "${json_dir}/nlohmann/json.hpp"
            EXPECTED_HASH SHA256=9bea4c8066ef4a1c206b2be5a36302f8926f7fdc6087af5d20b417d0cf103ea6
            TLS_VERIFY ON TIMEOUT 60)
        target_include_directories(marketreplay SYSTEM PRIVATE "${json_dir}")
    endif()
endif()

include(CTest)
if(BUILD_TESTING)
    if(MARKETREPLAY_BUILD_CLI)
        foreach(case IN ITEMS fifo session generate invalid limits)
            add_test(NAME replay.${case} COMMAND ${CMAKE_COMMAND}
                -Dcli=$<TARGET_FILE:marketreplay> -Dcase=${case}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/replay.cmake)
        endforeach()
    endif()

    add_executable(book_tests tests/book_tests.cpp)
    target_link_libraries(book_tests PRIVATE market_replay)
    foreach(case IN ITEMS fifo non_crossing sweep invalid invariants)
        add_test(NAME reference.${case} COMMAND book_tests ${case})
    endforeach()

    add_executable(session_tests tests/session_tests.cpp)
    target_link_libraries(session_tests PRIVATE market_replay)
    foreach(case IN ITEMS lifecycle queue identities limits deterministic conservation)
        add_test(NAME session.${case} COMMAND session_tests ${case})
    endforeach()
endif()
