# Packages bRunner for Android as an APK, run with cmake -P by the bRunnerApk target:
# compiles SDL's Java activity and bRunner's to dex, links the manifest, adds the native
# libraries and signs the result with the debug key.
#
# Takes: SDK_TOOLS (a build-tools folder), ANDROID_JAR, JAVAC, MANIFEST, JAVA_SOURCES (a
# list of folders), LIBRARIES (the runner's shared libraries),
# RUNTIME (optional bFoundry library), CXX_SHARED (the NDK's libc++_shared.so), MIN_SDK, DEBUGGABLE, KEYSTORE, WORK and OUTPUT.

function(run)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL 0)
        list(JOIN ARGN " " command)
        message(FATAL_ERROR "${command}\n${output}")
    endif()
endfunction()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/classes" "${WORK}/dex" "${WORK}/stage/lib/arm64-v8a")

# Keep the Android-only Bluetooth dependency out of native and desktop builds.
# CMake reuses a cached AAR when its hash matches.
set(host "${WORK}/../hiddenapibypass-6.2.aar")
file(DOWNLOAD "https://repo.maven.apache.org/maven2/org/lsposed/hiddenapibypass/hiddenapibypass/6.2/hiddenapibypass-6.2.aar"
    "${host}" TLS_VERIFY ON EXPECTED_HASH SHA256=dcdbd6fc8f70d722b06700cbe30888ded5d329bc3088d3ad92deddbdc8895db3)
file(ARCHIVE_EXTRACT INPUT "${host}" DESTINATION "${WORK}" PATTERNS classes.jar)
set(host_jar "${WORK}/classes.jar")
if(CMAKE_HOST_WIN32)
    set(separator ";")
else()
    set(separator ":")
endif()
configure_file("${CMAKE_CURRENT_LIST_DIR}/../../vendor/Vulkan-Headers/LICENSES/Apache-2.0.txt"
    "${WORK}/stage/assets/licenses/HiddenApiBypass-6.2.txt" COPYONLY)

# Java: SDL's activity, unchanged, and bRunner's, which extends it.
set(sources)
foreach(folder IN LISTS JAVA_SOURCES)
    file(GLOB_RECURSE found "${folder}/*.java")
    list(APPEND sources ${found})
endforeach()
run("${JAVAC}" --release 17 -nowarn -Xlint:none -encoding UTF-8 -classpath "${ANDROID_JAR}${separator}${host_jar}" -d "${WORK}/classes" ${sources})
file(GLOB_RECURSE classes "${WORK}/classes/*.class")
if(DEBUGGABLE)
    set(mode --debug)
else()
    set(mode --release)
endif()
run("${SDK_TOOLS}/d8" ${mode} --min-api ${MIN_SDK} --lib "${ANDROID_JAR}" --output "${WORK}/dex" "${host_jar}" ${classes})

configure_file("${ICON}" "${WORK}/res/drawable-nodpi/brunner.png" COPYONLY)
run("${SDK_TOOLS}/aapt2" compile --dir "${WORK}/res" -o "${WORK}/res.zip")
set(link "${SDK_TOOLS}/aapt2" link --manifest "${MANIFEST}" -I "${ANDROID_JAR}" -o "${WORK}/base.apk" "${WORK}/res.zip")
if(DEBUGGABLE)
    list(APPEND link --debug-mode)
endif()
run(${link})

# The code: the dex and the native libraries, bRunner's, bJIT's and bKRNL's and the C++
# runtime they share.
file(COPY "${WORK}/dex/classes.dex" DESTINATION "${WORK}/stage")
file(COPY ${LIBRARIES} "${CXX_SHARED}" DESTINATION "${WORK}/stage/lib/arm64-v8a")
if(RUNTIME)
    set(package "${RUNTIME_PACKAGE}")
    get_filename_component(filename "${RUNTIME}" NAME)
    file(READ "${package}/mod.json" manifest)
    string(JSON id GET "${manifest}" id)
    if(NOT id STREQUAL "bfoundry")
        message(FATAL_ERROR "Invalid mod identifier in ${package}")
    endif()
    file(COPY "${RUNTIME}" DESTINATION "${WORK}/stage/lib/arm64-v8a")
    set(resources "${WORK}/stage/assets/bundled/${id}/${filename}")
    foreach(item mod.json assets licences LICENSE)
        if(EXISTS "${package}/${item}")
            file(COPY "${package}/${item}" DESTINATION "${resources}")
        endif()
    endforeach()
endif()
file(GLOB_RECURSE staged RELATIVE "${WORK}/stage" "${WORK}/stage/*")
execute_process(COMMAND "${CMAKE_COMMAND}" -E chdir "${WORK}/stage" zip -q -X "${WORK}/base.apk" ${staged} RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "zip failed adding the code to the APK")
endif()

# Aligned, then signed: with the debug key, made where Android's tools keep it if missing.
run("${SDK_TOOLS}/zipalign" -f -P 16 4 "${WORK}/base.apk" "${WORK}/aligned.apk")
if(NOT EXISTS "${KEYSTORE}")
    get_filename_component(folder "${KEYSTORE}" DIRECTORY)
    file(MAKE_DIRECTORY "${folder}")
    run(keytool -genkeypair -keystore "${KEYSTORE}" -storepass android -keypass android -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US")
endif()
run("${SDK_TOOLS}/apksigner" sign --ks "${KEYSTORE}" --ks-pass pass:android --key-pass pass:android --ks-key-alias androiddebugkey --out "${OUTPUT}" "${WORK}/aligned.apk")
