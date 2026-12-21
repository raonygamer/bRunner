#!/usr/bin/env bash
# Install ccache outside the restored directory. Only compiler results are shared.
set -euo pipefail
version=4.14.4
case "$RUNNER_OS" in
    Linux)
        file=ccache-$version-linux-x86_64-glibc.tar.gz
        digest=239cfd2344a3de92629c7a517fea55f6d81f72bfcfae16075e6415628a57202a ;;
    Windows)
        file=ccache-$version-windows-x86_64.zip
        digest=e3084bd3660319dd27d561edb95e33a926b11ca1617985ea50ed8a2ec24fe80e ;;
    *) exit 2 ;;
esac
curl -fsSL --proto '=https' --retry 3 -o "$file" "https://github.com/ccache/ccache/releases/download/v$version/$file"
echo "$digest  $file" | sha256sum -c -
if [[ "$RUNNER_OS" == Windows ]]; then
    unzip -qj "$file" '*/ccache.exe' -d compiler-tools
    cygpath -w "$PWD/compiler-tools" >> "$GITHUB_PATH"
else
    mkdir compiler-tools
    tar -xzf "$file" --strip-components=1 -C compiler-tools "${file%.tar.gz}/ccache"
    echo "$PWD/compiler-tools" >> "$GITHUB_PATH"
fi

# Distinguish the NDK from host Linux. ccache also checks the compiler, flags and headers per object.
case "$BUILD_PLATFORM" in
    linux) compiler=g++-14 ;;
    windows) compiler=clang-cl ;;
    android) compiler="$ANDROID_HOME/ndk/$ANDROID_NDK_VERSION/toolchains/llvm/prebuilt/linux-x86_64/bin/clang++" ;;
    *) exit 2 ;;
esac
toolchain=$("$compiler" --version | sha256sum | cut -c1-16)
echo "prefix=ccache-$version-$BUILD_PLATFORM-$toolchain-" >> "$GITHUB_OUTPUT"
