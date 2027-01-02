# Zodiac Game Loop, Coroutines, Window and Keyboard — Design

Status: approved by the owner (2026-12-25). First part of plan 4's second half. It builds sections 8.2, 8.8 and 8.10a of `docs/superpowers/specs/2026-11-16-zodiac-script-api-design.md` (the "Script API spec", approved by the owner) and refines them where this document says so.

"My call" marks a decision made by the designer that the owner may still correct. Everything else was decided by the owner or by an approved spec.

## 1. Intent

Until now `main()` runs from start to end in one piece, and a script has no way to wait, so nobody can write a game yet. After this part a developer can write one that opens a window, reacts to keys, waits without freezing, and runs side jobs next to its main loop. Sound and speech are still missing; they come with the audio plan.

The owner is blind and ports games from BGT and NVGT. The loops they already write (`while(true){ wait(5); ... }`, menus nested inside the game loop) must work as they are.

## 2. Goals

- **L1.** `wait()` loops work as in BGT, nested ones too, and the window answers during every wait.
- **L2.** Coroutines: side jobs beside `main()`, on the same thread, that never fail silently.
- **L3.** A window and keyboard functions with NVGT's names, whose key presses are never lost and never fire late.
- **L4.** A script that opens no window (a server, Windows or Linux) runs the same loop with the same timing and needs no display. Excluding the window part as well (8.6) is for scripts that name none of its functions.
- **L5.** `wait(5)` is accurate to within 1 ms on an idle machine, and an idle game uses almost no processor time.
- **L6.** The loop leaves room for workers, threads and async results, which come next, without building them now.

## 3. Non-goals

- Workers, free threads, locks, async operations and their callbacks, the race checker, thread affinity in the plugin ABI, `verbose` and the native crash handler. They are the next plan.
- Sound, speech, menus and forms.
- Mouse, touch, game controllers and drawing. SDL makes them possible later.
- Changing key bindings, keyboard hooks, or keeping keys from the screen reader.

## 4. Anti-goals

- A key press that is lost because it was short, or one from earlier that sets off a menu opened later.
- An Enter that closes a menu and also acts in the game behind it.
- A side job that dies without a trace.
- A game that pays, in speed or size, for parts it excluded.

## 5. Constraints

- C++23, clang, AngelScript 2.39.0 with Zodiac's patches. Plugin ABI v1 does not change in this part.
- The size limit of a core-only hello release rises from 5 MB to **8 MB** (owner, 2026-12-25). It is a ceiling, not a target: every SDL subsystem that is not needed is compiled out, and each size increase is reported.
- No existing benchmark limit is raised. A script that never waits runs as fast as before.
- SDL3 is pinned by version and SHA-256 like the other dependencies (3.4.22 is current), built from source by the kit's toolchain, linked statically, and named in `THIRD_PARTY_LICENSES`.
- Builds and tests run on CI. A person with NVDA checks the window by hand before the branch merges.
- Every function is documented in `docs/api` in the same task that adds it, and CI checks that.

## 6. Approaches considered

**Window and keyboard**

| Option | For | Against |
|---|---|---|
| A. Own Win32 layer | Smallest and fastest; no new dependency | No window on Linux; each platform is new work |
| B. SDL3 | Windows and Linux together; later phones and controllers | Games grow by roughly 1 MB (estimate); an outside dependency |

**Chosen: B, by the owner**, who accepted the larger size.

**Coroutines.** One AngelScript context per coroutine, suspended by `wait()`. There is no real alternative: threads would bring data races into a feature whose point is having none, and rewriting scripts into state machines is not feasible.

**Alt+F4.** The options were closing the game with an optional handler, always closing at once, or leaving it to the script. **Chosen by the owner: the script decides** (8.4).

## 7. How it fits together

Two parts, each testable alone:

- **The scheduler** (`src/core`) owns the coroutines and decides who runs next and when to sleep. It knows no window; it gets a clock and an event source, so tests can drive it with a fake clock.
- **The window layer** (`src/window`) wraps SDL3 behind a small interface of our own. No SDL type leaves it, so the library can be replaced without touching the core or any script.

One turn of the loop:

1. Take in the window's events, when there is a window.
2. Resume every coroutine whose time has come, in the order they were started, `main` first.
3. Sleep until the next deadline or the next event, whichever is first. The sleep can also be woken from another thread, which the next plan needs.

SDL is initialized by the first `show_window`, never before, so a server that opens no window needs no display.

## 8. The script API

### 8.1 Waiting

- `void wait(int ms)`: the calling coroutine sleeps for ms milliseconds; the rest of the game goes on. 0 or less gives up the rest of this turn only.
- `void yield()`: the same as `wait(0)`.
- A loop that only yields keeps the processor busy, because it asks to run on every turn. The docs say so and recommend `wait(5)`.
- **Where waiting is impossible**, a catchable exception is raised and nothing blocks:
  - in a function that native code is calling (a sort's comparator): `wait() cannot be used inside a callback called by native code` (Script API spec);
  - in a global variable's initializer: `wait() cannot be used before main() starts` (my call).

  `yield()` raises the same texts with its own name.

### 8.2 Coroutines

```
coroutine c(open_door);
coroutine d(open_door_named, args);
```

- `coroutine(coroutine_function@ func)`, where func is `void func()`. An object's method works through AngelScript's own `coroutine_function(object.method)`.
- `coroutine(coroutine_args_function@ func, dictionary@ args)`, where func is `void func(dictionary@ args)`, like NVGT's `create_coroutine` (my call).
- A new coroutine first runs on the next turn of the loop, not inside the constructor (my call).
- `bool running`: true from the start until it has ended.
- `string error`: the message of the exception that ended it, empty otherwise.
- `void cancel()`: stops it. Its local objects are destroyed as when a function ends. Cancelling an ended one does nothing. A coroutine that cancels itself stops at that call.
- `coroutine` is a handle type. Letting go of the last handle does not stop the job (my call), so `coroutine(play_intro);` is a valid way to start one and forget it.
- An uncaught exception ends that coroutine only. The error and its call stack are logged at once, whether or not the script ever reads `error`.
- An uncaught exception in `main` ends the game with exit code 1.
- A finished coroutine frees its stack and arguments at once. Starting many short ones must not grow memory.

### 8.3 Ending the game

- `void exit(int code = 0)`: ends the game from anywhere on the game's thread, also from a coroutine or a function called deep inside others. It never returns, and `try` cannot catch it.
- The game also ends when `main` returns. Every other coroutine is then cancelled, objects are destroyed, modules shut down and logs are flushed, in today's order.
- Exit codes follow the existing rule (0 to 255, otherwise 1 with a warning).
- **Before `main` starts** (my call): `exit()`, starting a `coroutine` and `show_window()` in a global variable's initializer raise `<name>() cannot be used before main() starts`, like `wait()`. `zodiac build` runs initializers too, and a build must not end, start jobs or open a window this way. A script declares `coroutine@ c;` globally and starts it in `main`. The other window and keyboard functions answer as they do without a window.
- `restart_as_admin()` keeps its documented behaviour.

### 8.4 Window

- `bool show_window(string title)`: opens the window, or changes the title of the open one. False when it cannot open (no display), with the reason logged as a warning.
- `void close_window()`: closes it. Without a window every key counts as up.
- `bool is_window_active()`: true while the window has the keyboard focus.
- `bool window_close_requested()`: true once for each time the player asked to close the window (Alt+F4, the close button, Windows shutting down). Reading it clears it, so a player who answers "no" to "do you want to quit" can ask again later. **Nothing else happens on Alt+F4** (owner's decision). The docs show the check inside the one function every loop calls, and warn that a loop without it cannot be closed with Alt+F4.
- When Windows shuts down, the script gets the same request, but Windows ends the game itself if it takes too long.
- There is one window, a small plain one with the title and nothing drawn in it. A screen reader reads its title when it opens (my call).
- `string clipboard_get_text()`: the text on the system's clipboard, empty when it holds none. `bool clipboard_set_text(string text)`: puts text there; false when it cannot. Names as in NVGT. Both go through the window (my call): without an open one, the first returns an empty string and the second false. Text with a zero character in it is refused with false, not cut short.

### 8.5 Keyboard

Names and constants as in NVGT (`KEY_RETURN`, `KEY_LSHIFT`, `KEY_ESCAPE`, ...), as the enum `key_code`. A constant names a place on the keyboard, as in BGT and NVGT, so controls stay in place on every layout. `get_characters` follows the player's layout.

Keys are passed and returned as `int`, and the lists use up what they return, both as in NVGT (decided by the owner on 2026-12-29; before, the functions took `key_code` and the lists used up nothing).

- `bool key_pressed(int key)`: the key went down, and nobody has read that press yet.
- `bool key_repeating(int key)`: as `key_pressed`, and again at the system's repeat rate while the key is held.
- `bool key_released(int key)`: the key came up, and nobody has read that release yet.
- `bool key_down(int key)`: the key is held now. `bool key_up(int key)` is its opposite.
- `array<int>@ keys_pressed()`, `keys_repeating()`, `keys_released()`, `keys_down()`: all keys in that state. The first three use up what they return, just as asking the function of the same name for each of those keys does; `keys_down()` uses up nothing.
- `string get_characters()`: the text typed and not read yet, in the player's layout, Turkish letters included. Reading empties it.
- `void clear_input()`: drops every unread press, repeat, release and character, for example before a menu opens after a long `wait` (my call). Held keys stay held.

**Two rules decide how long a press lives** (my call; this refines the Script API spec's "state as of the last frame pump"). They hold for presses, repeats, releases and typed text alike, and for the game as a whole, not per coroutine:

1. **Reading uses it up**, as in NVGT. The Enter that closes a menu does not also act in the game loop behind it. With two coroutines asking for the same key, the first one to ask gets it.
2. **Unread, it is dropped after 500 ms**, but never before a coroutine has run at least once since it happened. So:
   - a tap shorter than the wait counts, also in a loop that waits in several places per pass;
   - a press during `wait(2000)` is still there when that wait ends, as in BGT and NVGT; `clear_input()` is for scripts that do not want it;
   - a key nobody asked about cannot set off a menu opened a minute later, and letters typed while walking do not appear in a chat box opened afterwards.

**Losing the focus** (Alt+Tab): every held key counts as up at once, so the character does not keep walking, and unread input is dropped. `key_released` does not report these keys, because the player did not let go of them to do something (my call). A script that must notice uses `key_up`.

**Built as recommended, not yet confirmed by the owner:**

- A key that is already held when the window gets the focus does nothing until it is pressed again, so the Enter that starts the game chooses nothing in its first menu. On Linux this holds only until the key repeats, and not for Shift, Ctrl, Alt and the Windows key.
- Two presses of a key before the script asks for it count as one.
- `key_pressed` and `keys_pressed` use up the waiting repeats of the key as well as its press, so the arrow that closed a menu does not move something behind it.

### 8.6 Leaving parts out

`[core] exclude` in `zodiac.toml` already accepts `window` and `keyboard` and starts to work now:

- An excluded part's functions do not exist, so a script using one fails to compile, in `zodiac run` and in `zodiac build` alike.
- Excluding `window` excludes `keyboard` too, since keys come through the window (my call).
- A release that excludes `window` contains no SDL code. A test compares the sizes.

## 9. The watchdog

In `zodiac run` only: when a coroutine runs longer than 250 ms without waiting, a warning names the file and line it was at. Nothing is stopped.

- `[runtime] watchdog_ms` changes the limit; 0 turns it off (my call for the names).
- It must also report a loop that never ends, not only a slow one that waits in the end.
- It warns once per place, not on every turn.
- It must never change what the script does. AngelScript's `Suspend` request is one way to find the line, but a request that lands inside a function called by native code would make `ScriptCalls` (`src/core/types/script_calls.hpp`) fail that call. The builder must avoid this.
- Releases contain none of it.

Decided while building it (the contract is in `src/core/loop/watchdog.hpp`):

- Finding the line: not `Suspend`, but the interrupt that a stop from outside uses (`asInterruptScripts`, `cmake/patches/angelscript-interrupt.patch`). It calls back at the script's next statement, also in a nested call, and the script goes on as if nothing had happened. The stop and the watchdog share one callback, which looks at what both want, and the stop comes first.
- Measuring: a thread of its own looks at the script eight times within the limit, at least every 100 ms. The game's thread only counts when scripts begin and end, so a script that is never slow pays next to nothing.
- When it checks: at 1, 2, 4, 10, 20, 40, 100, 200, 400 and 1000 times the limit, each time afresh, with the time that is over in the text. So a loop that never ends is found behind something slow in the same stretch, too. At 10 and at 100 times the limit a known place is reported once more, so that a loop that never ends is not silent because something at the same place was slow before. Once per place holds for each of these three lengths: a load of three seconds in every turn gives two lines, a loop that never ends three.
- Which line: the first one of the outermost loop that went round. For half the limit (four times the limit at 10 times, twenty at 100 times) the script calls back at every statement, which makes it about 15 times slower. A loop shows by a position in the bytecode that comes again within the same call of a function; single samples cannot tell a function that is called again from one that never returned, and named a short loop in `update()` instead of the endless one around it. Before and after that the script runs at full speed. A report comes at most about three quarters of the limit after its time, or four and a half times the limit at 10 times and twenty and a half at 100 times.
- How a loop is found: by the first statement seen in a call, and by the statements that were jumped back to. A table of all statements did not work: the main loop of a real game has several hundred, and drove out its own entries.
- When one round takes longer than the tracing sees, a line within the round is named. With the default limit, a round may take about 5 ms for the first report, 35 ms for the one after 2.5 seconds and 200 ms for the one after 25 seconds. That last one traces for longest, because the script is most likely stuck by then.
- What is slow in every turn is hardly traced again: at 10 times the limit only until the script comes back to the known place, one round of its loop at most. Something in there that never ends does not come back, and is reported. At 100 times the limit the script is always traced in full, so that a loop that never ends is found around a known place, too, even one that was slow for that long before. If the known place was slow for 10 times the limit, the report can come that late. Where the known place was slow for 100 times the limit, only a loop is reported, because a sampled line would be another one in each turn.
- How long a script needs depends on the computer, so a slower one can give a warning that another does not.
- What counts: each turn of `main()` and of a coroutine, and each round of the garbage collection between turns. Not the global initializers, `on_exit` and the clean-up at the end, which cannot wait. Time in which the whole process stood still, in a debugger or while the computer slept, does not count.
- The same place: a loop with all its lines and what it calls. Without a loop, it is the innermost function that was on the call stack at every look, with the lines seen there. A place that overlaps a reported one, or lies within or around it, is not reported again in this run, except as said above: at 10 and at 100 times the limit, only a loop that begins at the same line is the same place.
- A reader of the output who is gone does not stop the game because of a warning, as a line of the script itself does. The watchdog must never change what the script does.
- A long native call is reported when it is done, with the line of the next statement. Naming the line of the call itself would need a change in AngelScript's interpreter loop, which releases would pay for too.
- Only `zodiac run` turns it on (`ScriptRuntime::set_watchdog`), so tests and other tools get no lines that depend on the machine's speed.

## 10. Known limits, to be documented

- While the player holds the title bar with the mouse, Windows keeps the game's thread and the loop pauses. This is accepted: it needs a mouse on the title bar.
- A coroutine that works for a long time without waiting stops everything else, the window included. That is what workers will be for.

## 11. Success criteria

- A game with a menu nested in its loop runs unchanged in style: arrows move, Enter chooses, Escape leaves, and the closing Enter does nothing behind the menu.
- `wait(5)` measured over many turns stays within 1 ms of 5 ms on an idle machine. On CI, whose machines are shared, the figure is reported and only a gross error fails.
- A game doing `wait(5)` with an empty loop uses under 2 % of one core on an ordinary PC (reported, not gated).
- 1000 coroutines waiting on different deadlines run in deadline order across turns, and starting and ending 100 000 of them leaves memory where it was.
- A crashing coroutine writes its file and line, and `main` goes on.
- Tests press keys by injecting events: a tap between two waits is seen, also in a loop with two waits per pass; a press or a letter older than 500 ms is not; a read press is not seen twice; and losing the focus releases everything. They run on Windows and Linux CI without a real display.
- A hello release with the window part, and one without it, both stay under 8 MB, and the second is smaller.
- On a PC with NVDA: the title is read when the window opens, keys reach the game, typed Turkish letters arrive, Alt+Tab releases held keys, and Alt+F4 only sets the request.

## 12. Left to the builder

- The scheduler's data structures, and how the high-resolution sleep and SDL's event wait are combined.
- Which SDL subsystems and options are compiled out, and how the window part is linked only when it is wanted.
- How a context is reused between short coroutines.
- How the watchdog finds the line, within section 9.
- The order of the work and the size of the tasks.

## 13. Decided later

These points came after the approval and go before what the sections above say. The pages in `docs/api` describe the behaviour in full; the progress file `docs/superpowers/progress/2026-12-25-zodiac-game-loop.md` has the reasons.

- **`on_exit`** (owner, 2026-12-26): a script may declare `void on_exit()`, and Zodiac calls it when the game ends, to save for example. It cannot wait or start coroutines. See "Saving at the end with on_exit" in `docs/api/loop.md`.
- **A stop from outside** ends the game as `exit` does, also in a loop that never waits, and `on_exit` runs: SIGTERM, SIGINT, SIGHUP and SIGPIPE on Linux, Ctrl+C, Ctrl+Break and closing the console on Windows. A second stop ends the game at once. See "When a game is stopped from outside" in `docs/api/loop.md`.
- **Exit codes** (adds to 8.3): a stopped game ends with the code the system gives to a stopped program, not with one from 0 to 255. What ends the game first decides the code. See "The exit code of a game" in `docs/api/loop.md`.
- **The order at the end** (replaces "in today's order" in 8.3): the coroutines are cancelled, the local objects of `main` go, `on_exit` runs, the window closes, the objects in global variables go, the modules shut down. When `main` returns by itself, its local objects go first. See "What happens at the end of a game" in `docs/api/loop.md`.
- **Garbage collection in the loop**: one turn of the loop (section 7) also looks for objects that hold each other in a ring, in the time before the next deadline, or in up to a fifth of the time when there is none to spare. Without it, a game that runs for days used more and more memory. So the objects of a finished coroutine (8.2) go at once only when they cannot be part of a ring. See "When objects go" in `docs/api/loop.md`.
- **Where waiting is impossible** (adds to 8.1): also in `on_exit` and in a class's destructor. See "Where waiting is impossible" in `docs/api/loop.md`.
- **The clipboard** (adds to 8.4): `clipboard_set_text` also refuses text that is not valid UTF-8. See `docs/api/window.md`.
- **Changes to the language itself**, made along the way by patches to AngelScript: a copy of an object that cannot be copied is a compile error ("About arrays" in `docs/api/array.md`), and the members of a class start as they are declared, before the constructor's code (`docs/api/classes.md`). `THIRD_PARTY_LICENSES` lists every patch.
