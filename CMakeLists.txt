cmake_minimum_required(VERSION 3.25)

# bRunner runs BLACK (2006, original Xbox) by translating its code at run time with bJIT.
project(bRunner VERSION 0.1.0 LANGUAGES C CXX)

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

foreach(submodule bJIT bKRNL)
    if(NOT EXISTS "${PROJECT_SOURCE_DIR}/vendor/${submodule}/CMakeLists.txt")
        message(FATAL_ERROR "Missing vendor/${submodule}. Run: git submodule update --init")
    endif()
endforeach()
# bJIT comes first, so that bKRNL builds on the same recompiler instead of its own copy. Both
# are linked as shared libraries, which bRunner's binaries find beside them.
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

# What the runtime and mods build against: bRunner's public headers, with the RunnerContext
# bRunner hands them, and the bJIT that bRunner loads, which they share.
add_library(bRunnerSDK INTERFACE)
add_library(bRunner::SDK ALIAS bRunnerSDK)
target_include_directories(bRunnerSDK INTERFACE "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(bRunnerSDK INTERFACE bJIT::Shared)

foreach(submodule Vulkan-Headers SPIRV-Headers SDL)
    if(NOT EXISTS "${PROJECT_SOURCE_DIR}/vendor/${submodule}/include")
        message(FATAL_ERROR "Missing vendor/${submodule}. Run: git submodule update --init")
    endif()
endforeach()

# SDL3, static, with the subsystems bRunner uses: the window and its events, audio, and
# game controllers.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
foreach(subsystem GPU RENDER CAMERA SENSOR POWER DIALOG TRAY HAPTIC)
    set(SDL_${subsystem} OFF CACHE BOOL "" FORCE)
endforeach()
add_subdirectory(vendor/SDL EXCLUDE_FROM_ALL SYSTEM)

enable_testing()

# Everything but the entry point, so that the tests link the same code.
add_library(bRunnerCore STATIC
    src/CommandLine.cpp
    src/Diagnostics.cpp
    src/InputControl.cpp
    src/PresentationControl.cpp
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
    src/platform/CPUFeatures.cpp
    src/platform/Gamepads.cpp
    src/platform/Paths.cpp
    src/platform/SharedLibrary.cpp
    src/platform/Terminal.cpp
    src/platform/ThreadName.cpp
    src/platform/Window.cpp
    src/render/Renderer.cpp
    src/runtime/ModVersion.cpp
    src/runtime/Runtime.cpp
    src/runtime/RuntimePackage.cpp
    src/support/ByteArena.cpp
    src/render/RendererFactory.cpp
    src/render/null/NullRenderer.cpp
    src/render/vulkan/VulkanLoader.cpp
    src/render/vulkan/VulkanDraw.cpp
    src/render/vulkan/VulkanRenderer.cpp
    src/render/vulkan/VulkanPipelines.cpp
    src/render/vulkan/VulkanResources.cpp
    src/shader/nv2a/DisplayShaders.cpp
    src/shader/nv2a/FragmentShaderTranslator.cpp
    src/shader/nv2a/GeneralShaders.cpp
    src/shader/nv2a/SurfaceShaders.cpp
    src/shader/nv2a/VertexShaderTranslator.cpp
    src/shader/spirv/SPIRVBuilder.cpp
    src/shader/spirv/ShaderWriter.cpp
    src/xinput/XInput.cpp
)
target_include_directories(bRunnerCore PUBLIC src)
# The Khronos headers only; the Vulkan loader is opened at run time.
target_include_directories(bRunnerCore SYSTEM PUBLIC
    vendor/Vulkan-Headers/include
    vendor/SPIRV-Headers/include
)
target_link_libraries(bRunnerCore PUBLIC bRunner::SDK bKRNL::Shared SDL3::SDL3-static nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})

if(NOT MSVC)
    # Vulkan structures are filled by name, leaving the rest zero, as they are meant to be.
    set_source_files_properties(src/render/vulkan/VulkanDraw.cpp src/render/vulkan/VulkanPipelines.cpp src/render/vulkan/VulkanRenderer.cpp src/render/vulkan/VulkanResources.cpp PROPERTIES COMPILE_OPTIONS -Wno-missing-field-initializers)
endif()

add_executable(bRunner src/Main.cpp)
target_link_libraries(bRunner PRIVATE bRunnerCore)
target_compile_definitions(bRunner PRIVATE BRUNNER_VERSION="${PROJECT_VERSION}")
if(WIN32)
    set_target_properties(bRunner PROPERTIES OUTPUT_NAME bRunner)
    # A windowed program, which opens no console of its own, entered through main. Its
    # diagnostics still reach standard error where that is redirected.
    set_target_properties(bRunner PROPERTIES WIN32_EXECUTABLE ON)
    target_link_options(bRunner PRIVATE /ENTRY:mainCRTStartup)
else()
    set_target_properties(bRunner PROPERTIES OUTPUT_NAME brunner)
endif()

foreach(target bRunnerCore bRunner)
    target_compile_features(${target} PRIVATE cxx_std_23)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()

# The runtime, built into the mods folder's bundled folder beside the executable.
if(NOT EXISTS "${PROJECT_SOURCE_DIR}/packages/blackout-runtime/CMakeLists.txt")
    message(FATAL_ERROR "Missing packages/blackout-runtime. Run: git submodule update --init --recursive")
endif()
add_subdirectory(packages/blackout-runtime)
add_dependencies(bRunner BlackoutRuntime)

# Release builds are what ships beside the game, so only debug builds have the tests.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(BRUNNER_BUILD_TESTS_DEFAULT ON)
else()
    set(BRUNNER_BUILD_TESTS_DEFAULT OFF)
endif()
option(BRUNNER_BUILD_TESTS "Build and register bRunner's tests" ${BRUNNER_BUILD_TESTS_DEFAULT})
if(BRUNNER_BUILD_TESTS)
    add_test(NAME brunner-smoke COMMAND bRunner --version)
    add_subdirectory(tests)

    find_program(BRUNNER_BASH NAMES bash)
    if(BRUNNER_BASH)
        add_test(NAME format COMMAND "${BRUNNER_BASH}" tools/format.sh --check WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        set_tests_properties(format PROPERTIES LABELS format)
    endif()
endif()
