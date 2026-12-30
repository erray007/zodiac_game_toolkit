"""End-to-end tests of games that are stopped from outside, with real signals on POSIX systems and with Ctrl+Break on Windows: zodiac run, and
where zodiac build makes no releases yet, a game started as a release is (tests/stub_game.cpp). test_build.py stops a real release.
Needs ZODIAC_EXE and ZODIAC_TEST_WRITER, the module of tests/fixtures/modules/writer.cpp, in the environment, and ZODIAC_STUB_GAME where there is
one (CTest sets them)."""
import os
import shutil
import signal
import subprocess
import tempfile
import threading
import time
import unittest
from pathlib import Path

from stopping import FIRST_STOP, HOLD, ON_EXIT, PATIENCE, STOPS, WINDOWS, Game, script

EXE = os.environ["ZODIAC_EXE"]
STUB_GAME = os.environ.get("ZODIAC_STUB_GAME", "")
# Behind this long, a second stop is not taken for a part of the first (platform/stop_requests.hpp).
SECOND_STOP = 1.0
WRITER = os.environ["ZODIAC_TEST_WRITER"]
# An on_exit that says "saving", waits until the test has called Game.go(), and says "saved" when it has written three lines.
WRITING_ON_EXIT = HOLD + 'void on_exit()\n{\nsay("saving");\nhold();\nfor (int i = 0; i < 3; i++)\n{\nwrite_out("last");\nflush_out();\n}\nsay("saved");\n}\n'
ENDED = ["~local", "saving", "saved", "~global"]


class StopTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.env = dict(os.environ, ZODIAC_FORCE_NO_DESKTOP="1", APPDATA=temp.name, XDG_DATA_HOME=temp.name)

    def project(self, name, text, watchdog=0):
        """The watchdog is off unless a test asks for it: how fast the machine is would decide whether these games get a warning. None leaves the
        project file without the key."""
        folder = self.root / name
        folder.mkdir()
        modules = ""
        if "write_" in text:
            shutil.copy(WRITER, folder)
            modules = '[modules]\ndynamic = ["writer"]\n'
        if watchdog is not None:
            modules += "[runtime]\nwatchdog_ms = %d\n" % watchdog
        (folder / "zodiac.toml").write_text('[game]\nname = "%s"\nmain = "main.zs"\n%s' % (name, modules), encoding="utf-8")
        (folder / "main.zs").write_text(text, encoding="utf-8")
        return folder

    def run_game(self, name, text, watchdog=0, **options):
        folder = self.project(name, text, watchdog)
        return Game(self, [EXE, "run", folder, "--module-dir", folder], folder, self.env, **options)

    def built_game(self, name, text, watchdog=0, **options):
        folder = self.project(name, text, watchdog)
        subprocess.run([STUB_GAME, "make", str(folder), str(folder / "game")], check=True, env=self.env, timeout=60)
        return Game(self, [STUB_GAME, "run", folder / "game"], folder, self.env, **options)

    def starts(self):
        """Both kinds of games there are, each with its name and the function that starts one."""
        return [("run", self.run_game)] + ([("built", self.built_game)] if STUB_GAME else [])

    def test_a_stop_cleans_up_and_then_ends_the_process_as_ever(self):
        bodies = {"wait": "wait(100000000);", "coroutine": "coroutine(function() { wait(100000000); });\nwait(100000000);", "loop": "while (true)\n{\n}"}
        for kind, start in self.starts():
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

    def test_a_loop_that_never_ends_is_reported_while_it_runs_and_can_still_be_stopped(self):
        for limit, shown in ((None, 250), (20, 20)):
            for number, code in STOPS.items():
                with self.subTest(limit=limit, signal=number):
                    # In one line: when a busy machine gives the script no time while it is traced, any line of the loop can be named.
                    text = script("while (true) {}")
                    game = self.run_game("endless_%d_%d" % (shown, number), text, watchdog=limit)
                    # Only a failing test waits so long.
                    timer = threading.Timer(PATIENCE, game.process.kill)
                    timer.start()
                    self.addCleanup(timer.cancel)
                    line = game.process.stderr.readline().decode("utf-8").rstrip("\r\n")
                    self.assertIsNone(game.process.poll())
                    game.stop(number)
                    # On a busy machine the first line can be of a later check, and the stop can come behind the next lines.
                    result, out, err = game.end()
                    self.assertEqual((result, out), (code, ""))
                    lines = ["main.zs:%d: warning: the script ran for more than %d ms without wait()" % (text.split("\n").index("while (true) {}") + 1, shown * times) for times in (1, 2, 4, 10, 20, 40, 100, 200, 400, 1000)]
                    told = [line] + err.splitlines()
                    self.assertEqual(told, [each for each in lines if each in told])
                    self.assertLessEqual(len(told), 3)
                    self.assertEqual(game.log(), ["ready", "~local", "on_exit", "~global"])

    @unittest.skipUnless(STUB_GAME, "no releases here")
    def test_a_release_has_no_watchdog(self):
        game = self.built_game("silent", script("const int64 start = ticks();\nwhile (ticks() - start < 300)\n{\n}"), watchdog=1)
        self.assertEqual(game.end(), (5, "", ""))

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

    def test_what_a_module_left_in_its_buffer_is_written_after_a_stop(self):
        for kind, start in self.starts():
            with self.subTest(game=kind):
                game = start("buffered_" + kind, script('write_out("buffered");\nsay("written");\nwait(100000000);'))
                game.wait_for("written")
                game.stop()
                code, out, err = game.end()
                self.assertEqual((code, out.splitlines(), err), (STOPS[FIRST_STOP], ["buffered"], ""))

    @unittest.skipIf(WINDOWS, "signals")
    def test_a_stopped_game_whose_reader_is_gone_still_saves(self):
        for kind, start in self.starts():
            for number, code in STOPS.items():
                with self.subTest(game=kind, signal=number):
                    game = start("gone_%s_%d" % (kind, number), script("wait(100000000);", WRITING_ON_EXIT))
                    game.wait_for("ready")
                    game.lose_reader()
                    game.stop(number)
                    game.wait_for("saving")
                    # Late enough for a second stop, which this is not.
                    time.sleep(SECOND_STOP + 0.1)
                    game.go()
                    self.assertEqual(game.end(), (code, "", ""))
                    self.assertEqual(game.log(), ["ready"] + ENDED)

    @unittest.skipIf(WINDOWS, "signals")
    def test_a_reader_that_goes_with_the_stop_changes_nothing(self):
        # Ctrl+C in "zodiac run game 2>&1 | tee log" reaches the game and its reader alike, here while the game writes without a pause. The
        # error at the end of on_exit and the summary behind it have no reader either. With the watchdog, whose thread must not take the signal
        # while the game's thread deals with the lost reader.
        on_exit = WRITING_ON_EXIT.replace('say("saved");', 'say("saved");\nthrow("broken");')
        for kind, start in self.starts():
            for turn in range(5):
                with self.subTest(game=kind, turn=turn):
                    source, sink = os.pipe()
                    game = start("pipeline_%s_%d" % (kind, turn), script('while (true)\n{\nwrite_out("line");\nflush_out();\n}', on_exit), watchdog=1, output=sink, own_group=True)
                    os.close(sink)

                    def join():
                        signal.signal(signal.SIGINT, signal.SIG_DFL)
                        os.setpgid(0, game.process.pid)
                    reader = subprocess.Popen(["cat"], stdin=source, stdout=subprocess.DEVNULL, preexec_fn=join)
                    os.close(source)
                    try:
                        game.wait_for("ready")
                        os.killpg(game.process.pid, signal.SIGINT)
                        self.assertEqual(reader.wait(timeout=60), -signal.SIGINT)
                    finally:
                        reader.kill()
                        reader.wait()
                    game.wait_for("saving")
                    game.go()
                    self.assertEqual(game.end(), (-signal.SIGINT, "", ""))
                    self.assertEqual(game.log(), ["ready"] + ENDED)

    @unittest.skipIf(WINDOWS, "signals")
    def test_a_reader_that_goes_by_itself_stops_the_game(self):
        # As with "| head".
        bodies = {
            "waits": 'while (true)\n{\nwrite_out("line");\nflush_out();\nwait(1);\n}',
            "loops": 'while (true)\n{\nwrite_out("line");\nflush_out();\n}',
            # The module's own thread meets it.
            "thread": "write_from_thread();\nwait(100000000);",
            "thread_loop": "write_from_thread();\nwhile (true)\n{\n}",
        }
        for kind, start in self.starts():
            for name, body in bodies.items():
                with self.subTest(game=kind, body=name):
                    game = start("%s_%s" % (kind, name), script(body, WRITING_ON_EXIT))
                    game.wait_for("ready")
                    self.assertTrue(game.process.stdout.readline())
                    game.lose_reader()
                    game.wait_for("saving")
                    time.sleep(SECOND_STOP + 0.1)
                    game.go()
                    self.assertEqual(game.end(), (-signal.SIGPIPE, "", ""))
                    self.assertEqual(game.log(), ["ready"] + ENDED)

    @unittest.skipIf(WINDOWS, "signals")
    def test_a_warning_nobody_reads_changes_nothing(self):
        # The loop outlasts the longer times, too. The line the script writes itself behind it stops the game as ever.
        slow = "const int64 start = ticks();\nwhile (ticks() - start < 400)\n{\n}\nwait(1);\n"
        for name, more, code, log in (("silent", 'say("goes_on");', 5, ["ready", "goes_on", "~local", "on_exit", "~global"]), ("writes", 'write_out("line");\nflush_out();\nwait(1);\nsay("goes_on");', -signal.SIGPIPE, ["ready", "~local", "on_exit", "~global"])):
            with self.subTest(game=name):
                source, sink = os.pipe()
                os.close(source)
                game = self.run_game("unread_" + name, script(slow + more), watchdog=10, output=sink)
                os.close(sink)
                self.assertEqual(game.end(), (code, "", ""))
                self.assertEqual(game.log(), log)

    @unittest.skipIf(WINDOWS, "signals")
    def test_a_lost_reader_is_no_request_of_anybody_s(self):
        # So the first Ctrl+C behind it lets the game finish, and the second is the one that does not.
        for stops, code, log in ((1, -signal.SIGPIPE, ENDED), (2, -signal.SIGINT, ENDED[:2])):
            with self.subTest(stops=stops):
                game = self.run_game("asked_%d" % stops, script('hold();\nwrite_out("line");\nflush_out();\nwait(100000000);', WRITING_ON_EXIT.replace("hold();", 'while (!file_exists("save"))\n{\n}', 1)))
                game.wait_for("ready")
                game.lose_reader()
                game.go()
                game.wait_for("saving")
                for _ in range(stops):
                    time.sleep(SECOND_STOP + 0.1)
                    self.assertIsNone(game.process.poll())
                    game.stop(signal.SIGINT)
                time.sleep(0.1)
                (game.folder / "save").write_bytes(b"")
                self.assertEqual(game.end()[0], code)
                self.assertEqual(game.log(), ["ready"] + log)

    @unittest.skipIf(WINDOWS, "signals")
    def test_a_game_that_ends_by_itself_keeps_its_code_without_a_reader(self):
        for kind, start in self.starts():
            with self.subTest(game=kind):
                game = start("own_end_" + kind, script("", WRITING_ON_EXIT))
                game.wait_for("saving")
                game.lose_reader()
                game.go()
                self.assertEqual(game.end(), (5, "", ""))
                self.assertEqual(game.log(), ["ready"] + ENDED)

    @unittest.skipIf(WINDOWS, "signals")
    def test_a_summary_nobody_reads_does_not_change_the_code(self):
        crash = 'coroutine(function() { throw("broken"); });\nwait(1);\n'
        for name, body, code in (("stopped", crash + 'say("waits");\nwait(100000000);', -signal.SIGTERM), ("crashed", 'say("waits");\nhold();\nthrow("broken");', 1)):
            with self.subTest(game=name):
                game = self.run_game(name, script(body, WRITING_ON_EXIT))
                game.wait_for("waits")
                game.lose_reader()
                game.stop() if name == "stopped" else game.go()
                game.wait_for("saving")
                game.go()
                self.assertEqual(game.end()[0], code)
                self.assertEqual(game.log(), ["ready", "waits"] + ENDED)

    @unittest.skipIf(WINDOWS, "signals")
    def test_a_game_that_ignores_lost_readers_goes_on(self):
        # systemd starts its services so.
        game = self.run_game("goes_on", script('write_from_thread();\nwhile (!thread_failed())\n{\nwait(1);\n}\nsay("failed");\nwait(1);', ON_EXIT), ignored=(signal.SIGPIPE,))
        game.wait_for("ready")
        game.lose_reader()
        self.assertEqual(game.end(), (5, "", ""))
        self.assertEqual(game.log(), ["ready", "failed", "~local", "on_exit", "~global"])


if __name__ == "__main__":
    unittest.main()
