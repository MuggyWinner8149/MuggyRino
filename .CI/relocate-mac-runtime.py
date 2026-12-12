#!/usr/bin/env python3
"""Point app-bundle runtime links at the copies verified by the packaging step."""

import re
import subprocess
import sys
from pathlib import Path


def relocate(binary: Path, frameworks: Path) -> None:
    listing = subprocess.check_output(["otool", "-L", str(binary)], text=True)
    dependencies = {
        line.strip().split(" (compatibility version ", 1)[0]
        for line in listing.splitlines()
        if line.startswith(("\t/opt/", "\t/usr/local/"))
    }
    if binary.suffix == ".dylib":
        # otool -L also prints the library's own install ID.
        install_ids = subprocess.check_output(
            ["otool", "-D", str(binary)], text=True
        ).splitlines()
        dependencies.difference_update(line.strip() for line in install_ids)
    arguments = []
    for old in sorted(dependencies):
        framework = re.search(r"[^/]+\.framework/Versions/[^/]+/[^/]+$", old)
        name = framework[0] if framework else Path(old).name
        if name in ("libssl.dylib", "libcrypto.dylib"):
            name = name.replace(".dylib", ".3.dylib")
        if not (frameworks / name).is_file():
            raise SystemExit(f"Missing packaged dependency {name} for {binary.name}")
        arguments.extend(("-change", old, f"@executable_path/../Frameworks/{name}"))
    if arguments:
        subprocess.run(["install_name_tool", *arguments, str(binary)], check=True)


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit("Usage: relocate-mac-runtime.py MuggyRino.app")
    contents = Path(sys.argv[1]).resolve() / "Contents"
    frameworks = contents / "Frameworks"
    relocate(contents / "MacOS" / "MuggyRino", frameworks)
    for lib_name in ("libssl.3.dylib", "libcrypto.3.dylib"):
        lib = frameworks / lib_name
        if lib.is_file():
            relocate(lib, frameworks)


if __name__ == "__main__":
    main()
