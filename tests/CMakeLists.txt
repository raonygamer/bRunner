brunner_test_driver()
target_sources(brunner-tests PRIVATE ModLibraryTest.cpp Guest.cpp package/PackageTest.cpp)
target_link_libraries(brunner-tests PRIVATE bRunner::SDK miniz bJIT::TestSuite bKRNL::TestSuite nlohmann_json::nlohmann_json)

add_test(NAME brunner-tests COMMAND brunner-tests --suite brunner)
add_test(NAME brunner-list COMMAND brunner-tests --list --suite brunner)
set_tests_properties(brunner-list PROPERTIES PASS_REGULAR_EXPRESSION "brunner / Mod libraries")
add_test(NAME brunner-unknown-suite COMMAND brunner-tests --suite does-not-exist)
set_tests_properties(brunner-unknown-suite PROPERTIES WILL_FAIL TRUE)

foreach(suite IN ITEMS bjit bjit-based bjit-magnum bjit-magnum-based bkrnl bkrnl-based)
    add_test(NAME "${suite}" COMMAND brunner-tests --suite "${suite}")
endforeach()

# This loadable fixture exercises discovery through the same shared-library ABI as a real runtime.
# The newer external copy rejects its package, so the runner must retry the bundled one.
add_library(brunner-test-runtime MODULE runtime/Runtime.cpp)
target_link_libraries(brunner-test-runtime PRIVATE bRunner::SDK)
set(test_mods "${CMAKE_BINARY_DIR}/tests/runtime")
set_target_properties(brunner-test-runtime PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "$<1:${test_mods}/bundled/example>"
    RUNTIME_OUTPUT_DIRECTORY "$<1:${test_mods}/bundled/example>")
set(library "${CMAKE_SHARED_MODULE_PREFIX}brunner-test-runtime${CMAKE_SHARED_MODULE_SUFFIX}")
set(version "1.0.0")
configure_file(runtime/mod.json.in "${test_mods}/bundled/example/mod.json" @ONLY)
set(version "2.0.0")
configure_file(runtime/mod.json.in "${test_mods}/external/mod.json" @ONLY)
add_custom_command(TARGET brunner-test-runtime POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:brunner-test-runtime>" "${test_mods}/external/${library}"
    VERBATIM)
add_dependencies(brunner-tests brunner-test-runtime)
target_sources(brunner-tests PRIVATE runtime/LaunchTest.cpp)
target_include_directories(brunner-tests PRIVATE "$<TARGET_PROPERTY:bKRNLTestSuite,SOURCE_DIR>")
add_test(NAME brunner-runtime COMMAND brunner-tests --suite brunner-runtime)
set_tests_properties(brunner-runtime PROPERTIES TIMEOUT 15)
