"""Tests for tools/check_docs.py, the docs/api checker and example extractor.

Contract under test: GitHub's anchor rules (lower case, punctuation but "-" and "_" dropped, spaces made "-", "-1", "-2" for repeats, inline
code and link syntax reduced to text); a broken file link or anchor, in the page or in another page, is reported with its page and line,
while links with a scheme and links inside code are not checked; the page shape (H1 first, "## Contents" second and linking every heading,
every section ending with the back link, index.md linked both ways, unique headings, no tables, no images, fenced blocks with a language and
closed); the whole Markdown subset render_docs.py reads (no "_" or "~" around text, escapes, character references, reference links,
titled links, hard breaks or tabs outside code, and no block GitHub renders that the renderer does not, which the renderer then refuses
too); the zodiac.toml headings for every section and key project_file_keys finds; and extract writing exactly the c and cpp blocks
that are not marked as declarations."""

import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_docs

BACK = "[Back to contents](#contents)"


def page(title: str, sections: list, intro: str = "Part of the [reference](index.md).") -> str:
    """A well-formed page: title, intro, Contents linking every section, each section ending with the back link."""
    lines = [f"# {title}", "", intro, "", "## Contents", ""]
    for heading, _ in sections:
        lines.append(f"- [{heading}](#{check_docs.slug(check_docs.heading_text(heading))})")
    for heading, body in sections:
        lines += ["", f"## {heading}", "", body, "", BACK]
    return "\n".join(lines) + "\n"


class DocsTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.folder = Path(self.temp.name)

    def write(self, name: str, text: str):
        (self.folder / name).write_text(text, encoding="utf-8", newline="\n")

    def write_index(self, *pages: str):
        self.write("index.md", page("Reference", [("Pages", "\n".join(f"- [{name}]({name}): a page." for name in pages))], intro="The reference."))

    def problems(self, project_file: Path = None) -> list:
        return check_docs.check(self.folder, project_file)

    def test_slugs_follow_github(self):
        self.assertEqual(check_docs.slug("string.find"), "stringfind")
        self.assertEqual(check_docs.slug("random_float(min, max)"), "random_floatmin-max")
        self.assertEqual(check_docs.slug("[pack] writable"), "pack-writable")
        self.assertEqual(check_docs.slug("A  B"), "a--b")
        self.assertEqual(check_docs.slug("dictionary = { repeat { string, ? } }"), "dictionary---repeat--string---")
        self.assertEqual(check_docs.slug("zodiac build --patch"), "zodiac-build---patch")
        self.assertEqual(check_docs.heading_text("The `file` object and [links](x.md)"), "The file object and links")
        self.assertEqual(check_docs.slug(check_docs.heading_text("`array<T>` initializer")), "arrayt-initializer")

    def test_a_closing_hash_run_needs_space_before_it(self):
        parsed = check_docs.Page("p.md", "# C#\n## Notes ##\n### F# and C# #\n")
        self.assertEqual([text for _, text, _, _ in parsed.headings], ["C#", "Notes", "F# and C#"])

    def test_headings_and_prose_stay_inside_the_subset(self):
        parsed = check_docs.Page("p.md", "# array<T>\n## Ağaç\n## `array<T>` and `ağaç`\nText with <b>tags</b>.\nText with *emphasis*.\n`<ok>` and `*ok*` and [x](a.md).\n")
        self.assertEqual(parsed.problems, [
            (1, 'heading text outside code spans must be ASCII without "<"'),
            (2, 'heading text outside code spans must be ASCII without "<"'),
            (4, 'GitHub reads "<" outside a code span as HTML; put the text in a code span'),
            (5, 'GitHub reads "*" outside a code span as emphasis; put the text in a code span'),
        ])

    def test_a_star_in_a_link_s_text_is_emphasis_too_but_not_in_its_target(self):
        parsed = check_docs.Page("p.md", "# T\n[a *b* c](x.md)\n[`*ok*`](x.md) and [ok](https://e.com/a*b)\n")
        self.assertEqual(parsed.problems, [(2, 'GitHub reads "*" outside a code span as emphasis; put the text in a code span')])

    def test_inline_markdown_outside_the_subset_is_reported(self):
        cases = (
            ("Some _stress_ here.", check_docs.EMPHASIS_PROBLEM),
            ("Strong __words__ too.", check_docs.EMPHASIS_PROBLEM),
            # A code span counts as punctuation next to "_", as its backtick does on GitHub.
            ("A span `x`_then emphasis_ here.", check_docs.EMPHASIS_PROBLEM),
            ("Gone ~~text~~ here.", check_docs.STRIKETHROUGH_PROBLEM),
            ("Gone ~text~ here.", check_docs.STRIKETHROUGH_PROBLEM),
            ("An escaped \\* star.", check_docs.ESCAPE_PROBLEM),
            ("A [link \\_ text](x.md).", check_docs.ESCAPE_PROBLEM),
            ("An escaped \\`backtick` here.", check_docs.ESCAPED_BACKTICK_PROBLEM),
            ("Fish &amp; chips.", check_docs.ENTITY_PROBLEM),
            ("A &#38; and a &#x26;.", check_docs.ENTITY_PROBLEM),
            ("Get it from https://www.nvaccess.org today.", check_docs.AUTOLINK_PROBLEM),
            ("Or http://example.com.", check_docs.AUTOLINK_PROBLEM),
            ("Or www.example.com for short.", check_docs.AUTOLINK_PROBLEM),
            ("Write to someone@example.com.", check_docs.AUTOLINK_PROBLEM),
            ("Or ftp://files.example.com/game.zip.", check_docs.AUTOLINK_PROBLEM),
            ("See [the page][page].", check_docs.REFERENCE_LINK),
            ("See [the page][].", check_docs.REFERENCE_LINK),
            ("[page]: x.md", check_docs.REFERENCE_LINK),
            ('See [the page](x.md "title").', check_docs.LINK_SYNTAX),
            ("See [the page](x y.md).", check_docs.LINK_SYNTAX),
            ("A hard break  ", check_docs.HARD_BREAK),
            ("A hard break\\", check_docs.HARD_BREAK),
            ("A\ttab.", check_docs.TAB),
        )
        for line, problem in cases:
            with self.subTest(line=line):
                self.assertIn((2, problem), check_docs.Page("p.md", f"# T\n{line}\n").problems)

    def test_inline_markdown_inside_the_subset_passes(self):
        text = "\n".join((
            "# T",
            "Names like host_paths, data_folder and snake_case_words, and _ alone.",
            "In code: `_x_`, `~~y~~`, `\\*`, `&amp;`, `[a][b]` and `a\tb`.",
            "A [link](a_b_c.md#x_y_z), a [[pack] writable](x.md) and [two](a.md) [links](b.md).",
            "Paths like C:\\Users and one & two; a ~ alone and LONGFI~1.OGG.",
            "A backslash in a code span: `\\` counts as `/`.",
            "Not references: &foo; and &nbsp without its semicolon; links: [https://e.com](https://e.com), `www.e.com`, data:/x.",
            "## [files] host_paths",
            "```text",
            "_inside_ ~~a~~ \\* &amp; [x][y] https://e.com  ",
            "```",
        )) + "\n"
        self.assertEqual(check_docs.Page("p.md", text).problems, [])

    def test_emphasis_across_the_lines_of_a_paragraph_is_reported_at_its_first_line(self):
        self.assertEqual(check_docs.Page("p.md", "# T\n\nSome _stress\nhere_ now.\n").problems, [(3, check_docs.EMPHASIS_PROBLEM)])
        self.assertEqual(check_docs.Page("p.md", "# T\n\nGone ~~text\nhere~~ now.\n").problems, [(3, check_docs.STRIKETHROUGH_PROBLEM)])
        # Two paragraphs are read apart.
        self.assertEqual(check_docs.Page("p.md", "# T\n\nSome _stress\n\nhere_ now.\n").problems, [])

    def test_a_heading_holds_no_inline_markdown_either(self):
        self.assertEqual(check_docs.Page("p.md", "# T\n## The _real_ name\n").problems, [(2, check_docs.EMPHASIS_PROBLEM)])

    def test_an_escaped_backslash_at_a_line_end_is_an_escape_not_a_hard_break(self):
        self.assertEqual(check_docs.Page("p.md", "# T\n\nEnds in \\\\\n").problems, [(3, check_docs.ESCAPE_PROBLEM)])

    def test_html_and_tables_are_reported_once(self):
        self.assertEqual(check_docs.Page("p.md", "# T\n\n<b>bold</b>\n").problems, [(3, 'GitHub reads "<" outside a code span as HTML; put the text in a code span')])
        self.assertEqual(check_docs.Page("p.md", "# T\n\n| a | b |\n").problems, [(3, check_docs.TABLE)])
        # A list item's text starting with "<" too.
        self.assertEqual(check_docs.Page("p.md", "# T\n\n- <b>x</b>\n").problems, [(3, 'GitHub reads "<" outside a code span as HTML; put the text in a code span')])

    def test_the_renderer_refuses_a_table_line(self):
        import render_docs
        with self.assertRaises(render_docs.RenderError) as raised:
            render_docs.render_page("t.md", "# T\n\n| a | b |\n")
        self.assertEqual(str(raised.exception), f"t.md:3: {check_docs.TABLE}")

    def test_block_markdown_outside_the_subset_is_reported(self):
        cases = (
            ("1. one", 3, check_docs.OUTSIDE),
            ("> quote", 3, check_docs.OUTSIDE),
            ("* star item", 3, check_docs.OUTSIDE),
            ("+ plus item", 3, check_docs.OUTSIDE),
            ("    indented code", 3, check_docs.OUTSIDE),
            ("---", 3, check_docs.OUTSIDE),
            ("text\n===", 4, check_docs.OUTSIDE),
            ("text\n-", 4, check_docs.OUTSIDE),
            ("  ## indented heading", 3, check_docs.OUTSIDE),
            ("~~~text\ncode\n~~~", 3, check_docs.OUTSIDE),
            ("   - odd", 3, check_docs.LIST_LINE),
            ("- a\n    - jump", 4, check_docs.LIST_DEPTH),
            ("  - starts deep", 3, check_docs.LIST_DEPTH),
            ("- a\nnot an item", 4, check_docs.LIST_LINE),
            ("- a\n```text\ncode\n```", 4, check_docs.LIST_LINE),
            ("- # Title", 3, check_docs.OUTSIDE),
            ("- > quote", 3, check_docs.OUTSIDE),
            ("- 1. one", 3, check_docs.OUTSIDE),
            ("- - x", 3, check_docs.OUTSIDE),
            ("- ---", 3, check_docs.OUTSIDE),
            ("- [ ] task", 3, check_docs.OUTSIDE),
            ("- [x] done", 3, check_docs.OUTSIDE),
            ("- ```text", 3, check_docs.OUTSIDE),
            ("-  ```text", 3, check_docs.OUTSIDE),
            ("-    ```text", 3, check_docs.OUTSIDE),
            ("-  - x", 3, check_docs.OUTSIDE),
            ("-   [ ] task", 3, check_docs.OUTSIDE),
            ("-  # Title", 3, check_docs.OUTSIDE),
        )
        for body, line, problem in cases:
            with self.subTest(body=body):
                self.assertIn((line, problem), check_docs.Page("p.md", f"# T\n\n{body}\n").problems)

    def test_lists_inside_the_subset_pass(self):
        text = "# T\n\n- a\n  - b\n    - c\n  - d\n- e\n\nA paragraph\nover two lines.\n- a list right after it\n\n- [link](x.md)\n"
        self.assertEqual(check_docs.Page("p.md", text).problems, [])

    def test_the_renderer_stops_at_every_block_the_checker_reports(self):
        import render_docs
        for body in ("1. one", "  ## indented heading", "~~~text\ncode\n~~~", "- a\nnot an item", "Some _stress_ here."):
            with self.subTest(body=body):
                with self.assertRaises(render_docs.RenderError):
                    render_docs.render_page("t.md", f"# T\n\n{body}\n")

    def test_repeated_slugs_get_suffixes_in_page_order(self):
        parsed = check_docs.Page("p.md", "# T\n## a.b\n## ab\n## a-1\n## ab\n")
        self.assertEqual([anchor for _, _, anchor, _ in parsed.headings], ["t", "ab", "ab-1", "a-1", "ab-2"])

    def test_a_well_formed_folder_has_no_problems(self):
        self.write_index("a.md", "b.md")
        self.write("a.md", page("A", [("string.find", "See [b](b.md#bcount) and [find](#stringfind)."), ("Two", "```angelscript\nvoid main()\n{\n}\n```")]))
        self.write("b.md", page("B", [("b.count", "Back to [a](a.md). [Site](https://example.com/x#y), [mail](mailto:a@b.c)."), ("[pack] writable", "See [[pack] writable](#pack-writable).")]))
        self.assertEqual(self.problems(), [])

    def test_link_text_may_hold_brackets(self):
        self.write_index("a.md")
        self.write("a.md", page("A", [("[pack] section", "[[pack] gone](#pack-gone)")]))
        self.assertEqual(self.problems(), [("a.md", 11, '"#pack-gone" names an anchor that no heading has')])

    def test_broken_links_name_their_page_and_line(self):
        self.write_index("a.md")
        self.write("a.md", page("A", [("One", "[x](missing.md) [y](#nowhere) [z](index.md#nowhere)")]))
        problems = self.problems()
        self.assertIn(("a.md", 11, '"missing.md" names a file that does not exist'), problems)
        self.assertIn(("a.md", 11, '"#nowhere" names an anchor that no heading has'), problems)
        self.assertIn(("a.md", 11, '"index.md#nowhere" names an anchor that no heading has'), problems)

    def test_links_inside_code_are_not_checked(self):
        self.write_index("a.md")
        self.write("a.md", page("A", [("One", "`[x](missing.md)`\n\n```text\n[y](missing.md)\n| not a table |\n![no](image.png)\n```")]))
        self.assertEqual(self.problems(), [])

    def test_shape_rules(self):
        self.write_index("a.md")
        self.write("a.md", "Intro first\n# A\n\n## Contents\n\n- [One](#one)\n\n## One\n\nText without the back link.\n\n## Two\n\n| a | b |\n\n![alt](x.png)\n\n" + BACK + "\n\n## Two\n\n```\ncode\n```\n\n" + BACK + "\n\n# Again\n\n```text\nopen\n")
        problems = [(line, text) for name, line, text in self.problems() if name == "a.md"]
        self.assertIn((1, "the page must start with its H1 title on the first line"), problems)
        self.assertIn((8, 'the section "One" must end with ' + BACK), problems)
        self.assertIn((12, 'the Contents list has no link to "Two"'), problems)
        self.assertIn((14, "tables read badly in a screen reader; use a list"), problems)
        self.assertIn((16, "images are not allowed; describe it in text"), problems)
        self.assertIn((20, 'the heading "Two" repeats line 12'), problems)
        self.assertIn((22, "a fenced block must name its language"), problems)
        self.assertIn((28, '"Again" is a second H1'), problems)
        self.assertIn((30, "the fenced block is not closed"), problems)
        self.assertIn((1, "the page must link to index.md"), problems)

    def test_contents_must_be_the_second_heading(self):
        self.write_index("a.md")
        self.write("a.md", "# A\n\n[i](index.md)\n\n## One\n\n" + BACK + "\n")
        self.assertIn(("a.md", 5, 'the second heading must be "## Contents"'), self.problems())

    def test_index_links_every_page(self):
        self.write_index("a.md")
        self.write("a.md", page("A", [("One", "x")]))
        self.write("b.md", page("B", [("One", "x")]))
        self.assertEqual(self.problems(), [("index.md", 1, "the table of contents has no link to b.md")])

    def test_project_file_keys_come_from_the_header_list(self):
        header = 'struct ProjectKey{};\ninline constexpr ProjectKey project_file_keys[]={\n{"game","main"},\n{"build.sign","command"},\n};\nint other[]={\n{"x","y"},\n};\n'
        sections, keys = check_docs.project_file_keys(header)
        self.assertEqual(sections, {"game", "build.sign"})
        self.assertEqual(keys, {("game", "main"), ("build.sign", "command")})
        self.assertEqual(check_docs.project_file_keys("no list here"), (set(), set()))

    def test_the_real_header_lists_every_known_key(self):
        header = (Path(__file__).resolve().parents[1] / "src" / "core" / "project_file.hpp").read_text(encoding="utf-8")
        _, keys = check_docs.project_file_keys(header)
        self.assertTrue(check_docs.KNOWN_KEYS <= keys)
        self.assertEqual(len(keys), 19)

    def test_project_file_page_needs_every_section_and_key(self):
        header = self.folder / "project_file.hpp"
        header.write_text('inline constexpr ProjectKey project_file_keys[]={\n{"game","main"},\n{"game","name"},\n};\n', encoding="utf-8")
        self.write_index("project-file.md")
        self.write("project-file.md", page("zodiac.toml", [("[game] section", "x"), ("[game] main", "y")]))
        problems = self.problems(header)
        self.assertIn(("project-file.md", 1, 'no heading "[game] name" for the key project_file_keys lists'), problems)
        self.assertTrue(any("no longer finds" in text for _, _, text in problems))

    def test_normalized_code_keeps_spaces_only_between_words(self):
        self.assertEqual(check_docs.normalized_code("int (*f)(zodiac_host* h, /* x */ int  y); // tail"), "int(*f)(zodiac_host*h,int y);")

    def test_plugin_declarations_must_be_in_the_headers(self):
        headers = self.folder / "include"
        headers.mkdir()
        (headers / "plugin.h").write_text("struct zodiac_host{\nint (*vfs_open)(zodiac_host*,const char* path); /* opens */\n};\n", encoding="utf-8")
        (headers / "plugin.hpp").write_text("class VfsFile{\nbool is_open() const noexcept{return file_!=nullptr;}\n};\n", encoding="utf-8")
        self.write_index("plugins.md")
        body = "```c declaration\nint (*vfs_open)(zodiac_host*, const char* path);\nint (*vfs_gone)(void);\n```\n\n```cpp declaration\nclass VfsFile;\nbool is_open() const noexcept;\n```"
        self.write("plugins.md", page("Plugins", [("Entries", body)]))
        problems = check_docs.check(self.folder, plugin_headers=headers)
        self.assertEqual(problems, [("plugins.md", 13, '"int (*vfs_gone)(void);" is not in plugin.h')])

    def test_rendered_html_links_and_ids(self):
        out = self.folder / "html"
        out.mkdir()
        (out / "index.html").write_text('<html lang="en"><head><title>T</title></head><body><h2 id="a">A</h2><a href="b.html#x">x</a><a href="#a">a</a><a href="#nope">n</a><a href="gone.html">g</a><a href="https://e.com/#z">e</a></body></html>', encoding="utf-8")
        (out / "b.html").write_text('<html><head></head><body><p id="y"></p></body></html>', encoding="utf-8")
        problems = check_docs.check_html(out)
        self.assertEqual(problems, [
            ("b.html", 1, 'the html element needs lang="en"'),
            ("b.html", 1, "the page needs a <title>"),
            ("index.html", 1, '"#nope" names an id that index.html lacks'),
            ("index.html", 1, '"b.html#x" names an id that b.html lacks'),
            ("index.html", 1, '"gone.html" names a file that does not exist'),
        ])
        self.write("index.md", "# I\n")
        self.write("c.md", "# C\n")
        self.assertIn(("c.html", 1, "c.md was not rendered"), check_docs.check_html(out, self.folder))

    def test_extract_writes_c_and_cpp_blocks_only(self):
        self.write("plug-ins.md", "# P\n\n```cpp\nint a;\n```\n\n```angelscript\nvoid main(){}\n```\n\n```c\nint b;\n```\n\n```c declaration\nint (*f)(void);\n```\n")
        out = self.folder / "out"
        out.mkdir()
        (out / "stale.cpp").write_text("old", encoding="utf-8")
        written = check_docs.extract(self.folder, out)
        self.assertEqual(sorted(path.name for path in written), ["plug_ins_11.c", "plug_ins_3.cpp"])
        self.assertEqual(sorted(path.name for path in out.iterdir()), ["plug_ins_11.c", "plug_ins_3.cpp"])
        self.assertEqual((out / "plug_ins_3.cpp").read_text(encoding="utf-8"), "int a;\n")

    def test_main_exit_codes(self):
        self.write_index("a.md")
        self.write("a.md", page("A", [("One", "x")]))
        with redirect_stdout(io.StringIO()):
            self.assertEqual(check_docs.main(["check", str(self.folder)]), 0)
        self.write("a.md", page("A", [("One", "[x](gone.md)")]))
        out = io.StringIO()
        with redirect_stdout(out), redirect_stderr(io.StringIO()):
            self.assertEqual(check_docs.main(["check", str(self.folder)]), 1)
        self.assertIn('docs/api/a.md:11: "gone.md" names a file that does not exist', out.getvalue())


if __name__ == "__main__":
    unittest.main()
