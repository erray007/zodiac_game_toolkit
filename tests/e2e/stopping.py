"""Games that are stopped from outside, for test_stop.py and test_build.py: the script they run, and how they are started and stopped.

A test never waits for a set time to know what the game does: the game writes a line to log.txt in its folder at each step, and does not go on
from some of them before the test has made the file "go" there."""
import os
import signal
import subprocess
import time
from pathlib import Path

WINDOWS = os.name == "nt"
# What stops a game, and the exit code its process then has as subprocess tells it: minus the signal, or STATUS_CONTROL_C_EXIT.
STOPS = {signal.CTRL_BREAK_EVENT: 0xC000013A} if WINDOWS else {signal.SIGTERM: -signal.SIGTERM, signal.SIGINT: -signal.SIGINT, signal.SIGHUP: -signal.SIGHUP}
FIRST_STOP = next(iter(STOPS))
# Far more than anything here takes. Only a failing test reaches it.
PATIENCE = 60

SCRIPT = """void say(const string&in text)
{
append_file("log.txt", text + "\\n");
}
class thing
{
string name;
thing(const string&in n)
{
name = n;
}
~thing()
{
say("~" + name);
}
}
thing global("global");
"""
ON_EXIT = """void on_exit()
{
say("on_exit");
}
"""
# Waits until the test has called Game.go(). Not a part of SCRIPT: zodiac build warns that "go" is not among the assets.
HOLD = """void hold()
{
while (!file_exists("go"))
{
}
}
"""


def script(body, on_exit=ON_EXIT):
    """A script whose main() has an object of its own, says "ready" and goes on with body."""
    return SCRIPT + on_exit + 'int main()\n{\nthing local("local");\nsay("ready");\n' + body + "\nreturn 5;\n}\n"


def own_console():
    """On Windows a stop goes through the console the test and the game share, so the test needs one."""
    import ctypes
    kernel32 = ctypes.WinDLL("kernel32")
    if not kernel32.GetConsoleCP():
        kernel32.AllocConsole()


class Game:
    """A game that runs, started with command, its folder and the signals it is to ignore. Stopped for good when the test ends. With output, all it
    writes goes there instead of to end(). With own_group, it leads a process group, which others can join."""

    def __init__(self, test, command, folder, env=None, ignored=(), output=None, own_group=False):
        self.test = test
        self.folder = Path(folder)
        options = {}
        if WINDOWS:
            own_console()
            options["creationflags"] = subprocess.CREATE_NEW_PROCESS_GROUP
        else:
            # A test that runs in the background would hand on a SIGINT that is ignored, and Python itself ignores SIGPIPE.
            def prepare():
                for number in (*STOPS, signal.SIGPIPE):
                    signal.signal(number, signal.SIG_IGN if number in ignored else signal.SIG_DFL)
                if own_group:
                    os.setpgid(0, 0)
            options["preexec_fn"] = prepare
            options["restore_signals"] = False
        streams = {"stdout": subprocess.PIPE, "stderr": subprocess.PIPE} if output is None else {"stdout": output, "stderr": subprocess.STDOUT}
        self.process = subprocess.Popen([str(part) for part in command], stdin=subprocess.DEVNULL, env=env, **streams, **options)
        test.addCleanup(self.close)

    def close(self):
        if self.process.poll() is None:
            self.process.kill()
        self.process.communicate()

    def log(self):
        file = self.folder / "log.txt"
        return file.read_text(encoding="utf-8").split() if file.exists() else []

    def wait_for(self, line):
        deadline = time.monotonic() + PATIENCE
        while line not in self.log():
            if self.process.poll() is not None:
                self.test.fail("the game ended with %d before %r: %r" % (self.process.returncode, line, self.process.communicate()))
            if time.monotonic() > deadline:
                self.test.fail("the game never said %r, only %r" % (line, self.log()))
            time.sleep(0.01)

    def stop(self, number=FIRST_STOP):
        os.kill(self.process.pid, number)

    def lose_reader(self):
        """Whoever reads the game's standard output goes, so the next line the game writes there cannot be written."""
        self.process.stdout.close()

    def go(self):
        (self.folder / "go").write_bytes(b"")

    def end(self):
        """The exit code, standard output and standard error, once the game has ended."""
        out, err = self.process.communicate(timeout=PATIENCE)
        return self.process.returncode, (out or b"").decode("utf-8"), (err or b"").decode("utf-8")
