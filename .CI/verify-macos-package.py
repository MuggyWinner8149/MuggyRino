#!/usr/bin/env python3
"""Check native launch settings and both Mach-O slices at the package baseline."""

import plistlib
import re
import subprocess
import sys
from pathlib import Path

MACH_O_MAGIC = {
    bytes.fromhex(magic)
    for magic in (
        "feedface", "cefaedfe", "feedfacf", "cffaedfe",
        "cafebabe", "bebafeca", "cafebabf", "bfbafeca",
    )
}
ARCHITECTURES = {"arm64", "x86_64"}
SYSTEM_PREFIXES = ("/System/Library/", "/usr/lib/")


def output(*command: str) -> str:
    return subprocess.check_output(command, text=True)


def version_parts(version: str) -> tuple[int, ...]:
    parts = tuple(map(int, version.split(".")))
    return parts + (0,) * (3 - len(parts))


def verify_binary(path: Path, deployment_target: tuple[int, ...]) -> list[str]:
    errors = []
    architectures = set(output("lipo", "-archs", str(path)).split())
    if architectures != ARCHITECTURES:
        return [f"expected arm64 and x86_64, found {', '.join(sorted(architectures))}"]
    for arch in sorted(ARCHITECTURES):
        build = output("vtool", "-arch", arch, "-show-build", str(path))
        minimum = re.search(r"^\s*(?:minos|version)\s+(\d+(?:\.\d+){1,2})\s*$", build, re.M)
        if not minimum or version_parts(minimum[1]) > deployment_target:
            found = minimum[1] if minimum else "unknown"
            errors.append(f"{arch} deployment target {found}")

        # otool includes the dylib's ID in this listing. It must be relocatable too.
        links = output("otool", "-arch", arch, "-L", str(path))
        for library in re.findall(r"^\t(/.+?) \(compatibility version ", links, re.M):
            if not library.startswith(SYSTEM_PREFIXES):
                errors.append(f"{arch} has an absolute library path {library}")
    return errors


def main() -> None:
    bundle = Path(sys.argv[1])
    target = version_parts(sys.argv[2])
    contents = bundle / "Contents"
    main_binary = contents / "MacOS" / "MuggyRino"
    if not main_binary.is_file():
        raise SystemExit(f"Missing executable {main_binary}")
    with (contents / "Info.plist").open("rb") as file:
        if plistlib.load(file).get("LSRequiresNativeExecution") is not True:
            raise SystemExit("MuggyRino must require native macOS launches.")

    checked = 0
    errors = []
    for path in sorted(contents.rglob("*")):
        if path.is_symlink() or not path.is_file():
            continue
        with path.open("rb") as file:
            if file.read(4) not in MACH_O_MAGIC:
                continue
        checked += 1
        for problem in verify_binary(path, target):
            errors.append(f"{path.relative_to(bundle)}: {problem}")
    if not checked or errors:
        raise SystemExit("\n".join(errors) or "No Mach-O binaries were found.")
    print(f"Verified {checked} universal binaries for macOS {sys.argv[2]} and later.")


if __name__ == "__main__":
    main()
