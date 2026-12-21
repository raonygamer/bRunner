# Releases

Work on `dev`. Open a pull request into `main` when the release is ready. Bump the CMake project version above the latest published tag. The required `verify` job waits for formatting, all three Release builds, Linux tests, package checks and, in bFoundry, clang-tidy. Each merge into `main` creates a GitHub release tagged `v<project version>` at the merged commit. A pull request never publishes.

The mod repositories pin the shared workflows and the matching bRunner SDK by commit. Advance their pins together when a mod needs a new SDK. bRunner builds its own pinned runtime. Its desktop archives and separate mod pack take the most recent published version of each optional mod, keeping an existing newer version from the previous pack. The APK includes bFoundry alone.

## GitHub environments

Allow only the branch `main` in the `release` environment. Keep the `validation` environment empty. The publishing jobs use the repository's short-lived GitHub token.

| Setting in release | Kind | Repository | Purpose |
| --- | --- | --- | --- |
| ANDROID_KEYSTORE | Secret | bRunner | Base64 of the original Android signing keystore. The signing job checks the certificate fingerprint and 16 KB alignment. |
| MODIO_READ_KEY | Secret | bRunner and bFoundry | Public game key distributed with Browse. |
| MODIO_SOURCES | Variable | bRunner and bFoundry | Optional JSON object mapping trusted mod UUIDs to numeric profile IDs. |
| MODIO_BAUDIO_ID | Variable | bRunner | Public bAudio profile to check for a newer scanned download. |
| MODIO_MOD_ID | Variable | Each mod | Numeric profile ID of the destination on game 15104. |
| MODIO_TOKEN | Secret | Each mod | Raw mod.io read/write OAuth token of a team member with upload rights. |

The upload job sends the same universal archive to [mod.io](https://docs.mod.io/restapi/docs/add-modfile) with a ZIP filename. It checks the remote version and checksum before retrying. If credentials are missing or the service is unavailable, the GitHub release remains available. Fix the settings and rerun only the failed upload job while its artifact is retained. Platform moderation can still delay visibility.

bJIT and bKRNL publish their own Linux, Windows and Android SDKs with commit-based tags. They do not use mod.io.
