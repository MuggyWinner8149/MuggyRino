#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
# SPDX-License-Identifier: MIT

"""Build the branded Finder window around a signed MuggyRino bundle."""

import argparse
from pathlib import Path

import dmgbuild


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bundle", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    bundle = args.bundle.resolve()
    if bundle.name != "MuggyRino.app" or not bundle.is_dir():
        parser.error("bundle must be the staged MuggyRino.app")

    ci = Path(__file__).resolve().parent
    dmgbuild.build_dmg(
        str(args.output.resolve()),
        "MuggyRino",
        settings={
            "files": [str(bundle)],
            "symlinks": {"Applications": "/Applications"},
            "format": "UDZO",
            "filesystem": "HFS+",
            "icon": str(ci.parent / "resources/muggyrino.icns"),
            "background": str(ci / "installer-art/mac-background.png"),
            "window_rect": ((160, 155), (624, 380)),
            "icon_size": 92,
            "text_size": 13,
            "icon_locations": {"MuggyRino.app": (155, 216), "Applications": (469, 216)},
            "show_status_bar": False,
            "show_toolbar": False,
            "show_pathbar": False,
            "show_sidebar": False,
        },
    )


if __name__ == "__main__":
    main()
