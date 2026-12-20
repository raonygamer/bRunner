# Packages bRunner for Android as an APK, run with cmake -P by the bRunnerApk target:
# compiles SDL's Java activity and bRunner's to dex, links the manifest, adds the native
# libraries and signs the result with the debug key.
#
# Takes: SDK_TOOLS (a build-tools folder), ANDROID_JAR, JAVAC, MANIFEST, JAVA_SOURCES (a
# list of folders), LIBRARIES_DIR (the build's bin folder, whose .so files are packaged),
# MOD_LIBRARIES (runtime and optional mods), CXX_SHARED (the NDK's libc++_shared.so), MIN_SDK, DEBUGGABLE, KEYSTORE, WORK and OUTPUT.

function(run)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL 0)
        list(JOIN ARGN " " command)
        message(FATAL_ERROR "${command}\n${output}")
    endif()
endfunction()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/classes" "${WORK}/dex" "${WORK}/stage/lib/arm64-v8a")

# Java: SDL's activity, unchanged, and bRunner's, which extends it.
set(sources)
foreach(folder IN LISTS JAVA_SOURCES)
    file(GLOB_RECURSE found "${folder}/*.java")
    list(APPEND sources ${found})
endforeach()
run("${JAVAC}" --release 17 -nowarn -Xlint:none -encoding UTF-8 -classpath "${ANDROID_JAR}" -d "${WORK}/classes" ${sources})
file(GLOB_RECURSE classes "${WORK}/classes/*.class")
if(DEBUGGABLE)
    set(mode --debug)
else()
    set(mode --release)
endif()
run("${SDK_TOOLS}/d8" ${mode} --min-api ${MIN_SDK} --lib "${ANDROID_JAR}" --output "${WORK}/dex" ${classes})

# The manifest, without resources of its own.
set(link "${SDK_TOOLS}/aapt2" link --manifest "${MANIFEST}" -I "${ANDROID_JAR}" -o "${WORK}/base.apk")
if(DEBUGGABLE)
    list(APPEND link --debug-mode)
endif()
run(${link})

# The code: the dex and the native libraries, bRunner's, bJIT's and bKRNL's and the C++
# runtime they share.
file(COPY "${WORK}/dex/classes.dex" DESTINATION "${WORK}/stage")
file(GLOB libraries "${LIBRARIES_DIR}/*.so")
file(COPY ${libraries} "${CXX_SHARED}" DESTINATION "${WORK}/stage/lib/arm64-v8a")
foreach(library IN LISTS MOD_LIBRARIES)
    get_filename_component(package "${library}" DIRECTORY)
    get_filename_component(filename "${library}" NAME)
    file(READ "${package}/mod.json" manifest)
    string(JSON id GET "${manifest}" id)
    if(NOT id MATCHES "^[a-z][a-z0-9-]*$")
        message(FATAL_ERROR "Invalid mod identifier in ${package}")
    endif()
    file(COPY "${library}" DESTINATION "${WORK}/stage/lib/arm64-v8a")
    set(resources "${WORK}/stage/assets/bundled/${id}/${filename}")
    foreach(item mod.json assets licences LICENSE)
        if(EXISTS "${package}/${item}")
            file(COPY "${package}/${item}" DESTINATION "${resources}")
        endif()
    endforeach()
endforeach()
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
