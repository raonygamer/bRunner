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
file(GLOB_RECURSE java_files CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/src/platform/android/java/*.java ${PROJECT_SOURCE_DIR}/vendor/SDL/android-project/app/src/main/java/*.java)
if(DEFINED ENV{HOME})
    set(keystore "$ENV{HOME}/.android/debug.keystore")
else()
    set(keystore "${CMAKE_BINARY_DIR}/android/debug.keystore")
endif()
# Package only targets built for this ABI. Other folders under RUNNER_MODS_DIR
# may contain desktop builds, private settings or locally installed mods.
set(BRUNNER_ANDROID_MOD_SOURCES "" CACHE STRING "Additional bFoundry mod source directories to build into the APK")
set(mod_targets)
if(BRUNNER_ANDROID_MOD_SOURCES)
    if(NOT TARGET bFoundry)
        message(FATAL_ERROR "Bundled mods require BRUNNER_BUILD_RUNTIME")
    endif()
    include("${PROJECT_SOURCE_DIR}/packages/bFoundry/cmake/FoundryMod.cmake")
    foreach(source IN LISTS BRUNNER_ANDROID_MOD_SOURCES)
        get_filename_component(source "${source}" ABSOLUTE)
        get_filename_component(name "${source}" NAME)
        add_subdirectory("${source}" "android/mods/${name}" EXCLUDE_FROM_ALL)
        get_directory_property(mod DIRECTORY "${source}" DEFINITION PROJECT_NAME)
        if(NOT TARGET "${mod}")
            message(FATAL_ERROR "Expected a mod target named ${mod} in ${source}")
        endif()
        list(APPEND mod_targets "${mod}")
    endforeach()
endif()
set(mod_libraries)
set(mod_files)
if(TARGET bFoundry)
    list(PREPEND mod_targets bFoundry)
    get_target_property(runtime_binary bFoundry BINARY_DIR)
    get_directory_property(package DIRECTORY "${runtime_binary}" DEFINITION FOUNDRY_PACKAGE_DIR)
    file(GLOB_RECURSE mod_files "${package}/assets/*" "${package}/licences/*")
    list(APPEND mod_files "${package}/mod.json")
endif()
foreach(mod IN LISTS mod_targets)
    list(APPEND mod_libraries "$<TARGET_FILE:${mod}>")
endforeach()

set(apk "${CMAKE_BINARY_DIR}/bRunner.apk")
# Rewritten only when they change, so that the APK is packaged again when they do.
set(settings "${CMAKE_BINARY_DIR}/android/package.settings")
file(CONFIGURE OUTPUT "${settings}" CONTENT "mods=${mod_targets}\ndebuggable=${debuggable}\nmin_sdk=${BRUNNER_ANDROID_MIN_SDK}\nkeystore=${keystore}\ntools=${tools}\njar=${jar}\n")
add_custom_command(OUTPUT "${apk}"
    COMMAND "${CMAKE_COMMAND}"
        "-DSDK_TOOLS=${tools}"
        "-DANDROID_JAR=${jar}"
        "-DJAVAC=${Java_JAVAC_EXECUTABLE}"
        "-DMANIFEST=${CMAKE_BINARY_DIR}/android/AndroidManifest.xml"
        "-DJAVA_SOURCES=${java_sources}"
        "-DMOD_LIBRARIES=${mod_libraries}"
        "-DLIBRARIES_DIR=${CMAKE_LIBRARY_OUTPUT_DIRECTORY}"
        "-DCXX_SHARED=${CMAKE_SYSROOT}/usr/lib/aarch64-linux-android/libc++_shared.so"
        "-DMIN_SDK=${BRUNNER_ANDROID_MIN_SDK}"
        "-DDEBUGGABLE=${debuggable}"
        "-DKEYSTORE=${keystore}"
        "-DWORK=${CMAKE_BINARY_DIR}/android/package"
        "-DOUTPUT=${apk}"
        -P "${PROJECT_SOURCE_DIR}/cmake/android/Package.cmake"
    DEPENDS main bRunnerCore bJIT::Shared bKRNL::Shared ${mod_targets} ${mod_files} ${java_files} "${CMAKE_BINARY_DIR}/android/AndroidManifest.xml" "${settings}" "${PROJECT_SOURCE_DIR}/cmake/android/Package.cmake"
    COMMENT "Packaging bRunner.apk"
    VERBATIM)
add_custom_target(bRunnerApk ALL DEPENDS "${apk}")
