# Cross-compiles for Android on aarch64 with the NDK, which ANDROID_NDK_HOME or
# ANDROID_NDK_ROOT names: Clang, Bionic and the shared libc++, which bRunner, bJIT, bKRNL,
# the runtime and mods then share. ANDROID_PLATFORM may raise the API level.

# The NDK is kept in the cache, so that the build configures again without the variables, and
# passed to the projects that check the compiler.
if(NOT BRUNNER_ANDROID_NDK)
    if(DEFINED ENV{ANDROID_NDK_HOME})
        set(BRUNNER_ANDROID_NDK "$ENV{ANDROID_NDK_HOME}")
    elseif(DEFINED ENV{ANDROID_NDK_ROOT})
        set(BRUNNER_ANDROID_NDK "$ENV{ANDROID_NDK_ROOT}")
    else()
        message(FATAL_ERROR "set ANDROID_NDK_HOME or ANDROID_NDK_ROOT to the Android NDK")
    endif()
    set(BRUNNER_ANDROID_NDK "${BRUNNER_ANDROID_NDK}" CACHE PATH "The Android NDK")
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES BRUNNER_ANDROID_NDK)

# The NDK's toolchain on CMake's own Android support, rather than its older one, which adds
# -g to every build type: release builds are -O3 without debug information.
set(ANDROID_USE_LEGACY_TOOLCHAIN_FILE OFF)
set(ANDROID_ABI arm64-v8a)
set(ANDROID_STL c++_shared)
if(NOT ANDROID_PLATFORM)
    set(ANDROID_PLATFORM android-31)
endif()
include("${BRUNNER_ANDROID_NDK}/build/cmake/android.toolchain.cmake")
