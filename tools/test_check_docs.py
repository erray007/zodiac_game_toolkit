"""Tests for tools/check_docs.py, the docs/api checker and example extractor.

Contract under test: GitHub's anchor rules (lower case, punctuation but "-" and "_" dropped, spaces made "-", "-1", "-2" for repeats, inline
code and link syntax reduced to text); a broken file link or anchor, in the page or in another page, is reported with its page and line,
while links with a scheme and links inside code are not checked; the page shape (H1 first, "## Contents" second and linking every heading,
every section ending with the back link, index.md linked both ways, unique headings, no tables, no images, fenced blocks with a language and
closed); the zodiac.toml headings for every section and key project_file_keys finds; and extract writing exactly the c and cpp blocks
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
        self.assertEqual(check_docs.slug("array<T> = { repeat T }"), "arrayt---repeat-t-")
        self.assertEqual(check_docs.slug("zodiac build --patch"), "zodiac-build---patch")
        self.assertEqual(check_docs.heading_text("The `file` object and [links](x.md)"), "The file object and links")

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

    def test_project_file_keys(self):
        source = (
            'const auto game=section(root,"game");\n'
            'if(const toml::node* name_node=(*game)->get("name"))\n'
            'string_array(*modules,"modules","static",project.static_modules);\n'
            'output_mode(*diagnostics,"console",project.diagnostics.console);\n'
            'const toml::node* sign_node=(*build)->get("sign");\n'
            'string_array(sign,"build.sign","command",project.build.sign_command);\n'
            'for(const auto& [key,value]:{std::pair{"enabled",&project.pack.enabled},{"writable",&project.pack.writable}})\n'
            'boolean(*release,"release","run_as_admin",project.release.run_as_admin);\n'
        )
        sections, keys = check_docs.project_file_keys(source)
        self.assertEqual(sections, {"game", "modules", "diagnostics", "build", "build.sign", "pack", "release"})
        self.assertEqual(keys, {("game", "name"), ("modules", "static"), ("diagnostics", "console"), ("build.sign", "command"), ("pack", "enabled"), ("pack", "writable"), ("release", "run_as_admin")})

    def test_project_file_page_needs_every_section_and_key(self):
        source = self.folder / "project_file.cpp"
        source.write_text('section(root,"game");\n(*game)->get("main");\n(*game)->get("name");\n', encoding="utf-8")
        self.write_index("project-file.md")
        self.write("project-file.md", page("zodiac.toml", [("[game] section", "x"), ("[game] main", "y")]))
        problems = self.problems(source)
        self.assertIn(("project-file.md", 1, 'no heading "[game] name" for the key project_file.cpp reads'), problems)
        self.assertTrue(any("no longer finds" in text for _, _, text in problems))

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
