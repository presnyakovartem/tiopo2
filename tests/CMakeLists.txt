# Explicit/local sources take precedence, avoiding a mixture of a partial
# installed GTest package and GoogleMock built against a different GTest.
set(DENTOBASE_GTEST_SOURCE_DIR "" CACHE PATH "Local GoogleTest source directory")
if(NOT DENTOBASE_GTEST_SOURCE_DIR AND FETCHCONTENT_SOURCE_DIR_GOOGLETEST)
    set(DENTOBASE_GTEST_SOURCE_DIR "${FETCHCONTENT_SOURCE_DIR_GOOGLETEST}")
endif()
if(NOT DENTOBASE_GTEST_SOURCE_DIR)
    find_path(DENTOBASE_LOCAL_GTEST_ROOT googlemock/CMakeLists.txt
        PATHS "${PROJECT_SOURCE_DIR}/third_party/googletest" /usr/src/googletest
        NO_DEFAULT_PATH)
    if(DENTOBASE_LOCAL_GTEST_ROOT)
        set(DENTOBASE_GTEST_SOURCE_DIR "${DENTOBASE_LOCAL_GTEST_ROOT}")
    endif()
endif()
if(DENTOBASE_GTEST_SOURCE_DIR)
    if(NOT EXISTS "${DENTOBASE_GTEST_SOURCE_DIR}/googlemock/CMakeLists.txt")
        message(FATAL_ERROR "GoogleTest/GoogleMock sources not found: ${DENTOBASE_GTEST_SOURCE_DIR}")
    endif()
    add_subdirectory("${DENTOBASE_GTEST_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/googletest")
else()
    find_package(GTest CONFIG QUIET)
    if(TARGET GTest::gmock_main)
        # Complete installed framework: no downloads required.
    elseif(TARGET GTest::gtest)
        message(FATAL_ERROR "Installed GTest has no GoogleMock. Install libgmock-dev or specify DENTOBASE_GTEST_SOURCE_DIR.")
    elseif(DENTOBASE_OFFLINE)
        message(FATAL_ERROR "Offline build needs installed GoogleTest/GoogleMock or -DDENTOBASE_GTEST_SOURCE_DIR=/path/to/googletest")
    else()
        include(FetchContent)
        FetchContent_Declare(googletest
            URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip)
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(googletest)
    endif()
endif()

file(GLOB_RECURSE DENTOBASE_UNIT_SOURCES CONFIGURE_DEPENDS "unit/*.cpp")
find_package(SQLite3 REQUIRED)
add_executable(dentobase_tests ${DENTOBASE_UNIT_SOURCES})
target_link_libraries(dentobase_tests PRIVATE SQLite::SQLite3)

function(dentobase_configure_test_target target)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(${target} PRIVATE
        dentobase_business dentobase_data_access dentobase_cache
        dentobase_config dentobase_logging GTest::gmock_main)
endfunction()
dentobase_configure_test_target(dentobase_tests)

# One registration = one GoogleTest process for the entire unit suite.
add_test(NAME dentobase_unit COMMAND dentobase_tests --gtest_shuffle)
set_tests_properties(dentobase_unit PROPERTIES LABELS "unit;offline")

if(DENTOBASE_BUILD_INTEGRATION_TESTS)
    file(GLOB DENTOBASE_INTEGRATION_SOURCES CONFIGURE_DEPENDS
        "integration/*Test.cpp" "integration/*IT.cpp")
    add_executable(dentobase_integration_tests ${DENTOBASE_INTEGRATION_SOURCES})
    dentobase_configure_test_target(dentobase_integration_tests)
    add_test(NAME dentobase_integration COMMAND dentobase_integration_tests --gtest_shuffle)
    set_tests_properties(dentobase_integration PROPERTIES
        LABELS "integration" ENVIRONMENT "DENTOBASE_INTEGRATION=1" RUN_SERIAL TRUE)

endif()

option(DENTOBASE_BUILD_E2E_TESTS "Build the independent HTTP black-box test client" OFF)
if(DENTOBASE_BUILD_E2E_TESTS)
    pkg_check_modules(DENTOBASE_E2E_HTTP REQUIRED IMPORTED_TARGET cpp-httplib)
    find_package(nlohmann_json REQUIRED)
    file(GLOB DENTOBASE_E2E_SOURCES CONFIGURE_DEPENDS "e2e/*E2ETest.cpp")
    add_executable(dentobase_e2e_tests ${DENTOBASE_E2E_SOURCES})
    set_property(TARGET dentobase_e2e_tests PROPERTY INCLUDE_DIRECTORIES "")
    # Deliberately exclude every DentoBase, PostgreSQL and Redis target: this
    # executable knows only the public HTTP contract of a separate process.
    target_link_libraries(dentobase_e2e_tests PRIVATE
        GTest::gtest_main PkgConfig::DENTOBASE_E2E_HTTP nlohmann_json::nlohmann_json)
    add_test(NAME dentobase_e2e COMMAND dentobase_e2e_tests --gtest_shuffle)
    set_tests_properties(dentobase_e2e PROPERTIES
        LABELS "e2e" RUN_SERIAL TRUE)
endif()
