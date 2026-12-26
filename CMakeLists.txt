cmake_minimum_required(VERSION 3.25)

# Native bootstrap for an Xbox title and its selected runtime.
project(bRunner VERSION 1.1.1 LANGUAGES C CXX)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# Binaries load bJIT and bKRNL from their own folder, wherever it is copied to.
set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
set(CMAKE_BUILD_RPATH "$ORIGIN")

# Executables must be position independent so that they load above the title's addresses.
include(CheckPIESupported)
check_pie_supported()

# Frame pointers in every part built here, bJIT and bKRNL included, so that profilers walk the
# call stacks cheaply instead of copying the stack at each sample; they cost about 1%.
option(BRUNNER_FRAME_POINTERS "Keep frame pointers, for profilers' call stacks" ON)
if(BRUNNER_FRAME_POINTERS AND NOT MSVC)
    add_compile_options(-fno-omit-frame-pointer -mno-omit-leaf-frame-pointer)
endif()

# When consumed as an SDK the top-level project decides which tests to link.
if(PROJECT_IS_TOP_LEVEL AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(BRUNNER_BUILD_TESTS_DEFAULT ON)
else()
    set(BRUNNER_BUILD_TESTS_DEFAULT OFF)
endif()
option(BRUNNER_BUILD_TESTS "Build and register bRunner's tests" ${BRUNNER_BUILD_TESTS_DEFAULT})

foreach(submodule bJIT bKRNL miniz)
    if(NOT EXISTS "${PROJECT_SOURCE_DIR}/vendor/${submodule}/CMakeLists.txt")
        message(FATAL_ERROR "Missing vendor/${submodule}. Run: git submodule update --init")
    endif()
endforeach()
# bJIT comes first, so that bKRNL builds on the same recompiler instead of its own copy. Both
# are linked as shared libraries, which bRunner's binaries find beside them.
if(BRUNNER_BUILD_TESTS AND PROJECT_IS_TOP_LEVEL)
    set(BJIT_BUILD_TEST_SUITE ON)
    set(BKRNL_BUILD_TEST_SUITE ON)
endif()
set(BJIT_BUILD_SHARED ON CACHE BOOL "" FORCE)
set(BJIT_BUILD_RUNNER OFF CACHE BOOL "" FORCE)
set(BJIT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BKRNL_BUILD_SHARED ON CACHE BOOL "" FORCE)
set(BKRNL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(vendor/bJIT EXCLUDE_FROM_ALL)
add_subdirectory(vendor/bKRNL EXCLUDE_FROM_ALL)

# Mods' manifests are JSON.
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install OFF CACHE INTERNAL "")
add_subdirectory(vendor/json EXCLUDE_FROM_ALL SYSTEM)

# The bootstrap and runtime share one codec and one copy of the package index.
block()
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(BUILD_SHARED_LIBS ON)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(INSTALL_PROJECT OFF CACHE BOOL "" FORCE)
    add_subdirectory(vendor/miniz EXCLUDE_FROM_ALL SYSTEM)
endblock()
# Use one filename on desktop and in APKs, without a versioned symlink.
set_property(TARGET miniz PROPERTY VERSION)
set_property(TARGET miniz PROPERTY SOVERSION)
set_property(TARGET miniz PROPERTY RUNTIME_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")

enable_testing()

add_library(bRunnerCore SHARED
    src/Run.cpp
    src/CommandLine.cpp
    src/Diagnostics.cpp
    src/Log.cpp
    src/LogControl.cpp
    src/game/GameDisc.cpp
    src/package/Archive.cpp
    src/package/Input.cpp
    src/package/Path.cpp
    src/platform/Paths.cpp
    src/platform/Restart.cpp
    src/platform/SharedLibrary.cpp
    src/platform/ThreadLabels.cpp
    src/runtime/ModVersion.cpp
    src/runtime/Runtime.cpp
    src/runtime/RuntimePackage.cpp
)
add_library(bRunner::Core ALIAS bRunnerCore)
set_property(TARGET bRunnerCore PROPERTY BRUNNER_VERSION "${PROJECT_VERSION}")
if(WIN32)
    set(platforms windows)
elseif(ANDROID)
    set(platforms android posix)
    target_link_libraries(bRunnerCore PRIVATE log)
    target_sources(bRunnerCore PRIVATE src/platform/android/PackageLibrary.cpp)
else()
    set(platforms posix)
endif()
foreach(unit LogOutput NativeFile Paths Restart SharedLibrary Terminal ThreadName)
    foreach(platform IN LISTS platforms)
        set(source "src/platform/${platform}/${unit}.cpp")
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
            target_sources(bRunnerCore PRIVATE "${source}")
            break()
        endif()
    endforeach()
endforeach()
target_include_directories(bRunnerCore PUBLIC "${PROJECT_SOURCE_DIR}/include" PRIVATE src)
target_link_libraries(bRunnerCore PUBLIC bJIT::Shared bKRNL::Shared PRIVATE miniz nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})
target_compile_definitions(bRunnerCore PRIVATE RUNNER_BUILDING RUNNER_VERSION="${PROJECT_VERSION}" RUNNER_ARCHITECTURE="${BJIT_HOST_ARCHITECTURE}")
target_compile_features(bRunnerCore PUBLIC cxx_std_23)
set_target_properties(bRunnerCore PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
if(NOT WIN32)
    target_link_options(bRunnerCore PRIVATE "LINKER:--exclude-libs,ALL" "LINKER:--no-undefined")
endif()

add_library(bRunnerSDK INTERFACE)
add_library(bRunner::SDK ALIAS bRunnerSDK)
target_link_libraries(bRunnerSDK INTERFACE bRunnerCore)

if(NOT ANDROID)
    configure_file(src/platform/brunner.png "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/brunner.png" COPYONLY)
endif()
add_executable(bRunner)
target_link_libraries(bRunner PRIVATE bRunnerCore)
if(WIN32)
    enable_language(RC)
    target_sources(bRunner PRIVATE src/platform/windows/Main.cpp src/platform/windows/Icon.rc)
    target_link_libraries(bRunner PRIVATE user32)
    target_include_directories(bRunner PRIVATE src/platform/windows)
    set_target_properties(bRunner PROPERTIES OUTPUT_NAME bRunner)
    # A windowed program, which opens no console of its own, entered through main. Its
    # diagnostics still reach standard error where that is redirected.
    set_target_properties(bRunner PROPERTIES WIN32_EXECUTABLE ON)
    target_link_options(bRunner PRIVATE /ENTRY:mainCRTStartup)
else()
    target_sources(bRunner PRIVATE src/Main.cpp)
    set_target_properties(bRunner PROPERTIES OUTPUT_NAME brunner)
endif()

# The mods folder, RUNNER_MODS_DIR, which bRunner reads to load mods, and the runtime and
# the mods built here are built into: RUNNER_MODS_DIR from the environment where it is set,
# which the build then keeps; otherwise the repository's run/mods, which every build
# shares, with the settings in it. tools/package-mods.sh builds each system's runtime
# into it. A script beside the executable starts bRunner on the run folder: the game,
# run/game.iso, the user's own, the hard disk, run/storage, and the mods.
set(BRUNNER_RUN_DIR "${PROJECT_SOURCE_DIR}/run")
if(DEFINED ENV{RUNNER_MODS_DIR} AND NOT "$ENV{RUNNER_MODS_DIR}" STREQUAL "")
    file(TO_CMAKE_PATH "$ENV{RUNNER_MODS_DIR}" mods)
    set(RUNNER_MODS_DIR "${mods}" CACHE PATH "The mods folder: where bRunner's script loads mods from, and the runtime is built" FORCE)
else()
    set(RUNNER_MODS_DIR "${BRUNNER_RUN_DIR}/mods" CACHE PATH "The mods folder: where bRunner's script loads mods from, and the runtime is built")
endif()
# For the runtime's build: see foundry_mods_dir.
set(ENV{RUNNER_MODS_DIR} "${RUNNER_MODS_DIR}")
set(BRUNNER_MODS_DIR "${RUNNER_MODS_DIR}")
file(TO_NATIVE_PATH "${BRUNNER_MODS_DIR}" BRUNNER_MODS_DIR_NATIVE)
if(WIN32)
    file(TO_NATIVE_PATH "${BRUNNER_RUN_DIR}/game.iso" BRUNNER_GAME_NATIVE)
    file(TO_NATIVE_PATH "${BRUNNER_RUN_DIR}/storage" BRUNNER_HDD_NATIVE)
    configure_file(cmake/launch/brunner.cmd.in "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/brunner.cmd" @ONLY NEWLINE_STYLE CRLF)
else()
    configure_file(cmake/launch/brunner.sh.in "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/brunner.sh" @ONLY FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
endif()

foreach(target bRunnerCore bRunner)
    target_compile_features(${target} PRIVATE cxx_std_23)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror=shadow)
    endif()
endforeach()

include(cmake/Tests.cmake)
if(BRUNNER_BUILD_TESTS AND PROJECT_IS_TOP_LEVEL)
    add_subdirectory(tests)
endif()

# The runtime, built into the mods folder's bundled folder beside the executable; not where
# the runtime's own build adds bRunner for its library.
option(BRUNNER_BUILD_RUNTIME "Package the default runtime mod from packages/bFoundry" ON)
if(BRUNNER_BUILD_RUNTIME)
    if(NOT EXISTS "${PROJECT_SOURCE_DIR}/packages/bFoundry/CMakeLists.txt")
        message(FATAL_ERROR "Missing packages/bFoundry. Run: git submodule update --init --recursive")
    endif()
    add_subdirectory(packages/bFoundry)
    add_dependencies(bRunner bFoundry)
endif()

# These are standalone packages for shared storage. No mod target is an APK input.
set(BRUNNER_MOD_SOURCES "" CACHE STRING "Additional mod projects to build separately")
set(mod_sources ${BRUNNER_MOD_SOURCES})
if(ANDROID)
    set(BRUNNER_ANDROID_MOD_SOURCES "" CACHE STRING "Additional mod projects for Android builds")
    list(APPEND mod_sources ${BRUNNER_ANDROID_MOD_SOURCES})
    list(REMOVE_DUPLICATES mod_sources)
    set(mod_build android/mods)
else()
    set(mod_build mods)
endif()
if(mod_sources)
    if(NOT TARGET bFoundry)
        message(FATAL_ERROR "Building mods requires BRUNNER_BUILD_RUNTIME")
    endif()
    include("${PROJECT_SOURCE_DIR}/packages/bFoundry/cmake/FoundryMod.cmake")
    foreach(source IN LISTS mod_sources)
        get_filename_component(name "${source}" NAME)
        add_subdirectory("${source}" "${mod_build}/${name}" EXCLUDE_FROM_ALL)
    endforeach()
endif()


if(BRUNNER_BUILD_TESTS AND PROJECT_IS_TOP_LEVEL)
    add_test(NAME brunner-smoke COMMAND bRunner --version)

    find_program(BRUNNER_BASH NAMES bash)
    if(BRUNNER_BASH)
        add_test(NAME format COMMAND "${BRUNNER_BASH}" tools/format.sh --check WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        set_tests_properties(format PROPERTIES LABELS format)
    endif()

    # Each project's Doxyfile treats undocumented declarations as test failures.
    find_program(BRUNNER_DOXYGEN NAMES doxygen)
    if(BRUNNER_DOXYGEN)
        add_test(NAME docs COMMAND "${BRUNNER_DOXYGEN}" Doxyfile WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        set_tests_properties(docs PROPERTIES LABELS docs)
        if(BRUNNER_BUILD_RUNTIME)
            add_test(NAME foundry-docs COMMAND "${BRUNNER_DOXYGEN}" Doxyfile WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/packages/bFoundry")
            set_tests_properties(foundry-docs PROPERTIES LABELS docs)
        endif()
    endif()
endif()
