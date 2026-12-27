#!/usr/bin/env bash
# SPDX-License-Identifier: MIT

set -euo pipefail

attestation_inputs=false
if [[ ${1:-} == --attestation-inputs ]]; then
    attestation_inputs=true
    shift
fi
if [[ $# -ne 1 ]]; then
    echo "Usage: $0 [--attestation-inputs] artifact-directory" >&2
    exit 2
fi

repo=${GITHUB_REPOSITORY:?Missing release repository}
tag=${GITHUB_REF_NAME:?Missing release tag}
commit=${MUGGYRINO_RELEASE_COMMIT:?Missing verified build commit}
stable='(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})'
repository_pattern='^[A-Za-z0-9][A-Za-z0-9-]{0,38}/[Mm][Uu][Gg][Gg][Yy][Rr][Ii][Nn][Oo]$'

if [[ ! "$repo" =~ $repository_pattern || ! "$tag" =~ ^v$stable$ || ! "$commit" =~ ^[0-9a-f]{40}$ ]]; then
    echo 'Invalid MuggyRino release repository, tag, or build commit.' >&2
    exit 1
fi

if ! gh api "repos/$repo" --jq '.private' | grep -qx false; then
    echo 'The MuggyRino release repository must be publicly readable.' >&2
    exit 1
fi

mac_asset=${MUGGYRINO_MAC_RELEASE_ASSET:-MuggyRino-macos-universal.dmg}
case "$mac_asset" in
    MuggyRino-macos-universal.dmg | MuggyRino-macos-universal-preview.dmg) ;;
    *)
        echo 'Invalid macOS release package name.' >&2
        exit 1
        ;;
esac

packages=(
    "$1/MuggyRino-macos-universal/$mac_asset"
    "$1/MuggyRino-windows-x64/MuggyRino-windows-x64-setup.exe"
    "$1/MuggyRino-windows-x64/MuggyRino-windows-x64-portable.zip"
    "$1/MuggyRino-windows-arm64/MuggyRino-windows-arm64-setup.exe"
    "$1/MuggyRino-windows-arm64/MuggyRino-windows-arm64-portable.zip"
    "$1/MuggyRino-linux-x86_64/MuggyRino-linux-x86_64.AppImage"
    "$1/MuggyRino-linux-aarch64/MuggyRino-linux-aarch64.AppImage"
)

expected_assets='[]'
for package in "${packages[@]}"; do
    if [[ ! -f "$package" || ! -s "$package" ]]; then
        echo "Missing or empty release artifact $package" >&2
        exit 1
    fi
    sha256=$(sha256sum "$package" | awk '{print $1}')
    # PowerShell writes manifests with CRLF on Windows.
    if ! tr -d '\r' < "${package%/*}/SHA256SUMS" | grep -Fx "$sha256  ${package##*/}" > /dev/null; then
        echo "Release artifact $package did not match its build checksum." >&2
        exit 1
    fi
    size=$(wc -c < "$package")
    expected_assets=$(jq -c --arg name "${package##*/}" --arg digest "sha256:$sha256" --argjson size "$size" '
        . + [{name: $name, digest: $digest, size: $size, state: "uploaded"}]
    ' <<< "$expected_assets")
done

verify_tag() {
    local ref="refs/tags/$tag"
    local remote_commit
    remote_commit=$(git ls-remote --exit-code "https://github.com/$repo.git" "$ref" "$ref^{}" |
        awk -v ref="$ref" '$2 == ref {tag = $1} $2 == ref "^{}" {commit = $1} END {print (commit ? commit : tag)}')
    if [[ "$remote_commit" != "$commit" ]]; then
        echo 'The remote release tag no longer points to the built commit.' >&2
        return 1
    fi
}

load_releases() {
    gh api --paginate --slurp "repos/$repo/releases?per_page=100"
}

tag_release() {
    jq -c --arg tag "$tag" '.[][] | select(.tag_name == $tag)'
}

verify_latest_version() {
    if ! jq -e --arg tag "$tag" --arg stable "^v?$stable$" '
        def version: sub("^v"; "") | split(".") | map(tonumber);
        all(.[][] | select(.draft == false and .prerelease == false) | .tag_name | select(test($stable));
            version < ($tag | version))
    ' > /dev/null; then
        echo 'A stable MuggyRino release at this version or newer is already published.' >&2
        return 1
    fi
}

missing_draft_assets() {
    jq -ces --argjson expected "$expected_assets" '
        if length != 1 or .[0].draft != true or .[0].prerelease != false or (.[0].assets | type) != "array" then
            error("Expected exactly one stable draft release for this tag")
        else
            [.[0].assets[] | {name, digest, size, state}] as $uploaded |
            if ($uploaded | length) != ($uploaded | unique_by(.name) | length) then
                error("The draft has duplicate asset names")
            elif ($uploaded - $expected | length) != 0 then
                error("The draft has assets outside the verified build")
            else
                ($expected - $uploaded) | map(.name)
            end
        end
    '
}

wait_for_draft() {
    local require_all_assets=$1
    local attempt
    for attempt in {1..6}; do
        releases=$(load_releases) || return 1
        verify_latest_version <<< "$releases" || return 1
        release=$(tag_release <<< "$releases") || return 1
        if [[ -n "$release" ]]; then
            missing=$(missing_draft_assets <<< "$release") || return 1
            if [[ "$require_all_assets" == false || "$missing" == '[]' ]]; then
                return 0
            fi
        fi
        if [[ "$attempt" != 6 ]]; then
            sleep 5
        fi
    done
    echo 'GitHub has not listed the expected release draft and assets yet.' >&2
    return 1
}

verify_tag
if [[ "$attestation_inputs" == true ]]; then
    {
        printf 'subjects<<MUGGYRINO_RELEASE_SUBJECTS\n'
        printf '%s\n' "${packages[@]}"
        printf 'MUGGYRINO_RELEASE_SUBJECTS\n'
    } >> "${GITHUB_OUTPUT:?Missing workflow output file}"
    exit 0
fi
releases=$(load_releases)
verify_latest_version <<< "$releases"

release=$(tag_release <<< "$releases")
if [[ -z "$release" ]]; then
    notes=(--generate-notes)
    if [[ "$mac_asset" == MuggyRino-macos-universal-preview.dmg ]]; then
        notes+=(--notes 'Windows and Linux can use **Check for updates**. The Mac DMG is a manual preview for Intel and Apple silicon. It has no Apple notarization, so macOS may block it.')
    fi
    gh release create "$tag" --repo "$repo" --title "MuggyRino ${tag#v}" \
        --verify-tag "${notes[@]}" --draft
    wait_for_draft false
else
    missing=$(missing_draft_assets <<< "$release")
fi

if [[ "$missing" != '[]' ]]; then
    upload=()
    for package in "${packages[@]}"; do
        if jq -e --arg name "${package##*/}" 'index($name) != null' <<< "$missing" > /dev/null; then
            upload+=("$package")
        fi
    done

    # Keep matching uploads in place when resuming an interrupted release.
    verify_tag
    gh release upload "$tag" "${upload[@]}" --repo "$repo"
    wait_for_draft true
fi

verify_latest_version <<< "$releases"
verify_tag
gh release edit "$tag" --repo "$repo" --draft=false --latest
if [[ -n "${GITHUB_OUTPUT:-}" ]]; then
    printf 'assets=%s\n' "$expected_assets" >> "$GITHUB_OUTPUT"
fi
