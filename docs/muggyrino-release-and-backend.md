# MuggyRino release packages and backend priorities

## Release packages

[MuggyRino native packages](../.github/workflows/build.yml) builds macOS, Windows, and Linux packages. A manual run builds all targets or one selected platform and uploads the packages to the workflow run for testing. In a public GitHub repository named `MuggyRino`, pushing a stable tag such as `v1.2.3` starts a public release build. The tag must match the version in `CMakeLists.txt`. The tagged builds use that repository as their update feed.

| OS target | Release files |
| --- | --- |
| macOS 12 or later, Intel and Apple Silicon | `MuggyRino-macos-universal.dmg` |
| Windows 10 (1809 or later) and Windows 11, x64 | `MuggyRino-windows-x64-setup.exe` and `MuggyRino-windows-x64-portable.zip` |
| Windows 11, Arm64 | `MuggyRino-windows-arm64-setup.exe` and `MuggyRino-windows-arm64-portable.zip` |
| Linux x86-64, Ubuntu 22.04 baseline (glibc 2.35) | `MuggyRino-linux-x86_64.AppImage` |
| Linux ARM64, Ubuntu 24.04 baseline (glibc 2.39) | `MuggyRino-linux-aarch64.AppImage` |

The workflow requires both Windows installer smoke tests, both Linux AppImage launches, and launches of the macOS package on Intel and Apple silicon before it publishes. It checks the downloaded workflow artifacts against the platform builds' SHA-256 checksums, then prepares a draft release. A retry preserves matching uploads. The release goes public after all seven packages match their expected sizes and digests.

Set the repository variable `MUGGYRINO_MAC_PREVIEW=true` to publish the manual Mac preview alongside stable Windows and Linux packages. The preview uses the distinct name `MuggyRino-macos-universal-preview.dmg` and appears in the release notes. macOS may block a downloaded preview because it has no Apple notarization. Clear the variable and configure signing credentials to publish a notarized Mac DMG through a future version tag.

After publishing, the workflow checks the public GitHub endpoint used by **Check for updates** and confirms that the latest stable release has every verified package. For each public update, push the source and a matching version tag. GitHub Actions handles the packages and release publication from that tag.

After changing Qt or Mac packaging, run **MuggyRino native packages** with the `macos` platform before tagging. It builds the universal DMG and smoke-tests it on Apple silicon and Intel macOS 15. Tagged releases also rehearse upgrades from the previous public version. macOS 12 is the bundle's deployment target. A runtime compatibility check on macOS 12 needs a Mac running that version.

On Windows, Setup adds a Start menu shortcut. The portable ZIP stores the profile in the extracted folder. On Linux, make the AppImage executable before opening it. If the desktop cannot mount the AppImage, run it with `--appimage-extract-and-run`.

MuggyRino moves YouTube and TikTok logins saved in existing settings into the system credential store. Windows protects these entries with the current Windows account. On Linux, use a desktop session with an unlocked Secret Service keyring. Keep the entire portable folder when moving it on the same system. Reconnect accounts when moving to a different system or if an older login could not be associated with the current profile.

New settings backups and exports omit the old YouTube and TikTok credentials. A backup made before this change can still contain them. Keep such copies private.

Clients built with the correct public MuggyRino feed can discover a newer release and download the matching asset. The workflow's `updateRepository` input lets a manual build target that feed for testing. Users of a build without a feed need to install a feed-enabled package once. Test upgrades and profile retention on all supported platforms against an earlier feed-enabled build. Windows Authenticode signing uses a separate publisher certificate or signing service. Until that is set up, Windows can show an unknown-publisher prompt for the generated installer.

The update button shows download progress and the target version on hover. Hiding the card leaves the download running. Cancel or quit to discard a download in progress. MuggyRino checks the package size and SHA-256 before offering the next action. AppImages that can be replaced in place offer **Restart now**. Windows Setup, portable archives, and Mac disk images open for installation after the download.

For tagged publication, set the GitHub repository variable `MUGGYRINO_MAC_SIGN_IDENTITY` to the Developer ID Application certificate identity. Store the following as repository secrets for the hosted macOS runner.

| Secret | Value |
| --- | --- |
| `MUGGYRINO_MAC_CERTIFICATE_BASE64` | Base64-encoded PKCS#12 export of the Developer ID Application certificate and private key |
| `MUGGYRINO_MAC_CERTIFICATE_PASSWORD` | Password for that export |
| `MUGGYRINO_MAC_NOTARY_KEY_BASE64` | Base64-encoded App Store Connect team API key file |
| `MUGGYRINO_MAC_NOTARY_KEY_ID` | API key identifier |
| `MUGGYRINO_MAC_NOTARY_ISSUER` | App Store Connect issuer ID |

The workflow imports these into a temporary keychain and passes the identity and notarization profile to the [macOS packaging script](../.CI/package-muggyrino-macos.sh). Manual workflow builds still produce an ad hoc signed DMG for local testing.

The Mac bundle requires native launches and the package verifier checks both CPU slices in the app, media helpers, plugins, and frameworks. Run local startup checks on the Mac's native architecture. The CI smoke tests run on both Intel and Apple Silicon hosts.

### Download page and package managers

The [download page](https://muggywinner8149.github.io/MuggyRino/) reads the latest public GitHub release. Once the updater feed has passed its checks, the release workflow deploys the page with a fresh saved listing for visitors whose network cannot reach the GitHub API. Run **Publish MuggyRino download page** from `main` to refresh the page on its own. The `github-pages` environment allows `main` and stable release tags.

The package workflow produces WinGet metadata for both current Windows Setup downloads after the public update feed passes its checks. Microsoft’s package repository handles WinGet validation and publication. The Mac DMG preview and Linux AppImages remain available from the download page.

## Backend changes worth making

1. Keep native Qt Widgets and C++ for the interface and platform integration. Establish measured CPU, memory, first-paint, and scroll latency on 1, 10, and 30 active splits. Keep decoding, remote enrichment, and storage out of paint and layout callbacks.
2. Give each provider a small shared event contract for message, room state, and connection changes. Scope account authorization to the provider adapter. Coalesce refresh signals per split, preserve per-room ordering, deduplicate provider event IDs, and retain explicit reconnect gaps. Deliver real chat promptly while bounding lower-priority appearance and metadata work.
3. Use one SQLite WAL writer for opt-in chat history and separate read connections for text search and cursor-based pagination. Batch commits and hydrate only a window of messages around the reading position. Keep the current profile's history behind limits and provider retention rules. Surface coverage gaps alongside results.
4. Treat a background as a workload with a visibility budget. Pause hidden animation, use a bounded image cache, and set a per-profile frame cap. Keep async decoding outside Qt's painting loop. Put external media and provider helpers behind typed input/output contracts so they can be upgraded or restarted independently.
5. Keep backend bindings narrow. Validate JSON shapes, expose stale data honestly, and deduplicate subscriptions. Use replayable fixtures for each adapter and benchmark representative bursts before changing frameworks or adding another runtime.
