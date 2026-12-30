#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
# SPDX-License-Identifier: MIT

"""Rehearse a packaged upgrade with a disposable, populated profile."""

import argparse
import hashlib
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location(
    "muggyrino_fixture", Path(__file__).with_name("muggyrino-soak.py")
)
fixture = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fixture)

VERSION = r"v?(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})"
ASSETS = {
    "macos": ("MuggyRino-macos-universal.dmg", "MuggyRino-macos-universal-preview.dmg"),
    "windows-x64": ("MuggyRino-windows-x64-setup.exe",),
    "windows-arm64": ("MuggyRino-windows-arm64-setup.exe",),
    "linux-x64": ("MuggyRino-linux-x86_64.AppImage",),
    "linux-arm64": ("MuggyRino-linux-aarch64.AppImage",),
}
ROOMS = ("soak_00", "soak_01")
FILTER_ID = "59d3d3d2-b3e3-4d70-b6e5-b1818d8ba765"


def version_parts(value):
    match = re.fullmatch(VERSION, value)
    if not match:
        raise ValueError(f"Expected a stable MuggyRino version, got {value!r}")
    return tuple(map(int, match.groups()))


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


class IncompletePackage(ValueError):
    pass


def verify_package(path, digest, size):
    if path.stat().st_size != size or sha256(path) != digest:
        raise IncompletePackage(
            f"Package contents do not match the verified copy of {path.name}"
        )


def download_release(repo, tag, platform, output, portable=False):
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9-]*/MuggyRino", repo, re.IGNORECASE):
        raise ValueError("The release repository must be owner/MuggyRino")
    endpoint = "latest"
    if tag:
        version_parts(tag)
        endpoint = f"tags/{tag}"
    release = json.loads(
        subprocess.check_output(
            [
                "gh",
                "api",
                "--hostname",
                "github.com",
                f"repos/{repo}/releases/{endpoint}",
            ],
            timeout=45,
        )
    )
    release_tag = release["tag_name"]
    version_parts(release_tag)
    if release["draft"] or release["prerelease"] or (tag and tag != release_tag):
        raise ValueError("Expected the published, stable MuggyRino release")
    assets = {entry["name"]: entry for entry in release["assets"]}
    choices = ASSETS[platform]
    if portable and platform.startswith("windows-"):
        arch = platform.removeprefix("windows-")
        choices = (f"MuggyRino-windows-{arch}-portable.zip",)
    for name in choices:
        if name in assets:
            asset = assets[name]
            break
    else:
        raise ValueError(f"{release_tag} has no MuggyRino {platform} installer")
    digest = re.fullmatch(r"sha256:([0-9a-f]{64})", asset.get("digest") or "")
    if not digest or asset["state"] != "uploaded" or not 0 < asset["size"] <= 1024**3:
        raise ValueError(f"{release_tag} has no usable digest or size for {name}")

    output.mkdir(parents=True, exist_ok=True)
    destination = output / name
    if destination.exists():
        verify_package(destination, digest[1], asset["size"])
    else:
        with tempfile.TemporaryDirectory(dir=output) as staging:
            download = Path(staging) / name
            subprocess.run(
                [
                    "gh",
                    "release",
                    "download",
                    release_tag,
                    "--repo",
                    repo,
                    "--pattern",
                    name,
                    "--output",
                    str(download),
                ],
                check=True,
                timeout=180,
            )
            verify_package(download, digest[1], asset["size"])
            download.replace(destination)
    return destination, release_tag


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def write_json(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False) + "\n", encoding="utf-8")


def populate_profile(directory):
    fixture.seed_profile(directory, ROOMS, 128)
    settings = directory / "Settings" / "settings.json"
    preferences = read_json(settings)
    preferences.update(
        {
            "appearance": {"theme": {"name": "Light"}, "badges": {"scale": 1.3}},
            "filtering": {
                "filters": [
                    {
                        "name": "Upgrade fixture filter",
                        "filter": 'channel.name == "soak_00"',
                        "id": FILTER_ID,
                    }
                ]
            },
            "moltorino": {"tray": {"hideOnClose": False}},
        }
    )
    write_json(settings, preferences)
    layout_file = directory / "Settings" / "window-layout.json"
    layout = read_json(layout_file)
    layout["windows"][0]["tabs"][0]["splits2"]["filters"] = [FILTER_ID]
    write_json(layout_file, layout)
    misc = directory / "Misc"
    misc.mkdir()
    write_json(
        misc / "saved-chat-drafts.json",
        {
            "version": 1,
            "drafts": {
                hashlib.sha256(
                    b"twitch:soak_00"
                ).hexdigest(): "A draft from before the upgrade.",
            },
        },
    )
    write_json(
        misc / "saved-messages.json",
        {
            "version": 1,
            "messages": [
                {
                    "key": FILTER_ID,
                    "messageId": "upgrade-fixture-message",
                    "platform": "Twitch",
                    "channel": ROOMS[0],
                    "author": "viewer01",
                    "text": "Save this before upgrading.",
                    "note": "Check after restart",
                    "sentAt": "",
                }
            ],
        },
    )


def profile_state(directory):
    settings = read_json(directory / "Settings" / "settings.json")
    layout = read_json(directory / "Settings" / "window-layout.json")
    main = next(window for window in layout["windows"] if window["type"] == "main")
    tabs = []
    for tab in main["tabs"]:
        split = tab["splits2"]
        tabs.append(
            {
                "title": tab["title"],
                "selected": tab.get("selected", False),
                "channel": split["data"]["name"],
                "anonymous": split["data"].get("anonymous", False),
                "filters": split.get("filters", []),
            }
        )
    return {
        "theme": settings["appearance"]["theme"]["name"],
        "badge_size": settings["appearance"]["badges"]["scale"],
        "filters": settings["filtering"]["filters"],
        "tabs": tabs,
        "drafts": read_json(directory / "Misc" / "saved-chat-drafts.json"),
        "saved_messages": read_json(directory / "Misc" / "saved-messages.json"),
    }


def run(command, **options):
    subprocess.run(
        [str(part) for part in command],
        check=True,
        timeout=120,
        env=fixture.application_environment(),
        **options,
    )


def install_package(platform, package, program, work, portable=False):
    if platform.startswith("windows"):
        run(
            [
                package,
                "/VERYSILENT",
                "/SUPPRESSMSGBOXES",
                "/NORESTART",
                "/SP-",
                f"/DIR={program}",
            ]
        )
        return program / "MuggyRino.exe", program

    if platform.startswith("linux"):
        program.mkdir(exist_ok=True)
        staged = program / "download.AppImage"
        image = program / "MuggyRino.AppImage"
        shutil.copyfile(package, staged)
        staged.chmod(0o755)
        staged.replace(image)
        run([image, "--appimage-extract"], cwd=work, stdout=subprocess.DEVNULL)
        unpacked = work / "squashfs-root"
        binary_dir = unpacked / "usr" / "bin"
        dependencies = subprocess.check_output(
            ["ldd", str(binary_dir / "MuggyRino")],
            text=True,
            timeout=20,
            env=fixture.application_environment(),
        )
        missing = [
            line.strip() for line in dependencies.splitlines() if "=> not found" in line
        ]
        if missing:
            raise RuntimeError("Missing Linux desktop libraries: " + ", ".join(missing))
        return unpacked / "AppRun", binary_dir

    bundle = program / "MuggyRino.app"
    staged = work / bundle.name
    with tempfile.TemporaryDirectory(dir=work) as mount:
        run(["hdiutil", "verify", package], stdout=subprocess.DEVNULL)
        run(
            [
                "hdiutil",
                "attach",
                "-readonly",
                "-nobrowse",
                "-mountpoint",
                mount,
                package,
            ],
            stdout=subprocess.DEVNULL,
        )
        try:
            source = Path(mount) / bundle.name
            run(["codesign", "--verify", "--deep", "--strict", source])
            run(["ditto", source, staged])
        finally:
            run(["hdiutil", "detach", mount], stdout=subprocess.DEVNULL)
    binary_dir = Path("Contents/MacOS")
    program.mkdir(exist_ok=True)
    previous = work / "previous.app"
    if bundle.exists():
        # A local portable profile is carried across explicitly. CI exercises
        # the ordinary external profile with the entire app bundle replaced.
        if portable:
            for name in ("modes", "Settings", "Misc", "Logs", "Cache"):
                source = bundle / binary_dir / name
                if source.is_dir():
                    shutil.copytree(source, staged / binary_dir / name)
                elif source.is_file():
                    shutil.copy2(source, staged / binary_dir / name)
        bundle.replace(previous)
    try:
        staged.replace(bundle)
    except OSError:
        if previous.exists():
            previous.replace(bundle)
        raise
    if portable:
        (bundle / binary_dir / "modes").write_text("portable\n", encoding="utf-8")
    return bundle / binary_dir / "MuggyRino", bundle / binary_dir


def app_version(executable, binary_dir):
    run([executable, "--moltorino-release-identity"])
    marker = binary_dir / ".moltorino-release-identity-probe.json"
    result = read_json(marker)["publicVersion"]
    marker.unlink()
    return result


def quit_normally(process):
    if sys.platform == "win32":
        run(
            [
                "powershell.exe",
                "-NoProfile",
                "-NonInteractive",
                "-Command",
                f"$p = Get-Process -Id {process.pid}; if (!$p.CloseMainWindow()) {{ exit 1 }}",
            ]
        )
    else:
        process.terminate()  # MuggyRino handles SIGTERM by saving and quitting.
    if process.wait(timeout=30) != 0:
        raise RuntimeError("MuggyRino failed to shut down normally")


def launch_options(options, platform, version):
    if platform == "linux-x64" and version_parts(version) <= (1, 0, 33):
        # These published AppImages predate the PCRE2 JIT launcher fix.
        # New candidates are tested with their packaged launcher defaults.
        return options | {"QT_ENABLE_REGEXP_JIT": "0"}
    return options


def reopen(executable, profile, version, first_message, output, options):
    settings = profile / "Settings" / "settings.json"
    preferences = read_json(settings)
    # The fixture has no accounts or plugins. Dismiss the first-run card in
    # the fixture and use the same launch command as a normal installation.
    preferences.setdefault("muggyrino", {}).setdefault("welcome", {})[
        "lastSeenVersion"
    ] = version
    write_json(settings, preferences)
    server = fixture.ChatServer(ROOMS)
    with (
        fixture.serving(server) as port,
        fixture.serving(fixture.LocalProxy(port)) as proxy_port,
        output.open("wb") as log,
    ):
        env = fixture.fixture_environment(port, proxy_port) | options
        process = subprocess.Popen(
            [str(executable)],
            stdout=log,
            stderr=subprocess.STDOUT,
            env=env,
        )
        try:
            fixture.wait_for(server.ready, process, 65, "opening both saved chats")
            server.send(first_message, 4)
            logs = fixture.LogCheck(profile / "Logs/Twitch/Channels", len(ROOMS))
            fixture.wait_for(
                lambda: logs.caught_up(first_message + 4),
                process,
                20,
                "saving the numbered messages",
            )
            if logs.unexpected or logs.lines != (first_message + 4) * len(ROOMS):
                raise RuntimeError(
                    "A saved chat dropped, duplicated, or reordered messages"
                )
            quit_normally(process)
        finally:
            fixture.stop_copy(process)
    return profile_state(profile)


def verify_state(expected, actual):
    for key, value in expected.items():
        if key == "badge_size" and abs(value - actual[key]) < 0.00001:
            continue
        if value != actual[key]:
            raise RuntimeError(f"The upgraded profile changed {key}")


def check_upgrade(args):
    hosted = os.environ.get("RUNNER_ENVIRONMENT") == "github-hosted"
    if args.platform.startswith("windows") and (sys.platform != "win32" or not hosted):
        raise ValueError(
            "The Windows setup check needs an isolated GitHub-hosted Windows runner"
        )
    if args.platform == "macos" and sys.platform != "darwin":
        raise ValueError("The DMG check needs a Mac")
    if args.platform.startswith("linux") and not sys.platform.startswith("linux"):
        raise ValueError("The AppImage check needs Linux")

    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    report = {"platform": args.platform, "status": "running", "steps": []}
    options = {}
    portable = args.platform == "macos" and not hosted
    profile = None
    cleanup_profile = False
    try:
        before = args.previous
        previous_tag = args.previous_tag
        if args.repo:
            before, previous_tag = download_release(
                args.repo, previous_tag, args.platform, output / "downloads"
            )
        before = before.resolve()
        candidate = args.candidate.resolve()
        digest = sha256(candidate)
        if args.sums:
            expected_record = f"{digest}  {candidate.name}"
            if (
                expected_record
                not in args.sums.read_text(encoding="utf-8").splitlines()
            ):
                raise ValueError(
                    "The candidate is missing from the verified build checksums"
                )
        if args.platform.startswith("linux"):
            profile = output / "profiles/MuggyRino"
            options["XDG_DATA_HOME"] = str(profile.parent)
            # Match the graphics backends used by the AppImage smoke tests.
            options["QT_QPA_PLATFORM"] = (
                "minimal" if args.platform == "linux-x64" else "xcb"
            )
            options["APPIMAGE"] = str(output / "program/MuggyRino.AppImage")
        elif not portable:
            root = (
                Path(os.environ["LOCALAPPDATA"])
                if sys.platform == "win32"
                else Path.home() / "Library/Application Support"
            )
            profile = root / "MuggyRino"
            profile.mkdir()  # Refuse to overwrite any existing host profile.
            cleanup_profile = True
        report["profile_mode"] = "portable" if portable else "standard"

        program = output / "program"
        previous_work = output / "install-previous"
        previous_work.mkdir()
        old, old_bin = install_package(
            args.platform, before, program, previous_work, portable
        )
        if portable:
            profile = old_bin
        previous_version = app_version(old, old_bin)
        if previous_tag and version_parts(previous_version) != version_parts(
            previous_tag
        ):
            raise RuntimeError(
                "The previous installer version differs from its release"
            )
        if version_parts(previous_version) >= version_parts(args.version):
            raise RuntimeError(
                "The candidate must be newer than the previous installer"
            )
        report.update(previous=previous_version, candidate=args.version)
        old_options = launch_options(options, args.platform, previous_version)
        populate_profile(profile)
        expected = profile_state(profile)
        verify_state(
            expected,
            reopen(
                old, profile, previous_version, 0, output / "previous.log", old_options
            ),
        )
        report["steps"].append(
            "previous package loaded and saved the populated profile"
        )

        with tempfile.TemporaryDirectory(dir=output) as staging:
            partial = Path(staging) / candidate.name
            with candidate.open("rb") as source, partial.open("wb") as destination:
                destination.write(
                    source.read(min(65536, candidate.stat().st_size // 2))
                )
            try:
                verify_package(partial, digest, candidate.stat().st_size)
            except IncompletePackage:
                pass
            else:
                raise RuntimeError("An interrupted package transfer was accepted")
        verify_state(
            expected,
            reopen(
                old,
                profile,
                previous_version,
                4,
                output / "after-interruption.log",
                old_options,
            ),
        )
        report["steps"].append("incomplete transfer rejected and previous app reopened")

        verify_package(candidate, digest, candidate.stat().st_size)
        candidate_work = output / "install-candidate"
        candidate_work.mkdir()
        current, current_bin = install_package(
            args.platform, candidate, program, candidate_work, portable
        )
        version = app_version(current, current_bin)
        if version_parts(version) != version_parts(args.version):
            raise RuntimeError(
                "The installed candidate does not match the expected version"
            )
        verify_state(expected, profile_state(profile))
        current_options = launch_options(options, args.platform, version)
        verify_state(
            expected,
            reopen(
                current, profile, version, 8, output / "candidate.log", current_options
            ),
        )
        verify_state(
            expected,
            reopen(
                current,
                profile,
                version,
                12,
                output / "candidate-reopen.log",
                current_options,
            ),
        )
        report["steps"].append(
            "candidate installed and the same profile survived two launches"
        )
        report.update(status="passed", ordered_messages=16 * len(ROOMS))
    except Exception as error:
        report.update(status="failed", error=str(error))
        raise
    finally:
        fixture.save_result(output, report)
        if cleanup_profile:
            shutil.rmtree(profile)
    print(json.dumps(report, indent=2))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    fetch = commands.add_parser(
        "fetch", help="Fetch and check an official packaged release"
    )
    fetch.add_argument("--repo", required=True)
    fetch.add_argument("--tag")
    fetch.add_argument("--platform", choices=ASSETS, required=True)
    fetch.add_argument("--output", type=Path, required=True)
    fetch.add_argument("--portable", action="store_true", help="Fetch the portable Windows ZIP")
    upgrade = commands.add_parser(
        "upgrade", help="Install, reopen, and compare an existing profile"
    )
    old = upgrade.add_mutually_exclusive_group(required=True)
    old.add_argument("--repo")
    old.add_argument("--previous", type=Path)
    upgrade.add_argument("--previous-tag")
    upgrade.add_argument("--platform", choices=ASSETS, required=True)
    upgrade.add_argument("--candidate", type=Path, required=True)
    upgrade.add_argument("--version", required=True)
    upgrade.add_argument("--sums", type=Path)
    upgrade.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.command == "fetch":
        package, _ = download_release(
            args.repo, args.tag, args.platform, args.output.resolve(), args.portable
        )
        print(package)
    else:
        version_parts(args.version)
        check_upgrade(args)


if __name__ == "__main__":
    main()
