"""End-to-end tests of games that are stopped from outside, with real signals on POSIX systems and with Ctrl+Break on Windows: zodiac run, and
where zodiac build makes no releases yet, a game started as a release is (tests/stub_game.cpp). test_build.py stops a real release.
Needs ZODIAC_EXE in the environment, and ZODIAC_STUB_GAME where there is one (CTest sets them)."""
import os
import signal
import subprocess
import tempfile
import time
import unittest
from pathlib import Path

from stopping import FIRST_STOP, HOLD, ON_EXIT, STOPS, WINDOWS, Game, script

EXE = os.environ["ZODIAC_EXE"]
STUB_GAME = os.environ.get("ZODIAC_STUB_GAME", "")
# Behind this long, a second stop is not taken for a part of the first (platform/stop_requests.hpp).
SECOND_STOP = 1.0


class StopTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.env = dict(os.environ, ZODIAC_FORCE_NO_DESKTOP="1", APPDATA=temp.name, XDG_DATA_HOME=temp.name)

    def project(self, name, text):
        folder = self.root / name
        folder.mkdir()
        (folder / "zodiac.toml").write_text('[game]\nname = "%s"\nmain = "main.zs"\n' % name, encoding="utf-8")
        (folder / "main.zs").write_text(text, encoding="utf-8")
        return folder

    def run_game(self, name, text, ignored=()):
        folder = self.project(name, text)
        return Game(self, [EXE, "run", folder], folder, self.env, ignored)

    def built_game(self, name, text):
        folder = self.project(name, text)
        subprocess.run([STUB_GAME, "make", str(folder), str(folder / "game")], check=True, env=self.env, timeout=60)
        return Game(self, [STUB_GAME, "run", folder / "game"], folder, self.env)

    def test_a_stop_cleans_up_and_then_ends_the_process_as_ever(self):
        bodies = {"wait": "wait(100000000);", "coroutine": "coroutine(function() { wait(100000000); });\nwait(100000000);", "loop": "while (true)\n{\n}"}
        starts = {"run": self.run_game}
        if STUB_GAME:
            starts["built"] = self.built_game
        for kind, start in starts.items():
            for body_name, body in bodies.items():
                for number, code in STOPS.items():
                    for on_exit, last in ((ON_EXIT, ["on_exit"]), ("", [])):
                        name = "%s_%s_%d_%d" % (kind, body_name, number, len(last))
                        with self.subTest(game=name):
                            game = start(name, script(body, on_exit))
                            game.wait_for("ready")
                            game.stop(number)
                            self.assertEqual(game.end(), (code, "", ""))
                            self.assertEqual(game.log(), ["ready", "~local"] + last + ["~global"])

    def test_a_second_stop_ends_a_game_that_hangs_in_on_exit(self):
        game = self.run_game("hangs", script("wait(100000000);", 'void on_exit()\n{\nsay("saving");\nwhile (true)\n{\n}\n}\n'))
        game.wait_for("ready")
        game.stop()
        game.wait_for("saving")
        time.sleep(SECOND_STOP + 0.1)
        self.assertIsNone(game.process.poll())
        game.stop()
        self.assertEqual(game.end()[0], STOPS[FIRST_STOP])
        self.assertEqual(game.log(), ["ready", "~local", "saving"])

    def test_a_stop_while_the_game_ends_leaves_it_its_end_and_its_code(self):
        on_exit = HOLD + 'void on_exit()\n{\nsay("saving");\nhold();\nsay("saved");\n}\n'
        game = self.run_game("saves", script("", on_exit))
        game.wait_for("saving")
        game.stop()
        game.go()
        self.assertEqual(game.end(), (5, "", ""))
        self.assertEqual(game.log(), ["ready", "~local", "saving", "saved", "~global"])
        # Also once on_exit is over, while the global objects go.
        last = HOLD + 'class last\n{\n~last()\n{\nsay("closing");\nhold();\nsay("closed");\n}\n}\nlast g_last;\n'
        game = self.run_game("closes", script("", last))
        game.wait_for("closing")
        game.stop()
        game.go()
        self.assertEqual(game.end(), (5, "", ""))
        self.assertIn("closed", game.log())

    def test_a_stopped_game_with_errors_still_prints_its_summary(self):
        game = self.run_game("errors", script('coroutine(function() { throw("broken"); });\nwait(1);\nsay("waits");\nwait(100000000);'))
        game.wait_for("waits")
        game.stop()
        code, out, err = game.end()
        self.assertEqual((code, out.splitlines()), (STOPS[FIRST_STOP], ["Run failed: 1 error"]))
        self.assertIn("runtime error: broken", err)

    def test_before_the_game_runs_a_stop_is_the_system_s(self):
        # A global initializer runs while the scripts are built, as in zodiac build.
        game = self.run_game("early", script("", HOLD + 'int early()\n{\nsay("early");\nhold();\nreturn 1;\n}\nint g_early = early();\n' + ON_EXIT))
        game.wait_for("early")
        game.stop()
        self.assertEqual(game.end()[0], STOPS[FIRST_STOP])
        self.assertEqual(game.log(), ["early"])

    @unittest.skipIf(WINDOWS, "signals")
    def test_two_signals_at_once_are_one_stop(self):
        # As a terminal that closes, timeout and systemd send them. Both are there before the game sees either.
        game = self.run_game("twice", script("wait(100000000);", HOLD + 'void on_exit()\n{\nsay("saving");\nhold();\nsay("saved");\n}\n'))
        game.wait_for("ready")
        game.stop(signal.SIGSTOP)
        game.stop(signal.SIGTERM)
        game.stop(signal.SIGHUP)
        game.stop(signal.SIGCONT)
        game.wait_for("saving")
        game.go()
        self.assertIn(game.end()[0], (-signal.SIGTERM, -signal.SIGHUP))
        self.assertEqual(game.log(), ["ready", "~local", "saving", "saved", "~global"])

    @unittest.skipIf(WINDOWS, "signals")
    def test_a_signal_that_is_ignored_at_the_start_stays_ignored(self):
        # nohup, and SIGINT for the background jobs of a shell script.
        for number in (signal.SIGHUP, signal.SIGINT):
            with self.subTest(signal=number):
                game = self.run_game("ignored_%d" % number, script('hold();\nsay("goes on");', HOLD + ON_EXIT), ignored=(number,))
                game.wait_for("ready")
                game.stop(number)
                game.go()
                self.assertEqual(game.end(), (5, "", ""))
                self.assertEqual(game.log(), ["ready", "goes", "on", "~local", "on_exit", "~global"])


if __name__ == "__main__":
    unittest.main()
