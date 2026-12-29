# Standalone mod builds test themselves. Nested mods follow the runner unless explicitly configured.
function(brunner_test_option name description)
    if(PROJECT_IS_TOP_LEVEL)
        option(${name} "${description}" ON)
    elseif(NOT DEFINED ${name})
        set(${name} "${BRUNNER_BUILD_TESTS}" PARENT_SCOPE)
    endif()
endfunction()

# One test executable per build tree, even when a mod is the top-level project.
function(brunner_test_driver)
    if(TARGET brunner-tests)
        # An SDK added with EXCLUDE_FROM_ALL may already have registered suites.
        if(PROJECT_IS_TOP_LEVEL AND NOT TARGET brunner-test-build)
            add_custom_target(brunner-test-build ALL DEPENDS brunner-tests)
        endif()
        return()
    endif()
    set(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/..")
    add_executable(brunner-tests "${root}/tests/Main.cpp" "${root}/tests/Suite.cpp")
    if(WIN32)
        target_sources(brunner-tests PRIVATE "${root}/tests/windows/Process.cpp")
    else()
        target_sources(brunner-tests PRIVATE "${root}/tests/posix/Process.cpp")
    endif()
    target_include_directories(brunner-tests PRIVATE "${root}/include")
    target_compile_features(brunner-tests PRIVATE cxx_std_23)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # Match the launcher's already loaded SDK when a suite links the runtime
        # directly. The runtime's own search path is confined to its package.
        target_link_options(brunner-tests PRIVATE "LINKER:--no-as-needed")
        target_link_libraries(brunner-tests PRIVATE bRunner::SDK miniz)
    endif()
    set_target_properties(brunner-tests PROPERTIES
        CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests"
        BUILD_RPATH_USE_ORIGIN ON BUILD_RPATH "$ORIGIN")
    if(MSVC)
        target_compile_options(brunner-tests PRIVATE /W4 /permissive-)
    else()
        target_compile_options(brunner-tests PRIVATE -Wall -Wextra -Wpedantic -Werror=shadow)
    endif()
    if(WIN32)
        add_custom_command(TARGET brunner-tests POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different $<TARGET_RUNTIME_DLLS:brunner-tests> $<TARGET_FILE_DIR:brunner-tests>
            COMMAND_EXPAND_LISTS VERBATIM)
    endif()
endfunction()

# Keep per-suite includes, definitions, assets and link dependencies local to its own sources.
function(brunner_add_test name source)
    cmake_parse_arguments(PARSE_ARGV 2 test "" "ARGUMENT" "SOURCES;LIBRARIES;INCLUDES;DEFINITIONS")
    if(test_UNPARSED_ARGUMENTS OR test_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid test arguments for ${name}: ${test_UNPARSED_ARGUMENTS} ${test_KEYWORDS_MISSING_VALUES}")
    endif()
    brunner_test_driver()
    set(target "tests-${name}")
    add_library("${target}" OBJECT "${source}" ${test_SOURCES})
    target_compile_features("${target}" PRIVATE cxx_std_23)
    set_target_properties("${target}" PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
    target_compile_definitions("${target}" PRIVATE BRUNNER_TEST_NAME="${name}" ${test_DEFINITIONS})
    if(DEFINED test_ARGUMENT)
        target_compile_definitions("${target}" PRIVATE BRUNNER_TEST_ARGUMENT="${test_ARGUMENT}")
    endif()
    target_include_directories("${target}" PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../include" ${test_INCLUDES})
    target_link_libraries("${target}" PRIVATE ${test_LIBRARIES})
    target_link_libraries(brunner-tests PRIVATE "${target}")
    add_test(NAME "${name}" COMMAND brunner-tests --suite "${name}")
endfunction()
