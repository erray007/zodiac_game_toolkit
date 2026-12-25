#!/usr/bin/env python3
"""Checks the user reference in docs/api and its HTML rendering, and extracts its C and C++ examples for the build to compile (Task 14 of
the library-and-packs plan).

    python -I tools/check_docs.py check <docs/api> [--project-file <src/core/project_file.hpp>] [--plugin-headers <include/zodiac>]
    python -I tools/check_docs.py check-html <html folder> [--pages <docs/api>]
    python -I tools/check_docs.py extract <docs/api> <out_dir>

check reports every problem as one line "<page>:<line>: <problem>" and exits 1 when there is one, 0 otherwise:
- Links: every relative link (a file, a folder, "#anchor" or "file.md#anchor") of every page must name an existing file or folder, and an
  anchor must name a heading of the page it points into. Anchors follow GitHub's rules (github-slugger): the heading's text (inline code
  marks and link syntax dropped) in lower case, every character but letters, digits, spaces, "-" and "_" dropped, each space made "-";
  a repeated slug gets "-1", "-2" and so on, in page order. Links with a scheme (https:, mailto:) and links inside code are not checked.
- The Markdown subset (what tools/render_docs.py renders the way GitHub does), so a page that passes renders as GitHub shows it:
  - heading text outside code spans is ASCII without "<" (GitHub reads "<x>" as HTML, and slugs non-ASCII punctuation by rules this
    checker does not copy); a heading's closing "#" run needs a space before it, so "## C#" keeps its "#";
  - prose outside code spans (a link's text included, its target not) holds no "<" (HTML), no "*" emphasis, no "_" emphasis (a "_"
    inside a word is none; read across the lines of a paragraph too, and with a code span counting as punctuation), no "~"
    strikethrough, no backslash before punctuation (an escape) or before a backtick, no character reference ("&amp;", a name HTML5
    defines, or a number), no bare web or e-mail address (GitHub links it), no reference link or definition, and no link with a
    space or a title in its target;
  - blocks: a list line is "- " after an even number of spaces, one level deeper at most, and every line up to the next blank one
    belongs to the list; an item's own text starts no block (a heading, a quote, a nested list, a rule, a task box "[ ]"); no
    paragraph line starts another block GitHub renders (indented code, a quote, a table, a numbered or "*"
    or "+" list, HTML, a thematic break or setext underline, a heading indented by spaces, a "~~~" fence); no line outside code
    blocks ends in a hard break (two spaces or a backslash) or holds a tab.
- Page shape (so NVDA's heading and link lists work): one H1, on the first line; the second heading is "## Contents", whose section links
  to every other heading of the page; every other heading's section (up to the next heading) ends with the line
  "[Back to contents](#contents)"; every page but index.md links to index.md, and index.md links to every page; heading texts are unique
  within a page; no tables (a line starting with "|") and no images ("![") outside code; every fenced block names its language and is
  closed.
- With --project-file, the zodiac.toml page (project-file.md) has a heading "[<section>] section" for every section and "[<section>] <key>"
  for every key of project_file.hpp's project_file_keys, the list load_project warns against (a table inside a section, such as
  build.sign, is a section of its own).
- With --plugin-headers, every line of the plugin page's "c declaration" blocks is in plugin.h and of its "cpp declaration" blocks in
  plugin.hpp, compared without comments and with white space kept only between two word characters; a line ending in ";" may also stand
  for a definition, whose body follows its text there.
check-html checks the pages tools/render_docs.py wrote: each has lang="en" and a <title>, and every relative href names a file of the
folder and, after "#", an id of that file. With --pages, every page of that folder has its .html.
extract writes the body of every fenced block whose language is c or cpp to <out_dir>/<page stem>_<line>.<c|cpp> (line: the opening
fence's; "-" in the stem made "_"), after removing the .c and .cpp files out_dir held, and prints the written paths, one per line. A block
whose info string goes on with the word "declaration" ("```c declaration") quotes declarations, not a whole source file, and is left out.
Exit 0, or 2 on a usage error.
"""

import argparse
import re
import sys
from html.entities import html5
from html.parser import HTMLParser
from pathlib import Path

FENCE = re.compile(r"^ {0,3}(`{3,})(.*)$")
# A closing run of "#" counts only after white space, as CommonMark says: "## C#" is the heading "C#".
HEADING = re.compile(r"^(#{1,6})(?:[ \t]+(.*?))?(?:[ \t]+#+)?[ \t]*$")
# Link text may hold one level of balanced brackets, as "[[pack] writable](project-file.md#pack-writable)" does.
LINK = re.compile(r"!?\[((?:[^\[\]]|\[[^\[\]]*\])*)\]\(([^)\s]*)\)")
CODE_SPAN = re.compile(r"(`+)(.+?)\1")
SCHEME = re.compile(r"^[A-Za-z][A-Za-z0-9+.-]*:")
# github-slugger's removal set, restricted to ASCII (headings must be ASCII, see check): every punctuation mark but "-" and "_".
SLUG_DROP = re.compile(r"[\x00-\x1f!-,./:-@\[-^`{-~]")
BACK_LINK = "[Back to contents](#contents)"
# The block structure render_docs.py reads: a list line is "- " after an even number of spaces (two per level), and a paragraph line
# may not start another block construct GitHub would render (indented code, a quote, a table, a numbered or "*"/"+" list, HTML, a
# thematic break or a setext underline, a heading indented by one to three spaces, a "~~~" fence).
LIST_ITEM = re.compile(r"^( *)- (.*)$")
UNSUPPORTED = re.compile(r"^(?: {4,}\S|\s*>|\s*\||\s*\d+[.)] |\s*[*+] |\s*<|\s*(?:-+|\*{3,}|_{3,})\s*$|=+\s*$| {1,3}#{1,6}(?:[ \t]|$)| {0,3}~{3,})")
LIST_LINE = 'a list line must be "- " after an even number of spaces'
LIST_DEPTH = "a list may go only one level deeper at a time"
OUTSIDE = "this Markdown is outside the subset the manual renders"
# Inline Markdown that GitHub renders and render_docs.py prints as it is, looked for outside code spans and link targets:
# - "_" emphasis: a run that may open (not after a letter, digit or "_", before a non-space) and a later one that may close;
#   "_" inside a word, as in host_paths, is no emphasis;
# - "~" strikethrough (GitHub's extension), one or two tildes around text;
# - a backslash before ASCII punctuation, which GitHub drops (the escape), and one at the end of a line (a hard break);
# - a character reference ("&amp;", "&#38;", "&#x26;"), which GitHub turns into its character;
# - a reference link ("[text][label]", "[text][]") or its definition ("[label]: target"), and a link whose target has a space or a
#   title ("[text](a b)", "[text](a "t")"), which the subset's LINK does not read.
# - a bare web or e-mail address, which GitHub turns into a link (its autolink extension).
# The rules read the text with each code span replaced by NEUTRAL, a character that is neither a word character nor white space, as
# the span's backtick is to GitHub: "`x`_bar_" is emphasis there, which removing the span would hide.
NEUTRAL = "\x01"
UNDERSCORE_EMPHASIS = re.compile(r"(?<!\w)_+(?=[^\s_]).*?(?<=[^\s_])_+(?!\w)", re.S)
STRIKETHROUGH = re.compile(r"(?<!~)(~~?)(?=[^\s~]).*?(?<=[^\s~])\1(?!~)", re.S)
ESCAPE = re.compile(r"\\[!-/:-@\[-`{-~]")
ENTITY = re.compile(r"&(?:(#[0-9]{1,7}|#[xX][0-9A-Fa-f]{1,6})|([A-Za-z][A-Za-z0-9]{1,31}));")
# cmark-gfm's extended autolinks: http://, https:// and ftp:// addresses, www. ones and e-mail addresses (the left look-behinds
# let each run of address characters be tried once, so a long word costs linear time).
AUTOLINK = re.compile(r"(?i)(?<![\w/])(?:https?://|ftp://|www\.)\S|(?<![\w.+-])[\w.+-]+@[\w-]+(?:\.[\w-]+)+")
REFERENCE_DEFINITION = re.compile(r"^ {0,3}\[[^\]]+\]:")
# A list item's own text that GitHub reads as a block inside the item: a heading, a nested "- " list, a task box, a fence. The item's
# content starts at its first non-space character when one to four spaces follow the marker, so up to three more spaces may lead
# (four or more are an indented code block, which UNSUPPORTED reports).
ITEM_UNSUPPORTED = re.compile(r"^ {0,3}(?:#{1,6}(?:[ \t]|$)|- |\[[ xX]\](?: |$)|`{3,})")
TABLE = "tables read badly in a screen reader; use a list"
EMPHASIS_PROBLEM = 'GitHub reads "_" around text as emphasis; put the text in a code span'
STRIKETHROUGH_PROBLEM = 'GitHub reads "~" around text as strikethrough; put the text in a code span'
ESCAPE_PROBLEM = "GitHub drops a backslash before punctuation; put the text in a code span"
ENTITY_PROBLEM = 'GitHub reads "&name;" as a character reference; put the text in a code span'
AUTOLINK_PROBLEM = "GitHub turns a bare address into a link; write [text](address) or put it in a code span"
ESCAPED_BACKTICK_PROBLEM = "GitHub reads a backslash before a backtick as an escape, so no code span starts there; remove it"
INLINE_RULES = (
    (UNDERSCORE_EMPHASIS, EMPHASIS_PROBLEM),
    (STRIKETHROUGH, STRIKETHROUGH_PROBLEM),
    (ESCAPE, ESCAPE_PROBLEM),
)
REFERENCE_LINK = 'reference links are outside the subset; write "[text](target)"'
LINK_SYNTAX = "a link the subset cannot read (a space or a title in its target); write \"[text](target)\""
HARD_BREAK = "a line ending in two spaces or a backslash is a hard break on GitHub; remove it"
TAB = "a tab outside a code block counts as four spaces on GitHub; use spaces"


def escaped_backtick(line: str) -> bool:
    """Whether a backslash outside a code span escapes a backtick: GitHub then starts no code span there, while CODE_SPAN (and so
    render_docs.py) still reads one. Read left to right as CommonMark reads it: a backslash escapes the character after it, and a
    code span's content (a backslash in it included) is literal."""
    at = 0
    while at < len(line):
        if line[at] == "\\":
            if line.startswith("`", at + 1):
                return True
            at += 2
            continue
        if line[at] == "`":
            span = CODE_SPAN.match(line, at)
            if span:
                at = span.end()
                continue
            while at < len(line) and line[at] == "`":
                at += 1
            continue
        at += 1
    return False


def character_reference(match) -> bool:
    """Whether an ENTITY match is one GitHub converts: any numeric one, and a named one HTML5 defines (only those)."""
    return match.group(1) is not None or match.group(2) + ";" in html5


def prose_of(text: str) -> str:
    """The prose of a line whose code spans are NEUTRAL: link targets left out (only the text of a link is prose)."""
    return LINK.sub(lambda link: link.group(1), text)


def inline_problems(text: str, prose: str = None) -> list:
    """The inline-subset problems of one line's text, its code spans already NEUTRAL; prose is prose_of(text) when the caller has
    it already."""
    problems = []
    if prose is None:
        prose = prose_of(text)
    for pattern, problem in INLINE_RULES:
        if pattern.search(prose):
            problems.append(problem)
    if any(character_reference(match) for match in ENTITY.finditer(prose)):
        problems.append(ENTITY_PROBLEM)
    # A link's own text is no autolink on GitHub, so links are left out whole here.
    if AUTOLINK.search(LINK.sub(NEUTRAL, text)):
        problems.append(AUTOLINK_PROBLEM)
    if "][" in prose:
        problems.append(REFERENCE_LINK)
    elif "](" in prose:
        problems.append(LINK_SYNTAX)
    return problems


EXAMPLE_EXTENSIONS = {"c": ".c", "cpp": ".cpp"}
HEADERS = {"c": "plugin.h", "cpp": "plugin.hpp"}


def slug(text: str) -> str:
    """GitHub's anchor for a heading text, before the duplicate suffix."""
    return SLUG_DROP.sub("", text.lower()).replace(" ", "-")


def heading_text(raw: str) -> str:
    """The text GitHub slugs: inline code marks removed (their content kept) and links reduced to their text."""
    text = CODE_SPAN.sub(lambda match: match.group(2), raw)
    return LINK.sub(lambda match: match.group(1), text)


class Page:
    """One parsed page: headings (level, text, slug, line), links (target, line), fenced blocks (language, line, body), the lines
    outside code (line, text, the text with code spans removed) and the Markdown subset's problems (line, text)."""

    def __init__(self, name: str, text: str):
        self.name = name
        self.headings = []
        self.links = []
        self.blocks = []
        self.prose = []
        self.problems = []
        seen = {}
        fence = None
        # The depth of the list the previous line was in (render_docs.py reads every line up to a blank one as part of it), or None.
        list_depth = None
        # The paragraph being read: (line, its prose with code spans NEUTRAL) for each of its lines. GitHub reads emphasis and
        # strikethrough across the lines of a paragraph, so those two rules see the paragraph whole as well.
        paragraph = []

        def end_paragraph():
            if len(paragraph) > 1:
                joined = "\n".join(prose for _, prose in paragraph)
                for pattern, problem in ((UNDERSCORE_EMPHASIS, EMPHASIS_PROBLEM), (STRIKETHROUGH, STRIKETHROUGH_PROBLEM)):
                    if pattern.search(joined) and not any(pattern.search(prose) for _, prose in paragraph):
                        self.problems.append((paragraph[0][0], problem))
            paragraph.clear()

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
                end_paragraph()
                if list_depth is not None:
                    self.problems.append((number, LIST_LINE))
                    list_depth = None
                language = match.group(2).strip()
                if not language:
                    self.problems.append((number, "a fenced block must name its language"))
                fence = (match.group(1), language, number, [])
                continue
            # One pass over the code spans: NEUTRAL in their place, and without them (no page holds NEUTRAL itself).
            neutral = CODE_SPAN.sub(NEUTRAL, line)
            stripped = neutral.replace(NEUTRAL, "")
            prose = prose_of(neutral)
            self.prose.append((number, line, stripped))
            heading = HEADING.match(line)
            if escaped_backtick(line):
                self.problems.append((number, ESCAPED_BACKTICK_PROBLEM))
            if not line.strip():
                end_paragraph()
                list_depth = None
            else:
                item = LIST_ITEM.match(line)
                if heading or item or list_depth is not None:
                    end_paragraph()
                if list_depth is not None or (item and not heading):
                    if not item or len(item.group(1)) % 2:
                        self.problems.append((number, LIST_LINE))
                    else:
                        depth = len(item.group(1)) // 2
                        if depth > (list_depth + 1 if list_depth is not None else 0):
                            self.problems.append((number, LIST_DEPTH))
                        list_depth = depth
                        # The item's own text: a block GitHub would render inside the item (a heading, a quote, a nested list, a
                        # rule, a task box) is outside the subset too.
                        # (Item text starting with "<" has the HTML problem below already.)
                        own = item.group(2)
                        if ITEM_UNSUPPORTED.match(own) or (UNSUPPORTED.match(own) and not own.lstrip().startswith("<")):
                            self.problems.append((number, OUTSIDE))
                    if list_depth is None:
                        list_depth = 0
                elif not heading:
                    paragraph.append((number, prose))
                    # A table is a problem of its own (and render_docs.py refuses it through it); a line starting with "<" has the
                    # HTML problem below. Every other block GitHub would start here is OUTSIDE.
                    if line.lstrip().startswith("|"):
                        self.problems.append((number, TABLE))
                    elif UNSUPPORTED.match(line) and not line.lstrip().startswith("<"):
                        self.problems.append((number, OUTSIDE))
                if "\t" in stripped:
                    self.problems.append((number, TAB))
                # An odd run of backslashes ends the line with an escape-free backslash: a hard break; an even run is escaped ones.
                trailing = len(line) - len(line.rstrip("\\"))
                if not heading and (line.endswith("  ") or trailing % 2):
                    self.problems.append((number, HARD_BREAK))
                if not heading and REFERENCE_DEFINITION.match(line):
                    self.problems.append((number, REFERENCE_LINK))
            if heading:
                raw = heading.group(2) or ""
                outside = CODE_SPAN.sub("", raw)
                if "<" in outside or any(ord(c) > 127 for c in outside):
                    self.problems.append((number, 'heading text outside code spans must be ASCII without "<"'))
                text_of = heading_text(raw)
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
            elif "<" in stripped:
                self.problems.append((number, 'GitHub reads "<" outside a code span as HTML; put the text in a code span'))
            # A link's text is prose too (only its target is left out): a "*" there would be emphasis on GitHub.
            elif "*" in prose:
                self.problems.append((number, 'GitHub reads "*" outside a code span as emphasis; put the text in a code span'))
            for problem in inline_problems(CODE_SPAN.sub(NEUTRAL, heading.group(2) or "")) if heading else inline_problems(neutral, prose):
                self.problems.append((number, problem))
            for link in LINK.finditer(stripped):
                if link.group(0).startswith("!"):
                    continue
                self.links.append((link.group(2), number))
        end_paragraph()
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


def project_file_keys(header: str) -> tuple:
    """The sections and (section, key) pairs of project_file.hpp's project_file_keys array: its {"section","key"} entries."""
    block = re.search(r"project_file_keys\[\]=\{(.*?)\n\};", header, re.S)
    keys = set(re.findall(r'\{"([\w.]+)","(\w+)"\}', block.group(1))) if block else set()
    return {section for section, _ in keys}, keys


# What project_file_keys must find at least, so a change of project_file.hpp's layout that the pattern no longer sees fails loudly.
KNOWN_KEYS = {("game", "main"), ("game", "name"), ("modules", "static"), ("diagnostics", "console"), ("build.sign", "command"), ("pack", "writable"), ("release", "run_as_admin")}


def project_file_problems(pages: dict, header: str) -> list:
    sections, keys = project_file_keys(header)
    problems = []
    missing = KNOWN_KEYS - keys
    if missing:
        problems.append(("project-file.md", 1, f"check_docs.py no longer finds {sorted(missing)} in project_file.hpp's project_file_keys; update project_file_keys"))
    page = pages.get("project-file.md")
    if page is None:
        return problems + [("project-file.md", 1, "docs/api needs project-file.md, the zodiac.toml reference")]
    texts = {text for _, text, _, _ in page.headings}
    for section in sorted(sections):
        if f"[{section}] section" not in texts:
            problems.append(("project-file.md", 1, f'no heading "[{section}] section"'))
    for section, key in sorted(keys):
        if f"[{section}] {key}" not in texts:
            problems.append(("project-file.md", 1, f'no heading "[{section}] {key}" for the key project_file_keys lists'))
    return problems


def normalized_code(text: str) -> str:
    """C or C++ text without comments, its white space kept, as one space, only between two word characters."""
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", " ", text)
    text = re.sub(r"\s+", " ", text).strip()
    return re.sub(r"(?<=\W) | (?=\W)", "", text)


def header_problems(pages: dict, headers: Path) -> list:
    problems = []
    page = pages.get("plugins.md")
    if page is None:
        return [("plugins.md", 1, "docs/api needs plugins.md, the plugin reference")]
    texts = {language: normalized_code((headers / name).read_text(encoding="utf-8")) for language, name in HEADERS.items()}
    quoted = 0
    for info, number, body in page.blocks:
        words = info.split()
        if len(words) != 2 or words[1] != "declaration" or words[0] not in HEADERS:
            continue
        text = texts[words[0]]
        for offset, line in enumerate(body.splitlines(), start=1):
            wanted = normalized_code(line)
            if not wanted:
                continue
            quoted += 1
            if wanted in text or (wanted.endswith(";") and wanted[:-1] + "{" in text):
                continue
            problems.append(("plugins.md", number + offset, f'"{line.strip()}" is not in {HEADERS[words[0]]}'))
    if not quoted:
        problems.append(("plugins.md", 1, "plugins.md quotes no declaration of plugin.h or plugin.hpp"))
    return problems


def check(folder: Path, project_file: Path = None, plugin_headers: Path = None) -> list:
    pages = read_pages(folder)
    problems = link_problems(folder, pages) + shape_problems(pages)
    if project_file is not None:
        problems += project_file_problems(pages, project_file.read_text(encoding="utf-8"))
    if plugin_headers is not None:
        problems += header_problems(pages, plugin_headers)
    return sorted(problems)


class HtmlPage(HTMLParser):
    """The ids, the hrefs (with their lines), the html element's lang and whether a <title> with text exists."""

    def __init__(self, text: str):
        super().__init__(convert_charrefs=True)
        self.ids = set()
        self.hrefs = []
        self.lang = None
        self.title = ""
        self.in_title = False
        self.feed(text)
        self.close()

    def handle_starttag(self, tag, attrs):
        values = dict(attrs)
        if "id" in values:
            self.ids.add(values["id"])
        if tag == "html":
            self.lang = values.get("lang")
        if tag == "title":
            self.in_title = True
        if tag == "a" and "href" in values:
            self.hrefs.append((values["href"], self.getpos()[0]))

    def handle_endtag(self, tag):
        if tag == "title":
            self.in_title = False

    def handle_data(self, data):
        if self.in_title:
            self.title += data


def check_html(folder: Path, pages: Path = None) -> list:
    parsed = {path.name: HtmlPage(path.read_text(encoding="utf-8")) for path in sorted(folder.glob("*.html"))}
    problems = []
    if "index.html" not in parsed:
        problems.append(("index.html", 1, "the rendered manual has no index.html"))
    if pages is not None:
        for page in sorted(pages.glob("*.md")):
            if page.with_suffix(".html").name not in parsed:
                problems.append((page.with_suffix(".html").name, 1, f"{page.name} was not rendered"))
    for name, page in parsed.items():
        if page.lang != "en":
            problems.append((name, 1, 'the html element needs lang="en"'))
        if not page.title.strip():
            problems.append((name, 1, "the page needs a <title>"))
        for href, number in page.hrefs:
            if SCHEME.match(href):
                continue
            path_part, _, anchor = href.partition("#")
            target = path_part or name
            into = parsed.get(target)
            if into is None:
                if not (folder / target).exists():
                    problems.append((name, number, f'"{href}" names a file that does not exist'))
                continue
            if anchor and anchor not in into.ids:
                problems.append((name, number, f'"{href}" names an id that {target} lacks'))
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


def report(problems: list, prefix: str, folder: Path, done: str) -> int:
    for page, number, problem in problems:
        print(f"{prefix}{page}:{number}: {problem}")
    if problems:
        print(f"{len(problems)} problems in {folder.as_posix()}", file=sys.stderr)
        return 1
    print(done)
    return 0


def main(argv: list) -> int:
    parser = argparse.ArgumentParser(description="Checks docs/api and its HTML rendering, and extracts its C and C++ examples.")
    commands = parser.add_subparsers(dest="command", required=True)
    check_command = commands.add_parser("check")
    check_command.add_argument("folder", type=Path)
    check_command.add_argument("--project-file", type=Path)
    check_command.add_argument("--plugin-headers", type=Path)
    html_command = commands.add_parser("check-html")
    html_command.add_argument("folder", type=Path)
    html_command.add_argument("--pages", type=Path)
    extract_command = commands.add_parser("extract")
    extract_command.add_argument("folder", type=Path)
    extract_command.add_argument("out_dir", type=Path)
    arguments = parser.parse_args(argv)
    if arguments.command == "extract":
        for path in extract(arguments.folder, arguments.out_dir):
            print(path.as_posix())
        return 0
    if arguments.command == "check-html":
        problems = check_html(arguments.folder, arguments.pages)
        return report(problems, f"{arguments.folder.as_posix()}/", arguments.folder, f"the rendered manual is fine: {len(list(arguments.folder.glob('*.html')))} pages")
    problems = check(arguments.folder, arguments.project_file, arguments.plugin_headers)
    return report(problems, "docs/api/", arguments.folder, f"docs/api is fine: {len(read_pages(arguments.folder))} pages")


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
