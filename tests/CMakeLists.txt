brunner_test_driver()
target_sources(brunner-tests PRIVATE
    platform/ControllerTouchTest.cpp
    ModLibraryTest.cpp
    Guest.cpp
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
target_link_libraries(brunner-tests PRIVATE bRunnerObjects bJIT::TestSuite bKRNL::TestSuite)

# Generated modules are checked with the SPIR-V validator where one is installed, except in
# builds for another system, which cannot run the build machine's.
if(NOT CMAKE_CROSSCOMPILING)
    find_program(BRUNNER_SPIRV_VAL NAMES spirv-val)
endif()
if(BRUNNER_SPIRV_VAL)
    target_compile_definitions(brunner-tests PRIVATE RUNNER_SPIRV_VAL="${BRUNNER_SPIRV_VAL}")
endif()

add_test(NAME brunner-tests COMMAND brunner-tests --suite brunner)
add_test(NAME brunner-list COMMAND brunner-tests --list --suite brunner)
set_tests_properties(brunner-list PROPERTIES PASS_REGULAR_EXPRESSION "brunner / Mod libraries")
add_test(NAME brunner-unknown-suite COMMAND brunner-tests --suite does-not-exist)
set_tests_properties(brunner-unknown-suite PROPERTIES WILL_FAIL TRUE)

foreach(suite IN ITEMS bjit bjit-based bjit-magnum bjit-magnum-based bkrnl bkrnl-based)
    add_test(NAME "${suite}" COMMAND brunner-tests --suite "${suite}")
endforeach()
