# Releases

Work on `dev`. Open a pull request into `main` when the release is ready. Bump the CMake project version above the latest published tag. The required `verify` job waits for formatting, all three Release builds, Linux tests, package checks and, in bFoundry, clang-tidy. Each new version merged into `main` creates a GitHub release tagged `v<project version>` at the merged commit. A pull request never publishes.

The mod repositories pin their shared workflows and bRunner SDK by commit. Advance the pins together when a mod needs a new SDK. All three bRunner packages contain the pinned bFoundry runtime. Each mod publishes its own universal `.bmod` through its repository and mod.io.

The separate co-op `.bpack` preserves the original bFoundry, bGraphics, bMultiplayer and Gameplay+ archives from GitHub. bAudio ships separately. After a mod API change, publish the matching mods before opening the bRunner release PR. Publish bMultiplayer before Gameplay+ when Gameplay+ needs its new API.

Development builds run the offline pack tests and build the runner packages. Pull requests to `main` and pushes to `main` also fetch the latest public releases from the [pack list](../tools/ci/pack.json), verify their checksums and build the pack. A mismatched `api_version` blocks assembly. The optional `declared_dependencies` labels never affect this check.

## GitHub environments

Allow only the branch `main` in the `release` environment. Keep the `validation` environment empty. The publishing jobs use the repository's short-lived GitHub token.

| Setting in release | Kind | Repository | Purpose |
| --- | --- | --- | --- |
| ANDROID_KEYSTORE | Secret | bRunner | Base64 of the original Android signing keystore. The signing job checks the certificate fingerprint and 16 KB alignment. |
| MODIO_READ_KEY | Secret | bRunner and bFoundry | Public game key distributed with Browse. |
| MODIO_SOURCES | Variable | bRunner and bFoundry | Optional JSON object mapping trusted mod UUIDs to numeric profile IDs. |
| MODIO_MOD_ID | Variable | Each mod | Numeric profile ID of the destination on game 15104. |
| MODIO_TOKEN | Secret | Each mod | Raw mod.io read/write OAuth token of a team member with upload rights. |

The upload job sends the same universal archive to [mod.io](https://docs.mod.io/restapi/docs/add-modfile) with a ZIP filename. It checks the remote version and checksum before retrying. If credentials are missing or the service is unavailable, the GitHub release remains available. Fix the settings and rerun only the failed upload job while its artifact is retained. If the fix requires changing only a mod’s `.github/workflows/build.yml`, the same version can be merged to retry publication. The checks still run and the upload uses the byte-identical GitHub archive. Any source change requires a new version. Platform moderation can still delay visibility.

bJIT and bKRNL publish their own Linux, Windows and Android SDKs with commit-based tags. They do not use mod.io.

## Incremental builds

The native workflow restores ccache by platform and compiler version. Successful builds on `dev` save up to 256 MB per platform. Pull requests and `main` only restore. Each job starts with a clean build directory and still runs its normal checks. See **Build and test** for the hit counts. Signing and publishing run in separate jobs.
