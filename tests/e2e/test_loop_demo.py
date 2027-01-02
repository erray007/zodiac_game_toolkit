"""End-to-end tests of examples/loop_demo, the first game loop a developer reads: in zodiac run and as a release, on SDL's dummy video driver. Where
zodiac build makes no releases yet, a game started as a release is stands in (tests/stub_game.cpp). No key can reach a game from outside on that
driver, so test_window plays the example through with keys; here it ends by being stopped, and with its own exit code when it gets no window.
Needs ZODIAC_EXE and ZODIAC_MODULE_DIR, and ZODIAC_STUB_GAME where there is one (CTest sets them)."""
import os
import shutil
import subprocess
import tempfile
import time
import unittest
from pathlib import Path

from stopping import FIRST_STOP, PATIENCE, STOPS, WINDOWS, Game

EXE = os.environ["ZODIAC_EXE"]
MODULE_DIR = os.environ["ZODIAC_MODULE_DIR"]
STUB_GAME = os.environ.get("ZODIAC_STUB_GAME", "")
ROOT = Path(__file__).resolve().parents[2]
EXAMPLE = ROOT / "examples" / "loop_demo"
# What the example prints when nobody presses a key. The last line comes after 3 seconds.
UNTOUCHED = ["You stand in front of a closed door. Enter tries the door, Escape opens the menu.", "The door opens."]
# The window is open, as in a game that waits for its player.
IDLE = """int main()
{
if(!show_window("Idle")) return 3;
const int64 start = ticks();
while(ticks() - start < 5000)
{
wait(5);
}
return 7;
}
"""


def process_times(process):
    """The seconds of processor time of a process that has ended; on POSIX systems, of all the ended processes this one has started."""
    if WINDOWS:
        import ctypes
        from ctypes import wintypes
        times = [wintypes.FILETIME() for _ in range(4)]
        if not ctypes.WinDLL("kernel32", use_last_error=True).GetProcessTimes(wintypes.HANDLE(int(process._handle)), *map(ctypes.byref, times)):
            raise ctypes.WinError(ctypes.get_last_error())
        return sum((each.dwHighDateTime << 32) + each.dwLowDateTime for each in times[2:]) / 1e7
    import resource
    usage = resource.getrusage(resource.RUSAGE_CHILDREN)
    return usage.ru_utime + usage.ru_stime


def processor_time(command, env, patience=PATIENCE):
    """The exit code of a program and the seconds of processor time it took, its start and end included."""
    before = 0 if WINDOWS else process_times(None)
    with subprocess.Popen(command, env=env) as process:
        try:
            process.wait(patience)
        except BaseException:
            # The end of the with block waits for the process without a limit.
            process.kill()
            raise
        return process.returncode, process_times(process) - before


def commands(folder, env):
    """The two ways to start the game of a project folder: in zodiac run, and as a release, which it makes here."""
    with open(folder / "zodiac.toml", "a", encoding="utf-8") as file:
        # How fast the machine is would decide whether the game gets a warning.
        file.write("\n[runtime]\nwatchdog_ms = 0\n")
    if WINDOWS:
        subprocess.run([EXE, "build", str(folder), "--no-window", "--module-dir", MODULE_DIR], check=True, env=env, stdout=subprocess.DEVNULL, timeout=300)
        release = folder / "release" / (folder.name + ".exe")
        command = [str(release)]
        # Only here: what stub_game runs is the game's data and no whole game.
        print("the release %s has %d bytes" % (release.name, release.stat().st_size), flush=True)
    else:
        # stub_game finds the modules in the project's folder.
        for module in Path(MODULE_DIR).glob("zodiac_mod_example.*"):
            shutil.copy(module, folder)
        release = folder / "game"
        subprocess.run([STUB_GAME, "make", str(folder), str(release)], check=True, env=env, timeout=PATIENCE)
        command = [STUB_GAME, "run", str(release)]
    return [("run", [EXE, "run", str(folder), "--module-dir", MODULE_DIR]), ("release", command)]


class LoopDemoTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        cls.root = Path(temp.name)
        cls.env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", ZODIAC_FORCE_NO_DESKTOP="1", APPDATA=temp.name, XDG_DATA_HOME=temp.name)
        cls.games = commands(Path(shutil.copytree(EXAMPLE, cls.root / "loop_demo")), cls.env)

    def test_the_game_goes_on_without_keys_until_it_is_stopped(self):
        for kind, command in self.games:
            with self.subTest(game=kind):
                # What the game prints into a pipe is only there once it has ended, so nothing tells when the door is open. A busy machine gets
                # another try with twice the time.
                seconds = 4
                while True:
                    game = Game(self, command, self.root, self.env)
                    time.sleep(seconds)
                    self.assertIsNone(game.process.poll())
                    game.stop()
                    code, out, err = game.end()
                    self.assertEqual((code, err), (STOPS[FIRST_STOP], ""))
                    lines = out.splitlines()
                    if lines == UNTOUCHED:
                        break
                    self.assertEqual(lines, UNTOUCHED[:len(lines)])
                    seconds *= 2
                    self.assertLess(seconds, PATIENCE, "the door never opens")

    def test_without_a_window_the_game_says_so_and_ends_with_its_exit_code(self):
        env = dict(self.env, SDL_VIDEO_DRIVER="no_such_driver")
        for kind, command in self.games:
            with self.subTest(game=kind):
                result = subprocess.run(command, capture_output=True, env=env, timeout=PATIENCE)
                self.assertEqual((result.returncode, result.stdout.decode("utf-8").splitlines()), (1, ["The game could not open its window."]))
                errors = result.stderr.decode("utf-8").splitlines()
                self.assertEqual(len(errors), 1, errors)
                self.assertIn("warning: show_window() cannot open the window: ", errors[0])

    def test_an_idle_loop(self):
        folder = self.root / "idle"
        folder.mkdir()
        (folder / "zodiac.toml").write_text('[game]\nname = "idle"\nmain = "main.zs"\n', encoding="utf-8")
        (folder / "main.zs").write_text(IDLE, encoding="utf-8")
        for kind, command in commands(folder, self.env):
            with self.subTest(game=kind):
                code, seconds = processor_time(command, self.env)
                self.assertEqual(code, 7)
                # Printed only: a shared machine decides too much of it.
                print("an idle wait(5) loop of 5 seconds, %s: %.0f ms of processor time, start and end included" % (kind, seconds * 1000), flush=True)

    def test_a_game_that_never_ends_is_ended_and_not_waited_for(self):
        endless = self.root / "endless.zs"
        endless.write_text("void main()\n{\nwhile(true)\n{\nwait(1000);\n}\n}\n", encoding="utf-8")
        with self.assertRaises(subprocess.TimeoutExpired):
            processor_time([EXE, "run", str(endless)], self.env, patience=1)

    def test_the_manual_quotes_the_example(self):
        # docs/api/index.md explains the example with pieces of it, each in a block marked "angelscript quote".
        script = (EXAMPLE / "main.zs").read_text(encoding="utf-8")
        quotes = (ROOT / "docs" / "api" / "index.md").read_text(encoding="utf-8").split("\n```angelscript quote\n")[1:]
        self.assertTrue(quotes)
        for quote in quotes:
            self.assertIn("\n" + quote.split("\n```\n")[0] + "\n", script)


if __name__ == "__main__":
    unittest.main()
