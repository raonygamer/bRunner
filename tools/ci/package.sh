#!/usr/bin/env bash
set -euo pipefail
args=(--linux native-linux/mods --windows native-windows/mods --android native-android/mods
      --output output --native-shaders)
if [[ "$PROJECT" == bRunner ]]; then
    version=$(sed -nE 's/^project\(bRunner VERSION ([0-9.]+) .*/\1/p' sdk/CMakeLists.txt)
    [[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
    # Development builds can advance the mod ABI before the corresponding releases exist.
    # Require the real, matching pack both when validating a release PR and when publishing.
    if [[ "${GITHUB_BASE_REF:-}" == main || "$GITHUB_REF" == refs/heads/main ]]; then
        python3 sdk/tools/ci/bundle.py published
        args+=(--published-mods published)
    fi
    python3 sdk/tools/package-release.py "${args[@]}" --version "$version" \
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
# A source change requires a new version. A publishing workflow repair can retry the original mod.
if [[ "${GITHUB_BASE_REF:-}" == main || "$GITHUB_REF" == refs/heads/main ]]; then
    last=$(gh release list --repo "$GITHUB_REPOSITORY" --limit 1 --exclude-drafts --exclude-pre-releases \
        --json tagName --jq '.[0].tagName // ""')
    if [[ -z "$last" ]]; then
        echo "First release of $PROJECT."
    elif [[ "$PROJECT" != bRunner && "$last" == "v$version" ]]; then
        gh api "repos/$GITHUB_REPOSITORY/compare/$last...$GITHUB_SHA" |
            jq -e '.behind_by == 0 and (.files | length) == 1 and
                   .files[0].status == "modified" and .files[0].filename == ".github/workflows/build.yml"' >/dev/null ||
            { echo "::error::Bump the project version above $last before merging."; exit 1; }
        # A rebuild may differ. Only the file already on GitHub may be mirrored to mod.io.
        archive="${PROJECT,,}-$version.bmod"
        gh release download "$last" --repo "$GITHUB_REPOSITORY" --dir published \
            --pattern "$archive" --pattern SHA256SUMS
        (cd published && sha256sum "$archive" | cmp - SHA256SUMS)
        mv "published/$archive" published/SHA256SUMS dist/
    elif [[ "$last" == "v$version" || $(printf '%s\n' "$last" "v$version" | sort -V | tail -1) != "v$version" ]]; then
        echo "::error::Bump the project version above $last before merging."
        exit 1
    fi
fi
