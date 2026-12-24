add_executable(bRunnerTests
    Main.cpp
    platform/ControllerTouchTest.cpp
    ModLibraryTest.cpp
    ContentHashTest.cpp
    TextureProviderTest.cpp
    DrawFrameTest.cpp
    IndexBoundsTest.cpp
    VertexPackingTest.cpp
    MethodDecoderTest.cpp
    MixerTest.cpp
    PresentationTest.cpp
    SurfaceConversionTest.cpp
    RendererTest.cpp
    SPIRVBuilderTest.cpp
    SPIRVValidation.cpp
    NV2ADrawTest.cpp
    GPUThreadTest.cpp
    ShaderTranslatorTest.cpp
)
target_link_libraries(bRunnerTests PRIVATE bRunnerObjects)
target_compile_features(bRunnerTests PRIVATE cxx_std_23)
set_target_properties(bRunnerTests PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON OUTPUT_NAME brunner-tests)
if(MSVC)
    target_compile_options(bRunnerTests PRIVATE /W4 /permissive-)
else()
    target_compile_options(bRunnerTests PRIVATE -Wall -Wextra -Wpedantic -Werror=shadow)
endif()

# Generated modules are checked with the SPIR-V validator where one is installed, except in
# builds for another system, which cannot run the build machine's.
if(NOT CMAKE_CROSSCOMPILING)
    find_program(BRUNNER_SPIRV_VAL NAMES spirv-val)
endif()
if(BRUNNER_SPIRV_VAL)
    target_compile_definitions(bRunnerTests PRIVATE RUNNER_SPIRV_VAL="${BRUNNER_SPIRV_VAL}")
endif()

add_test(NAME brunner-tests COMMAND bRunnerTests)
