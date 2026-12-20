# bRunner on Android: libmain.so, which SDL's activity runs, and the APK, bRunner.apk in the
# build's folder, built when the Android SDK is found: ANDROID_HOME or ANDROID_SDK_ROOT, with
# a build-tools folder and a platform's android.jar.

# The system log, where bRunner's log goes.
target_link_libraries(bRunnerObjects PUBLIC log)
target_link_libraries(bRunnerCore PRIVATE log)

add_library(main SHARED src/platform/android/Main.cpp)
target_link_libraries(main PRIVATE bRunnerCore SDL3::Headers)
target_include_directories(main PRIVATE src)
target_compile_features(main PRIVATE cxx_std_23)
set_target_properties(main PROPERTIES CXX_EXTENSIONS OFF)
target_compile_options(main PRIVATE -Wall -Wextra -Wpedantic)

set(BRUNNER_ANDROID_PACKAGE "dev.raony.brunner" CACHE STRING "The Android package's name")
set(BRUNNER_ANDROID_TARGET_SDK 35 CACHE STRING "The Android API level the package targets")
string(REGEX REPLACE "^android-" "" BRUNNER_ANDROID_MIN_SDK "${ANDROID_PLATFORM}")

set(sdk "")
foreach(variable ANDROID_HOME ANDROID_SDK_ROOT)
    if(sdk STREQUAL "" AND DEFINED ENV{${variable}} AND IS_DIRECTORY "$ENV{${variable}}")
        set(sdk "$ENV{${variable}}")
    endif()
endforeach()
set(BRUNNER_ANDROID_SDK "${sdk}" CACHE PATH "The Android SDK, for the APK")

# The newest build tools and platform.
set(tools "")
set(jar "")
if(IS_DIRECTORY "${BRUNNER_ANDROID_SDK}")
    file(GLOB versions LIST_DIRECTORIES true "${BRUNNER_ANDROID_SDK}/build-tools/*")
    list(SORT versions COMPARE NATURAL ORDER DESCENDING)
    foreach(folder IN LISTS versions)
        if(tools STREQUAL "" AND EXISTS "${folder}/aapt2" AND EXISTS "${folder}/d8" AND EXISTS "${folder}/apksigner" AND EXISTS "${folder}/zipalign")
            set(tools "${folder}")
        endif()
    endforeach()
    file(GLOB platforms LIST_DIRECTORIES true "${BRUNNER_ANDROID_SDK}/platforms/android-*")
    list(SORT platforms COMPARE NATURAL ORDER DESCENDING)
    foreach(folder IN LISTS platforms)
        if(jar STREQUAL "" AND EXISTS "${folder}/android.jar")
            set(jar "${folder}/android.jar")
        endif()
    endforeach()
endif()
find_package(Java COMPONENTS Development QUIET)
find_program(BRUNNER_ZIP zip)
find_program(BRUNNER_KEYTOOL keytool)

if(tools STREQUAL "" OR jar STREQUAL "" OR NOT Java_JAVAC_EXECUTABLE OR NOT BRUNNER_ZIP OR NOT BRUNNER_KEYTOOL)
    message(STATUS "bRunner: no APK; it needs the Android SDK's build tools and a platform (ANDROID_HOME), javac, zip and keytool")
    return()
endif()
message(STATUS "bRunner: APK with ${tools} and ${jar}")

math(EXPR android_version "${PROJECT_VERSION_MAJOR} * 1000000 + ${PROJECT_VERSION_MINOR} * 10000 + ${PROJECT_VERSION_PATCH}")
configure_file(src/platform/android/AndroidManifest.xml.in "${CMAKE_BINARY_DIR}/android/AndroidManifest.xml" @ONLY)
# Debuggable lets run-as reach the app's own files, where mods are copied, and profilers
# attach; the native code is the same either way.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(default ON)
else()
    set(default OFF)
endif()
option(BRUNNER_ANDROID_DEBUGGABLE "Builds a debuggable APK" ${default})
set(debuggable ${BRUNNER_ANDROID_DEBUGGABLE})
set(java_sources "${PROJECT_SOURCE_DIR}/vendor/SDL/android-project/app/src/main/java" "${PROJECT_SOURCE_DIR}/src/platform/android/java")
# The Bluetooth HID host API first shipped in Android 17 QPR1.
set(hid_sources "${PROJECT_SOURCE_DIR}/src/platform/android/legacy")
if(jar MATCHES "/android-([0-9.]+)[^/]*/android.jar$")
    if(CMAKE_MATCH_1 VERSION_GREATER_EQUAL "37.1")
        set(hid_sources "${PROJECT_SOURCE_DIR}/src/platform/android/hid")
    endif()
endif()
list(APPEND java_sources "${hid_sources}")
file(GLOB_RECURSE java_files CONFIGURE_DEPENDS ${hid_sources}/*.java ${PROJECT_SOURCE_DIR}/src/platform/android/java/*.java ${PROJECT_SOURCE_DIR}/vendor/SDL/android-project/app/src/main/java/*.java)
if(DEFINED ENV{HOME})
    set(keystore "$ENV{HOME}/.android/debug.keystore")
else()
    set(keystore "${CMAKE_BINARY_DIR}/android/debug.keystore")
endif()
set(libraries)
foreach(target IN ITEMS main bRunnerCore bJIT::Shared bKRNL::Shared Zydis Zycore asmjit)
    if(TARGET ${target})
        get_target_property(kind ${target} TYPE)
        if(kind STREQUAL "SHARED_LIBRARY")
            list(APPEND libraries "$<TARGET_FILE:${target}>")
        endif()
    endif()
endforeach()
set(runtime "")
set(runtime_files)
if(TARGET bFoundry)
    set(runtime "$<TARGET_FILE:bFoundry>")
    get_target_property(runtime_binary bFoundry BINARY_DIR)
    get_directory_property(package DIRECTORY "${runtime_binary}" DEFINITION FOUNDRY_PACKAGE_DIR)
    file(GLOB_RECURSE runtime_files "${package}/assets/*" "${package}/licences/*")
    list(APPEND runtime_files "${package}/mod.json")
endif()

set(apk "${CMAKE_BINARY_DIR}/bRunner.apk")
# Rewritten only when they change, so that the APK is packaged again when they do.
set(settings "${CMAKE_BINARY_DIR}/android/package.settings")
file(CONFIGURE OUTPUT "${settings}" CONTENT "runtime=${BRUNNER_BUILD_RUNTIME}\ndebuggable=${debuggable}\nmin_sdk=${BRUNNER_ANDROID_MIN_SDK}\nkeystore=${keystore}\ntools=${tools}\njar=${jar}\n")
add_custom_command(OUTPUT "${apk}"
    COMMAND "${CMAKE_COMMAND}"
        "-DSDK_TOOLS=${tools}"
        "-DANDROID_JAR=${jar}"
        "-DICON=${PROJECT_SOURCE_DIR}/src/platform/brunner.png"
        "-DJAVAC=${Java_JAVAC_EXECUTABLE}"
        "-DMANIFEST=${CMAKE_BINARY_DIR}/android/AndroidManifest.xml"
        "-DJAVA_SOURCES=${java_sources}"
        "-DRUNTIME=${runtime}"
        "-DRUNTIME_PACKAGE=${package}"
        "-DLIBRARIES=${libraries}"
        "-DCXX_SHARED=${CMAKE_SYSROOT}/usr/lib/aarch64-linux-android/libc++_shared.so"
        "-DMIN_SDK=${BRUNNER_ANDROID_MIN_SDK}"
        "-DDEBUGGABLE=${debuggable}"
        "-DKEYSTORE=${keystore}"
        "-DWORK=${CMAKE_BINARY_DIR}/android/package"
        "-DOUTPUT=${apk}"
        -P "${PROJECT_SOURCE_DIR}/cmake/android/Package.cmake"
    DEPENDS src/platform/brunner.png vendor/Vulkan-Headers/LICENSES/Apache-2.0.txt ${libraries} ${runtime} ${runtime_files} ${java_files} "${CMAKE_BINARY_DIR}/android/AndroidManifest.xml" "${settings}" "${PROJECT_SOURCE_DIR}/cmake/android/Package.cmake"
    COMMENT "Packaging bRunner.apk"
    VERBATIM)
add_custom_target(bRunnerApk ALL DEPENDS "${apk}")
