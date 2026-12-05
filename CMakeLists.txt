
cmake_minimum_required(VERSION 3.10.0)
project(git-good)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Make sure developers do not run cmake in the main project directory, to keep
# build artifacts from becoming clutter
if (${CMAKE_SOURCE_DIR} STREQUAL ${CMAKE_BINARY_DIR})
    message(FATAL_ERROR "In-source builds not allowed.
    Please make a new directory (called a build directory) and run CMake from there.
    You may need to remove CMakeCache.txt.")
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
find_package(Threads REQUIRED)
find_package(Boost 1.50 REQUIRED COMPONENTS system log log_setup filesystem)
message(STATUS "Boost version: ${Boost_VERSION}")

include_directories(include)

# Nginx config parser (from Assignment 1)
add_library(config_parser src/config_parser.cc)

# CRUD Store library
add_library(crud_store src/file_crud_store.cc)
target_link_libraries(crud_store PUBLIC Boost::system Boost::filesystem)

# Cache store library
add_library(cache_store src/cache_store.cc)
target_link_libraries(cache_store PUBLIC Threads::Threads Boost::system)

# Upstream HTTP client library (A9 caching reverse proxy origin fetch)
add_library(upstream_http_client src/upstream_http_client.cc)
target_link_libraries(upstream_http_client PUBLIC Boost::system Threads::Threads)

# Handler library
add_library(request_handlers
    src/caching_proxy_backend.cc
    src/proxy_http_headers.cc
    src/proxy_origin_fetch.cc
    src/caching_proxy_config.cc
    src/caching_proxy_handler.cc
    src/crud_handler.cc
    src/echo_handler.cc
    src/static_file_handler.cc
    src/not_found_handler.cc
    src/health_handler.cc
    src/handler_factory.cc
    src/request_router.cc
    src/handler_config.cc)

# Boost::log_setup must come before Boost::log (see Assignment 4 hints).
target_link_libraries(request_handlers PUBLIC config_parser crud_store Boost::log_setup Boost::log)

# Server library (shared by the binary and the unit tests so coverage is measured)
add_library(server_lib src/server.cc src/session.cc src/logger.cc)
# Boost::log_setup must come before Boost::log (see Assignment 4 hints).
target_link_libraries(server_lib PUBLIC Threads::Threads Boost::system request_handlers Boost::log_setup Boost::log)

# Web server
add_executable(webserver src/server_main.cc)
target_link_libraries(webserver server_lib config_parser Boost::system Boost::log_setup Boost::log)

# Config parser unit tests
add_executable(config_parser_test tests/config_parser_test.cc)
target_link_libraries(config_parser_test config_parser gtest_main)
gtest_discover_tests(config_parser_test WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tests)

# HTTP session tests
add_executable(session_test tests/session_test.cc)
target_link_libraries(session_test server_lib Boost::system gtest_main)
gtest_discover_tests(session_test PROPERTIES TIMEOUT 10)

# HTTP server unit tests
add_executable(server_test tests/server_test.cc)
target_link_libraries(server_test server_lib Boost::system gtest_main)
gtest_discover_tests(server_test PROPERTIES TIMEOUT 10)

# Echo handler unit tests
add_executable(echo_handler_test tests/echo_handler_test.cc)
target_link_libraries(echo_handler_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(echo_handler_test)

# Static file handler unit tests
add_executable(static_file_handler_test tests/static_file_handler_test.cc)
target_link_libraries(static_file_handler_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(static_file_handler_test)

# Static handler configuration unit tests
add_executable(static_handler_config_test tests/static_handler_config_test.cc)
target_link_libraries(static_handler_config_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(static_handler_config_test)

# Not-found handler unit tests
add_executable(not_found_handler_test tests/not_found_handler_test.cc)
target_link_libraries(not_found_handler_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(not_found_handler_test)

# Health handler unit tests
add_executable(health_handler_test tests/health_handler_test.cc)
target_link_libraries(health_handler_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(health_handler_test)

# FileCrudStore unit tests
add_executable(file_crud_store_test tests/file_crud_store_test.cc)
target_link_libraries(file_crud_store_test PRIVATE crud_store gtest_main)
gtest_discover_tests(file_crud_store_test)

# FakeCrudStore unit tests
add_executable(fake_crud_store_test tests/fake_crud_store_test.cc)
target_link_libraries(fake_crud_store_test PRIVATE crud_store gtest_main)
gtest_discover_tests(fake_crud_store_test)

# Cache store unit tests
add_executable(cache_store_test tests/cache_store_test.cc)
target_link_libraries(cache_store_test PRIVATE cache_store gtest_main)
gtest_discover_tests(cache_store_test)

# CRUD handler unit tests (uses FakeCrudStore, no filesystem access)
add_executable(crud_handler_test tests/crud_handler_test.cc)
target_link_libraries(crud_handler_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(crud_handler_test)

# Request router unit tests
add_executable(request_router_test tests/request_router_test.cc)
target_link_libraries(request_router_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(request_router_test)

# Handler configuration unit tests
add_executable(handler_config_test tests/handler_config_test.cc)
target_link_libraries(handler_config_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(handler_config_test)

# Caching proxy backend unit tests
add_executable(caching_proxy_backend_test tests/caching_proxy_backend_test.cc)
target_link_libraries(caching_proxy_backend_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(caching_proxy_backend_test PROPERTIES TIMEOUT 10)

# Caching proxy request path unit tests
add_executable(caching_proxy_handler_test tests/caching_proxy_handler_test.cc)
target_link_libraries(caching_proxy_handler_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(caching_proxy_handler_test)

# Caching proxy configuration unit tests
add_executable(caching_proxy_config_test tests/caching_proxy_config_test.cc)
target_link_libraries(caching_proxy_config_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(caching_proxy_config_test)

# Upstream HTTP client unit tests (A9 origin fetch, mock origin server)
add_executable(upstream_http_client_test tests/upstream_http_client_test.cc)
target_link_libraries(upstream_http_client_test PRIVATE upstream_http_client gtest_main Threads::Threads)
gtest_discover_tests(upstream_http_client_test PROPERTIES TIMEOUT 30)

# Upstream proxy integration test (handler + client + mock origin)
add_executable(upstream_proxy_integration_test tests/upstream_proxy_integration_test.cc)
target_link_libraries(upstream_proxy_integration_test PRIVATE request_handlers upstream_http_client gtest_main Threads::Threads)
gtest_discover_tests(upstream_proxy_integration_test PROPERTIES TIMEOUT 30)

# Handler factory unit tests
add_executable(handler_factory_test tests/handler_factory_test.cc)
target_link_libraries(handler_factory_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(handler_factory_test)

# Logger unit tests
add_executable(logger_test tests/logger_test.cc)
target_link_libraries(logger_test server_lib gtest_main)
gtest_discover_tests(logger_test PROPERTIES TIMEOUT 10)

# Integration test (starts the real server and checks the echo over a socket)
add_test(NAME integration_test
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration_test.sh $<TARGET_FILE:webserver>)
set_tests_properties(integration_test PROPERTIES TIMEOUT 60)

# Routing integration test (real HTTP requests with configured locations)
add_test(NAME routing_integration_test
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/routing_integration_test.sh
            $<TARGET_FILE:webserver>)
set_tests_properties(routing_integration_test PROPERTIES TIMEOUT 30)

# Static file integration test (real HTTP requests for files, MIME types, 404s)
add_test(NAME static_file_integration_test
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/static_file_integration_test.sh
            $<TARGET_FILE:webserver>)
set_tests_properties(static_file_integration_test PROPERTIES TIMEOUT 30)

# Server lifecycle integration test (startup failures, port conflicts,
# graceful shutdown on SIGTERM/SIGINT, survival after bad clients)
add_test(NAME server_lifecycle_integration_test
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/server_lifecycle_integration_test.sh
            $<TARGET_FILE:webserver>)
set_tests_properties(server_lifecycle_integration_test PROPERTIES TIMEOUT 60)

# CRUD integration test (create, retrieve, delete, then confirm the record
# is gone, against the real server and a temporary data_path)
add_test(NAME crud_integration_test
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/crud_integration_test.sh
            $<TARGET_FILE:webserver>)
set_tests_properties(crud_integration_test PROPERTIES TIMEOUT 30)

# Code coverage: cmake -DCMAKE_BUILD_TYPE=Coverage .. && make coverage
include(cmake/CodeCoverageReportConfig.cmake)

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

# Create a config with a valid port and location but no "/" route.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/no_root_location.conf"
     "port 8080;\nlocation /echo {\n  handler echo;\n}\n")

add_test(
    NAME WebserverMissingRootLocation
    COMMAND $<TARGET_FILE:webserver>
            "${CMAKE_CURRENT_BINARY_DIR}/no_root_location.conf"
)
set_tests_properties(WebserverMissingRootLocation PROPERTIES WILL_FAIL TRUE)

# Cache policy library
add_library(cache_policy src/cache_policy.cc)
target_link_libraries(cache_policy PUBLIC Boost::system)

# Cache policy unit tests
add_executable(cache_policy_test tests/cache_policy_test.cc)
target_link_libraries(cache_policy_test PRIVATE cache_policy gtest_main)
gtest_discover_tests(cache_policy_test)

# Cache freshness library
add_library(cache_freshness src/cache_freshness.cc)
target_link_libraries(cache_freshness PUBLIC cache_store)

target_link_libraries(request_handlers PUBLIC cache_freshness cache_policy)

# Cache freshness unit tests
add_executable(cache_freshness_test tests/cache_freshness_test.cc)
target_link_libraries(cache_freshness_test PRIVATE cache_freshness gtest_main)
gtest_discover_tests(cache_freshness_test)

generate_coverage_report(
    TARGETS webserver server_lib config_parser request_handlers crud_store cache_store cache_policy cache_freshness
    TESTS caching_proxy_backend_test caching_proxy_handler_test caching_proxy_config_test cache_freshness_test cache_policy_test cache_store_test config_parser_test file_crud_store_test fake_crud_store_test crud_handler_test session_test server_test echo_handler_test static_file_handler_test static_handler_config_test not_found_handler_test health_handler_test request_router_test handler_config_test handler_factory_test logger_test)