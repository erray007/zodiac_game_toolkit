#!/usr/bin/env python3
"""Gives the build of another commit the archives of the dependencies that this build has downloaded, so that they are not fetched again.

    python -I tools/share_downloads.py <from> <to>

Both are the folders of FetchContent (FETCHCONTENT_BASE_DIR), such as .deps/windows-release and build/main/_deps; <to> need not exist yet.
Only the archives are copied, not the sources: the other build extracts them and applies the patches of its own commit. CMake checks an archive
that is there against the hash in that commit's cmake/Dependencies.cmake, and downloads it when it is missing or another one, so an archive that
the other commit does not use does no harm. With no archive in <from> nothing is copied, and the other build downloads everything. Exit codes:
0, or 2 when <from> is not a folder.
"""

import argparse
import shutil
import sys
from pathlib import Path


def share(source: Path, target: Path) -> list[Path]:
    """Copies every archive below source to its place below target unless something is there, and returns their paths relative to both."""
    copied = []
    # Where ExternalProject, which FetchContent uses, keeps an archive; the folders beside it hold the marks of the finished steps.
    for archive in sorted(source.glob("*-subbuild/*-populate-prefix/src/*")):
        place = archive.relative_to(source)
        if not archive.is_file() or (target / place).exists():
            continue
        (target / place).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(archive, target / place)
        copied.append(place)
    return copied


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Copies downloaded dependency archives to the folder of another build.")
    parser.add_argument("source", metavar="from", type=Path, help="the FetchContent folder that has them")
    parser.add_argument("target", metavar="to", type=Path, help="the FetchContent folder of the other build")
    args = parser.parse_args(argv)
    if not args.source.is_dir():
        print(f"share_downloads: {args.source} is not a folder", file=sys.stderr)
        return 2
    for place in share(args.source, args.target):
        print(f"share_downloads: {place.name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
