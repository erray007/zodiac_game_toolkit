"""Tests for tools/render_docs.py, the renderer of the kit's HTML manual.

Contract under test: every page becomes one HTML page with lang="en", its title, GitHub's anchors as heading ids (repeats included), nested
lists, paragraphs, <pre><code> blocks with their text escaped, code spans, and links with ".md" rewritten to ".html"; style.css is written
and stale files go; anything outside the Markdown subset stops the rendering with the page and line; and the real docs/api renders into a
folder check_docs.check_html accepts."""

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_docs
import render_docs


class RenderTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.folder = Path(self.temp.name)

    def test_one_page(self):
        text = (
            "# string\n\nThe `string` type. Part of the [reference](index.md).\n\n## Contents\n\n- [A b](#a-b)\n  - [s.find](#sfind)\n- [Again](other.md#x-y)\n\n"
            "## A b\n\nOne & two\nlines.\n\n### s.find\n\n```angelscript\nif(a < b) x = \"<y>\";\n```\n\n## A b!\n\n[[pack] key](https://e.com/a.md)\n"
        )
        page = render_docs.render_page("string.md", text)
        self.assertTrue(page.startswith('<!DOCTYPE html>\n<html lang="en">\n'))
        self.assertIn("<title>string - Zodiac reference</title>", page)
        self.assertIn('<h1 id="string">string</h1>', page)
        self.assertIn("<p>The <code>string</code> type. Part of the <a href=\"index.html\">reference</a>.</p>", page)
        self.assertIn('<ul>\n<li><a href="#a-b">A b</a><ul>\n<li><a href="#sfind">s.find</a></li>\n</ul>\n</li>\n<li><a href="other.html#x-y">Again</a></li>\n</ul>\n', page)
        self.assertIn('<h2 id="a-b">A b</h2>', page)
        self.assertIn("<p>One &amp; two\nlines.</p>", page)
        self.assertIn('<h3 id="sfind">s.find</h3>', page)
        self.assertIn('<pre><code class="language-angelscript">if(a &lt; b) x = "&lt;y&gt;";\n</code></pre>', page)
        self.assertIn('<h2 id="a-b-1">A b!</h2>', page)
        self.assertIn('<a href="https://e.com/a.md">[pack] key</a>', page)
        self.assertNotIn("<script", page)

    def test_a_longer_closing_fence_ends_the_block_as_the_checker_ends_it(self):
        # CommonMark: a run of at least as many backticks closes the block; the checker accepts it, so the renderer must too.
        page = render_docs.render_page("t.md", "# T\n\n```angelscript\nint a = 1;\n``\n````\n\nafter\n")
        self.assertIn('<pre><code class="language-angelscript">int a = 1;\n``\n</code></pre>', page)
        self.assertIn("<p>after</p>", page)
        # A run that is followed by text does not close it.
        page = render_docs.render_page("t.md", "# T\n\n```angelscript\n```x\n```\n")
        self.assertIn('<pre><code class="language-angelscript">```x\n</code></pre>', page)

    def test_index_title(self):
        self.assertIn("<title>Zodiac reference</title>", render_docs.render_page("index.md", "# Zodiac reference\n"))

    def test_outside_the_subset_names_the_line(self):
        for text, line in (("# T\n\n1. one\n", 3), ("# T\n\n> quote\n", 3), ("# T\n\n   - odd\n", 3), ("# T\n\n- a\n    - jump\n", 4), ("# T\n\nsome *stress*\n", 3), ("# T\n\n---\n", 3)):
            with self.subTest(text=text):
                with self.assertRaises(render_docs.RenderError) as raised:
                    render_docs.render_page("t.md", text)
                self.assertTrue(str(raised.exception).startswith(f"t.md:{line}: "), str(raised.exception))

    def test_render_writes_pages_and_style_and_removes_stale_files(self):
        pages = self.folder / "pages"
        pages.mkdir()
        (pages / "index.md").write_text("# Index\n\n[A](a.md)\n", encoding="utf-8")
        (pages / "a.md").write_text("# A\n", encoding="utf-8")
        out = self.folder / "out"
        out.mkdir()
        (out / "old.html").write_text("old", encoding="utf-8")
        written = render_docs.render(pages, out)
        self.assertEqual(sorted(path.name for path in written), ["a.html", "index.html", "style.css"])
        self.assertEqual(sorted(path.name for path in out.iterdir()), ["a.html", "index.html", "style.css"])
        self.assertIn("Canvas", (out / "style.css").read_text(encoding="utf-8"))

    def test_the_real_reference_renders_and_its_links_resolve(self):
        pages = Path(__file__).resolve().parents[1] / "docs" / "api"
        out = self.folder / "manual"
        render_docs.render(pages, out)
        self.assertEqual(check_docs.check_html(out, pages), [])


if __name__ == "__main__":
    unittest.main()
