cmake_minimum_required(VERSION 3.25)

# bRunner runs BLACK (2006, original Xbox) by translating its code at run time with bJIT.
project(bRunner VERSION 1.0.471 LANGUAGES C CXX)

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

foreach(submodule bJIT bKRNL)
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


foreach(submodule Vulkan-Headers SPIRV-Headers SDL)
    if(NOT EXISTS "${PROJECT_SOURCE_DIR}/vendor/${submodule}/include")
        message(FATAL_ERROR "Missing vendor/${submodule}. Run: git submodule update --init")
    endif()
endforeach()

# SDL3, static, with the subsystems bRunner uses: the window and its events, audio, game
# controllers, and the system's file dialogs.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_DIALOG ON CACHE BOOL "" FORCE)
foreach(subsystem GPU RENDER CAMERA SENSOR POWER TRAY HAPTIC)
    set(SDL_${subsystem} OFF CACHE BOOL "" FORCE)
endforeach()
add_subdirectory(vendor/SDL EXCLUDE_FROM_ALL SYSTEM)
# Linked into bRunner's shared library.
set_target_properties(SDL3-static PROPERTIES POSITION_INDEPENDENT_CODE ON)

enable_testing()

# bRunner's code, compiled once: its library is built from it, and the tests link it as their
# own, private parts and all.
add_library(bRunnerObjects OBJECT
    src/Run.cpp
    src/CommandLine.cpp
    src/Diagnostics.cpp
    src/Log.cpp
    src/LogControl.cpp
    src/InputControl.cpp
    src/PresentationControl.cpp
    src/SoundControl.cpp
    src/Runner.cpp
    src/game/GameDisc.cpp
    src/game/Revision.cpp
    src/apu/ADPCM.cpp
    src/apu/Mixer.cpp
    src/apu/Placement.cpp
    src/apu/Reverb.cpp
    src/apu/VoiceFilter.cpp
    src/d3d/Device.cpp
    src/d3d/VerticalBlank.cpp
    src/d3d/Direct3D.cpp
    src/d3d/PushBuffer.cpp
    src/dsound/Buffers.cpp
    src/dsound/DirectSound.cpp
    src/dsound/Streams.cpp
    src/nv2a/ContentHash.cpp
    src/nv2a/GPU.cpp
    src/nv2a/GPUDraw.cpp
    src/nv2a/GPUNative.cpp
    src/nv2a/GPUThread.cpp
    src/nv2a/IndexBounds.cpp
    src/nv2a/Kelvin.cpp
    src/nv2a/MemoryWatch.cpp
    src/nv2a/MethodDecoder.cpp
    src/nv2a/PrimitiveAssembly.cpp
    src/nv2a/ShaderCache.cpp
    src/nv2a/TextureCache.cpp
    src/nv2a/TextureFormat.cpp
    src/nv2a/VertexCache.cpp
    src/platform/AudioOutput.cpp
    src/platform/Gamepads.cpp
    src/platform/Paths.cpp
    src/platform/Restart.cpp
    src/platform/SharedLibrary.cpp
    src/platform/ThreadLabels.cpp
    src/platform/Window.cpp
    src/render/DirectOutput.cpp
    src/render/Renderer.cpp
    src/runtime/ModVersion.cpp
    src/runtime/Runtime.cpp
    src/runtime/RuntimePackage.cpp
    src/support/ByteArena.cpp
    src/render/RendererFactory.cpp
    src/render/null/NullRenderer.cpp
    src/render/vulkan/Pass.cpp
    src/render/vulkan/Presentation.cpp
    src/render/vulkan/VulkanLoader.cpp
    src/render/vulkan/VulkanDraw.cpp
    src/render/vulkan/VulkanRenderer.cpp
    src/render/vulkan/VulkanPipelines.cpp
    src/render/vulkan/VulkanResources.cpp
    src/shader/nv2a/DisplayShaders.cpp
    src/shader/nv2a/NativeShaders.cpp
    src/shader/nv2a/FragmentShaderTranslator.cpp
    src/shader/nv2a/GeneralShaders.cpp
    src/shader/nv2a/SurfaceShaders.cpp
    src/shader/nv2a/VertexShaderTranslator.cpp
    src/shader/spirv/SPIRVBuilder.cpp
    src/shader/spirv/ShaderWriter.cpp
    src/xinput/XInput.cpp
)

# What differs between systems and processors, in a folder for each: Android takes its own
# file where it has one, and posix's otherwise.
if(WIN32)
    set(RUNNER_PLATFORMS windows)
elseif(ANDROID)
    set(RUNNER_PLATFORMS android posix)
    target_sources(bRunnerObjects PRIVATE src/platform/android/BluetoothTriggers.cpp src/platform/android/Environment.cpp src/platform/android/Waydroid.cpp src/platform/android/GamePicker.cpp)
else()
    set(RUNNER_PLATFORMS posix)
endif()
foreach(RUNNER_UNIT IN ITEMS platform/LogOutput platform/Paths platform/Restart platform/SharedLibrary platform/Terminal platform/ThreadName platform/VulkanLibrary)
    get_filename_component(RUNNER_UNIT_FOLDER ${RUNNER_UNIT} DIRECTORY)
    get_filename_component(RUNNER_UNIT_NAME ${RUNNER_UNIT} NAME)
    foreach(RUNNER_PLATFORM IN LISTS RUNNER_PLATFORMS)
        set(RUNNER_UNIT_SOURCE src/${RUNNER_UNIT_FOLDER}/${RUNNER_PLATFORM}/${RUNNER_UNIT_NAME}.cpp)
        if(EXISTS ${PROJECT_SOURCE_DIR}/${RUNNER_UNIT_SOURCE})
            target_sources(bRunnerObjects PRIVATE ${RUNNER_UNIT_SOURCE})
            break()
        endif()
    endforeach()
endforeach()
# The processor bJIT translates for, amd64 or aarch64.
target_sources(bRunnerObjects PRIVATE src/platform/${BJIT_HOST_ARCHITECTURE}/CPUFeatures.cpp src/nv2a/${BJIT_HOST_ARCHITECTURE}/ContentHash.cpp src/nv2a/${BJIT_HOST_ARCHITECTURE}/IndexBounds.cpp)
target_include_directories(bRunnerObjects PUBLIC src "${PROJECT_SOURCE_DIR}/include")
# The Khronos headers only; the Vulkan loader is opened at run time.
target_include_directories(bRunnerObjects SYSTEM PUBLIC
    vendor/Vulkan-Headers/include
    vendor/SPIRV-Headers/include
)
target_link_libraries(bRunnerObjects PUBLIC bJIT::Shared bKRNL::Shared SDL3::SDL3-static nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})
target_compile_definitions(bRunnerObjects PUBLIC RUNNER_BUILDING PRIVATE RUNNER_VERSION="${PROJECT_VERSION}")
# Only what RUNNER_API marks is exported.
set_target_properties(bRunnerObjects PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

# bRunner's library: libbRunnerCore.so or bRunnerCore.dll, beside the executable. The runtime and mods
# link it, and reach bRunner's parts through its public headers in include/runner.
add_library(bRunnerCore SHARED $<TARGET_OBJECTS:bRunnerObjects>)
add_library(bRunner::Core ALIAS bRunnerCore)
target_include_directories(bRunnerCore PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_include_directories(bRunnerCore SYSTEM PUBLIC vendor/Vulkan-Headers/include vendor/SPIRV-Headers/include)
target_link_libraries(bRunnerCore PUBLIC bJIT::Shared bKRNL::Shared PRIVATE SDL3::SDL3-static nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})
set_target_properties(bRunnerCore PROPERTIES OUTPUT_NAME bRunnerCore)
if(ANDROID)
    # SDL's symbols stay its own but JNI_OnLoad, which registers its Java natives.
    target_link_options(bRunnerCore PRIVATE "LINKER:--version-script=${PROJECT_SOURCE_DIR}/src/platform/android/libbRunnerCore.map" "LINKER:--no-undefined")
    set_property(TARGET bRunnerCore APPEND PROPERTY LINK_DEPENDS "${PROJECT_SOURCE_DIR}/src/platform/android/libbRunnerCore.map")
elseif(NOT WIN32)
    # The static libraries' symbols, SDL's among them, stay its own.
    target_link_options(bRunnerCore PRIVATE "LINKER:--exclude-libs,ALL" "LINKER:--no-undefined")
endif()

# What the runtime and mods build against.
add_library(bRunnerSDK INTERFACE)
add_library(bRunner::SDK ALIAS bRunnerSDK)
target_link_libraries(bRunnerSDK INTERFACE bRunnerCore)

if(NOT MSVC)
    # Vulkan structures are filled by name, leaving the rest zero, as they are meant to be.
    set_source_files_properties(src/render/vulkan/VulkanDraw.cpp src/render/vulkan/VulkanPipelines.cpp src/render/vulkan/VulkanRenderer.cpp src/render/vulkan/VulkanResources.cpp PROPERTIES COMPILE_OPTIONS -Wno-missing-field-initializers)
endif()

if(NOT ANDROID)
    target_sources(bRunnerObjects PRIVATE src/platform/GamePicker.cpp)
    configure_file(src/platform/brunner.png "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/brunner.png" COPYONLY)
endif()
add_executable(bRunner src/Main.cpp)
target_link_libraries(bRunner PRIVATE bRunnerCore)
target_include_directories(bRunner PRIVATE src)
if(WIN32)
    enable_language(RC)
    target_sources(bRunner PRIVATE src/platform/windows/Icon.rc)
    target_include_directories(bRunner PRIVATE src/platform/windows)
    set_target_properties(bRunner PROPERTIES OUTPUT_NAME bRunner)
    # A windowed program, which opens no console of its own, entered through main. Its
    # diagnostics still reach standard error where that is redirected.
    set_target_properties(bRunner PROPERTIES WIN32_EXECUTABLE ON)
    target_link_options(bRunner PRIVATE /ENTRY:mainCRTStartup)
else()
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

foreach(target bRunnerObjects bRunnerCore bRunner)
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
option(BRUNNER_BUILD_RUNTIME "Build the runtime from packages/bFoundry" ON)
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

if(ANDROID)
    include(cmake/android/Android.cmake)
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
