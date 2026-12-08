find_package(GTest CONFIG REQUIRED)
include(GoogleTest)

# The public header must compile as C11 and the library must link into a C program.
add_executable(tstore_c_abi_test unit/c_abi_test.c)
target_link_libraries(tstore_c_abi_test PRIVATE tstore tstore_warnings)

add_test(NAME tstore_c_abi_test COMMAND tstore_c_abi_test)
set_tests_properties(tstore_c_abi_test PROPERTIES LABELS "unit")

# The C ABI layer: exported stubs, error reporting, struct_size and handles.
# Tests internal headers too, so it sees src/ like the library does.
add_executable(tstore_capi_tests unit/capi_test.cpp)
target_include_directories(tstore_capi_tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(tstore_capi_tests PRIVATE tstore tstore_warnings GTest::gtest_main)

# PRE_TEST lists the tests when ctest runs rather than at build time, so the
# build never has to execute an instrumented binary.
gtest_discover_tests(tstore_capi_tests
  DISCOVERY_MODE PRE_TEST
  PROPERTIES LABELS "unit")

# The golden corpus: one test per case directory. CONFIGURE_DEPENDS repeats the
# glob on every build, so a case added to the corpus gets its test on the next
# build (gtest_discover_tests would keep a stale list until the binary changed).
set(TSTORE_TESTDATA_DIR "${PROJECT_SOURCE_DIR}/../spec/testdata"
  CACHE PATH "Root of the golden corpus (spec/testdata)")
cmake_path(NORMAL_PATH TSTORE_TESTDATA_DIR OUTPUT_VARIABLE _testdata)

add_executable(tstore_golden_tests golden/golden_test.cpp)
target_link_libraries(tstore_golden_tests PRIVATE tstore_warnings GTest::gtest)

file(GLOB _golden_cases CONFIGURE_DEPENDS LIST_DIRECTORIES true
  "${_testdata}/recordbatch/*" "${_testdata}/segments/*")
set(_golden_tests "")
foreach(_dir IN LISTS _golden_cases)
  if(IS_DIRECTORY "${_dir}")
    cmake_path(GET _dir FILENAME _case)
    cmake_path(GET _dir PARENT_PATH _kind)
    cmake_path(GET _kind FILENAME _kind)
    add_test(NAME "golden.${_kind}.${_case}" COMMAND tstore_golden_tests "${_dir}")
    list(APPEND _golden_tests "golden.${_kind}.${_case}")
  endif()
endforeach()
if(NOT _golden_tests)
  add_test(NAME golden.corpus COMMAND tstore_golden_tests)
  set(_golden_tests golden.corpus)
endif()
set_tests_properties(${_golden_tests} PROPERTIES
  LABELS "golden"
  SKIP_REGULAR_EXPRESSION "\\[  SKIPPED \\]")
