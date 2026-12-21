#!/usr/bin/env bash
set -euo pipefail
args=(--linux native-linux/mods --windows native-windows/mods --android native-android/mods
      --output output --native-shaders)
if [[ "$PROJECT" == bRunner ]]; then
    version=$(sed -nE 's/^project\(bRunner VERSION ([0-9.]+) .*/\1/p' sdk/CMakeLists.txt)
    [[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
    python3 sdk/tools/ci/bundle.py published
    python3 sdk/tools/package-release.py "${args[@]}" --version "$version" --published-mods published \
        --linux-bin native-linux/bin --windows-bin native-windows/bin --apk native-android/bRunner.apk
    (cd output/bRunner && sha256sum -c SHA256SUMS)
    mv output/bRunner dist
else
    python3 sdk/tools/package-release.py "${args[@]}" --mod "${PROJECT,,}"
    mv output/mods dist
    version=$(unzip -p dist/*.bmod mod.json | jq -er .version)
    (cd dist && sha256sum *.bmod > SHA256SUMS)
fi
echo "version=$version" >> "$GITHUB_OUTPUT"
# A PR must carry a new version before it can promote a package to main.
if [[ "${GITHUB_BASE_REF:-}" == main || "$GITHUB_REF" == refs/heads/main ]]; then
    last=$(gh api "repos/$GITHUB_REPOSITORY/releases/latest" --jq .tag_name)
    if [[ "$last" == "v$version" || $(printf '%s\n' "$last" "v$version" | sort -V | tail -1) != "v$version" ]]; then
        echo "::error::Bump the project version above $last before merging."
        exit 1
    fi
fi
