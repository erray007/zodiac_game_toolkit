#!/usr/bin/env python3
"""Renders the user reference (docs/api/*.md) to HTML for the kit's docs folder, the manual the Start menu opens (Task 14, fix round 1).

    python -I tools/render_docs.py <docs/api> <out_dir>

Why a renderer of our own instead of cmark-gfm: the pages use a small Markdown subset that tools/check_docs.py enforces (ATX headings, "-"
lists nested by two spaces, paragraphs, fenced code blocks, code spans and inline links; no HTML, emphasis, tables or images), so about a
hundred lines render it exactly, with no third-party code to build, license or update, and the element ids come from check_docs.Page, the
same slugs the link checker verifies. Anything outside the subset stops the rendering with "<page>:<line>: <what>", so a page can never
render differently from what GitHub shows without the build failing.

For every page X.md it writes X.html: <!DOCTYPE html>, <html lang="en">, a <title> (the H1's text, then " - Zodiac reference"; index.md's
is "Zodiac reference"), a link to style.css, and the page in <main>: headings at their own level with GitHub's anchor as id, paragraphs,
<ul> lists, <pre><code class="language-X"> for code blocks, <code> for code spans and <a> for links, "Y.md" and "Y.md#z" rewritten to
"Y.html" and "Y.html#z". It also writes style.css: system colours (Canvas, CanvasText, LinkText), so Windows high contrast themes apply,
and no script anywhere. Stale .html and .css files in out_dir are removed first. Prints the files written; exit 0, or 1 on a page outside
the subset.
"""

import html
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_docs

LIST_ITEM = re.compile(r"^( *)- (.*)$")
# Lines a paragraph may not start with: other block constructs GitHub would render, which the subset leaves out.
UNSUPPORTED = re.compile(r"^(?: {4,}\S|\s*>|\s*\||\s*\d+[.)] |\s*[*+] |\s*<|\s*(?:-{3,}|\*{3,}|_{3,})\s*$|=+\s*$)")
STYLE = """body{margin:0 auto;max-width:50rem;padding:1rem;font-family:system-ui,"Segoe UI",sans-serif;font-size:1.1rem;line-height:1.5;color:CanvasText;background:Canvas}
a{color:LinkText}
a:focus{outline:2px solid}
code{font-family:Consolas,"Cascadia Mono",monospace}
pre{overflow-x:auto;padding:0.5rem;border:1px solid}
"""


class RenderError(Exception):
    pass


def href_of(target: str) -> str:
    if check_docs.SCHEME.match(target):
        return target
    path, mark, anchor = target.partition("#")
    if path.endswith(".md"):
        path = path[:-3] + ".html"
    return path + mark + anchor


def inline(text: str) -> str:
    """Code spans, links (whose text may hold code spans and one level of brackets) and escaped text."""
    out = []
    at = 0
    while at < len(text):
        if text[at] == "`":
            span = check_docs.CODE_SPAN.match(text, at)
            if span:
                out.append("<code>" + html.escape(span.group(2), quote=False) + "</code>")
                at = span.end()
                continue
        if text[at] == "[":
            link = check_docs.LINK.match(text, at)
            if link:
                out.append(f'<a href="{html.escape(href_of(link.group(2)))}">{inline(link.group(1))}</a>')
                at = link.end()
                continue
        out.append(html.escape(text[at], quote=False))
        at += 1
    return "".join(out)


def render_list(items: list) -> str:
    """items: (depth, text) pairs; a depth may grow by one level at a time."""
    out = []
    open_lists = 0
    for depth, text in items:
        if depth + 1 > open_lists:
            out.append("<ul>\n")
            open_lists += 1
        else:
            while open_lists > depth + 1:
                out.append("</li>\n</ul>\n")
                open_lists -= 1
            out.append("</li>\n")
        out.append("<li>" + inline(text))
    while open_lists:
        out.append("</li>\n</ul>\n")
        open_lists -= 1
    return "".join(out)


def render_page(name: str, text: str) -> str:
    page = check_docs.Page(name, text)
    if page.problems:
        number, problem = page.problems[0]
        raise RenderError(f"{name}:{number}: {problem}")
    anchors = {number: (level, anchor) for level, _, anchor, number in page.headings}
    lines = text.splitlines()
    body = []
    at = 0
    while at < len(lines):
        line = lines[at]
        number = at + 1
        fence = check_docs.FENCE.match(line)
        if fence:
            language = fence.group(2).split()[0]
            end = at + 1
            # The block ends as check_docs.Page ends it: a run of at least as many backticks with nothing after it (CommonMark).
            while end < len(lines):
                closing = check_docs.FENCE.match(lines[end])
                if closing and closing.group(1).startswith(fence.group(1)) and not closing.group(2).strip():
                    break
                end += 1
            if end == len(lines):
                raise RenderError(f"{name}:{number}: a fenced block is not closed")
            code = "\n".join(lines[at + 1:end]) + "\n"
            body.append(f'<pre><code class="language-{html.escape(language)}">{html.escape(code, quote=False)}</code></pre>\n')
            at = end + 1
            continue
        if not line.strip():
            at += 1
            continue
        if number in anchors:
            level, anchor = anchors[number]
            raw = check_docs.HEADING.match(line).group(2) or ""
            body.append(f'<h{level} id="{html.escape(anchor)}">{inline(raw)}</h{level}>\n')
            at += 1
            continue
        if LIST_ITEM.match(line):
            items = []
            while at < len(lines) and lines[at].strip():
                item = LIST_ITEM.match(lines[at])
                if not item or len(item.group(1)) % 2:
                    raise RenderError(f"{name}:{at + 1}: a list line must be \"- \" after an even number of spaces")
                depth = len(item.group(1)) // 2
                if depth > (items[-1][0] + 1 if items else 0):
                    raise RenderError(f"{name}:{at + 1}: a list may go only one level deeper at a time")
                items.append((depth, item.group(2)))
                at += 1
            body.append(render_list(items))
            continue
        paragraph = []
        while at < len(lines) and lines[at].strip() and not check_docs.FENCE.match(lines[at]) and not check_docs.HEADING.match(lines[at]) and not LIST_ITEM.match(lines[at]):
            if UNSUPPORTED.match(lines[at]):
                raise RenderError(f"{name}:{at + 1}: this Markdown is outside the subset the manual renders")
            paragraph.append(lines[at])
            at += 1
        body.append("<p>" + inline("\n".join(paragraph)) + "</p>\n")
    title = page.headings[0][1] if page.headings else name
    full_title = "Zodiac reference" if name == "index.md" else f"{title} - Zodiac reference"
    return ("<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"
            "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n"
            f"<title>{html.escape(full_title, quote=False)}</title>\n<link rel=\"stylesheet\" href=\"style.css\">\n</head>\n<body>\n<main>\n"
            + "".join(body) + "</main>\n</body>\n</html>\n")


def render(folder: Path, out_dir: Path) -> list:
    out_dir.mkdir(parents=True, exist_ok=True)
    for old in list(out_dir.glob("*.html")) + list(out_dir.glob("*.css")):
        old.unlink()
    written = []
    for page in sorted(folder.glob("*.md")):
        target = out_dir / page.with_suffix(".html").name
        target.write_text(render_page(page.name, page.read_text(encoding="utf-8")), encoding="utf-8", newline="\n")
        written.append(target)
    style = out_dir / "style.css"
    style.write_text(STYLE, encoding="utf-8", newline="\n")
    written.append(style)
    return written


def main(argv: list) -> int:
    if len(argv) != 2:
        print("usage: render_docs.py <docs/api> <out_dir>", file=sys.stderr)
        return 2
    try:
        for path in render(Path(argv[0]), Path(argv[1])):
            print(path.as_posix())
    except RenderError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
