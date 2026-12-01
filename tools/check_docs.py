#!/usr/bin/env python3
"""Checks the user reference in docs/api, and extracts its C and C++ examples for the build to compile (Task 14 of the library-and-packs plan).

    python -I tools/check_docs.py check <docs/api> [--project-file <src/core/project_file.cpp>]
    python -I tools/check_docs.py extract <docs/api> <out_dir>

check reports every problem as one line "<page>:<line>: <problem>" and exits 1 when there is one, 0 otherwise:
- Links: every relative link (a file, a folder, "#anchor" or "file.md#anchor") of every page must name an existing file or folder, and an
  anchor must name a heading of the page it points into. Anchors follow GitHub's rules (github-slugger): the heading's text (inline code
  marks and link syntax dropped) in lower case, every character but letters, digits, spaces, "-" and "_" dropped, each space made "-";
  a repeated slug gets "-1", "-2" and so on, in page order. Links with a scheme (https:, mailto:) and links inside code are not checked.
- Page shape (so NVDA's heading and link lists work): one H1, on the first line; the second heading is "## Contents", whose section links
  to every other heading of the page; every other heading's section (up to the next heading) ends with the line
  "[Back to contents](#contents)"; every page but index.md links to index.md, and index.md links to every page; heading texts are unique
  within a page; no tables (a line starting with "|") and no images ("![") outside code; every fenced block names its language and is
  closed.
- With --project-file, the zodiac.toml page (project-file.md) has a heading "[<section>] section" for every section and "[<section>] <key>"
  for every key that project_file.cpp reads (project_file_keys; a key that is a table of its own, such as [build] sign, is its section).
extract writes the body of every fenced block whose language is c or cpp to <out_dir>/<page stem>_<line>.<c|cpp> (line: the opening
fence's; "-" in the stem made "_"), after removing the .c and .cpp files out_dir held, and prints the written paths, one per line. A block
whose info string goes on with the word "declaration" ("```c declaration") quotes declarations, not a whole source file, and is left out.
Exit 0, or 2 on a usage error.
"""

import argparse
import re
import sys
from pathlib import Path

FENCE = re.compile(r"^ {0,3}(`{3,})(.*)$")
HEADING = re.compile(r"^(#{1,6})[ \t]+(.*?)[ \t]*#*[ \t]*$")
# Link text may hold one level of balanced brackets, as "[[pack] writable](project-file.md#pack-writable)" does.
LINK = re.compile(r"!?\[((?:[^\[\]]|\[[^\[\]]*\])*)\]\(([^)\s]*)\)")
CODE_SPAN = re.compile(r"(`+)(.+?)\1")
SCHEME = re.compile(r"^[A-Za-z][A-Za-z0-9+.-]*:")
# github-slugger's removal set, restricted to ASCII (the pages' headings are ASCII): every punctuation mark but "-" and "_".
SLUG_DROP = re.compile(r"[\x00-\x1f!-,./:-@\[-^`{-~]")
BACK_LINK = "[Back to contents](#contents)"
EXAMPLE_EXTENSIONS = {"c": ".c", "cpp": ".cpp"}


def slug(text: str) -> str:
    """GitHub's anchor for a heading text, before the duplicate suffix."""
    return SLUG_DROP.sub("", text.lower()).replace(" ", "-")


def heading_text(raw: str) -> str:
    """The text GitHub slugs: inline code marks removed (their content kept) and links reduced to their text."""
    text = CODE_SPAN.sub(lambda match: match.group(2), raw)
    return LINK.sub(lambda match: match.group(1), text)


class Page:
    """One parsed page: headings (level, text, slug, line), links (target, line), fenced blocks (language, line, body) and the lines
    outside code (line, text, the text with code spans removed)."""

    def __init__(self, name: str, text: str):
        self.name = name
        self.headings = []
        self.links = []
        self.blocks = []
        self.prose = []
        self.problems = []
        seen = {}
        fence = None
        for number, line in enumerate(text.splitlines(), start=1):
            match = FENCE.match(line)
            if fence is not None:
                if match and match.group(1).startswith(fence[0]) and not match.group(2).strip():
                    self.blocks.append((fence[1], fence[2], "\n".join(fence[3]) + "\n"))
                    fence = None
                else:
                    fence[3].append(line)
                continue
            if match:
                language = match.group(2).strip()
                if not language:
                    self.problems.append((number, "a fenced block must name its language"))
                fence = (match.group(1), language, number, [])
                continue
            stripped = CODE_SPAN.sub("", line)
            self.prose.append((number, line, stripped))
            heading = HEADING.match(line)
            if heading:
                text_of = heading_text(heading.group(2))
                base = slug(text_of)
                anchor = base
                if anchor in seen:
                    count = seen[base]
                    while anchor in seen:
                        count += 1
                        anchor = f"{base}-{count}"
                    seen[base] = count
                seen[anchor] = 0
                self.headings.append((len(heading.group(1)), text_of, anchor, number))
            for link in LINK.finditer(stripped):
                if link.group(0).startswith("!"):
                    continue
                self.links.append((link.group(2), number))
        if fence is not None:
            self.problems.append((fence[2], "the fenced block is not closed"))

    def anchors(self) -> set:
        return {anchor for _, _, anchor, _ in self.headings}


def read_pages(folder: Path) -> dict:
    return {path.name: Page(path.name, path.read_text(encoding="utf-8")) for path in sorted(folder.glob("*.md"))}


def link_problems(folder: Path, pages: dict) -> list:
    problems = []
    for page in pages.values():
        for target, number in page.links:
            if not target:
                problems.append((page.name, number, "an empty link target"))
                continue
            if SCHEME.match(target):
                continue
            path_part, _, anchor = target.partition("#")
            if path_part:
                resolved = (folder / path_part).resolve()
                if not resolved.exists():
                    problems.append((page.name, number, f'"{target}" names a file that does not exist'))
                    continue
                into = pages.get(resolved.name) if resolved.parent == folder.resolve() else None
                if into is None and anchor and resolved.suffix == ".md":
                    into = Page(resolved.name, resolved.read_text(encoding="utf-8"))
            else:
                into = page
            if anchor and (into is None or anchor not in into.anchors()):
                problems.append((page.name, number, f'"{target}" names an anchor that no heading has'))
    return problems


def shape_problems(pages: dict) -> list:
    problems = []
    for page in pages.values():
        for number, problem in page.problems:
            problems.append((page.name, number, problem))
        for number, line, stripped in page.prose:
            if line.lstrip().startswith("|"):
                problems.append((page.name, number, "tables read badly in a screen reader; use a list"))
            if "![" in stripped:
                problems.append((page.name, number, "images are not allowed; describe it in text"))
        headings = page.headings
        if not headings or headings[0][0] != 1 or headings[0][3] != 1:
            problems.append((page.name, 1, "the page must start with its H1 title on the first line"))
        for level, text, _, number in headings[1:]:
            if level == 1:
                problems.append((page.name, number, f'"{text}" is a second H1'))
        texts = {}
        for _, text, _, number in headings:
            if text in texts:
                problems.append((page.name, number, f'the heading "{text}" repeats line {texts[text]}'))
            else:
                texts[text] = number
        if len(headings) < 2 or headings[1][1] != "Contents" or headings[1][0] != 2:
            problems.append((page.name, headings[1][3] if len(headings) > 1 else 1, 'the second heading must be "## Contents"'))
            continue
        lines = {number: line for number, line, _ in page.prose}
        contents_start = headings[1][3]
        contents_end = headings[2][3] if len(headings) > 2 else max(lines, default=contents_start) + 1
        listed = {target[1:] for target, number in page.links if contents_start < number < contents_end and target.startswith("#")}
        for index, (level, text, anchor, number) in enumerate(headings):
            if index < 2:
                continue
            if anchor not in listed:
                problems.append((page.name, number, f'the Contents list has no link to "{text}"'))
            end = headings[index + 1][3] if index + 1 < len(headings) else None
            body = [lines[n] for n in sorted(lines) if n > number and (end is None or n < end) and lines[n].strip()]
            if not body or body[-1].strip() != BACK_LINK:
                problems.append((page.name, number, f'the section "{text}" must end with {BACK_LINK}'))
        if page.name != "index.md" and not any(target.partition("#")[0] == "index.md" for target, _ in page.links):
            problems.append((page.name, 1, "the page must link to index.md"))
    index = pages.get("index.md")
    if index is None:
        problems.append(("index.md", 1, "docs/api needs index.md, the table of contents"))
    else:
        linked = {target.partition("#")[0] for target, _ in index.links}
        for name in pages:
            if name != "index.md" and name not in linked:
                problems.append(("index.md", 1, f"the table of contents has no link to {name}"))
    return problems


def project_file_keys(source: str) -> tuple:
    """The sections and (section, key) pairs project_file.cpp reads: section(root,"s"); string_array, boolean and pattern_array calls with
    a literal section and key; output_mode(*s,"k"); (*s)->get("k"); and {"k",&project.s.k} pairs. A key that names a section of its own
    ("[build] sign" when "build.sign" is a section) counts as that section only."""
    sections = set(re.findall(r'section\(root,"([\w.]+)"\)', source))
    keys = set(re.findall(r'(?:string_array|boolean|pattern_array)\([^,()]+,"([\w.]+)","(\w+)"', source))
    keys |= set(re.findall(r'output_mode\(\*(\w+),"(\w+)"', source))
    keys |= set(re.findall(r'\(\*(\w+)\)->get\("(\w+)"\)', source))
    keys |= {(section, key) for key, section in re.findall(r'"(\w+)",&project\.(\w+)\.\1\b', source)}
    sections |= {section for section, _ in keys}
    keys = {(section, key) for section, key in keys if f"{section}.{key}" not in sections}
    return sections, keys


# What project_file_keys must find at least, so a change to project_file.cpp's style that the patterns no longer see fails loudly.
KNOWN_KEYS = {("game", "main"), ("game", "name"), ("modules", "static"), ("diagnostics", "console"), ("build.sign", "command"), ("pack", "writable"), ("release", "run_as_admin")}


def project_file_problems(pages: dict, source: str) -> list:
    sections, keys = project_file_keys(source)
    problems = []
    missing = KNOWN_KEYS - keys
    if missing:
        problems.append(("project-file.md", 1, f"check_docs.py no longer finds {sorted(missing)} in project_file.cpp; update project_file_keys"))
    page = pages.get("project-file.md")
    if page is None:
        return problems + [("project-file.md", 1, "docs/api needs project-file.md, the zodiac.toml reference")]
    texts = {text for _, text, _, _ in page.headings}
    for section in sorted(sections):
        if f"[{section}] section" not in texts:
            problems.append(("project-file.md", 1, f'no heading "[{section}] section"'))
    for section, key in sorted(keys):
        if f"[{section}] {key}" not in texts:
            problems.append(("project-file.md", 1, f'no heading "[{section}] {key}" for the key project_file.cpp reads'))
    return problems


def check(folder: Path, project_file: Path = None) -> list:
    pages = read_pages(folder)
    problems = link_problems(folder, pages) + shape_problems(pages)
    if project_file is not None:
        problems += project_file_problems(pages, project_file.read_text(encoding="utf-8"))
    return sorted(problems)


def extract(folder: Path, out_dir: Path) -> list:
    out_dir.mkdir(parents=True, exist_ok=True)
    for old in list(out_dir.glob("*.c")) + list(out_dir.glob("*.cpp")):
        old.unlink()
    written = []
    for name, page in read_pages(folder).items():
        for info, number, body in page.blocks:
            words = info.split()
            extension = EXAMPLE_EXTENSIONS.get(words[0]) if words else None
            if extension is None or "declaration" in words[1:]:
                continue
            target = out_dir / f"{Path(name).stem.replace('-', '_')}_{number}{extension}"
            target.write_text(body, encoding="utf-8", newline="\n")
            written.append(target)
    return written


def main(argv: list) -> int:
    parser = argparse.ArgumentParser(description="Checks docs/api and extracts its C and C++ examples.")
    commands = parser.add_subparsers(dest="command", required=True)
    check_command = commands.add_parser("check")
    check_command.add_argument("folder", type=Path)
    check_command.add_argument("--project-file", type=Path)
    extract_command = commands.add_parser("extract")
    extract_command.add_argument("folder", type=Path)
    extract_command.add_argument("out_dir", type=Path)
    arguments = parser.parse_args(argv)
    if arguments.command == "extract":
        for path in extract(arguments.folder, arguments.out_dir):
            print(path.as_posix())
        return 0
    problems = check(arguments.folder, arguments.project_file)
    for page, number, problem in problems:
        print(f"docs/api/{page}:{number}: {problem}")
    if problems:
        print(f"{len(problems)} problems in {arguments.folder.as_posix()}", file=sys.stderr)
        return 1
    print(f"docs/api is fine: {len(read_pages(arguments.folder))} pages")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
