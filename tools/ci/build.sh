#!/usr/bin/env bash
# Run from the isolated Actions workspace with bRunner in sdk/ and optional mods in source/.
set -euo pipefail
export RUNNER_MODS_DIR="$PWD/staged/mods"
# SDL precompiled headers prevent reuse of its objects without relaxing ccache checks.
options=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON)
case "$PROJECT" in
    bRunner|bFoundry) source=sdk ;;
    bGraphics|bAudio|bMultiplayer|gameplay-enhancements)
        source=source
        options+=("-DBRUNNER_SOURCE_DIR=$PWD/sdk")
        if [[ "$PROJECT" == gameplay-enhancements ]]; then
            test -f bMultiplayer/CMakeLists.txt
            options+=("-DBMULTIPLAYER_SOURCE_DIR=$PWD/bMultiplayer")
        fi ;;
    *) exit 2 ;;
esac
case "$BUILD_PLATFORM" in
    linux)
        export CC=gcc-14 CXX=g++-14
        if [[ "$source" == sdk ]]; then options+=(-DBRUNNER_BUILD_TESTS=ON); fi ;;
    windows)
        export CC=clang-cl CXX=clang-cl
        if [[ "$source" == sdk ]]; then options+=(-DBRUNNER_BUILD_TESTS=ON); fi
        options+=("-DCMAKE_PROJECT_INCLUDE=$PWD/sdk/tools/ci/clang-cl.cmake") ;;
    android)
        export ANDROID_NDK_HOME="$ANDROID_HOME/ndk/$ANDROID_NDK_VERSION"
        # Use the stable HID API even if the image also contains preview platforms.
        mkdir -p android-sdk/platforms
        ln -s "$ANDROID_HOME/platforms/android-37.1" android-sdk/platforms/
        ln -s "$ANDROID_HOME/build-tools" android-sdk/
        options+=("-DCMAKE_TOOLCHAIN_FILE=$PWD/sdk/cmake/toolchains/android-a64.cmake"
                  "-DBRUNNER_ANDROID_SDK=$PWD/android-sdk" -DBRUNNER_ANDROID_DEBUGGABLE=OFF) ;;
    *) exit 2 ;;
esac
if [[ "$BUILD_PLATFORM" != linux ]]; then
    options+=(-DBAUDIO_BUILD_TESTS=OFF -DBGRAPHICS_BUILD_TESTS=OFF -DGAMEPLAY_BUILD_TESTS=OFF -DBMULTIPLAYER_BUILD_TESTS=OFF)
fi
cmake -S "$source" -B build "${options[@]}"
jobs=$(( $(nproc) * 4 / 5 ))
targets=()
# A runtime-only Android build requires neither an APK nor its Java dependencies.
if [[ "$PROJECT" == bFoundry && "$BUILD_PLATFORM" != linux ]]; then
    targets=(--target bFoundry)
    if [[ "$BUILD_PLATFORM" == windows ]]; then targets+=(brunner-tests); fi
fi
cmake --build build "${targets[@]}" --parallel "$(( jobs > 0 ? jobs : 1 ))"
if [[ "$BUILD_PLATFORM" == linux ]]; then
    ctest --test-dir build --output-on-failure --no-tests=error -LE format
elif [[ "$BUILD_PLATFORM" == windows && "$source" == sdk ]]; then
    ctest --test-dir build --output-on-failure --no-tests=error --timeout 150 \
        -R '^foundry-(runner-(update|handoff)|identifier|binary-packet|network-.+)$'
fi
# Only allow redistributable assets into artifacts, including short-lived PR builds.
case "$PROJECT" in
    bRunner)
        case "$BUILD_PLATFORM" in
            android) cp build/bRunner.apk staged/ ;;
            linux|windows)
                mkdir staged/bin
                cp build/bin/brunner.png staged/bin/
                if [[ "$BUILD_PLATFORM" == linux ]]; then
                    cp build/bin/brunner build/bin/*.so staged/bin/
                else
                    cp build/bin/bRunner.exe build/bin/*.dll staged/bin/
                fi ;;
        esac ;;
    bFoundry) ;;
    *)
        rm -rf staged/mods/bundled
        if [[ "$PROJECT" == gameplay-enhancements ]]; then rm -rf staged/mods/bmultiplayer; fi
        if [[ "$PROJECT" == bGraphics ]]; then rm -rf staged/mods/bgraphics/assets/textures; fi ;;
esac
