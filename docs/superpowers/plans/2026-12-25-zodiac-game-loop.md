# Zodiac Game Loop, Coroutines, Window and Keyboard — Implementation Plan

> **For agentic workers:** work task by task, each with an implementer and then an independent reviewer. Where the superpowers plugin is installed, use superpowers:subagent-driven-development; where it is not (a cloud session), follow "How we work" in the repository's `CLAUDE.md`. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Let a script wait without freezing, run coroutines beside `main()`, open a window and read the keyboard, on Windows and Linux.

**Architecture:** A `Scheduler` in `src/core/loop/` runs `main()` and every coroutine on its own AngelScript context and asks a `LoopHost` for the time, the sleep and the events, so tests use a fake one. The keyboard rules live in a plain `InputState` class without any SDL. A separate library, `zodiac_window`, wraps SDL3 and feeds `InputState`; a release links it only when the game has not excluded the window.

**Tech Stack:** C++23, clang (llvm-mingw on Windows, clang 18 with libc++ on Linux), AngelScript 2.39.0 with Zodiac's patches, SDL 3.4.22 (static), doctest, Python e2e tests, CMake and Ninja.

**Spec:** `docs/superpowers/specs/2026-12-25-zodiac-game-loop-design.md` ("the design"). It refines sections 8.2, 8.8 and 8.10a of `docs/superpowers/specs/2026-11-16-zodiac-script-api-design.md`.

## Global Constraints

- English only in code, comments, docs and commit messages. The author of every commit is the owner; no AI attribution of any kind.
- Flush-left C++ and CMake: no indentation. Python and YAML keep theirs. A header comment per file describes its contract.
- Edit files with the Edit and Write tools only: no heredoc, no `sed -i`.
- Never touch the untracked `test.zs`.
- Builds, tests and benchmarks run on CI (`.github/workflows/ci.yml`, on every push). On the owner's PC only light compiles and single tests, at most 2 jobs. A Linux cloud machine may build and run the Linux preset itself.
- Push only `feat/game-loop`. A push cancels the branch's running CI, so push once per verification.
- No benchmark limit is raised. No op may pass its limit against main. `cmake/release_order.txt` keeps its functions and their order.
- Hello size gate: **8 MB** (8388608 bytes), measured on Release. Report the size after every task.
- Plugin ABI v1 does not change.
- Script errors are catchable script exceptions, never C++ exceptions into AngelScript, never undefined behaviour on bad input. The one exception is `exit()`, which `try` cannot catch.
- Third-party code is pinned by version and SHA-256 and named in `THIRD_PARTY_LICENSES`.
- Every new declaration is documented in `docs/api` in the task that adds it, with an example that compiles and runs (`docs_check`, `test_api_docs`).
- Exact texts:
  - `wait() cannot be used inside a callback called by native code`; `yield() cannot be used inside a callback called by native code`
  - `<name>() cannot be used before main() starts`, where `<name>` is `wait`, `yield`, `exit`, `coroutine` or `show_window`
- Exact values: unread input lives 500 ms; the watchdog's default is 250 ms, key `[runtime] watchdog_ms`, 0 is off.
- Progress is kept in `docs/superpowers/progress/2026-12-25-zodiac-game-loop.md`, committed with `[skip ci]` after every step worth keeping.
- Owner rule: after each task's review is clean, stop and ask the owner before the next task.

## Review Focus

1. **A script destructor that calls `wait()`.** Destructors run while a cancelled or finished coroutine is cleaned up, where nothing can wait. The call must raise the callback text, and the cleanup must finish. Test in Task 2.
2. **Cancelling from odd places:** a coroutine that cancels itself, one that cancels a coroutine later in the same turn, and one that cancels `main`'s other jobs while the list is being walked. None may be resumed after its cancel, and no entry skipped. Tests in Task 2.
3. **`exit()` deep inside native code:** in a sort's comparator called from a coroutine. The game must end with the given code, not with an exception. Test in Task 3.
4. **A press between two waits of the same pass**, and a tap (down and up) shorter than one wait. Both must be seen once. Tests in Task 5.
5. **A server with no display** whose script calls `show_window`: false and one warning, no crash, and the loop goes on. Test in Task 4.

---

### Task 1: The scheduler, `wait` and `yield`

**Files:**
- Create: `src/core/loop/scheduler.hpp`, `src/core/loop/scheduler.cpp`, `src/core/loop/loop_binding.cpp`, `src/platform/sleeper.hpp`, `src/platform/windows/sleeper.cpp`, `src/platform/posix/sleeper.cpp`, `tests/test_loop.cpp`, `docs/api/loop.md`
- Modify: `src/core/script_runtime.cpp` and `.hpp` (`run`, registration), `src/core/library/system_binding.cpp` (`main_context`), `src/core/CMakeLists.txt`, `tests/CMakeLists.txt`, `docs/api/index.md`

**Interfaces:**
- Produces, in namespace `zodiac::loop`:

```cpp
// What the loop needs from outside: the clock, the sleep and the events. Tests use a fake one.
class LoopHost{
public:
virtual ~LoopHost()=default;
virtual std::int64_t now_us() noexcept=0;
// Takes in waiting events, when there is a window. Called once at the start of every turn.
virtual void begin_turn(std::int64_t now_us) noexcept=0;
// ran: whether any coroutine ran in this turn.
virtual void end_turn(bool ran) noexcept=0;
// Returns at deadline_us, at an event, or after wake(), whichever is first.
virtual void sleep_until(std::int64_t deadline_us) noexcept=0;
// From any thread: ends the current or the next sleep.
virtual void wake() noexcept=0;
};
enum class MainEnd{finished,exception,exited,aborted};
class Scheduler{
public:
Scheduler(asIScriptEngine* engine,Diagnostics& diagnostics,LoopHost& host);
// Runs main_function as the first coroutine until it ends; then cancels all others.
MainEnd run_main(asIScriptFunction* main_function);
asIScriptContext* main_context() const noexcept;
// The script functions wait and yield; name is the one in the error text.
void wait(std::int64_t milliseconds,const char* name) noexcept;
};
```

- Produces: `zodiac::platform::Sleeper` with `void sleep_until(std::int64_t deadline_us) noexcept` (on `monotonic_us`'s clock) and `void wake() noexcept`. Windows: `CreateWaitableTimerExW` with `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION` and an event. Linux: `ppoll` or `clock_nanosleep` with an eventfd.
- Script: `void wait(int ms)`, `void yield()`.

- [ ] **Step 1: Write the failing tests** in `tests/test_loop.cpp`, with a fake `LoopHost` whose `sleep_until` moves its clock to the deadline and records it:

```cpp
TEST_CASE("wait suspends main until its deadline")            // main: wait(5); wait(5); -> recorded deadlines are start+5000 and start+10000 us
TEST_CASE("wait(0), a negative wait and yield run again on the next turn without a sleep") // 3 turns, no recorded sleep
TEST_CASE("wait inside a sort comparator raises the callback text") // caught text == "wait() cannot be used inside a callback called by native code", and the sort's array is intact
TEST_CASE("yield in a comparator names yield")
TEST_CASE("wait in a global initializer raises the before-main text") // build() reports "wait() cannot be used before main() starts"
TEST_CASE("nested wait loops work")                           // a menu function with its own while(true){wait(5);...} called from main's loop
TEST_CASE("a script that never waits runs in one turn and returns main's value")
TEST_CASE("the real sleeper: 200 waits of 5 ms, and wake() from another thread ends a long sleep") // each >= 5 ms; the median is printed; fails only above 25 ms
```

- [ ] **Step 2: Run them to see them fail** (CI, or the Linux preset on a cloud machine: `cmake --workflow --preset linux`). Expected: they do not compile.
- [ ] **Step 3: Implement** the scheduler, the sleeper, the binding and `ScriptRuntime::run` on top of it. `run()`'s results and error texts stay as they are (`tests/test_script_runtime.cpp` and `tests/test_elevation.cpp` pass unchanged). `system_.main_context` points at the main coroutine's context. A script that never waits must not pay for the loop beyond one turn.
- [ ] **Step 4: Write `docs/api/loop.md`** with `wait` and `yield`: what goes on during a wait, the cost of a loop that only yields, both error texts, and the recommendation `wait(5)`. Link it from `index.md`.
- [ ] **Step 5: Push; CI green on every job.** Note the sleeper's median on both systems, the hello size and the bench result.

### Task 2: `coroutine`

**Files:**
- Create: `src/core/loop/coroutine.hpp`, `src/core/loop/coroutine.cpp`
- Modify: `src/core/loop/scheduler.*`, `src/core/loop/loop_binding.cpp`, `tests/test_loop.cpp`, `docs/api/loop.md`

**Interfaces:**
- Consumes: Task 1's `Scheduler` and fake host.
- Produces, for scripts: `funcdef void coroutine_function()`, `funcdef void coroutine_args_function(dictionary@ args)`, and the reference type `coroutine` with
  - factories `coroutine(coroutine_function@ func)` and `coroutine(coroutine_args_function@ func, dictionary@ args)`;
  - `bool get_running() const property`, `string get_error() const property`, `void cancel()`.
- Produces, for C++: `ScriptRuntime::report_exception` takes the context whose exception and call stack it reports.

- [ ] **Step 1: Write the failing tests:**

```cpp
TEST_CASE("a coroutine first runs on the next turn, then interleaves with main") // order log "m1 c1 m2 c2"
TEST_CASE("coroutines run in the order they were started, main first")
TEST_CASE("the dictionary reaches the function, and a method works through a delegate")
TEST_CASE("an uncaught exception ends only its coroutine")   // diagnostics hold file, line and call stack once; error == the text; running == false; main goes on
TEST_CASE("an exception nobody reads is still reported")     // the handle was dropped at once
TEST_CASE("cancel destroys the local objects and never resumes") // a script class's destructor count
TEST_CASE("cancel twice, on an ended one, on itself, and on one due later in the same turn")
TEST_CASE("a destructor that waits raises the callback text and the cleanup finishes")
TEST_CASE("dropping the last handle does not stop the job")
TEST_CASE("starting a coroutine in a global initializer raises the before-main text")
TEST_CASE("a null function raises an exception")
TEST_CASE("1000 coroutines with different waits run in deadline order across turns")
TEST_CASE("100000 short coroutines leave no contexts and no script objects behind") // GC statistics and the context count return to their start
```

- [ ] **Step 2: Run them to see them fail.** Expected: `coroutine` is not a data type.
- [ ] **Step 3: Implement.** A finished coroutine gives up its context, function and arguments at once, which also breaks every reference cycle through its stack; contexts are reused. The list may change while it is walked (started, ended and cancelled entries).
- [ ] **Step 4: Document** the type, its members, both forms, the "next turn" rule, dropping the handle, and what a crash writes. Include the door example of the design.
- [ ] **Step 5: Push; CI green, the AddressSanitizer job included.** Add `test_loop` to the CI step "Test script callbacks, packs and the VFS under AddressSanitizer".

### Task 3: `exit` and the end of the game

**Files:**
- Modify: `src/core/loop/scheduler.*`, `src/core/loop/loop_binding.cpp`, `src/core/script_runtime.*`, `src/core/types/script_calls.hpp` only if a test shows it must, `tests/test_loop.cpp`, `tests/e2e/test_cli.py`, `tests/e2e/test_build.py`, `docs/api/loop.md`

**Interfaces:**
- Consumes: `MainEnd::exited`, `Scheduler`.
- Produces: `void exit(int code = 0)` for scripts; `void Scheduler::exit(int code) noexcept`; `ScriptRuntime::run` returns the code, which `exit_code_of` checks as today.

- [ ] **Step 1: Write the failing tests:**

```cpp
TEST_CASE("exit ends the game from main, from a nested function and from a coroutine") // run() returns 3
TEST_CASE("try does not catch exit, and nothing after it runs")
TEST_CASE("exit inside a comparator called from a coroutine ends the game with its code")
TEST_CASE("when main returns or exits, the other coroutines are cancelled and their objects destroyed")
TEST_CASE("exit in a global initializer raises the before-main text")
TEST_CASE("restart_as_admin still ends the game with 0, and does nothing from a coroutine")
```

  And in the e2e suites: a script with `exit(7)` gives the process exit code 7 in `zodiac run` and in a built release; `exit(300)` gives 1 with today's warning.
- [ ] **Step 2: Run them to see them fail.** Expected: no matching function `exit`.
- [ ] **Step 3: Implement** with the context's `Abort`, which `try` cannot catch.
- [ ] **Step 4: Document** `exit`, the exit codes and what happens at the end of a game.
- [ ] **Step 5: Push; CI green.**

### Task 4: SDL3, the window, and leaving it out

**Files:**
- Create: `src/window/CMakeLists.txt`, `src/window/window_part.hpp`, `src/window/sdl_window.cpp`, `src/core/loop/window_binding.cpp`, `tests/test_window.cpp`, `docs/api/window.md`
- Modify: `cmake/Dependencies.cmake`, `THIRD_PARTY_LICENSES`, `cmake/ZodiacKitStage.cmake`, `cmake/CaptureReleaseLink.cmake`, `src/cli/build_command.cpp` (link inputs), `src/release/stub.cpp`, `src/cli/main.cpp`, `src/core/script_runtime.*`, `.github/workflows/ci.yml` (size gate; Linux packages SDL needs to build), `tests/e2e/test_build.py` (`SIZE_LIMIT`), `tests/e2e/test_kit.py`, `docs/api/project-file.md`, `docs/api/index.md`

**Interfaces:**
- Consumes: `LoopHost`.
- Produces:

```cpp
// src/window/window_part.hpp: no SDL name appears here.
struct InputEvent{
enum class Kind:std::uint8_t{key_down,key_repeat,key_up,text,focus_gained,focus_lost,close_request};
Kind kind;
std::uint16_t key=0;          // key_code value
std::string text;             // UTF-8, Kind::text only
std::int64_t time_us=0;       // on monotonic_us's clock
};
class WindowPart{
public:
virtual ~WindowPart()=default;
// Opens the window or changes its title. The reason on failure.
virtual std::expected<void,std::string> show(std::string_view title)=0;
virtual void close() noexcept=0;
virtual bool is_open() const noexcept=0;
virtual bool is_active() const noexcept=0;
virtual std::string clipboard_text()=0;                          // UTF-8, empty when there is none
virtual bool set_clipboard_text(const std::string& text)=0;
virtual void poll(std::vector<InputEvent>& out)=0;
virtual void sleep_until(std::int64_t deadline_us) noexcept=0;  // also ends at an event or at wake()
virtual void wake() noexcept=0;                                  // from any thread
};
std::unique_ptr<WindowPart> make_window_part();
```

- `ScriptRuntime` takes the part as an optional factory before `build` and `load_bytecode`; without one, the window and keyboard functions are not registered. The core never names SDL or `make_window_part`.
- Script: `bool show_window(const string &in title)`, `void close_window()`, `bool is_window_active()`, `bool window_close_requested()`, `string clipboard_get_text()`, `bool clipboard_set_text(const string &in text)`.

- [ ] **Step 1: Write the failing tests:**

```cpp
TEST_CASE("show_window opens, renames and close_window closes") // a fake WindowPart
TEST_CASE("a failed show_window returns false with one warning and the loop goes on")
TEST_CASE("window_close_requested is true once per request, and nothing else happens")
TEST_CASE("show_window in a global initializer raises the before-main text")
TEST_CASE("the SDL part opens on SDL's dummy driver, passes on events and wakes from another thread")
TEST_CASE("the clipboard gives back the Turkish text it was given; without a window it is empty and false; a zero character is refused")
```

  e2e: `exclude = ["window"]` makes a script with `show_window` fail to compile in `zodiac run` and `zodiac build`; it also removes the keyboard functions; the game built without the window is smaller and holds no SDL symbol (its link map); both games stay within `SIZE_LIMIT = 8388608`.
- [ ] **Step 2: Run them to see them fail.**
- [ ] **Step 3: Add SDL 3.4.22**, pinned, static, with the project's release flags, and only the video, events and locale parts it needs: no audio, joystick, haptic, camera, GPU, render, sensor or dialog. Keep the dummy video driver. On Linux, X11 and Wayland are loaded at run time, so a server without them still starts.
- [ ] **Step 4: Implement** the SDL part and the bindings. SDL is initialized by the first `show_window`. The kit ships `libzodiac_window.a` and `libSDL3.a`; `zodiac build` adds them only when the window is not excluded, and the release stub gets the factory through a forced symbol, as static modules do. `link.txt` gets the system libraries SDL needs.
- [ ] **Step 5: Document** the six functions, the `ui_frame` pattern for `window_close_requested`, the title bar limit of the design's section 10, and `[core] exclude`, which works now.
- [ ] **Step 6: Push; CI green**, the kit jobs included. Report both hello sizes and the size SDL adds. `test_release_order` and the bench gate must pass unchanged.

### Task 5: The keyboard

**Files:**
- Create: `src/core/loop/input_state.hpp`, `src/core/loop/input_state.cpp`, `src/core/loop/keyboard_binding.cpp`, `tests/test_input.cpp`, `docs/api/keyboard.md`
- Modify: `src/window/sdl_window.cpp` (key and text events), `src/core/script_runtime.cpp`, `tests/test_window.cpp`, `docs/api/index.md`, `docs/api/project-file.md`

**Interfaces:**
- Consumes: `InputEvent`, `LoopHost::begin_turn` and `end_turn`.
- Produces:

```cpp
class InputState{
public:
static constexpr std::int64_t lifetime_us=500000;
void begin_turn(std::int64_t now_us) noexcept;   // drops input that was offered and is older than lifetime_us
void end_turn(bool ran) noexcept;                // ran: everything unread counts as offered
void add(const InputEvent& event);
bool take_pressed(std::uint16_t key) noexcept;
bool take_repeating(std::uint16_t key) noexcept; // also takes a press
bool take_released(std::uint16_t key) noexcept;
bool down(std::uint16_t key) const noexcept;
std::string take_text();
void clear() noexcept;                           // held keys stay held
};
```

- Script: `enum key_code` with NVGT's names (`src/input.cpp` of the public repository samtupy/nvgt, to read only; SDL scancode values) and the functions of the design's section 8.5: `key_pressed`, `key_repeating`, `key_released`, `key_down`, `key_up`, `keys_pressed`, `keys_repeating`, `keys_released`, `keys_down`, `get_characters`, `clear_input`.

- [ ] **Step 1: Write the failing tests:**

```cpp
TEST_CASE("a tap shorter than the wait is seen once by key_pressed and once by key_released, and key_down is false")
TEST_CASE("a press is seen in a loop with two waits per pass")
TEST_CASE("reading a press uses it up for every coroutine")
TEST_CASE("an unread press and unread text are gone after 500 ms once a turn has offered them") // seen at 499 ms, not at 501 ms
TEST_CASE("a press during wait(2000) is there when it ends, and clear_input drops it")
TEST_CASE("key_repeating reports the press and the repeats, key_pressed only the press")
TEST_CASE("losing the focus: every key is up, unread input is dropped, key_released stays false")
TEST_CASE("the keys_ lists use up what they return, and keys_down nothing") // decided by the owner on 2026-12-29
TEST_CASE("get_characters returns Turkish text whole and then empty") // "ğüşıöçİ"
TEST_CASE("a key value outside the enum is false, and without a window everything is false or empty")
TEST_CASE("the Enter that closes a menu does nothing in the loop behind it")
TEST_CASE("SDL events on the dummy driver reach key_pressed and get_characters")
```

- [ ] **Step 2: Run them to see them fail.**
- [ ] **Step 3: Implement.** Text input is on while the window is open. The unread text has a fixed upper limit of 4096 bytes, cut at a whole character, so a stuck key cannot grow memory. Checking a key costs no allocation.
- [ ] **Step 4: Document** every function, both rules with the menu example, Alt+Tab, `clear_input`, and the full list of key names.
- [ ] **Step 5: Push; CI green.**

### Task 6: The watchdog

**Files:**
- Create: `src/core/loop/watchdog.hpp`, `src/core/loop/watchdog.cpp`
- Modify: `src/core/loop/scheduler.*`, `src/core/project_file.*` (`[runtime] watchdog_ms`), `src/core/CMakeLists.txt` (dev core only), `src/cli/main.cpp`, `tests/test_loop.cpp`, `tests/test_project_file.cpp`, `docs/api/loop.md`, `docs/api/project-file.md`

**Interfaces:**
- Produces: `Project::watchdog_ms` (int, default 250, 0 is off, negative is a project file error in the file's existing style); the warning `<file>:<line>: warning: the script ran for more than <n> ms without wait()`.

- [ ] **Step 1: Write the failing tests:** a loop that works for 300 ms and then waits is reported once with its file and line, however many turns repeat it; a loop that never ends is reported while it runs (the test ends it from the diagnostics sink); 0 turns it off; a slow sort with a script comparator finishes with the right order and no exception while the watchdog fires; the release core holds no watchdog symbol.
- [ ] **Step 2: Run them to see them fail.**
- [ ] **Step 3: Implement** within the design's section 9. Beware of `ScriptCalls::execute`, which treats a suspended nested call as failed. A script that is never slow must not run measurably slower in `zodiac run`: report the bench of the dev core with and without the watchdog.
- [ ] **Step 4: Document** the warning, the key and how to fix what it finds.
- [ ] **Step 5: Push; CI green.**

### Task 7: A small game, end to end

**Files:**
- Create: `examples/loop_demo/zodiac.toml`, `examples/loop_demo/main.zs`, `tests/e2e/test_loop_demo.py`
- Modify: `tests/CMakeLists.txt`, `docs/api/index.md` (a "Your first game loop" section), `README.md` if it lists the features

- [ ] **Step 1: Write the example:** a window, a menu nested in the game loop (arrows, Enter, Escape), a coroutine that opens a door after 3 seconds, typed text, and `window_close_requested` in one `ui_frame`. It prints what happens to the console through `example_print`, since there is no speech yet.
- [ ] **Step 2: Write the e2e test:** the example runs on the dummy driver in `zodiac run` and as a release and ends with its exit code. A second script with an empty `wait(5)` loop runs for 5 seconds; its processor time is printed, not gated.
- [ ] **Step 3: Push; CI green.** Report the final sizes, timings and bench results against main.
- [ ] **Step 4: Write the owner's NVDA checklist** into the task report, not into the repository: the title is read when the window opens, keys reach the game, Turkish letters arrive, Alt+Tab releases held keys, Alt+F4 only sets the request, and the closing Enter does nothing behind the menu.

### After the last task

A whole-branch review, one fix wave, and the owner's NVDA check on a PC. Then ask the owner before a single squash merge to main.
