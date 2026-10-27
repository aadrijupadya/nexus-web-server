
cmake_minimum_required(VERSION 3.10.0)
project(git-good)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Make sure developers do not run cmake in the main project directory, to keep
# build artifacts from becoming clutter
if (${CMAKE_SOURCE_DIR} STREQUAL ${CMAKE_BINARY_DIR})
    message(FATAL_ERROR "In-source builds not allowed.
    Please make a new directory (called a build directory) and run CMake from there.
    You may need to remove CMakeCache.txt." )
endif()

# Turn on debug builds if we are building in a devel shell
if (CMAKE_BUILD_TYPE STREQUAL "" AND "$ENV{DEVEL_SHELL}" STREQUAL "1")
    message(STATUS "Setting debug build type by default in devel shell")
    set(CMAKE_BUILD_TYPE Debug)
endif()

# Output binaries to a sub directory "bin"
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# Enable cmake testing
include(CTest)
enable_testing()

# Enable GoogleTest
include(GoogleTest)
add_subdirectory(/usr/src/googletest googletest)

# Enable Boost
# Use static libraries so binaries can be deployed without a full boost install
set(Boost_USE_STATIC_LIBS ON)
find_package(Boost 1.50 REQUIRED COMPONENTS system)
message(STATUS "Boost version: ${Boost_VERSION}")

include_directories(include)

# Nginx config parser (from Assignment 1)
add_library(config_parser src/config_parser.cc)

# Handler library
add_library(request_handlers src/echo_handler.cc)

# Server library (shared by the binary and the unit tests so coverage is measured)
add_library(server_lib src/server.cc src/session.cc)
target_link_libraries(server_lib PUBLIC Boost::system request_handlers)

# Web server
add_executable(webserver src/server_main.cc)
target_link_libraries(webserver server_lib config_parser Boost::system)

# Config parser unit tests
add_executable(config_parser_test tests/config_parser_test.cc)
target_link_libraries(config_parser_test config_parser gtest_main)

gtest_discover_tests(config_parser_test WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tests)

# HTTP session tests
add_executable(session_test tests/session_test.cc)
target_link_libraries(session_test server_lib Boost::system gtest_main)
gtest_discover_tests(session_test PROPERTIES TIMEOUT 10)

#HTTP server unit tests
add_executable(server_test tests/server_test.cc)
target_link_libraries(server_test server_lib Boost::system gtest_main)
gtest_discover_tests(server_test PROPERTIES TIMEOUT 10)

# Echo handler unit tests
add_executable(echo_handler_test tests/echo_handler_test.cc)
target_link_libraries(echo_handler_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(echo_handler_test)

# Integration test (starts the real server and checks the echo over a socket)
add_test(NAME integration_test
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration_test.sh $<TARGET_FILE:webserver>)
set_tests_properties(integration_test PROPERTIES TIMEOUT 60)

# Code coverage: cmake -DCMAKE_BUILD_TYPE=Coverage .. && make coverage
include(cmake/CodeCoverageReportConfig.cmake)
generate_coverage_report(
    TARGETS webserver server_lib config_parser
    TESTS config_parser_test session_test server_test)

# Webserver startup validation tests.
# These exercise error-handling paths in server_main.cc.
add_test(
    NAME WebserverMissingArguments
    COMMAND $<TARGET_FILE:webserver>
)
set_tests_properties(WebserverMissingArguments PROPERTIES WILL_FAIL TRUE)

add_test(
    NAME WebserverMissingConfig
    COMMAND $<TARGET_FILE:webserver> nonexistent_config_file
)
set_tests_properties(WebserverMissingConfig PROPERTIES WILL_FAIL TRUE)

# Create an invalid-port config file at CMake configuration time.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/invalid_port.conf" "port 0;\n")

add_test(
    NAME WebserverInvalidPort
    COMMAND $<TARGET_FILE:webserver>
            "${CMAKE_CURRENT_BINARY_DIR}/invalid_port.conf"
)
set_tests_properties(WebserverInvalidPort PROPERTIES WILL_FAIL TRUE)
