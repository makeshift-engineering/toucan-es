# The public header must compile as C11 and the library must link into a C program.
add_executable(tstore_c_abi_test unit/c_abi_test.c)
target_link_libraries(tstore_c_abi_test PRIVATE tstore tstore_warnings)

add_test(NAME tstore_c_abi_test COMMAND tstore_c_abi_test)
set_tests_properties(tstore_c_abi_test PROPERTIES LABELS "unit")
