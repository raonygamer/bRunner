# ccache cannot parse clang-cl's -clang: forwarding syntax. Keep the exact
# language option in the hash and pass it through to clang-cl unchanged.
if(CMAKE_CXX_COMPILER_LAUNCHER STREQUAL "ccache" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    foreach(dialect STANDARD EXTENSION)
        if(CMAKE_CXX23_${dialect}_COMPILE_OPTION STREQUAL "-clang:-std=c++23")
            set(CMAKE_CXX23_${dialect}_COMPILE_OPTION "--ccache-skip;-clang:-std=c++23")
        endif()
    endforeach()
endif()

# Use Ninja's native MSVC dependency tracking instead of -clang:-MF and related flags.
foreach(lang C CXX)
    if(CMAKE_${lang}_COMPILER_LAUNCHER STREQUAL "ccache" AND CMAKE_${lang}_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        set(CMAKE_${lang}_DEPFILE_FORMAT msvc)
        set(CMAKE_DEPFILE_FLAGS_${lang} "/showIncludes")
    endif()
endforeach()
