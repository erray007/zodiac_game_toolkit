"""Tests of tools/share_downloads.py, and that every workflow that builds another commit builds it with that commit's own dependencies."""

import contextlib
import io
import re
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import share_downloads

WORKFLOWS = Path(__file__).resolve().parent.parent / ".github" / "workflows"


def put(path: Path, content: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(content)


class ShareTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.source = Path(folder.name) / "source"
        self.target = Path(folder.name) / "other" / "_deps"
        self.archive = Path("sdk-subbuild/sdk-populate-prefix/src/sdk_1.zip")
        put(self.source / self.archive, b"archive")

    def run_main(self, *args) -> tuple[int, str]:
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            status = share_downloads.main([str(arg) for arg in args])
        return status, out.getvalue()

    def test_only_the_archives_are_copied(self):
        # A finished step or a patched source of this build would keep the other one from applying its own patches.
        put(self.source / "sdk-src/source/engine.cpp", b"patched")
        put(self.source / "sdk-subbuild/sdk-populate-prefix/src/sdk-populate-stamp/sdk-populate-done", b"")
        put(self.source / "sdk-subbuild/CMakeLists.txt", b"")
        status, out = self.run_main(self.source, self.target)
        self.assertEqual((status, out), (0, "share_downloads: sdk_1.zip\n"))
        self.assertEqual([path.relative_to(self.target) for path in self.target.rglob("*") if path.is_file()], [self.archive])
        self.assertEqual((self.target / self.archive).read_bytes(), b"archive")

    def test_an_archive_that_is_there_stays(self):
        put(self.target / self.archive, b"its own")
        self.assertEqual(self.run_main(self.source, self.target), (0, ""))
        self.assertEqual((self.target / self.archive).read_bytes(), b"its own")

    def test_a_source_that_is_not_there(self):
        status, out = self.run_main(self.source / "nowhere", self.target)
        self.assertEqual(status, 2)
        self.assertIn("is not a folder", out)


class WorkflowTest(unittest.TestCase):
    def test_another_commit_is_built_with_its_own_dependencies(self):
        # With this tree's sources, main's bench had the engine patches of the branch, and a patch that made the engine slower went unseen.
        seen = 0
        for workflow in sorted(WORKFLOWS.glob("*.yml")):
            for step in re.split(r"^ *- (?=name:|uses:)", workflow.read_text(encoding="utf-8"), flags=re.M):
                # A step that configures in another commit's worktree: main-src, base-src, again-src or src-<label>.
                if "--preset" not in step or not re.search(r"\b(?:\w+-src|src-\$label)\b.*\n?.*--preset|Push-Location \w+-src", step):
                    continue
                seen += 1
                with self.subTest(workflow=workflow.name, step=step.splitlines()[0]):
                    self.assertNotIn("FETCHCONTENT_SOURCE_DIR_", step)
                    self.assertIn("tools/share_downloads.py", step)
        self.assertEqual(seen, 6)


if __name__ == "__main__":
    unittest.main()
