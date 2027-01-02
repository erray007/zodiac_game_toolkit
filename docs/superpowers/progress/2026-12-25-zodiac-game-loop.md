# Progress: the game loop plan

Plan: `docs/superpowers/plans/2026-12-25-zodiac-game-loop.md`. Design: `docs/superpowers/specs/2026-12-25-zodiac-game-loop-design.md`. Branch: `feat/game-loop`, cut from main 8773efe.

Read this file first when you resume. Write down after every step worth keeping: the commits, the CI run ids and their results, the reviews' findings, the owner's decisions, and what comes next.

## State

- 2026-12-25: the owner approved the design. The plan is written. No code yet.
- Baseline on main 8773efe (CI 51750073471, green): hello 3 657 216 bytes, 47 benchmark operations within their limits.
- 2026-12-25: a new cloud session took over. Its git identity was set to the author of main's latest commit, and it can read the CI runs. The owner approved the plan and Task 1.
- 2026-12-25, Task 1 implemented, not yet reviewed: 3970356 (failing tests), b4a525b (implementation), 3c10228 (docs), 422785b (last test). CI 51762983532 on 422785b started; its result is not known yet.
  - Reported by the implementer: the Linux preset passes locally, 44 of 44. A 5 ms wait has a median of 5.07 to 5.12 ms on Linux. The `test_loop` cases that existed then pass cross-compiled under Wine, which is not real Windows. Benchmarks were not run.
  - Decisions the plan did not make: a failed global initializer now also prints its reason (`main.zs:3: runtime error: <text>`); `wait` in a destructor after `main` has ended raises the callback text; `restart_as_admin` acts only while `ScriptRuntime::run` runs `main`; a context suspended by something other than `wait` continues on the next turn instead of ending the game.
  - Known limit: Windows 10 before version 1803 has no high-resolution timer, so waits there step by about 15.6 ms.

## Next

CI 51762983532 on 422785b is green on every job (the release job is skipped on branches). Hello is 3 662 848 bytes, 5 632 more than main. All 47 benchmark operations are within their limits, with a geometric mean of 0.9983 against main, on an EPYC 7763. The sleeper's median is not in the CI logs, because ctest hides the output of a passing test, so the Windows figure Task 1 asks for is still missing.

First review of 15a728b..422785b: not ready, no critical finding. To fix:

- Important: the sleeper's median is not printed on CI, on either system. A direct CI step must print it and fail when the line is missing.
- Minor 1: an exception text of about 1000 characters or more in a global initializer crashes the process on Linux. It is older than this branch: `asCString::Format` reuses a consumed `va_list`. Needs an engine patch with `va_copy` and a test.
- Minor 2: with stripped bytecode, a failed initializer's reason has no script name and no "(line unknown)".
- Minor 3: no test sleeps past the sleeper's first one-second slice.
- Minor 4: `loop.md` names too few of the places where waiting is impossible, the other text an array's constructor call gives, and the coarser timer of Windows 10 before 1803.
- Minor 5: `restart_as_admin` after a `wait` has no test.
- Nit 1: an empty exception text in an initializer prints nothing after "runtime error:". Nit 2: a lasting `ppoll` error would become a busy loop.

Fix round for all eight findings, not yet reviewed: 65faa0d (tests), f9a10aa (fixes), 5542e8b (docs and the array test), 2835abf (an empty commit that only started CI; hold back a real commit for that from now on). The engine crash is fixed by `cmake/patches/angelscript-long-format.patch`. The implementer reports 44 of 44 on the Linux preset and clean AddressSanitizer runs.

CI 51771196345 on 2835abf is green on every job. A 5 ms wait, median of 200: 5.054 ms on Windows (at most 5.570) and 5.079 ms on Linux (at most 5.101). Hello is 3 663 360 bytes, 6 144 more than main. The Windows gate passes on an EPYC 9V74: 47 operations within their limits, geometric mean 0.9979 against main. The Linux benchmark, which only reports, put `string_construct_short` at 1.051 and `string_construct_long` at 1.089 against the sample add-ons (limit 1.05, one process, EPYC 9V74). Main and 422785b passed there, but on another processor (Xeon 6975P-C), so whether this branch has any part in it is not known.

Second review, of 58add42..2835abf: the eight findings are fixed at their cause, but not ready. No critical or important finding. To fix:

- Minor 1, new in the fix round: a failed initializer in an included file can name `main.zs`, when the engine gives its reason no section (`array<maker> g(2);` whose constructor waits).
- Minor 2: no test notices if the patch loses its second fix, the cut last character of a text of exactly 1023 characters.
- Nit 1: an engine message of 1 GiB or more still crashes (`r < int(n)` overflows), against what `THIRD_PARTY_LICENSES` says.
- Nit 2: the comment about held messages in `script_runtime.hpp` now stands above the wrong declaration.

Second fix round for all four, not yet reviewed: 959ba00 (fixes and tests), dbffb54 (docs). When the engine gives a failed initializer's reason no place, the line now names the variable's own file and line. A message that does not fit in memory, or of 2 GiB and more, is cut short instead of crashing. The implementer reports 44 of 44 on the Linux preset and clean AddressSanitizer runs. Seen by reading and left as it is: the same kind of error inside `main()` names the main script first, and the call stack below it gives the real place.

CI 51779673866 on dbffb54 is green on every job. A 5 ms wait, median of 200: 5.061 ms on Windows (at most 5.622) and 5.065 ms on Linux (at most 5.087). Hello is 3 663 872 bytes, 6 656 more than main. The Windows gate passes on an EPYC 9V74, geometric mean 1.0004 against main. The Linux benchmark drew a Xeon 8573C and passed all 47 operations, the two string constructions included. The Windows gate has not drawn that Xeon in this branch.

Third review, of 7a806eb..dbffb54: the four findings are fixed, but not ready. No critical or important finding. To fix:

- Minor 1, there since b4a525b: a failed initializer names the wrong file when the failing line comes from a mixin class in another file. The engine takes the row from the exception but the section from the function's declaration.
- Minor 2: `exceptions.md` says the line is the variable's own whenever an array creates its objects; for `resize` it is the line of the call.
- Minor 3: no test covers a shortened message or a failed allocation in the format patch.
- Nit 1: the patch promises "the start of the text", which a C library may not write for texts above 2 GiB. Nit 2: no test would notice a remembered place left over from an earlier build. Nit 3: `exceptions.md` does not say that an uncaught exception in `main()` can name only the main script, with the place in the call stack. Whether to change that behaviour is a question for the owner.

Third fix round for all six, not yet reviewed: 24de23e (patches, tests, CI step), ba03d3e (docs). `cmake/patches/angelscript-initializer-section.patch` is new, and so is `tests/test_engine_memory.cpp`, which also runs under AddressSanitizer. The implementer reports 45 of 45 on the Linux preset and clean AddressSanitizer runs.

For the owner to decide, both in `report_exception` and left as they are:

- An uncaught exception in `main()` from an array's constructor names only the main script in its first line; the place is in the call stack.
- For one from `resize` in a function that `main()` calls, the first line names the call's line and the call stack the line after it.

CI 51787892380 on ba03d3e is green on every job, `test_engine_memory` included on both systems. A 5 ms wait, median of 200: 5.264 ms on Windows (at most 5.787) and 5.069 ms on Linux (at most 5.174). Hello is unchanged at 3 663 872 bytes. The Windows gate passes on an EPYC 9V45, geometric mean 0.9917 against main; the Linux benchmark passes all 47 operations on a Xeon 8573C.

Fourth review, of 4c73b8e..ba03d3e: five of the six findings are fixed, but not ready. No critical or important finding. Open:

- Minor 1: a failed initializer still names the wrong file and line when a class with a mixin from another file is copied and the generated copy constructor itself raises the exception. The cause is older than this branch: `asCCompiler::CompileMemberInitializationCopy` does not switch to the mixin's file, as `CompileMemberInitialization` does. The same happens inside `main()`. The reviewer tried a fix of a few lines for the initializer section patch: both cases then named the right place. It needs a copy case in the mixin test.
- Nit 1: the test of a `vsnprintf` that always fails does not check that it failed; add `CHECK(refused==1);`.

2026-12-25, the owner's decision: fix these two, then go on through the tasks of this plan without asking before each one, until the game loop and the window are finished. Every task still needs a green CI and a clean review before the next one starts. The merge to main, and decisions about how the engine behaves for a game developer, still go to the owner.

Fourth fix round for both, not yet reviewed: 6dc3d81 (patch and tests), 47da9a3 (test check). The search for more of the same found one: the base class's constructor call had no line of its own, so a call stack could name a neighbouring member's line. It now names the class's declaration, or the start of a written constructor's body. The implementer reports 45 of 45 on the Linux preset and clean AddressSanitizer runs.

CI 51800259688 on 47da9a3 is green on every job. A 5 ms wait, median of 200: 5.263 ms on Windows (at most 5.581, EPYC 9V45) and 5.083 ms on Linux (at most 5.238). Hello is 3 664 384 bytes, 7 168 more than main. The Windows gate passes with a geometric mean of 1.0036 against main; the Linux benchmark passes all 47 operations.

Fifth review, of 24a203a..47da9a3: **ready, Task 1 is done.** Two nits are left, to be fixed with Task 2 and reviewed there:

- The header of `angelscript-initializer-section.patch` leaves out a derived class without members, whose base constructor call had no line at all; no test has one.
- Older than this branch: `cmake/ZodiacApplyPatch.cmake` sets no policy version, so applying the patches again fails with a CMake 3.x from the system. The pinned CMake works.

## Task 2: `coroutine`

Implemented, not yet reviewed: ac3df70 (Task 1's two nits), bbc8fd0 (`coroutine` and its tests), bd208ce (engine patch and stress test), fa5c568 (docs, `test_loop` in CI's AddressSanitizer step), e315d5f (more tests), ea84b6a (cleanups one after the other). The implementer reports 45 of 45 on the Linux preset, 54 cases in `test_loop`, and clean AddressSanitizer runs.

- `cmake/patches/angelscript-pending-abort.patch` is new: a context told to abort inside a native function could lose the request when that function made another nested call. `exit()` in Task 3 needs this too.
- A chain of cancels, each made by the cleanup before it, stopped after about 50 at the engine's nesting limit. Cleanups now run one after the other.

For the owner to look at, all easy to change; the implementer chose them because neither the design nor the plan does:

- Starting a coroutine after `main()` has ended, from a destructor, raises `coroutine() cannot be used after main() has ended`.
- A null function raises `the function of the coroutine is null`. A null dictionary is allowed and passed on.
- An exception with an empty text gives the `error` "unknown exception", so an empty `error` on an ended coroutine means it did not crash.
- A coroutine that something else stopped, such as a plugin, gets an `error` and a line that says it did not finish.
- When a coroutine crashes, the game keeps `main()`'s exit code, but `zodiac run` still ends with "Run failed: 1 error".
- `main()`'s own exception is reported before the other coroutines are cancelled, in the order they were started.
- Seen and left as it is: after a `throw()`, the first line of the report is right, but the top line of the call stack names the line after it. This is the second point under Task 1's "For the owner to decide", and more common than thought there.

CI 51815063976 on ea84b6a is green on every job, `test_loop` under AddressSanitizer included. Hello is 3 674 624 bytes, 10 240 more than after Task 1. The Windows gate passes on an EPYC 9V74: 47 operations within their limits, geometric mean 1.0074 against main; the Linux benchmark passes on a Xeon 6975P-C. A 5 ms wait, median of 200: 5.056 ms on Windows, 5.085 ms on Linux.

First review of b11498b..ea84b6a: not ready. Task 1's two nits are fixed, and none of the choices above contradicts the design. To fix:

- Important: a coroutine that cancels itself runs on when the cancel happens in a destructor at the very end of a nested function (a local variable in a sort comparator, in another object's destructor, in a constructor an array calls, or in an `opEquals` that `find` calls). `asCContext::PopState` drops the abort request. `exit()` would have the same fault.
- Minor 1: after a self-cancel while the stack unwinds to a `catch`, the start of that block still runs.
- Minor 2: a crash can go unreported when the garbage collection step after it destroys an object that cancels the same coroutine.

For the owner, older than this branch: a function that calls itself without end is not stopped in reasonable time, because the engine has no stack size limit. `zodiac run` printed nothing within 60 seconds. A limit would turn it into a script error; it is not part of this plan.

First fix round for all three, not yet reviewed: 66f2a1e (engine patch, scheduler, tests), 203c48f (abort checks out of the instruction loop, one more test, docs). The implementer reports 45 of 45 on the Linux preset, 61 cases in `test_loop`, clean AddressSanitizer runs, and the loop, nested exception and runtime tests passing under Wine. The search for more of the same found and fixed these:

- After an abort, native calls later in the same statement or in a loop's condition still ran, and an array assignment went on calling `opAssign`, after an exception too.
- An exception from a native function that had also asked to suspend was lost, and its returned value was destroyed twice.
- An abort just before a function returned a string leaked the string.
- An abort from a destructor on a context of its own reached nobody.

To know when reviewing: 32 of 33 changes made to the patch on purpose are caught by the tests; the survivor is a safety rule in `CanAbortAt`. Local benchmarks were noisy (medians from 2 % faster to 11 % slower), so CI's gate decides about speed.

The implementer's choices, for the owner to look at:

- A script asked to stop before its end counts as stopped, even if nothing was left to run.
- A request made only by the garbage collection after a script has ended is ignored, so its result or its crash stands.
- A destructor that stops its own context also stops the script it interrupted.
- A destructor on a context of its own that cancels the coroutine still finishes first.

For the owner to decide, two AngelScript bugs reported by the implementer, older than this round and not fixed:

- When a member's constructor throws, the base class's destructor runs although its constructor never did. Reading a string member there crashes the game.
- In a function with two `try` blocks that each catch an exception, the locals of the second are never destroyed. One string in each leaks 80 bytes.

For Task 3: `Scheduler::cancel` aborts the running coroutine's context, not the active one. If `exit()` must also cut short a destructor on a context of its own, it has to abort both.

CI 51833542422 on 203c48f, first attempt: Windows, the kit and the clean machine are green. The Windows gate passes on an EPYC 7763, geometric mean 1.0099 against main. Hello is 3 675 136 bytes, 512 more than ea84b6a. A 5 ms wait has a median of 5.066 ms on Windows and 5.072 ms on Linux. The Linux job failed in the AddressSanitizer step, on time alone: "concurrent random reads through a mount" in `test_pack_mount` took 37.7 s against its limit of 30 s, with every read right. The steps after it, the Linux benchmark among them, did not run.

- The six runs before took 16.3 to 24.4 s there. This runner was slow from the start: the Python unit tests took 9 s instead of 4 to 6, and all of ctest 251 s instead of 102 to 166.
- ea84b6a and 203c48f built side by side under AddressSanitizer on one machine, three runs each, take the same time: 14.7 to 16.7 s and 14.9 to 19.3 s for this test, and no slowdown in `test_array`, `test_dictionary` or `test_pack`. So this branch is not the cause; the slow runner is the likely one.
- The limit is unchanged and the failed job was started again on the same commit. The test is older than this branch and has little room on a slow runner, so it can fail again.

The second attempt of CI 51833542422, on the same commit, is green on every job. The slow test took 27.6 s this time, on an EPYC 7763.

The Linux benchmark, which only reports, put `string_construct_long` at 1.146 and `string_construct_short` at 1.127 against the sample add-ons (limit 1.05) on that EPYC 7763. This is older than the branch and answers the open question under Task 1's second fix round: on Linux with an AMD processor the two were over the limit before it too (1.127 and 1.131 on 5674f0b, 2026-12-18), and on Intel they pass. The Windows gate against main shows no change in them (1.000 and 1.019, EPYC 7763). For the owner: whether to look into it, outside this plan.

Second review, of e1a7a46..203c48f: not ready. The first two findings are fixed at their cause, the third only when the crash is not inside a callback. No leak, double release or stale request was found, and the reviewer's own 12 deliberate faults were all caught. To fix:

- Important: a crash inside a callback, such as a sort comparator, is still lost when the clean-up behind it cancels or aborts the same script. For a coroutine this is older than the round and contradicts `loop.md` ("cannot fail without a trace"). For `main()` it is new in this round: no script can reach it today, but a crashing callback whose clean-up calls `exit(0)` would end the game with 0 and no trace.
- Minor: an abort is still lost two contexts deep, when a destructor on a context of its own throws and one of its locals aborts. `coroutine::cancel` is not affected; `exit()` could be.
- Nit 1: the comment on `WillExceptionBeCaught` in `script_calls.hpp` says Zodiac never asks it; the scheduler now does.
- Nit 2: by reading only, the line for `MainEnd::aborted` could name a wrong execution state. Nothing reaches it today; to settle with `exit()` at the latest.
- Seen by reading, not tested: `CALLBND` (imported script functions) has no abort stop after a native call.

The reviewer confirmed that the two AngelScript bugs above are real and also in unpatched AngelScript 2.39.0. The first is a crash that ordinary game code can reach.

Second fix round for all five, not yet reviewed: 08dc485 (engine patch, scheduler, tests), 9c6677e (docs, the state in `main()`'s line). The engine now remembers whether a request to stop came before or behind an exception. Reported by the implementer:

- A request before the exception: the script ends as stopped. A request from the clean-up behind an exception that nothing would have caught: the crash is reported and `error` says how. A request that comes after an execution has ended goes to the one below it, from any depth.
- `CALLBND` cannot reach a native function: Zodiac never binds imported functions, and calling one raises "Unbound function called".
- 45 of 45 on the Linux preset, clean AddressSanitizer runs (65 cases in `test_loop`, 15 in `test_nested_exceptions`), the loop, nested exception and runtime tests pass under Wine. `bench_types` against the engine before both rounds is 2 % faster on average, the slowest operation 4 % slower.
- Two of the changes made to the patch on purpose are not caught by a test: "pass on: active always behind" makes no difference with today's callers, and "can: any call" has no test that catches it.

The implementer's choices, for the owner to look at:

- An exception an outer `try` would have caught counts as caught. When the clean-up behind it cancels the coroutine, the coroutine ends as cancelled, with an empty `error` and no report.
- When a destructor of a cancelled coroutine stops "its" script, that stops the script that called `cancel()`. Before, the request was lost. Not in `loop.md`.

CI 51854265091 on 9c6677e is green on every job. The Windows gate drew the Xeon 8573C for the first time on this branch, the processor of the earlier dictionary slowdown, and passes there: 47 operations within their limits, geometric mean 0.9984 against main. The Linux benchmark passes all 47 operations on an EPYC 9V45, so the slow string construction noted above does not show on every AMD processor. Hello is 3 675 648 bytes. A 5 ms wait, median of 200: 5.105 ms on Windows, 5.063 ms on Linux. The slow test in `test_pack_mount` took 14.9 s.

Third review, of 184dae4..9c6677e: **ready, Task 2 is done.** All five findings are fixed at their cause; no lost crash, late stop, leak or double release was found. Left, to be fixed with Task 3 and reviewed there:

- Minor 1: `cmake/Dependencies.cmake` and `THIRD_PARTY_LICENSES` say a request to abort "never takes the place of an exception". It does when it came first, or when a `try` would have caught the exception.
- Minor 2: no test catches the fault "can: any call" in `CanAbortAt`. One is possible: a method without arguments on a returned value in a `return`, `return text().used_method();`, with a test method registered on `string`. No visible effect with today's API.
- Nit 1: `main()`'s "did not finish" line prints a constant state, so another state, such as an error, would be named wrongly.
- Nit 2, by reading: after any destructor the engine makes a pending request again, which turns "behind an exception" into "before it". No caller today pops a crashed call, destroys an object and only then raises.

## Task 3: `exit` and the end of the game

To know from the review: `Abort` alone does not end the game when nothing runs below the context, so `exit()` needs its own flag in the scheduler. For the owner, once it is built: what `exit(0)` means when the clean-up behind an uncaught crash of `main()` calls it.

Implemented, not yet reviewed: 340e705 and eac2bc6 (Task 2's four leftovers), bfac121 (`exit`, its tests and docs), e661e8b (e2e tests, help text, `command-line.md`). The implementer reports 45 of 45 on the Linux preset, clean AddressSanitizer runs, 77 cases of `test_loop` under Wine, and `bench_types` at a geometric mean of 1.0029 against the state before. The two new tests in `test_build.py` run only on Windows, so CI is their first run; a real UAC restart was not tried.

The implementer's choices, for the owner to look at:

- The first thing that ends the game decides its code. A later `exit`, from a destructor during the clean-up, only stops that destructor.
- A crash of `main()` is always reported and keeps exit code 1, even when its clean-up calls `exit(0)`.
- A crashed coroutine does not end the game. When its clean-up calls `exit`, the crash is reported and the code of `exit` applies.
- Once `main()` has returned, its value stands. An `exit` in the destructor of one of `main()`'s own local objects, as it returns, does count.
- `exit` cleans up the coroutines first and `main()`'s objects last. A coroutine that exits ends like a cancelled one, with an empty `error`.
- Starting a coroutine after `exit` raises `coroutine() cannot be used after main() has ended`.
- `exit(300)` gives today's warning unchanged, which says "main() returned 300".
- The 0 of `restart_as_admin` beats an `exit` made behind it.

CI 51868617130 on e661e8b is green on every job. Hello is 3 677 184 bytes, 1 536 more than after Task 2. The Windows gate passes on an EPYC 7763: 47 operations within their limits, geometric mean 1.0031 against main; the Linux benchmark passes on a Xeon 8573C. A 5 ms wait, median of 200: 5.072 ms on Windows, 5.067 ms on Linux.

First review, of 24b7ca4..e661e8b: **ready, Task 3 is done.** Task 2's four leftovers are fixed at their cause, no older test became weaker, and none of the choices above contradicts the design. More than 400 000 runs that stopped scripts at every point found no hidden crash, late call, leak or wrong exit code. Left, to be fixed with Task 4 and reviewed there:

- Minor 1: `loop.md` ("What happens at the end of a game" and "The exit code of a game") and the comment at `scheduler.hpp:24` are wrong about the destructors of `main()`'s own local objects as it returns. An `exit` there still sets the code, and a coroutine can be started there, though it never gets a turn. `main()` counts as returned only once these objects are gone.
- Minor 2: `exit()` can hide a crash when native code runs a script on a context of its own and passes the exception on (`scheduler.cpp:290`). The reviewer reached it only with a test function; no caller in Zodiac does this.
- Nit: the test "a crash is kept when the native function around it destroys an object" does not try `exit(0);`. It works there.

## Task 4: the window

Implemented, not yet reviewed: a2bf576, 5d8e06d and d5d8eb9 (Task 3's three leftovers), c782ace (the window, the clipboard, SDL 3.4.22 and their tests), d82c735 (docs, licences, kit, CI, the 8 MB limit, linker and e2e tests), 685ffa4 (SDL left X11 out without a word when the linker is called `ld.lld-18`; configuring now stops when X11 or Wayland is missing). Reported by the implementer:

- 46 of 46 on the Linux preset. `test_window`, `test_loop` and `test_nested_exceptions` are clean under AddressSanitizer. The loop, nested exception, runtime and window tests pass under Wine.
- A game with an empty `main()`, cross-built: 4 631 040 bytes with the window, 3 689 472 without. The game without it has no SDL symbol in its link map.
- A 5 ms wait under Wine, median of 200: 5.376 ms without a window, 5.374 ms with one open.
- `bench_types` on Linux against the state before: geometric mean 0.9972.
- Tried by hand on Linux: X11, and Wayland under sway. Not tried: real Windows, NVDA, a real shutdown, `restart_as_admin` with a window open, GNOME and KDE.

The implementer's choices, for the owner to look at:

- The window is 400 x 200, cannot be resized, and nothing is drawn in it. A new title does not bring it to the front. Control characters in a title become spaces, invalid UTF-8 becomes U+FFFD.
- Alt alone and Alt+Space open no window menu.
- The clipboard works only while the window is open. Reading turns line ends into `\n`. Writing refuses a zero character or invalid UTF-8 and leaves the clipboard as it was; an empty text empties it.
- When the window cannot open, `show_window` returns false and warns once, until the reason changes. Before `main()` it raises an exception.
- Many close requests count as one, and `close_window` drops an unread one. A game that never asks for the request cannot be closed with Alt+F4.
- The window closes after `main()`'s objects and the coroutines are gone.
- When Windows shuts down, the game has about 4 seconds to save.
- On Linux, X11 is tried first, then Wayland. Losing the X11 display ends the game. Building Zodiac on Linux now needs the X11 and Wayland headers.

For the owner, older than this task: in a Linux release build `test_string_binding`, `test_array`, `test_dictionary`, `test_files`, `test_pack` and `test_pack_mount` fail. For example, `string(int8(-3))` gives 253.

- `test_string_binding` was run again on this state and on the one before Task 4: the same two cases fail in both. The other five are the implementer's report.
- CI builds Linux only in debug, where all tests pass, so it cannot see this. The Windows release build passes all 54 tests in CI. `zodiac build` makes games on Windows only, so no player gets such a build today.
- The cause is not known; the suspicion is how AngelScript passes small integers to native functions built with clang.

CI 51884200793 on 685ffa4 is green on every job: 46 tests on Linux, 54 on Windows in debug and 55 in release. Hello, which now holds the window, is 4 631 040 bytes; Task 3's was 3 677 184. The Windows gate passes on an EPYC 7763: 47 operations within their limits, geometric mean 1.0013 against main; the Linux benchmark step passes on an EPYC 9V45. A 5 ms wait, median of 200, on Windows: 5.064 ms without a window, 5.066 ms with one open on the dummy driver. On Linux: 5.075 and 5.074 ms. An event from another thread ends the sleep after a median of 20 us on Windows and 10 us on Linux.

First review, of e1a44bf..685ffa4: not ready. Task 3's three leftovers are fixed at their cause, no older test became weaker, and no other choice of the implementer contradicts the design. To fix:

- Important: when Windows shuts down, the time to save ends as soon as the window closes, which is before global objects are destroyed, modules shut down and the log is flushed. A game that saves in a global object's destructor can lose the save, against the "about 4 seconds" in `window.md`. Reproduced under Wine with a built game.
- Minor 1: Alt+F4 is ignored when Alt was already down as the window got the focus, because the check uses SDL's own modifier state. The other way round, AltGr+F4 counts as a request.
- Minor 2: tests still pass when these are broken on purpose: `is_window_active()` after the focus is lost, passing `focus_lost` on, a window message ending a sleep on Windows, the descriptor and its hang-up in the POSIX sleeper, the menu mnemonics hint, the Ctrl exclusion, and a `wake()` kept while the first window opens.
- Nit 1: two rules of `IsBehindException` in `angelscript-pending-abort.patch` have no test; the code is right.
- Nit 2: U+0080 to U+009F, U+2028 and U+2029 stay in a title, though the docs say control characters and line breaks become spaces.
- Nit 3: `window.md` does not say what happens when a shutdown is cancelled: the script has had its close request, and the window takes no input for the rest of the 4 seconds.

First fix round for all six, not yet reviewed: 97a46ec (code and docs), 2a4357f (engine patch comment, sleeper tests), 5feeee7 (window tests). Reported by the implementer:

- When Windows shuts down, the closed window now stays, without answering, until the global objects, the modules and the engine are gone, or until 4 seconds after the request. The reviewer's game that saves in a global object's destructor keeps its save in 4 of 4 runs under Wine.
- Found on the way and fixed: a shutdown that began while `show_window` was still opening the window was missed, and SDL could take in the question and the end of the session in one go.
- Alt+F4 now follows Windows' own key message.
- Every fault the review planted now makes a test fail, and so do the implementer's own.
- 46 of 46 on the Linux preset; the window, loop, nested exception and runtime tests pass under AddressSanitizer and under Wine. The benchmarks were not run again.

For the owner to look at:

- A window the script closes while Windows shuts down can stay on the screen until the game ends or the 4 seconds are over.
- After a cancelled shutdown the script has had its close request, and the window takes no input for the rest of the 4 seconds. `window.md` says so.
- Ctrl+Alt+F4 does not ask to close.
- Known limits: saving that takes longer than 4 seconds is not protected, and neither is a shutdown that begins after the window is gone. A real Windows shutdown was not tried.

CI 51899934123 on 5feeee7: Linux is green, the Windows debug job failed, so the kit jobs, the size check and the Windows benchmark gate did not run. One case of the new test for the end of the session failed, the one where the script closes the window before it has read the request; the other 53 tests passed. The test's own thread never found the window. The likely reason, by reading: `announced()` in the test takes any sent message for the end of the session, and on real Windows another one can come first, so the script closes the window before the shutdown has begun. The implementer proved it under Wine: one harmless message sent beforehand gives exactly CI's two errors. Which program sent it on the CI machine is not known.

19d65da fixes the test. The script now goes on only once the question of Windows is queued, with foreign messages around it, and the other Windows cases no longer rely on a quiet machine. 40 runs of `test_window` under Wine pass, 20 of them under load.

Left open by the implementer: a shutdown that begins in the very moment `show_window` opens the window can still be missed, or be answered too early when the window is raised. The tests ask only after `show_window` has returned now.

2026-12-26, the owner's decision: leave that gap as it is. A game that has only just opened its window has nothing to lose, and the case is too rare to spend work on.

CI 51903929137 on 19d65da is green on every job: 46 tests on Linux, 54 on Windows in debug and 55 in release. Hello is 4 632 576 bytes, 1 536 more than before the fix round. The Windows gate passes on an EPYC 7763: 47 operations within their limits, geometric mean 1.0011 against main. A 5 ms wait with a window open, median of 200: 5.069 ms on Windows, 5.066 ms on Linux.

Second review, of 3a18467..19d65da: not ready. All six findings are fixed at their cause, and undoing each fix makes a test fail. To fix:

- Important: when Windows tells the end of the session right after the answer to its question, one call can take in both, and the time to save is lost. Reproduced under Wine, in 2 of 60 runs under load and up to 10 of 60 with another message waiting; how often it happens on real Windows is not known. No test notices when the fix for this in `pump()` is removed, and 19d65da took the direct order out of the tests.
- Minor 1: using the clipboard during the time to save can end it, when another program's window answers for the clipboard. Older than the fix round, but `window.md` promises the time now.
- Minor 2: no test notices when a window that is opened again during the time to save stays closed for the game; the code is right. Three smaller rules around it have no test either.
- Nit 1: a close request that `close_window` itself takes in is never told to a game that opens a window again. It fits the documented rule; decide on purpose.
- Nit 2: the first lines of `sdl_window.cpp` and `window_part.hpp` still say that `close()` ends all of SDL.
- Nit 3: one Windows test needs the whole run to end within 3.9 seconds, which a stalled machine could miss.

Second fix round for all six, not yet reviewed: 11b5d8c (code and docs), f8ce545 (tests). Reported by the implementer:

- The race of the question and the end of a session is not closed: one Windows call takes in every sent message that is there, and a way around that would need extra threads, fibers or hooks. `window.md` now says that very rarely Windows ends the game without the seconds to save. Under Wine 1 of 60 and 3 of 60 of the reviewer's probes still lose the time; they send both messages directly after each other, which real Windows should do far less often.
- A test without guesses about time now notices when the fix in `pump()` is removed, and the end told straight after the answer is tested again.
- During the time to save the clipboard behaves as if there were no window, so it can no longer end that time. This also holds when the shutdown is called off.
- A window opened again is tested as open, focused, still there after the time, and able to take a request.
- 46 of 46 on the Linux preset, `test_window` clean under AddressSanitizer, 22 runs under Wine passed, 12 of them under load.

CI 51924213492 on f8ce545 is green on every job: 46 tests on Linux, 54 on Windows in debug and 55 in release. Hello is 4 633 088 bytes, 512 more than before this round. The Windows gate passes on an EPYC 7763: 47 operations within their limits, geometric mean 0.9984 against main. A 5 ms wait with a window open, median of 200: 5.076 ms on Windows, 5.086 ms on Linux.

Third review, of 9855808..f8ce545: not ready. Five of the six findings are fixed at their cause; the race was left open for a wrong reason. All of this was measured under Wine, not on real Windows. To fix:

- Important 1: `window.md` and the comments say the race is very rare, because Windows asks every program before it tells the first one. Microsoft's documentation says the two messages go to one application after the other, so the end right behind the game's own answer is the normal order. With both sent back to back, the time to save was lost in 2 of 240 tries on a quiet machine and 23 of 120 under load. With Wine's own session end it was kept in all 22 tries. The reviewer closed the race in a prototype: a hidden window on a thread of its own answers the end of the session only when the game has saved, or after 4 seconds. With the race lost on purpose, the save was kept in 4 of 4 runs with it and in none of 4 without.
- Important 2: the new test "told directly behind the answer" asks while the window is still opening, which is the gap the owner accepted. It kept 48 of 130 rounds, can fail by chance, and CI does not show its count.
- Minor: the time is still lost when the question arrives while a clipboard call waits for another program (10 of 10).
- Nit: no test covers that `close()` drops a close request it takes in itself.

Decision for the third fix round: close the race with such a hidden window instead of describing it, and fix the rest with it.

Third fix round for all four, not yet reviewed: d9b597e (code and tests), b704e00 (test), bd7df21 (docs). Reported by the implementer, all of the Windows part under Wine:

- `src/window/session_guard.*` is new: the hidden window on its own thread, from the first `show_window` until the runtime has saved everything. It covers the clipboard, Windows' own message loops and the moment of opening too. When it cannot be made, the game has its window and the close request but no time to save.
- The older ways around the race are gone: the hold in the game's window, the closed window that stayed on the screen, the locked clipboard. Their checks went with them, which the reviewer should look at.
- `test_window` passed 10 of 10 quiet runs and 60 of 60 under load. An earlier series under load had one failure and one hang in 12 runs. The failure was a fault of the test, fixed in b704e00; the hang was never explained and did not come back.
- With Wine's own session end, a game kept both its saves in 10 of 10 runs. 28 faults planted, all caught.
- 46 of 46 on the Linux preset, `test_window` clean under AddressSanitizer there, which has no guard. Hello is 4 632 576 bytes with the window, 512 fewer, and 3 688 448 without, unchanged.

For the owner to look at: the hidden window and its thread stay until the game ends, also after `close_window`; a request the script has not read is forgotten when it closes the window, also during a shutdown.

CI 51968687873 on bd7df21 is green on every job: 46 tests on Linux, 54 on Windows in debug and 55 in release. `test_window` takes 49 s on Windows, 39 s before. Hello is 4 632 576 bytes. The Windows gate passes on an EPYC 9V74: 47 operations within their limits, geometric mean 0.9933 against main. A 5 ms wait with a window open, median of 200: 5.052 ms on Windows, 5.077 ms on Linux.

Fourth review, of b1bb25e..bd7df21: **ready, Task 4 is done.** The race is closed at its cause, and no hang, deadlock or lifetime fault was found in the product, in about 2280 rounds of making and destroying the window under questions from another thread. All but CI was measured under Wine. The hang of the test was not seen again itself, but one like it was: Wine can leave a sent message with a window that is just being destroyed, and `join()` in the test then waits for ever. That this was the same hang is likely, not proven. Left, to be fixed with the memory growth and reviewed there:

- Minor 1: `join()` in `tests/test_window.cpp` (1162, 1183, `~SessionEnd`, 899) can wait for ever. It should take in messages while it waits, and fail the test after a time limit.
- Minor 2: the test "told directly behind the answer" (893-894) plays a fixed 100 ms and then expects the answer. It failed in 4 of 69 runs on a loaded machine, and can pass before the end was told at all.
- Minor 3: when a shutdown is called off before the game's own window has answered (`sdl_window.cpp:243`), the guard stays armed, and a new shutdown within 4 seconds brings no request. The game's window should reset the guard too.
- Minor 4: `window.md` does not say that a shutdown announced while no window is open brings no request. The game is held for its 4 seconds but never told.
- Nit 1: one shutdown can bring two requests, when the game works for over 4 seconds before its own window answers; `session_guard.hpp:9` says otherwise.
- Nit 2: no test notices when the guard starts only after the window has opened (`sdl_window.cpp:100`).
- Nit 3: the test case with two runs (1114) needs the second window open within the 4 seconds.
- Not confirmed by the reviewer: whether a test notices when `show()` no longer clears an old request (`sdl_window.cpp:98`).

2026-12-26, the owner's decision: no testing under Wine any more; it is not real Windows and cost hours. CI's real Windows checks what is Windows' own, and the owner's PC at the end what CI cannot.

## Memory grows in a long run (done, before Task 5)

2026-12-26, the owner reported that NVGT leaks memory in games without a window, such as servers on Linux, because garbage is not collected properly there. Measured in Zodiac, `zodiac run` of a Linux release build without a display: it has a leak of this kind too.

- Loops that keep making objects which point at each other, and `wait(1)` after each round, grew without a limit in sight: 50 pairs a round to 6.3 GB in 90 seconds, 20 dictionaries that hold themselves to 3.4 GB, 20 coroutines with such a pair each to 3.3 GB.
- A loop with the same kind of objects that do not point at each other stayed at 6.2 MB.
- The window makes no difference: a smaller loop grew alike with one open on the dummy driver and without one, to about 75 and 81 MB in 20 seconds.
- The cause, by reading: Zodiac leaves garbage collection to AngelScript, which takes one small step of its search for such rings each time a new object is made. That falls behind for good. `GarbageCollect` is called only when the runtime ends.
- Needed: the loop collects step by step itself, within a time limit per turn so that no turn is held up, with or without a window, in coroutines and in a loop that is never idle, and in releases as in `zodiac run`. A test must show that memory stays flat. The costs for games without such objects have to be measured. `loop.md` should say when destructors of such objects run.

Implemented, not yet reviewed: 2f1bd40 and 038e4d3 (Task 4's leftovers), 0a0b50f (two engine patches), fb4b5ed and d43a6d5 (the scheduler's collection and its tests), 9d5ce82 (docs). Reported by the implementer:

- The cause is confirmed in the engine's source: about one step of the search per new object, while a search needs 5 to 9 steps per object. Long lists without a ring grew too.
- `cmake/patches/angelscript-paced-collection.patch` lets the loop collect in small pieces and starts a search by growth. The scheduler collects in the time nothing is due, up to 100 us before the next deadline; a loop that never idles gives up to a fifth of its time, at most 1 ms at once. AngelScript's own automatic collection stays on, for scripts that never wait.
- Memory on Linux, before after 8 s and now after 12 s: rings 630 MB and 8.3 MB (flat over 100 s), dictionaries that hold themselves 300 and 10.7, coroutines 259 and 8.6, a list without a ring 667 and 7.0. A loop of `yield` alone went to 2.5 GB in 4 s and stays at 9.5 MB now.
- `wait` is as exact with garbage as without; no difference in idle CPU without such objects. A `yield` loop full of such objects makes about 6 600 turns a second instead of 8 400, and its longest turn is 0.9 to 1.4 ms instead of 7.5 to 10.
- `cmake/patches/angelscript-unmade-members.patch` fixes an older crash: when a constructor was interrupted by a `throw` in a member's constructor or by `exit`, the class's destructor ran on members that were never made. It no longer runs then. Whether this also settles the first of the two AngelScript bugs under Task 2 is for the review to say.
- 46 of 46 on the Linux preset, clean AddressSanitizer runs, `bench_types` without a difference beyond noise. 15 faults planted, one of them caught only by a test added for it. The new Windows tests were never run before CI and not seen failing.

For the owner to know:

- A ring usually goes within 1 to 2 seconds, in a game with many thousands of such objects in up to about a minute.
- Every object whose class could be part of a ring waits for the search, as before, also one that is in no ring. `loop.md` says so under "When objects go", and advises against saving in such a destructor.
- Two single steps cannot be divided: one script destructor, and one container's references, 5 to 7 ms for an array of 50 000 handles.
- Closing the window and having none open when Windows shuts down brings no request; `window.md` says so.

CI 51993806384 on 9d5ce82 is green on every job: 46 tests on Linux, 54 on Windows in debug and 55 in release, the new Windows tests among them. Hello is 4 636 672 bytes, 4 096 more than after Task 4. The Windows gate: 47 operations within their limits, geometric mean 1.0008 against main, limit 1.03. A 5 ms wait, median of 200, in the debug builds: 5.068 ms on Windows, 5.079 ms on Linux.

Review of dcc4c7e..9d5ce82: **not ready.** Everything was measured natively on Linux; Windows is covered by CI only.

- Important: memory still grows without a limit in a linked list or queue whose new items join at one end and whose old ones leave at the other. A queue of 5000 items that never waits runs into a limit of 2.5 GB in about 17 s, 4 of 4 runs; with `yield` it reached 257 to 1345 MB in 20 s, in one run 33 MB; a doubly linked list of 20 000 with `wait(1)` reached 1353 MB in 40 s, while other runs level off at 47 to 135 MB. Slower queues stay bounded. It was so before the fix too. The cause, traced: while a search is looking, the engine's automatic steps free the head of a dead chain, the next object then counts as alive with all behind it, and the search frees next to nothing. A trial fix that holds the automatic steps back during a search kept all seven shapes at 9 to 41 MB for 30 s.
- Minor 1: a search starts by the number of objects, not their size. Rings of 1 MB each level off at 189 MB with `wait(5)`, 1.55 GB with `yield` and 2.5 GB without a wait.
- Minor 2: `loop.md:370` says no destructor runs on an object whose constructor never finished. That is not fully true, see below.
- Minor 3: five planted faults survived the tests: no margin before a deadline, half the time instead of a fifth for the collection, no rest between searches, no cap of 256 steps at the end of an execution, and `HasUnmadeMember` looking only at a class's own members.
- Nit 1: `cmake/Dependencies.cmake:32` lacks a space between two pairs of arguments; CMake warns twice at each configure.
- Nit 2: an object in no ring that puts itself into a global in its destructor can now lose its handles and its dictionary's contents. `loop.md` should say so.
- The first AngelScript bug under Task 2 is settled in part: a base class with an object member, such as a string or an array, no longer has its destructor run when its constructor never did, and the crash is gone. A base with only numbers or handles still has it run, on zeros and null handles. The rest stays a question for the owner.
- The leftovers of the fourth review look settled, by reading and the green CI. Confirmed with the reviewer's own figures: flat memory for trees, dictionaries, delegates, coroutines and a slow server loop, unchanged waits and idle CPU. 12 of 17 planted faults were caught.

Fixed, not yet reviewed: e251a37, d22dfd5, 64eba1c, 8c9a272. Reported by the implementer:

- There is one search now, and every step belongs to it, whether the engine or the game loop takes it: first it looks, then it destroys. A search that is asked for no longer joins an old one that is under way.
- Queues, linked lists and array windows with 2000, 5000 and 20 000 items alive, with `wait(1)`, `yield` and no wait: 7 to 21 MB in 72 runs of 90 s. With 200 000 alive 144 to 166 MB, one run each. A new test with 54 combinations fails on the old engine for every form of queue.
- Arrays, strings and dictionaries report blocks above 4 KB to the collection. Rings of 1 MB each stay at 23 MB with `wait(5)`, 29 MB with `yield` and 43 MB without a wait. Memory that a plugin's own types hold is not counted.
- All five surviving faults are caught now, and 12 more planted in the new code. Of all 18, 7 were repeated on the final engine.
- Waits are as exact as before. A `yield` loop full of such objects makes 7 700 to 8 000 turns a second, before any fix 8 100 to 9 200; its longest turn is 0.7 ms instead of 8 to 10. With many living objects an idle game uses 0.17 s of CPU in 10 s instead of 0.06.
- 46 of 46 on the Linux preset, clean AddressSanitizer runs of eight tests. `test_loop` takes about 10 s longer. `test_pack_mount` once ran into its limit of 30 s while probes loaded the machine; it passed four times after that.

CI 52027892428 on 8c9a272 is green on every job: 46 tests on Linux, 54 on Windows in debug and 55 in release. Hello is 4 638 208 bytes, 1 536 more. The Windows gate: 47 operations within their limits, geometric mean 0.9966 against main. A 5 ms wait, median of 200, in the debug builds: 5.083 ms on Windows, 5.060 ms on Linux.

Second review, of 9d5ce82..8c9a272 by another reviewer: **not ready.** The queues are settled: 9 to 29 MB in the first reviewer's scripts, 8 to 46 MB in 11 new shapes. All figures are the reviewer's own, native on Linux.

- Important 1, new with 8c9a272: memory grows without a limit when objects hold a few hundred handles each. Rings with 500 handles each and no wait reached 3265 MB in 90 s, 4 of 4 runs grew; 9d5ce82 stayed at 22 MB. With `yield` and 100 000 objects alive 1965 MB after 150 s, still rising. The cause: the 32 steps the engine takes per new object count the references looked at as well, so one array of 500 handles uses them up, and a search never catches up. 50 handles stay flat, and so do 5000. In a trial that counts references only for the scheduler's pieces, every shape stayed level; its effect on pauses was not measured.
- Important 2: a destructor that hands on what its object carries, such as an enemy that drops its item into a global array, saves an item that is destroyed all the same: 200 of 200 items had lost their contents. In 9d5ce82 it was 198 of 200, or 1 of 200 when the enemies went at once. By reading, the original engine leaves the item whole. `loop.md` warns only about the dying object itself.
- Minor 1: with many small objects alive, large data in rings piles up further than `loop.md:340` and `scheduler.hpp:52` say. With 200 000 alive: 640 MB without a wait, 520 with `yield`, 174 with `wait(1)`. It levels off.
- Minor 2: large data in many small pieces, such as thousands of strings of 100 characters, is not counted. It levels off at 253 to 707 MB.
- Minor 3: three planted faults survive the tests: the engine's steps at the end of an execution beside the one search, references not counted as work, and `try_reserve` without its count.
- Nits: with 100 000 objects alive, one new object after 32 MB of new data takes 8 to 9 ms. `set_capacity(0)` in `array.cpp:782` seems to be reached by nothing.
- Nothing alive was destroyed wrongly in a random test against real reachability, with 2.2 million objects in `zodiac run` and 900 seeds in C++. AddressSanitizer is clean on the four tests around it. Waits are as exact as before. The longest turn of a loop full of rings was 1.0 to 5.1 ms, not the 0.7 ms reported. 14 of 19 planted faults were caught. In `test_string_binding`, LeakSanitizer reports 812 bytes from a plugin's returned array; whether that is older is not known.

Fixed, not yet reviewed: 0e6fb2f, 2b3b874, 40fcff6. Reported by the implementer:

- The collection now has a stated bound, for any number of handles per object and any number of objects alive; it stands above `PayForObject` in `cmake/patches/angelscript-paced-collection.patch`, in short in `scheduler.hpp`. A search must end before a certain amount is added, which depends only on what the last search left alive, and each new object pays its part of the work.
- All bytes that script objects, arrays, strings and dictionaries hold count now, not only large blocks. What a plugin's own types hold still does not.
- 500 handles each without a wait: 11 MB instead of 3265. 480 handles with `yield` and many alive: 84 to 88 MB instead of 1965. A random mix of shapes, 119 seeds with two runs each, 70 of them on an engine one small change older. The worst levels off at about 424 MB with about 80 MB alive, watched for 9 minutes.
- What a destructor hands on stays whole: 200 of 200 items, none before. Garbage is destroyed in groups, holders first, and each group is checked for holders from outside before and after its destructors.
- Large data in rings beside 100 000 small objects: 193 MB without a wait, 174 with `yield`, 52 with `wait(1)`. Many small strings: 68 MB at most.
- A loop full of rings makes about twice as many turns as with 8c9a272. Its longest turn was 0.4 to 2.9 ms in five runs, no reliable gain over 0.8 to 1.0. `bench_types` is level, the worst operation 4 % slower.
- 46 of 46 on the Linux preset, AddressSanitizer clean but for 812 older bytes, see the questions. 22 of 24 planted faults were caught; the other two changed nothing that was measured.

Questions for the owner from this, neither holds up the work:

- A native function registered through the C interface with an `array<string>@` parameter seems to leak that array on each call. It is older than this work, read from the leak report and not fixed. 2026-12-27, the owner's decision: fix it, as a small task of its own after `on_exit` and before the keyboard.
- Objects that a destructor makes in a ring while the game shuts down are not freed. It matters only at the very end. 2026-12-27, the owner's decision: it stays as it is.

CI 52064067915 on 40fcff6 is green on every job: 46 tests on Linux, 54 on Windows in debug and 55 in release. Hello is 4 647 424 bytes, 9 216 more. The Windows gate: 47 operations within their limits, geometric mean 1.0040 against main. A 5 ms wait, median of 200, in the debug builds: 5.090 ms on Windows, 5.072 ms on Linux. `test_loop` takes 50 s on Windows in debug, 32 s before.

Third review, of 8c9a272..40fcff6 by another reviewer: **not ready.** What the second review found is settled, and the first review's queues still are. Apart from the finding below, no hole was found in the bound. All figures are the reviewer's own, native on Linux.

- Important: objects in a ring whose destructor keeps another member of the ring pile up without a limit, which 8c9a272 did not do. A group is looked at again after a destructor that touched another member, and when something is kept, the others' destructors wait for a later search. So a search may run as few as one destructor per ring, and the garbage that was spared counts as alive, which puts the next search off. Pairs without a wait reached 1.2 GB in 10 s, rings of 16 with `wait(1)` 2.8 GB in 90 s, rings of 30 the limit of 3.5 GB in 26 s. The example that `loop.md` gives does it too: levels of 100 enemies whose items know their owner, one every 2 s, kept nearly every old level, about 1 MB each. In a trial that runs all destructors of a group and then looks once, all eight shapes tried stayed at 7 to 12 MB, and nothing in use was emptied.
- Minor 1: two parts of the group code are not covered by tests: leaving out `kept` for a whole group, and `groupGrow_loop`, which showed no effect at all.
- Minor 2: `GarbageCollect` with `asGC_DESTROY_GARBAGE` alone, called in the middle of a search, can empty something a script holds. Zodiac never calls it so.
- Minor 3: a dictionary's entries that are not handles are looked at but not counted as work. Beside 100 dictionaries of 5000 numbers, `wait(5)` ends 2 to 3 ms late at worst, as in earlier versions. `loop.md` speaks of handles only.
- Minor 4: with a million objects alive and `yield`, the longest turn was 41 ms, 108 to 126 before. It is not documented.
- Nit, by reading: when memory runs out, the search's list and table drop entries silently, and a lookup could loop for ever.
- The random test with saving destructors found nothing emptied, destroyed twice or leaked with the flags Zodiac uses. A loop full of rings makes about twice as many turns as with 8c9a272. 9 of 16 planted faults were caught; most of the others lie in the code named above, which can probably go.

Fixed, not yet reviewed: 358a973, 280c32c, 61fad0d, b1c2dd4. Reported by the implementer:

- The destructors of all garbage run first, in groups, holders first, with nothing broken yet. Then all is counted again, and only what nobody holds is broken: at most three rounds in a search, usually one. What was spared counts as in use only when a later search has found it alive, so it puts no search off. The looks between destructors and the growing groups are gone; the patch is 1420 lines instead of 1550.
- Of 60 random mixes of rings 40 grew on 40fcff6, up to 1017 MB in 5 s; none of 790 grows now, at most 24 MB, 400 of them on an earlier build of this design. 235 scripts of the three reviewers stay level, but for the one whose endless coroutines really are alive.
- One exception stays: garbage outlives two searches while destructors keep making new objects that hold it. The hardest such chain, 200 levels deep, levels off at 131 MB with small objects and at 2.2 to 3.0 GB with 20 KB each.
- The test "in a small ring the destructor of what another one has just kept does not run" was replaced: it checked a promise that `loop.md` does not give. Now all destructors of a ring run, once, and what they kept stays whole. In rare cases a kept item's destructor may already have run although it is in no ring; `loop.md` says so.
- Entries of a dictionary count as work, also numbers: the longest pause beside 500 000 of them is 0.5 ms instead of 2.2. Finding alone and destroying alone are steps of the one search too. A search that gets no memory for its lists gives up and leaves everything as it is.
- With a million objects alive a few turns still take 32 to 38 ms, when the list of objects moves; `loop.md` says so. After 60 000 objects with destructors die at once, clearing up takes 10 to 20 % longer in all.
- 46 of 46 on the Linux preset, AddressSanitizer clean but for the known 812 bytes, `bench_types` level. 15 kinds of planted faults were caught, 2 not: one cannot be reached by a script, one lies in the engine's own code.

CI 52101307020 on b1c2dd4 is green on every job: 46 tests on Linux, 54 on Windows in debug and 55 in release. Hello is 4 647 424 bytes, as before. The Windows gate: 47 operations within their limits, geometric mean 1.0021 against main. A 5 ms wait, median of 200, in the debug builds: 5.079 ms on Windows, 5.075 ms on Linux. `test_loop` takes 62 s on Windows in debug, 50 s before.

Fourth review, of 40fcff6..b1c2dd4 by another reviewer: **not ready**, one hole in the bound. What the third review found is settled, and nothing in use was found emptied. All figures are the reviewer's own, native on Linux.

- Important: objects that collected destructors make pile up without a limit in a loop without idle time. The list of new objects is worked off by 10 steps for each object the script makes; objects made by a destructor while the collection runs bring no steps of their own, and `PayForObject` pays for the search among the old objects only. Pairs of enemies whose destructor makes 20 collectable objects reached 2.1 GB in 40 s with `yield`, 2.5 GB without a wait, and about 2 GB in 25 s in an overloaded loop with `wait(1)`. With idle time the same script stays flat. 40fcff6 does it too, and the unpatched engine is worse. In a trial that also gives steps for the objects made since the last call, all six scripts tried stayed at 7 to 15 MB; its speed was not measured properly.
- Minor 1: a class in a ring that only inherits its destructor is not tested. The code is right.
- Minor 2: the second and third round of destructors are hardly tested: two rounds instead of three goes unnoticed.
- Minor 3, in the unpatched engine too: a destructor that puts an object of its ring into a global while the game ends makes the engine print "GC cannot destroy an object" and "Run failed", with exit code 0. `loop.md` does not say so.
- Nits: the 420 MB in `scheduler.hpp` was measured on an older version; leaving out the scaling of `heldLeft` is caught by no test, and no cost of the scaling was found.
- 17 kinds of faults were planted, 14 caught; the other three are named above. About 150 random mixes and 240 seeds of a step by step model found nothing emptied and nothing destroyed twice. One contrived mix, in which each death makes 20 objects that hold the dead ring, stood at 2.2 GB and was not run with the trial.

Fixed, not yet reviewed: 0a91def, 6fd40a3, 3eca4d1, bb07fc4, 9a9e27e, 5eec020, 47b6def. Reported by the implementer:

- Each object that a destructor makes leaves a debt of 10 looks, which the next objects of the script pay in parts; the rest is carried over. The reviewer's trial was not taken, as one object could have paid for everything. The six scripts of the finding stay at 7 MB; b1c2dd4 reached 241 to 1975 MB on them in the same runs.
- Two more holes were found and closed: lines of objects whose destructors each hand on the next one, and waves of destructors that each start a coroutine holding their object. On the second, a plain loop with `yield` took b1c2dd4 to 4.9 GB in 40 s.
- The bound: where M objects come of one that the script makes, there may be M times as much garbage. Not bounded: a destructor that always makes another object of its own kind, what one destructor makes before it returns, and large arrays made by some thousand destructors in one search. `loop.md` says so.
- The mix with 20 objects per death peaks at 2245 MB and then stays level at 1831 MB, which is M = 21 times some 150 MB in use.
- Speed against b1c2dd4: `bench_types` 0.998 in the median. In loops that do nothing but make objects, single ones cost 1.0 % more instructions, rings 5.6 %, replacing old objects 3.7 %. The turns at the 99th percentile take 0.34 ms instead of 0.26. When 60 000 objects die at once, the loop takes 2.9 to 3.2 s instead of 2.5.
- The scaling of `heldLeft` has a purpose and is tested now. The figure in `scheduler.hpp` was measured again, 441 MB. The messages at the end of a game are documented; whether to change them is a question for the owner.
- 46 of 46 on the Linux preset, AddressSanitizer on five tests and UBSan on three without a new report, 41 kinds of planted faults all noticed, two of them on an earlier build of this round. The Windows cross-build is complete; it was not run.

CI 52225308238 on 47b6def is green on every job: 46 tests on Linux, 54 on Windows in debug and 55 in release. Hello is 4 648 960 bytes, 1 536 more. The Windows gate: 47 operations within their limits, geometric mean 1.0083 against main, 1.0021 before. A 5 ms wait, median of 200, in the debug builds: 5.070 ms on Windows, 5.061 ms on Linux. `test_loop` takes 196 s on Windows in debug, 62 s before.

Fifth review, of b1c2dd4..47b6def by another reviewer: **ready**, with five minor points. Nothing in use was found emptied, destroyed twice or leaked, and no growth that a real game or server would meet. The hole of the fourth review is closed: enemies with 20 sparks in rings reached 2560 MB on b1c2dd4 and 15 MB now. Two servers with players that come and go stayed level for 400 s. All 16 planted faults were caught. All figures are the reviewer's own, native on Linux.

- Minor 1, new in this range: objects that destructors made still count as kept after they are gone, so searches run too often. With 100 000 objects alive and 3700 deaths per second that make 5 sparks each, 113 s took 66.5 s of processor time instead of 8.9; at 950 deaths per second 13.0 instead of 4.5. With 20 000 alive the difference was small. A one-line change brings the time back, but then the test of the waves fails, so the wrong count helps to hold the waves today.
- Minor 2, in b1c2dd4 too: one contrived wave still grows, rings of 50 objects with 300 handles each whose destructors start coroutines, at 200 ms per turn: 2.4 GB in 150 s. The comment in the patch says such objects cannot do that, and the list of what is not bounded leaves it out.
- Minor 3, in b1c2dd4 too: in an overloaded game whose destructors make objects, one new object can pay for the whole rest of a search. With 100 000 objects alive single turns took 100 to 200 ms. `loop.md` does not say so.
- Minor 4: "the destructors of a thousand objects may run at about the same time" is too low when much is in use; it is about half of what is in use.
- Minor 5: `test_loop` can be shortened. It is far from any timeout.
- Nits: a comment on `madeBefore` that is not true, 440 against 441 MB, and one error line for each object left when a ring made at shutdown is not freed, 9196 lines in one script. The last goes to the owner.

Fixed, not yet reviewed: 1a99476, 38e4b85. Reported by the implementer:

- Minor 1: an object carries a mark that a destructor made or kept it, and a search counts only the marked ones it finds alive. With 100 000 alive and 60 deaths per turn, 40 s take 2.6 s of processor time, against 18.1 on 47b6def and 2.0 on b1c2dd4. The waves are held by the bytes that destructors recently made for each object that went. An older mistake went with it: the number of handles that bounds a search was overwritten while the search still ran.
- Minor 2 fell out of that: the contrived wave stays at 164 to 178 MB for 140 s, on an earlier build with the same logic.
- Minor 3: single turns of 100 to 200 ms with up to 5 objects per destructor, but 0.6 to 1 s with 20; earlier versions are about the same. `loop.md` says both. Minor 4 is worded as the review asked. Minor 5: the two tests of lines use fewer rounds, one with a lower limit, and four tests are new.
- Slower than 47b6def: objects made in destructors that hold much data, 8.9 s instead of 5.7 with 100 000 alive, for 707 MB instead of 897. `bench_types` 0.991 of b1c2dd4 in the median, worst 1.005.
- 46 of 46 on the Linux preset, AddressSanitizer on five tests and UBSan on three without a new report, 27 planted faults all caught, the Windows cross-build complete and not run. Not repeated on the final version: 19 older planted faults in code that was not touched, 118 of the 119 random mixes.
- What stays: when destructors suddenly begin to make much more than before, all that one search's destructors make can be there at once, the first time. `loop.md` says so.

CI 52288020466 on 38e4b85 is green on every job: 46 tests on Linux, 54 on Windows in debug and 55 in release. Hello is 4 649 472 bytes, 512 more. The Windows gate: 47 operations within their limits, geometric mean 0.9998 against main. A 5 ms wait, median of 200, in the debug builds: 5.055 ms on Windows, 5.062 ms on Linux. `test_loop` takes 127 s on Windows in debug instead of 196.

Short review, of 47b6def..38e4b85 by the fifth reviewer: **ready.** The memory growth is done. No important point; nothing in use was emptied, destroyed twice or leaked in 250 new seeds of the model. A server with 2000 players that come and go stays level at 141 MB for 170 s and handles 114 800 players in 20 s, against 45 960 on 47b6def and 118 920 on b1c2dd4. The contrived wave is level at 161 MB. 12 of 13 planted faults were caught.

- Minor: the line in `EndSearch` that scales `heldKept` is not covered by a test. The code is right.
- Nit: without idle time one search runs the destructors of about as many objects as are in use, not of half as many. `loop.md` and `scheduler.hpp` should say so.
- Nit: the turns of 0.6 to 1 s with 20 objects per destructor are like those of 47b6def, not of b1c2dd4, which took 0.35 s but let such objects pile up. So "earlier versions are about the same" above holds for 47b6def only.
- Nit, by reading: when a search gives up for want of memory before its count, all that is marked as kept counts as in use until the next one.
- Against b1c2dd4, replacing old objects is about 7 % slower and rings with destructors about 4 %.

These leftovers go in as the first step of the `on_exit` task and are reviewed with it.

## `on_exit`, and a game stopped from outside (done, before Task 5)

2026-12-26, the owner's decision: a script may declare `void on_exit()`, the name NVGT uses, and Zodiac calls it when the game ends. As described to the owner:

- It runs when `main()` returns, after `exit`, after a crash of `main()`, and when a game on Linux is stopped from outside (SIGTERM, SIGINT, SIGHUP). When Windows shuts down, it runs once the game has seen the close request and left.
- Global variables are still there; the local objects of `main()` are gone. `wait` cannot be used in it. A script without it ends cleanly all the same.
- To settle in the task, with tests: a stop from outside ends the game as `exit` does, and a second one ends it at once, so that a hanging game can be stopped; its exit code; a crash or an `exit` inside `on_exit`; its place among the clean-up steps in `loop.md`; a wrong signature; a loop that never waits; Ctrl+C and closing the console on Windows. `loop.md` should also advise saving now and then during a long run.

2026-12-28, built: deb6487 (the leftovers of the memory review), 2bc2d44, 39da685 and e10f746. CI run 52345079803 tests e10f746, the first run of the Windows part. Not reviewed yet. The implementer's report, in short:

- After a stop the clean-up finishes, then the same signal is raised again, so a shell sees 143, 130 or 129; 128+n when the signal has no effect. On Windows the code is 0xC000013A. Whatever ends the game first decides the code.
- Order: coroutines end, the locals of `main()` go, `on_exit` runs, the window closes, globals go, modules shut down.
- A second stop ends the process at once; two within one second count as one. A loop that never waits is stopped at its next statement; a long native call is not interrupted. Ignored signals stay ignored.
- linux-debug: 48 of 48 tests. ASan and UBSan: the 8 affected tests pass. Seven faults were planted, all caught in the end; one needed two more cases.
- Speed: a plain counting loop is level with before (a first version was 12 % slower). A callback from native code, such as a comparison in a sort, costs about 20 ns more per sort of two numbers, about 8 %.
- Not tested: closing the console on Windows, a real Windows shutdown with `on_exit`, the first process of a container.

CI 52345079803 on e10f746: Linux green. On Windows 55 of 56 tests pass, `test_on_exit` and `stop_e2e` (Ctrl+Break against `zodiac run`) among them. `build_e2e` failed in the new test of a stopped release, before the game ran: `zodiac build` rightly warned that the script looks for a file "go" that is not among the assets, and the test wants no warnings. The test's script no longer has that line where it is not needed. A stop of a real release on Windows is therefore still untested until the next run.

CI 52348584355 on 1e18d2b, with that test fixed: green on every job, 48 tests on Linux, 56 and 57 on Windows. A release stopped with Ctrl+Break on real Windows runs its `on_exit`. The 47 benchmark operations are within their limits, geometric mean 1.0007 against main. Hello is 4 653 568 bytes, 4 096 more than before the task. A 5 ms wait takes 5.06 to 5.07 ms in the median on Windows. The first review of a1df3a8..1e18d2b has started.

First review of a1df3a8..1e18d2b: not ready. No memory, lifetime or lost-stop fault: 3600 runs stopped at random moments under AddressSanitizer and UBSan, `on_exit` ran exactly once each time. To fix:

- Important (Linux): with `zodiac run game | tee log`, Ctrl+C ends `tee` too. The next line the stopped game prints raises SIGPIPE, which ends it before `on_exit` has saved (3 of 3 runs when a line was printed after the reader had gone; exit code 141). Decided: SIGPIPE, if it is at its default, is taken like the other signals. The first one is a stop that cleans up, and one that comes after a stop is never a second stop.
- Minor: a stop before the first statement of `main()` skips `main()` but still runs `on_exit`, which could save the first values over a good save. `on_exit` must not run then, and `loop.md` should advise a "loaded" variable for a stop too.
- Nit: the line `if(stop_requested_)asInterruptScripts(interrupted);` in `run_main` does nothing that could be found.
- Nit: no test needs `std::fflush(nullptr)` in `end_stopped_process`, though the call is needed.

All fixed in fdb7070 and 81c58aa, not reviewed yet; CI run 52375009258. SIGPIPE stops a game once, never counts as a second stop, and does nothing from then on, until the last line is written. When Ctrl+C is waiting at the same moment, that one decides the code. A game that ends by itself keeps its own code when nobody reads its last lines. `on_exit` does not run when `main()` never began, the example in `loop.md` has a `loaded` variable, and the flush has a test with a module of its own. Seven planted faults, all caught. linux-debug: 48 of 48. Untested: a SIGPIPE from a real network connection.

CI 52375009258 on 81c58aa is green on every job: 48 tests on Linux, 56 and 57 on Windows, geometric mean 0.9973 against main, hello unchanged at 4 653 568 bytes. Second review, of 1e18d2b..81c58aa: **ready**. All five earlier findings are closed; 20 000 rounds of signals from three threads at once, no fault. Two nits, to be done as the first step of the next task and reviewed with it:

- `sent_on_` in `posix/stop_requests.cpp` does not say which signal was sent on to the game's thread. A Ctrl+C that arrives within those few instructions is taken for it and not counted. The game still stops and saves, but one that hangs then needs another Ctrl+C. Keep the signal's number instead.
- The test for our own handler in `listen` has no effect that a test could show.

`on_exit` and the stop from outside are done. Next: the array handed to a plugin's native function, first with a probe that shows whether it leaks.

For question 3 below: on Linux, closing the terminal more than a second after Ctrl+C counts as a second stop and can cut off a save. On Windows closing the console never does.

Questions for the owner, none blocking:

1. A wrong signature of `on_exit` is an error. Should it be a warning?
2. A crash in `on_exit` is reported but does not change the exit code. Should it?
3. Is one second right for counting two stops as one?
4. `on_exit` also runs when `restart_as_admin` ends the first copy. Is that wanted?
5. After a stop, `zodiac run` prints its summary but opens no result window. Is that fine?

What was found before it:

2026-12-26, found after a question of the owner. `zodiac run` of a Linux release build, native, without a window; the script loops on `wait(5)` and a global object's destructor writes a file. When `main()` returns, the file is there. After SIGTERM, SIGINT (Ctrl+C) and SIGHUP the process ends at once and the file is missing, one try each. Nothing in the source handles these signals, and SDL is told not to. The time to save in `window.md` is for Windows with a window only. Neither the plan nor the design says anything about this. Not tried: Ctrl+C and closing the console on Windows, a game with a window on Linux.

1. The leftovers of Task 4's fourth review and the memory growth above, reviewed like a task of its own. The keyboard waits for that; the owner is in no hurry.
2. Then `on_exit` and the stop from outside, also a task of its own, before Task 5.
3. Then the leak of an array handed to a plugin's native function, a small task of its own, before Task 5.

## An array handed to a plugin's function by handle (done, before Task 5)

The leak is real. 20 000 calls of a plugin's function with an `array<string>@` keep 20 000 references: 240 bytes per call for a small array made for the call. The same for the kit's other types (`dictionary@` about 1 668 bytes, `file@` 144), also when the function raises. `@+` and `&in` do not leak.

faaba03 fixes the two nits of the `on_exit` review. cd3d4f1 fixes the leak in the host: it registers such parameters as `T@+`, so the engine releases them after the call. A plugin changes nothing, with one exception below. CI run 52399490888 is the one on cd3d4f1; not reviewed yet. Reported: linux-debug 48 of 48; `test_host` and `test_string_binding` free of leaks, and now in CI's AddressSanitizer step; calls without handles cost the same; nine planted faults caught by tests, a tenth only by AddressSanitizer.

CI 52399490888 on cd3d4f1 is green on every job: 48 tests on Linux, 56 and 57 on Windows. The 47 benchmark operations are within their limits, geometric mean 0.9989 against main. Hello is 4 658 176 bytes, 4 608 more than before. 

First review of 25740e9..cd3d4f1: **not ready**. The signal code of faaba03 is right and the leak is closed for ordinary declarations, but rewriting the declaration is the wrong method. To fix:

- Important: `array<string>@[]@` and other handles followed by `[]` are refused now, and worked before.
- Important: `void f(array<string>@ ...)` called without arguments crashes; before it only leaked.
- Important: `plugins.md` tells plugins to return an argument with `ret_object`. For an argument taken by `&in` or `&inout`, or the object of a method on a kit type, that frees the script's array while it is in use. The fault is older, the promise is new.
- Important: the header does not say that a kit object cannot be kept past the call, and that this is new.
- Minor: a `(` or `+` in a comment before the parameter list spoils the count; no test notices when `sent_on_` is never cleared; planted faults that no test caught; the text on returning a `thing@+` and on another plugin's types.
- Nit: the engine's own error message shows the rewritten declaration.

Decided: the host no longer rewrites the parameters. It releases the arguments itself after the plugin's function returns and empties their slots, which the reviewer built as a trial. The two faults listed below as found and not fixed are done in the same round.

All of it is done in 5a61755 and eaec80a; CI run 52416468846. The host releases the arguments itself, `ret_object` adds a reference for every object of the kit, and a result set before an exception is released. Only the `+` of a `T@+` result is still kept from the engine, found with the engine's tokenizer. Reported: linux-debug 48 of 48, AddressSanitizer clean for the four affected tests, 36 planted faults caught. In a release build a call without objects costs the same (two ints 49 to 50 ns); `array<int>@` 54 ns (51 with the first fix, 46 while it leaked); a function that returns an array 69 ns, 11 more than before, mostly for the check for an exception.

CI 52416468846 on eaec80a is green on every job: 48 tests on Linux, 56 and 57 on Windows, geometric mean 0.9984 against main, hello 4 660 224 bytes. The second review, of cd3d4f1..eaec80a, by a new reviewer, has started.

Second review: **not ready**, but close. Every finding of the first review is closed and the method is sound. All of the following is to be fixed:

- Important: a template function called with a handle, `f<array<string>@>(...)`, still leaks and still gets the address of the handle. Older than this branch.
- Minor: a result leaks when releasing an argument raises (new): release the arguments first, then look for the exception.
- Minor: a script that calls a plugin's method on a null handle and catches the exception leaks the arguments. A fault of the engine, older than this branch; it needs an engine patch.
- Minor: the 11 ns for a returned handle can be saved with one line in the engine, which joins the same patch.
- Minor: the texts are wrong for types registered without `add_ref` and `release`.
- Not checked by the review: a function that returns another value type than a string, such as `dictionary_value f()`, seems to register although the host never constructs its result.
- Nits: `ret_array` missing in a list in `plugins.md`, function handles, two missing tests.

All of it is done in 8fd6b40 (a new engine patch, `angelscript-null-object.patch`) and 581d6ba. CI 52440687704 on 581d6ba is green on every job: 48 tests on Linux, 56 and 57 on Windows, geometric mean 0.9983 against main, hello 4 665 856 bytes. The third review, of eaec80a..581d6ba, has started. The patch also fixes a third fault of the engine, found by AddressSanitizer: a variadic function that takes objects by value (`string ...`) leaked all but one of them and crashed without any. Reported: linux-debug 48 of 48; CI's AddressSanitizer tests, `test_plugin_hpp` and `test_on_exit` clean; 56 planted faults caught, three of them only by LeakSanitizer. In a release build `array<int>@ f()` costs 61 ns (69 before), plain calls of a plugin 1 to 2 ns more, a call with a new array 136 ns (131 before), cause not found.

Third review, of eaec80a..581d6ba: **ready**, only nits. All earlier findings are closed; 66 cases against the patched engine, no fault from the patch. The leak of arrays handed to a plugin is done. The 5 ns come from where the compiler places the code, not from extra work (1579 against 1577 instructions per call); left as it is. Nits, to be done now and reviewed with the next task:

- A test that `counter@+ f(plain@)` registers.
- `T@+ ...` need no longer be refused, now that the engine cleans up a variadic call's arguments.

Two older faults of the engine that nothing in the kit reaches, recorded only: a generic function that returns a value type on the stack and then raises leaks it when the script catches the exception; a method in the objfirst or objlast convention with an auxiliary object that returns a value type in memory and takes a handle and a value type frees twice.

2026-12-29, decided by the owner after the fault of small numbers in Linux release builds was explained (servers run on Linux and store data): it is fixed before the keyboard. The work has started in a clone of its own. In the six failing tests only texts made from `bool`, `int8` and `int16` values are wrong; the stored values are right there. Whether another path stores a wrong value is part of the task, and so is a run of the tests in a Linux release build on CI.

Both nits are done in cee8617, not reviewed yet.

The small numbers are done in ec166b6 (a new engine patch, `angelscript-small-arguments.patch`, and `test_native_calls`) and c8e5460 (CI builds and tests the linux-release preset), not reviewed yet.

CI 52467165254 on c8e5460 is green on every job: 49 tests on Linux in debug and, for the first time, 49 in release; 57 and 58 on Windows; geometric mean 0.9986 against main, hello 4 666 880 bytes. The Linux job took 32 minutes.

Review of 581d6ba..c8e5460: **ready**, only nits. The small numbers and the two nits above are done. The cause is proven a second time: the six tests fail again when only the new call is taken out. 1200 random native functions over all calling conventions, none wrong; without the patch 504 of 600 were. 22 planted faults, all caught in release. `T@+ ...` neither leaks nor crashes. Windows and arm64 were judged from compiled assembly only; a shipped Linux game was not tested, because `zodiac build` does not make one on a Linux host, only the release `zodiac run`.

The nits are done, to be reviewed with the keyboard: a comment in the workflow stood at the wrong step, a test preset that finds no tests now fails, and `test_files` passes a false from a native function as the `sync` flag.

Two older faults of the engine, recorded only, nothing in the kit reaches them: the double free with an auxiliary object recorded above seems wider, a value type by value may be enough, whatever the function returns; an application that calls a native function before any module was built gets small arguments unextended.

About the fault and its fix:

- Cause, proven: the engine gave a native function a small argument without extending it to 32 bits. Functions compiled by clang for x86-64 Linux rely on their caller for that, and use it in a release build. Windows and arm64 Linux are not affected (from disassembly).
- Affected: `bool`, 8 and 16 bit integers and enums with such a base type, given by value to a native function in a register, also to a plugin's own from `register_native_function`. Not affected: `int` and larger, `float`, `double`, `string`, and functions registered with `register_function`.
- Stored values: variables, arrays, dictionaries, serialized dictionaries and files kept the right value in release before the fix. Wrong could be a text made from a small value and then saved, and what a plugin's native function did with one, such as one that writes to a database.
- Reported: 49 of 49 tests in linux-debug and in linux-release (42 of 48 in release before), AddressSanitizer clean, 18 planted faults, of which 3 change nothing. A small argument costs 2 to 3 ns.
- For macOS on Apple silicon, which the kit does not build, the arm64 code of the engine would need the same change.

Refused since this round, because the host cannot give such a result and the script went on with garbage or crashed: value types other than `string`, a plain `T`, `@ &`. Still accepted: `int &f()` and `string &f()`, which crash or raise when the script uses the result; ignoring the result works, as for `opAssign`.

An older fault, proven again in this round and fixed since (see the small numbers above): in a Linux release build `test_string_binding`, `test_array`, `test_dictionary`, `test_files`, `test_pack` and `test_pack_mount` failed, on eaec80a too. `string(int16(-300))` gave 65236 and `""+false` could give "true".

Another declaration that registered before is refused now, for the owner to know: `T@ &out`, which no function could set properly. `T@+ ...`, refused for a while because it crashed without arguments, is allowed again since cee8617.

For the owner:

1. A plugin's own type declared `thing@` is unchanged: the function must release it, or it leaks. Recommended: keep it and document `thing@+` as the simple way. If the host always released it, a plugin that does it right today would crash.
2. The pointer from `arg_array` is valid only until the function returns. Nothing said so before, and a plugin that kept it got away with it because of the leak. Recommended: keep the rule.

Found, not fixed, different causes:

- A function that sets its result with `ret_array` or `ret_object` and then raises leaks the result when the script catches the exception; a debug engine stops on an assertion.
- `array<string>@ &in` can be registered, but the plugin gets the address of the handle instead of the array and reads wrong memory.

## Task 5, the keyboard (done)

6826d58, the nits of the last review: CI 52482809976 is green on every job.

The keyboard is done in 132fd79, fc6ac61 and fbd8628; CI run 52494352602. `InputState` holds the two rules, `key_code` has NVGT's 234 names, `exclude = ["keyboard"]` leaves it out, `docs/api/keyboard.md` describes it. On Windows a key that was held before the window got the focus is no press until it is pressed again.

- Reported: 50 of 50 in linux-debug; in linux-release 49 of 50 in the first run and 50 of 50 in the second (`test_pack_mount`, see below). `test_input`, `test_window` and `test_loop` clean under AddressSanitizer, `test_loop` one line before the final state. 47 planted faults caught. Real X11 tried with Xvfb. The Windows code has only been compiled so far.
- Measured in release: `key_pressed` 31 ns; a turn with an open window 3 ns more, without a window 4 ns more; the start of any game 0.28 ms more, for the 234 names. 10 minutes without a window stayed at 7 204 KB.
- Not tested: Wayland, dead keys, input methods, anything with NVDA.

Found, older: the case "a recursive delete racing writes into its folder" of `test_pack_mount` fails at `REQUIRE(deletes.size()>=2)` on a machine under heavy load, 16 of 40 times also without the keyboard, never alone (12 times). Not changed.

CI 52494352602 on fbd8628: Windows failed on one test of 58, `build_e2e`. A game without the window must not contain the text `SDL_`, and the key name `KEY_SDL_PRIOR` brings it in; no SDL code is in the game. The test now leaves that one name out of its search. `test_input` and `test_window` passed on real Windows.

2026-12-29, checked after a question of the owner how existing games use keys: existing NVGT code keeps keys in `int` and takes `int[]` from the lists, neither of which compiles here, and calls `keys_pressed()` and `keys_released()` only to throw away what is unread, which does nothing here because the lists use nothing up. NVGT declares `bool key_pressed(int key)` and `int[]@ keys_pressed()`, and its lists use up what they return. 2026-12-29, decided by the owner: as in NVGT in both. Done in 72866e3, on 7ab9343, whose CI run 52501170735 was green on Windows and Linux when the new push ended it; point 3 below no longer holds.

- `keys_repeating`, which NVGT does not have, takes the press and the repeats, as `key_repeating` does. A list that gets no memory uses nothing up. `keyboard.md` has a section "Coming from NVGT".
- Reported: 50 of 50 in linux-debug; in linux-release 49, then 50 of 50, again only `test_pack_mount`; the three input and loop tests clean under AddressSanitizer in the final state; 14 of 15 new planted faults caught, the other changes nothing. `key_pressed` costs the same, `keys_pressed()` about 445 ns.
- Seen on the way, older, for the owner: `length()` of an array is `int` here and `uint` in NVGT, so `for(uint i=0;i<keys.length();i++)` warns "Signed/Unsigned mismatch". It works. To be decided separately, since it touches every script. And there is no `install_keyhook`, so a game that calls it does not compile until the call is taken out.

CI 52507816706 on 72866e3 is green on every job: 50 tests on Linux in debug and in release, 58 and 59 on Windows; geometric mean 1.0024 against main, hello 4 681 216 bytes, 14 336 more than before the keyboard.

Review of c8e5460..72866e3 by a new reviewer: **ready**, with five minor points and some nits, being fixed now. The fixes of 6826d58 are right too. 300 rounds of random steps agreed with the reviewer's own model of the two rules, memory stayed level with and without a window, and 9 of 13 planted faults were caught.

- Minor: two rules have no test through the host or after `clear_input()`; `keyboard.md` is wrong about what NVDA keeps for itself and does not list everything NVGT has and Zodiac lacks; on Windows a press might count as too old if the system's two clocks drift apart (not proven).
- Nits: text over the limit can lose a piece in the middle, `get_characters()` loses its text when memory runs out, two keys with one Windows code and input methods may lose repeats (by reading), one test gap.
- Not known: how the Windows part behaves with a real keyboard and NVDA, and whether the test of typed text ever ran on CI, since it skips itself without the focus.
- For the owner: should `get_key_name` and the other missing functions come later? A game that lets the player choose keys needs a key's spoken name.

All of it is done in 6a90484, 57c9942, 8d86080 and 0a332ea, not reviewed yet; CI run 52533213100.

- Text over the limit stays shut out until all kept text is read or old, so there is no hole. No event counts as older than the last look for events. Keys are told apart by their place on the keyboard (`src/window/key_origins.hpp`), which settles two keys with one Windows code and input methods, but for one case the messages cannot tell apart: a key held as the focus comes that has not repeated yet, and then the second key of its code; that press counts only when made again.
- CI now shows whether the test of typed text had the focus on Windows.
- Reported: 50 of 50 in linux-debug and linux-release, `test_input`, `test_window` and `test_loop` clean under AddressSanitizer, 25 planted faults all caught in the end, the Windows cross-build complete and not run. A turn with an open window costs 199 ns instead of 166, for one more look at the clock.

CI 52533213100 on 0a332ea: Linux green. On Windows 57 of 58 tests pass; `test_window` failed in one new check. The test was wrong, not the window: when Windows has input methods on and the window has the focus, SDL keeps the press an input method takes from the game, so the first message behind it is the press (read in SDL's source). 28570f8 expects both ways, and in CI run 52539437189 all 58 tests pass on Windows and all 50 on Linux. That run failed later, in the new step that shows whether the typed text test ran: its filter held a comma, which doctest takes for the end of a filter, so no test was found. The commit after it corrects the filter. The test of typed text did run on real Windows, with the focus, and passed; the log shows it now.

CI 52545614453 on e5e6373 is green on every job: 50 tests on Linux in debug and in release, 59 on Windows in release; geometric mean 0.9994 against main, hello 4 682 240 bytes. The new step found its test, which had the focus.

Review of 72866e3..e5e6373: **ready**. All 11 earlier findings are settled, but for the one documented case that the messages cannot tell apart; 13 new planted faults were all caught, and about 600 000 simulated key messages with twin keys and focus changes lost only presses of that case. Two nits, both in comments (what the key origins assume of Windows, and that `get_characters()` keeps its text without memory), are corrected in the commit that adds this line. Not checked: a real keyboard on Windows, NVDA, real input methods, dead keys, AltGr, Wayland. Task 5 is done; task 6, the watchdog, is next.

For the owner, all built as recommended:

1. A key held when the window gets the focus counts for nothing until it is pressed again. On X11 this cannot be told once the key repeats.
2. Two presses of one key before the script asks count as one.
3. The functions take `key_code`, not `int` as in NVGT; a script that keeps keys in an `int` must write `key_code(k)`. Old scripts need that change, the errors are clearer.
4. `key_pressed` also uses up the waiting repeats of its key.
5. Keys without a name appear in the lists as bare numbers.
6. Text input is on while the window is open; players who write Chinese, Japanese or Korean may see their input window during play.
7. Every game that does not exclude the keyboard pays the 0.28 ms at its start, servers included.

Another difference from NVGT: there, letting go of a key drops its unread press, so a short tap can be lost; here it is kept.

## Task 6: the watchdog

Built in d67e78e, 8cc3388, 8e25e8d and a6ecf99, not reviewed yet. A second thread looks at the running script eight times within the limit and asks it for its place through the interrupt a stop from outside uses (`src/core/loop/watchdog.hpp`); `Suspend` is not used, so calls from native code are not touched.

- Reported: 52 of 52 in linux-debug and in linux-release; the five tests it touches clean under AddressSanitizer; ThreadSanitizer shows only the engine's documented interrupt flags; 29 of 32 planted faults caught, the other three only delay something by one look or one statement; the Windows cross-build has no warnings and was not run.
- Cost: no difference beyond the noise in five script benches with the limit at 0 and at 250; about 0.4 ms more for starting and ending an empty game in `zodiac run`; a release holds none of it.
- Decided while building, in the design's section 9: what is watched, what counts as the same place, and that time in which the whole process stood still does not count.

CI 52582710744 on 73128c6 stopped before it built anything: the unit tests of the tools count the keys of the project file, and `watchdog_ms` is the twentieth. The commit that adds this line sets the count. These tests (`python -I -m unittest discover -s tools -p "test_*.py"`) are not part of ctest, so run them before a push as well.

CI 52583879572 on d13324a is green on every job: 52 tests on Linux in debug and in release, 60 and 61 on Windows; `test_watchdog` takes 2 to 5 seconds and is clean under AddressSanitizer there too; geometric mean 1.0024 against main; hello 4 682 240 bytes, the same as before the watchdog.

Review of 6624920..d13324a: **not ready**. The mechanism holds: 3234 random stops on real runs, none lost, the slowest 3 ms; 8400 random scripts gave the same with and without about 55 million looks. But the watchdog says too little, being fixed now:

- Important: an endless loop is not reported when something slow was reported before it, in the same turn or near a place that is known.
- Important: when the loop without a `wait` calls a function again and again, the warning names a loop inside that function, and `loop.md` then puts the `wait` in the wrong place.
- Minor: the warning can end a game with SIGPIPE when nobody reads its output; the warning that the watchdog cannot start is not documented; `test_cli.py` and `test_build.py` depend on the machine's speed; a note in `loop.md` is untrue below 8 ms; one planted fault needs a test.

All of it is done in the three commits before the one that adds this line, not reviewed yet.

- A stretch is checked at 1, 2, 4, 10 and so on up to 1000 times the limit. At 10 and 100 times, a place that is known is reported once more, with the longer time in the text. So an endless loop gives three lines, at 250 ms, 2.5 s and 25 s, and slow work in every turn no stream.
- When a check is due, the script calls back at every statement for a short time. A loop shows by a statement that comes again within one call, and the outermost loop that took the time is named, a slow `sort` by its own line.
- Only the watchdog's own warning is kept from ending a game whose output nobody reads.
- Reported: 52 of 52 in linux-debug and linux-release; about 50 planted faults all caught in the end; 16 000 random scripts the same with and without looks; 3213 real stops, none lost; clean under AddressSanitizer; no measurable cost for scripts that are never slow, and an endless loop runs at full speed outside the traced time. The Windows cross-build has no warnings and was not run. Most of the new tests were written after the code; the planted faults are the check on them.
- For the owner, both recommended as built: the three lines for an endless loop; and that slow work of over 2.5 s takes up to about a second longer while it is traced, once per place and only in `zodiac run`.

CI 52618392126 on 0cb0a56 is green on every job: 52 tests on Linux in debug and in release, 60 and 61 on Windows; geometric mean 1.0031 against main; hello unchanged.

Review of d13324a..0cb0a56: **not ready**, for one important point. The earlier findings are settled for ordinary programs: in 900 random programs with one endless loop the line at 2.5 s was right every time; no memory error, no lost stop in 1869, no change in what 6000 random scripts do. Being fixed now:

- Important: a loop with a body of about 300 statements or more, or around a recursion 100 deep, is never recognised, and all its warnings name a wrong line. That is the main loop of a big game.
- Minor: slow work in a called function is traced again in every turn, up to about a second each, so "once per place" above is not true yet; a loop whose round takes longer than a second is never named; the section in `loop.md` is too long.
- Nits: a tiny loop behind slow native calls can be named; five planted faults are not caught by `test_watchdog`.

Done in the three commits before the one that adds this line, not reviewed yet:

- A loop is found by the first statement seen in a call and by those that were jumped back to, so the length of its body plays no part. Right for bodies of up to 5000 statements and for recursion of any depth tried. A `do` loop as the first statement of a function, which was misread too, is right now.
- Slow work at a known place is traced until the script comes back to it, one round at most (0 to 40 ms measured, before up to 1000).
- A loop with long rounds is better, not solved: a round may take about 5 ms for the first line, 35 ms for the one at 2.5 s and 200 ms for the one at 25 s, which comes up to 4 s later for that. With longer rounds a line inside the loop is named; `loop.md` says so. Its "Good to know" has five points left.
- The tiny loop behind native calls stays as it is: it would need a look at the clock at every traced statement.
- Reported: 52 of 52 in linux-debug and linux-release; in 12 000 random programs the line at 2.5 s was always right and one first line wrong; 12 000 the same with and without looks; 43 of 44 planted faults caught, the other has no visible effect; no measurable cost for scripts that are never slow. Two tests of the real thread were made independent of a busy machine: one now checks the second line instead of the first, the other has its loop in one line.
- For the owner, recommended as built: the later third line, and not to look for longer rounds until a real game needs it.

CI 52657599605 on 42949f9 is green on every job: 52 tests on Linux in debug and in release, 60 and 61 on Windows; geometric mean 1.0010 against main; hello unchanged. `test_watchdog` takes 26 to 30 s on Windows now, 6 to 13 s on Linux.

Review of 0cb0a56..42949f9: **ready**. The earlier findings are settled; in 3500 random programs the last line named was never wrong; 1617 real stops, none lost. Two minor points and a nit, being fixed now: an endless loop that works mostly in a place that was slow for 100 times the limit before stays silent; one test of the real thread can get a second line on a very busy machine; `loop.md` is exact only for the line after 25 s.

Done in the three commits before the one that adds this line. At 100 times the limit the script is always traced to the end, and at 10 and 100 times two loops are the same place only when they begin at the same line: of 6000 random programs with slow stretches before the endless loop none is silent any more, and slow work in every turn still gives no stream of lines. The price: work of more than 25 s in every turn is traced for 5 s of each. Still so, as the contract says: after a place was slow for 10 times the limit, an endless loop around it is named only at the 25 s line; and it stays silent when the place was reported at 100 times the limit and a round takes longer than about 200 ms. Reported: 52 of 52 in both builds, 13 planted faults caught, clean under AddressSanitizer.

CI 52679522700 on 5534321 is green on every job: 52 tests on Linux in debug and in release, 60 and 61 on Windows; geometric mean 1.0040 against main; hello unchanged.

Last review, of 42949f9..5534321: **ready**. 900 of 900 random programs with slow stretches before the endless loop name it, 1470 real stops, none lost. One gap in the tests, closed in the commit before the one that adds this line; it goes to CI with the next push. Task 6 is done.

Found again on the way, older: the leak of locals behind a caught exception (see "two AngelScript bugs" above) needs less than was thought. One `try` that catches is enough when a block before it in the same function had a local variable of the same type: 2000 calls destroyed 2000 of 4000 objects. That matters for servers. 2026-12-30, decided by the owner: fix it, right after the watchdog and before task 7.

For the owner:

1. After one long native call the warning names the next statement, which may be the `wait()` itself. Naming the call would slow down every script, in releases too. Recommended: leave it, as `loop.md` says.
2. Opening the window or loading at the start may take longer than 250 ms on a real PC and give a warning. Not known yet. Recommended: look at it on Windows first.

Found on the way, older, not changed: calling a function handle straight from its constructor, `coroutine_function(f)();`, raises "Unbound function called" and then crashes the process, in a release as well. Recommended: a small task of its own.

## The leak behind a caught exception

Since 2026-12-30, on the owner's word. Proven cause: `asCContext::CleanStackFrame` asked for each local variable whether it was declared before the `try` block, but took the first declaration that had used the same place on the stack. Three faults came from it:

1. The leak. When an earlier block had used the place, the variable of the `try` block was neither destroyed nor released.
2. A crash, not known before. A declaration has no code of its own, so the parameters of a function that begins with a `try` block were taken for variables of the block and destroyed: `string f(string s){try{throw("x");}catch{} return s;}` ended the process. A handle declared right before such a block was null in the `catch` block.
3. Parameters by value without a name were destroyed by the exception and not at the end of the function.

Built: `cmake/patches/angelscript-caught-exception.patch`; the last declaration before the exception decides. The bytecode is unchanged. `tests/test_caught_exceptions.cpp` has a case for each way a place is used again, and random scripts against a C++ model, each from source, from bytecode and from stripped bytecode. Without the patch 34 of 200 random scripts fail; with it 19 000 more passed under AddressSanitizer. A throw that is caught costs as much as before or a little less, but for a function with 80 unused variables, 6 to 8 % more. 53 of 53 tests on Linux in debug and in release.

CI 52708494367 on ea16572 is green on every job: 53 tests on Linux in debug and in release, 61 and 62 on Windows, the AddressSanitizer run too; geometric mean 1.0019 against main; hello 4 682 752 bytes, 512 more.

Review of 988fe5c..ea16572: **not ready**. The patch does what it says and destroys nothing wrongly, but a second, older fault in the same clean-up (`asCContext::DetermineLiveObjects`) is as bad. When the engine itself raises the exception in the middle of an expression (a null handle, a division by zero), the temporary object that the instruction before made or destroyed has the wrong state: it leaks, or it is destroyed twice. `try{string s="a long text "+i+" "+(o/z);}catch{}` with `z` 0 crashes the game. The random test could not see it, because its expressions only threw from calls. Smaller points: a caught throw is slower when many older handles are alive (24 % with 10), and claims in the patch's header and in `exceptions.md` go too far.

Fixed in a79678b..1e007e7. `cmake/patches/angelscript-exception-position.patch` notes where the program pointer stood when the exception was raised, and one function decides for all who ask how far a script function has run. Found and cured with it: a call that cannot begin (a null function handle) was reported with the next statement's line; a function that begins with `try` and has no room on the stack was said to catch the exception, and its callers were cleaned up twice. The random test now divides, indexes and uses null handles in the middle of expressions, and fails on the engine without the patch; 13 000 more scripts passed under AddressSanitizer. A caught throw is at most 1.5 % slower than in the engine before both patches, and up to 70 times faster with many variables and handles. A build now configures again when a patch file changes. 53 of 53 tests on Linux in debug and in release.

CI 52742929632 on ca89dd7 is green on every job: 53 tests on Linux in debug and in release, 61 and 62 on Windows; geometric mean 1.0016 against main; hello 4 684 288 bytes, 1536 more.

Second review, of 5e74264..ca89dd7: **ready**. All seven findings are closed; 36 000 more random scripts and about 110 kinds of statement times 18 ways to fail showed no fault of the change. Two small points (a sentence in the patch's header that says too much about stopped executions, details no test holds) go into the next task. The leak behind a caught exception is done.

## Older faults of AngelScript

2026-12-30, decided by the owner: `coroutine_function(f)();` and the first two below are fixed in one small task before task 7. The other three were found by the review afterwards and go into the same task, as they are of the same kind and two of them crash.

1. `f(yes?a:b)` with a script class taken by value hands over the variable itself and not a copy: when `f` changes its parameter, the caller's `a` changes. Confirmed by running. `f(a)` copies. Recommended: fix it in the same small task as `coroutine_function(f)();`, whose cause is now known: the compiler gives a function's name turned into a funcdef no place on the stack and then calls whatever stands at place 0.
2. The constant -9223372036854775808 is saved in the bytecode as 0, so a release sees 0. Confirmed by reading `asCWriter::WriteEncodedInt64`.
3. A crash: `exit()` in a destructor that runs because of an early `return`, `break` or `continue`. Objects already destroyed are destroyed again. Confirmed by running.
4. A crash: a call with an `&out` argument within the arguments of another such call, as in `outer(first,q[inner(second)])`. The two share a place for the value, which is then used after it was freed. Confirmed by running.
5. A leak of one object when an execution is aborted inside a native constructor whose argument read a member of a temporary object. Confirmed by running.

2026-12-30, written: d4f3838..e998e2e, six patches and two new test programs, `tests/test_script_expressions.cpp` and `tests/test_stopped_scripts.cpp`. The random scripts of `test_caught_exceptions` are now also stopped anywhere and have output arguments. The review is done, its findings are below.

- CI run 52806272967 on 3632a93 is green: 55 of 55 on Linux in debug and in release, 63 and 64 on Windows. The benchmark's geometric mean is 0.9894 (limit 1.03), and hello.exe has 4,688,384 bytes, 4,096 more than before.
- Local results: 55 of 55 tests in debug and in release, 13 test programs clean under AddressSanitizer, 4,200 random scripts clean on the final engine. The Windows build was compiled but not run.
- Found and fixed on the way: a `return` statement wrote output arguments into local variables that were already destroyed, and a value to be returned was destroyed at the wrong address when writing an output argument failed.
- What a game developer can notice: an object passed by value is now always a copy (only a type that cannot be copied is passed as it is), so a function that returns a handle costs one copy more there. In a `return` statement the output arguments are written before the local variables go, so the order of destructors can shift a little.
- Point 3 is cured by the new engine alone. The others are in what the compiler writes, so a game that is already compiled keeps them until it is built again.
- The instructions in the compared bytecode are the same except where a script uses what was broken. What is recorded about the objects changes in ordinary scripts too, at the same size. `bench_types` shows no change beyond noise.
- Measured by the review: large scripts compile as fast as before (30,000 calls in one function 246 ms before, 245 ms after). Only calls with output arguments nested very deep are slower, 115 ms before and 156 ms after at a depth of 200. An older engine loads and runs the new bytecode; only -0.0 arrives there as 0.
- Seen and left alone: a 64 bit enum constant does not convert to `int64` ("No conversion from 'const e64' to 'const int64' available").

2026-12-30, the review of 3f27809..3632a93: not ready. No regression found, but point 4 is only partly cured. All of these are older faults or gaps in the tests, and all are being fixed:

1. Important: an `&out` argument that is written into an indexed property, such as `inner(p.i[string("abc").length()])`, still uses freed memory and ends a release with an abort.
2. Minor: an `&out` argument written into a property of a returned object, `inner(p.self().v)`, fails an assertion in debug builds. In release the result was right.
3. Important, and in every released game: arrays of script classes copy their elements by the copy constructor in `zodiac run`, but by the default constructor and `opAssign` when loaded from bytecode. A derived object put into an array of its base class loses its values there.
4. Minor: `array<base> k={derived_object};` is refused with an unreadable message when the base class has no copy constructor.
5. Minor: three changes to the new code survive the tests, and four pieces of it may not be needed.

2026-12-30, all five fixed: 6290dca..b0771f2, with six more patches, 24 in all. CI and the second review are still to come.

- Finding 1 was wider than the review saw: ordinary reads and comparisons of indexed properties, such as `p.name+p.names[make(1).number]`, had the fault too, without any `&out`, already in the untouched engine. The random scripts now use virtual properties, and the engine from before the fix aborted on each of the first 300 seeds.
- Finding 3 is cured by the new engine alone, also in games that are already compiled. The rest of a loaded class was compared field by field with a compiled one; only the open point below differs in a way that matters.
- Three more faults of the same kind were found and fixed: an object destroyed twice when a method's object and its arguments share a place, a handle lost in `p.next is second(first(a),first(b))`, and a number lost that an inner `&out` had written.
- Of the four pieces that seemed unneeded, two are needed and have tests now, and two were removed.
- Local results: 55 of 55 tests in debug and in release, 14 test programs clean under AddressSanitizer, 7,500 random scripts clean on the final engine. The bytecode of the benches, of a whole game and of the other test programs is the same as before. The Windows build was compiled but not run. Speed is unchanged (+0.2 % on average).
- Slower: calls with output arguments nested 200 deep in property indexes take 120 ms to compile, 8 ms before. They were only fast because the index was ignored.
- Correction: the patches said that AngelScript's SVN trunk has the same faults. That copy is older than 2.39.0; the project moved to GitHub. The patches now compare with 2.40.0 as of 2026-12-28.
- 2.40.0 in work also has fixes that Zodiac lacks (stack size in the generated copy constructor, the handle type in `PrepareArgument`, private inherited properties, bytecode validation). Not looked at yet.

Open, for the owner: a class that has an `opAssign` only for another type, or whose `opAssign` is deleted, cannot be copied by the engine when it runs from source. For a class derived from it, `a=b` crashes, and so do the elements of an array and `dictionary.get`; a member of such a class is silently not copied. From bytecode all of it is copied member by member. Older fault of AngelScript. 2.40.0 makes it a compile error.

2026-12-30, decided by the owner: a compile error, as 2.40.0 will have it, with a message that says what to write. A copy that the engine makes itself and that cannot be seen while compiling, such as one of an array or a dictionary, raises a script exception that says the class cannot be copied. It behaves the same from source and from bytecode. A class without any `opAssign` of its own is copied as before.

2026-12-31, CI run 52856784396 on 8b0c596: all tests passed (55 on Linux, 63 on Windows), but the Windows job failed in the benchmark. `string_concat_append` was about 23 % slower than usual in two of its three processes (ratio 1.094, limit 1.05) and as usual in the third. The other 46 operations were as usual. It had not happened in any of the 37 earlier Windows runs on record. Neither the limit nor the test was changed. What was measured afterwards, on the same code:

- `placement-study` 52863604106: eight machines, 192 copies in 384 processes, three of the machines with the same processor (EPYC 7763). Not one was slow (highest ratio 0.974).
- `gate-replica` 52864495640: the whole gate on eight machines, four with that processor. All eight passed, with ratios from 0.884 to 0.925.
- The failed job, repeated: passed.

So the code is not slower in general. What slowed the two processes is not known; it was most likely that one machine at that moment. If it comes back, study it with these two workflows.

Found on the way, a gap in CI that is still to be closed: the build of main that the benchmark compares with uses the AngelScript sources of the branch, patches included (`FETCHCONTENT_SOURCE_DIR_ANGELSCRIPT_SDK` in "Build main's bench"; `gate-replica`, `bench-ab` and `placement-study` do the same for another commit). A patch that slows the engine down does not show there. So far this was measured only on the development machine. Main's bench has to be built with main's own patches.

2026-12-31, the second review, of 698430f..8b0c596: ready. All findings are cured and no regression was found. Copies in 32 kinds of classes and 18 ways of copying are now the same from source and from bytecode. It found three more older faults, which are being fixed together with the classes that cannot be copied:

1. Important: named arguments written in another order than the parameters, `greet(how:name(1),who:name(2)+name(3))`, use freed memory when they need temporary objects. A release crashes.
2. An `&out` argument by value, written into a virtual property that holds a handle, leaks one object.
3. A copy constructor that takes a handle, `enemy(enemy@ o)`, crashes when such an object is passed by value.

Some changes to the new code also survived the tests and get tests of their own.

2026-12-31, written: b51fefd..1b29c93, ten commits with five more patches, 29 in all. CI and the review are still to come.

- A class that cannot be copied is refused as decided above. The message names the class, says why and what to write. Source, bytecode and stripped bytecode behave alike. Arrays of such a class work as long as nothing copies an element.
- What compiled before and does not any more: assigning an object with a member that cannot be assigned, such as a `file`, a `pack` or a plugin's type without `opAssign`. The member was lost without a word before.
- Differs from 2.40.0 on purpose: `T a=make()` and `T a=handle` use the class's copy constructor when it has one (2.40.0 refuses them), bytecode behaves like the source, and an inherited `opAssign` that would copy only a part of such a class is refused.
- Limits that remain: a class that holds an array of such objects compiles, and copying it raises an exception when the array is not empty, after the members before the array were already copied.
- The three faults of the second review are cured. Named arguments could also hand over a wrong number, not only a destroyed object. A constructor that takes its own class as `&out` no longer counts as a copy constructor. Two more faults were found and fixed: a mixin's `opAssign` crashed the compiler, and from bytecode a derived class lost its own members when its base class has an `opAssign`.
- The changes that survived the tests have tests now, and two without any effect were taken out.
- CI builds main's bench with main's own patches now (`tools/share_downloads.py`), in all four workflows and in `bench-files-study`. No limit changed.
- Local results: 55 of 55 tests in debug and in release, 118 tests of the tools, 14 test programs clean under AddressSanitizer, 3,000 new random scripts clean. The bytecode of the benches and of a whole game is the same as before. The Windows build was compiled but not run.

What all the engine's patches cost against main, measured on Linux only (six link layouts): the geometric mean is between 1.000 and 1.019 (limit 1.03). `math_hypot` is at 1.048 (limit 1.04), `random_choice` at 1.047 (limit 1.05), and `array_insert_last_string` between 1.01 and 1.04 (limit 1.04). About half of `math_hypot`'s cost is the check of small arguments in the x86-64 Linux call code (`angelscript-small-arguments.patch`), which Windows does not have. The gate runs on Windows.

CI run 52905962799 on 3b66236 is green: 55 of 55 on Linux in debug and in release, 63 and 64 on Windows. This was the first run against main's bench with main's own patches: the geometric mean is 0.9890 (limit 1.03), `math_hypot` 1.001, `random_choice` 1.000 and `array_insert_last_string` 1.016, so on Windows the patches cost nothing that shows. hello.exe has 4,700,160 bytes.

2026-12-31, the review of 4471c29..1b29c93: ready. The decision is met in 87 kinds of classes and 69 ways of copying, from source, bytecode and stripped bytecode, without a crash, a leak or a difference (5,972 scripts; the engine before had 491 crashes there). Its findings are being fixed with the next batch:

1. Important, older (since 684ccad, before this branch): `array<file> a(2)` throws "Null pointer access", `resize` leaves such an array empty, and each attempt leaks one object. The same with `pack`. `array<file@>` and a class with a `file` member work.
2. Minor: in an array of arrays of such classes a refused copy can still change the outer array, and some copies give "An exception occurred in a nested call" without the class's name.
3. Minor, older: a script ended at the very start of a constructor leaks the constructor's arguments.
4. Minor, older: a shared class with a deleted method cannot be declared in two modules.
5. Two changes to the new code survive the tests, and the messages leave out the namespace.

To know: for a class whose only `opAssign` takes a handle, itself by value, a base class or an interface, `e y=h;` and `e y=derived;` now use the copy constructor, as `e y=x;` already did.

2.40.0 as of 2026-12-28 was compared with Zodiac's engine in full. These faults of 2.39.0 crash or read freed memory, and are being fixed next:

1. `dictionary_value g=make();` as a global variable or a member with a value crashes.
2. An object with an `opImplCast` that is passed to `f(const other@&in)` writes past its memory.
3. Reading an object out of a dictionary as another class crashes when the stored class has a script `opCast` or `opImplCast`.
4. An `opAssign` that takes `type@&in` reads garbage in the default copy and in an array's copy.
5. A script function declared with `int ...` crashes the compiler.
6. When a member's `opAssign` throws, the copy of the object goes on with the next member.

Seen and left alone: a private property that a class inherits can be read from outside (closing it would break scripts that do so), and forged bytecode can name variables outside a function's stack.

Open, for the owner: when a class has its own `opAssign` and another class derives from it without one, `a=b` between two objects of the derived class copies only the part of the base class. The derived class's own members keep their old values, without a word. 2.39.0 and 2.40.0 do the same; an array's copies do copy all of it.

2026-12-31, looked at for the owner: `b=a`, `dictionary.get("k",b)` and `v[0]=a` lose the derived members; `boss c=a`, storing in a dictionary, copying a whole dictionary or array and `insert_last` do not. The untouched 2.39.0 gives the same results with NVGT's own dictionary and array source (NVGT itself was not run). Decided by the owner: copy the derived members too, but if that slows things down much, leave it as it is in NVGT. It is measured before it is taken.

2026-12-31, written: b84b02b..fc46c4a, 19 commits, 43 patches in all. CI run 52938042021 on 35fbfef is green: 55 of 55 on Linux in debug and in release, 63 and 64 on Windows. On Windows the geometric mean against main is 1.0022 (limit 1.03), `math_hypot` 0.999, `random_choice` 0.977 and `array_insert_last_string` 0.988. So the faster native calls show on Linux only; on Windows the engine is as fast as main. hello.exe has 4,705,280 bytes. The review is running.

- The six faults found by comparing with 2.40.0 are fixed, and so are all findings of the last review. A script function with `...` is a compile error now. Two more crashes were met on the way and fixed: the engine's own copy of what holds a `dictionary_value`, and the garbage collector at a `dictionary_value` that was never made.
- Assigning an object of a derived class copies all of it now. It costs nothing beyond the members that are copied: 18 ns before and 31 ns now with numbers (an `opAssign` written by hand: 35 ns), 18 and about 120 ns with numbers, a string and an object (by hand: about 127 ns). Classes that are not concerned compile to the same bytecode. So it is taken. The value of `a=b` is a `boss&` now, no longer an `enemy&`.
- Native calls on Linux are faster: whether a call needs anything special is decided once, 774 bytes are no longer cleared at each call, and the registers lie near the state in memory. Against main, on Linux: geometric mean 1.043 before and 0.904 now, `math_hypot` 1.069 and 0.958, `random_choice` 1.029 and 0.851. What the interpreter's other patches cost is about 1.3 % on average, for stopping a script on abort.
- What a game developer can notice besides: when a class's `opAssign` throws, `insert_last`, `insert_at`, the array's constructor with a value and `dictionary.set` add nothing (an array kept a half-made element before), and a copy ends at the `opAssign` that threw.
- A limit that remains and is in the docs: `=` between arrays of objects that hold a non-empty array of uncopyable objects can change the left array in part.
- Local results: 55 of 55 tests in debug and in release, 118 tests of the tools, 14 test programs clean under AddressSanitizer. The bytecode of the benches, of a whole game and of 885 other scripts is the same as before. Bytecode exchange with two older engines was tried with 2,021 scripts: no new crash. The Windows build was compiled but not run.

Older faults met on the way, fixed in 3eeae0a..d003fb1 (46 patches in all; CI and the review are still to come):

1. `cast<y>(q)` where `opCast` returns `y&` reads past the stack.
2. A function handle that is a reference parameter (`fn@&in g`) crashes when it is called directly.
3. An object that its constructor stored somewhere before throwing has null members, and reading one crashes.
4. Loading bytecode with a shared class whose `opAssign` is deleted, next to a module that defines it, stops at an assertion.

What a game developer can notice: `cast<body>(d["a"])` runs an operator that returns a reference (it gave null before); using a string, an array or an object that the constructor has not made throws "Null pointer access"; and a module that deletes the `opAssign` which a shared class has in another module is refused from source too (it used the other module's operator without a word before). Bytecode stays loadable both ways. Local results on Linux: 55 of 55 in debug and in release, 118 tests of the tools, 14 test programs clean under AddressSanitizer, 180 new random scripts clean; no slowdown was measured in member access or in the benches. The Windows build was compiled but not run.

Noticed and left alone: `void opCast(?&out)` of a registered type has the same pattern as fault 1, but no type of Zodiac reaches it. A second module that deletes a constructor which the first one defines is still accepted.

`test_pack_mount`, concurrent reads: its limit of 30 s is wall-clock time, and in a debug build on a fully loaded machine it can go beyond that (18 s alone, 31 to 42 s beside other heavy programs). It stays as it is. Its nine threads use 71 s of processor time together, so the same limit cannot be put on that, and processor time would hide threads that wait for each other, which is what the limit is there to show. When it fails, look first at what else was running. (Since 862fe2f the limit is gone: the test fails when no read ends for a minute.)

2026-12-31, CI run 52949239721 on a36904f is red: all tests passed on both systems, but `string_byte_ascii` is at 1.067 of main (limit 1.06) on an EPYC 9V45. `gate-replica` on Windows (runs 52953103789 against main, 52953119943 against 35fbfef, 52954793493, 52954812743 and 52954832012 against the three commits before the last) shows two slowdowns, both being looked into. No limit is touched.

- The dictionary: 564ef33 (reading a member that was never made) makes most `dict_*` operations 12 to 27 % slower on the Zen 3 and Zen 4 processors (EPYC 7763 and 9V74), about 20 ns each, in the add-on's dictionary as well, so the cause is in what both share. It does not show on the EPYC 9V45 or on Intel. So "no slowdown" above holds for the Linux measurement only.
- `string_byte_ascii`: about 5 % slower than main on the EPYC 9V45 only, since before 35fbfef.

2026-12-31, the review of 89df27a..fc46c4a and 9d2a3e9..d003fb1: no crash, no memory error, no wrong copy; ready but for the benchmarks. Its small findings are being fixed: two cases in which a shared class with a deleted `opAssign` is treated differently from source and from bytecode, `a=b` that does not compile when two levels of a hierarchy have an `opAssign`, a cast out of a dictionary that drops `const`, gaps in the tests and the docs, and number access in other objects that is 3 to 8 % slower in a Linux build. Recorded without a fix: `int k=(y=x)` with an inherited `opAssign` that returns `int` is a compile error now; and by-value arguments with a destructor in `asCALL_THISCALL_OBJFIRST`/`_OBJLAST` are freed wrongly, which nothing in the kit reaches.

Written after that, still to be measured on Windows, checked by CI and reviewed (seven commits from "Keep the interpreter's code in place when it reads a member" to "Go straight on after a native method that takes one integer"):

- The dictionary: no bench runs the instruction that 564ef33 changed, and the other machine code is the same but for its address: the instruction became 32 bytes longer and moved all code behind it. The check for null is now marked as the rare case and lies in what was padding, so the code is back where it was. This does not remove the sensitivity to the place of the code; why those processors have it is not proved.
- `string_byte_ascii`: after a native method that takes one integer, the usual case jumped over the check for an abort, once per call; on main it went straight on. It does so again. This moves other functions, so the study has to show that the dictionary stays fast with it. If not, this last commit goes out again.
- The review's findings are fixed. Number access in other objects was not slower in a second measurement on Linux (two builds that differ only in that commit, seven link layouts each); on Windows it is not measured.

Measured on Windows since: CI run 52972734525 on 26431bd is green (55 of 55 on Linux in debug and in release, 63 and 64 on Windows, geometric mean 1.0035, hello.exe 4,707,840 bytes). `placement-study` 52972732217, medians over main: on three EPYC 7763 `dict_lookup_10` 1.27 with 564ef33 and 1.02 to 1.03 with the fix, which is where it was before; `string_byte_ascii` on two EPYC 9V45 1.03 before and 0.99 and 1.00 now, on the 7763 0.90 and 0.87. The last commit does not make the dictionary slower, so it stays. Not explained: two EPYC 9V74 hardly showed the dictionary's slowdown in this study, though all of them did in `gate-replica`.

A third slowdown, older and not fixed yet: `gate-replica` 52975975225 on 26431bd against main has four of eight machines over a limit, each by a little. `string_concat_append` has 1.033 to 1.058 on four EPYC 7763 and 1.048 on a Xeon 8370C (limit 1.04), and about 1.00 on the EPYC 9V74 and 9V45. `placement-study` 52977594939 shows on one 7763 that most of it was there at 89df27a already, spread over the engine's patches: 1.039 there, 1.050 at 35fbfef, 1.056 now, and 1.018 for main built a second time. CI could not see it before run 52905962799, as it built main with the branch's patches. No limit is touched; the machine code is being compared with main's.

2026-12-31, the answer to the third slowdown ("Call a native function with a few arguments in a quarter of the instructions", patch 49), still to be measured on Windows, checked by CI and reviewed: read by hand, the Windows builds of main and of the branch run the same instructions for `s+="x"`, so only the place of the code is left as the cause, which is not proved. There was nothing to take back, but the call itself did a lot of old work each time. What a native function needs is now found out when it is registered, and one with at most four pointers and numbers is called directly: 69 instructions instead of 257. On Linux most operations of the benches take 10 to 57 % less time than before, and none more beyond the noise.

Measured on Windows since: `gate-replica` 52990694737 on db0bd06 against main, eight machines: geometric mean 0.764 to 0.809, `string_concat_append` 0.65 to 0.77, `string_construct_short` 0.54 to 0.63, `dict_lookup_10` 0.67 to 0.80. There was no EPYC 7763 among them. Two things went over a limit: `math_floor` is 1.11 to 1.13 of the add-on's (limit 1.05) on all four EPYC 9V45, which the cost of the call hid before, and `dict_lookup_100000` was 1.081 of main's once (limit 1.08), on a Xeon 6973P-C. CI run 52990695995 on db0bd06 is red for `math_floor` alone, on an EPYC 9V45; all tests passed on both systems. `floor`, `ceil` and `trunc` are being changed to the processor's own instruction.

Found on the way, older, fixed in "Give an assignment to a member the same value in a constructor as elsewhere" (patch 48): in a constructor, `k=j=n;` left the member `k` at 0 when `j` got its first value there, `int health=100;` with `health+=20;` gave 20, and other uses of such an assignment's value were 0 or refused. All of them give what they give outside a constructor now.

Seen then and fixed on 2026-12-31 ("Fix a crash, a member with a stray value and constructors refused without need", patches 50 to 52), still to be checked by CI and reviewed: `d["a"]=d["b"]="x"+n;` on a dictionary crashed; a constructor's local variable with the name of a member could be read, not yet set, by another member's declared value; and a string member that one path of an `if` sets and the other changes in a loop was refused, as it always had been. The constructor's parameters are still seen by the members' declared values, as in 2.39.0, since scripts can rely on it (`class c{int k=n*2;c(int n){}}`): with `int n=1;int k=n;` and `c(5)`, `k` is 5.

`floor`, `ceil`, `trunc` and `round` are one rounding instruction now where the processor has SSE4.1 (or is arm64), with the same results bit for bit ("Round with the processor's instruction in floor, ceil, trunc and round"). On Linux `math_floor` went from 1.02 to 1.03 of the add-on's to 0.99 to 1.00. arm64 was neither built nor run.

Measured on Windows: `gate-replica` 53008701464 on 44405fb against main, eight machines: geometric mean 0.759 to 0.806, `math_floor` 0.69 to 0.77 of main's and within the add-on's limit everywhere. Two EPYC 7763 were among them: `string_concat_append` is 0.78 and 0.79 there, so the third slowdown is gone on that processor too. One thing is left over a limit: `dict_lookup_100000` is 1.081 of main's on a Xeon 6973P-C (limit 1.08), the same as on db0bd06 (1.081), so it is no accident. It was 1.025 to 1.041 there on 26431bd, before the shorter native calls, though `dict_lookup_1000` takes 25 % less time there now. `placement-study` 53010477826 (twelve machines, none of them a 6973P-C) has it at 0.86 to 0.94 of main's on every EPYC 7763 and 9V74. The study can be asked for one processor now (`cpu`), and 53016156280 found four 6973P-C: `dict_lookup_100000` is 0.99 to 1.01 of main's up to 5d938fe and 1.08 to 1.12 from 93a9d65 on, `dict_get_ordered_100000` 1.00 to 1.01 and then 1.04 to 1.06. So the shorter native calls do it, on that processor alone, and only when most lookups wait for memory (`dict_lookup_1000` has 0.77). Two explanations are left: the place of the code, which slowed the same operation by 8 to 11 % on the Xeon 8573C before 8773efe (since 93a9d65 the interpreter's loop lies 0x12C0 lower, as `CallSystemFunction` shrank), or how many lookups the processor has under way at once (on a Xeon of the 8573C's kind under Linux, 256 nops per lookup made it 4 to 5 % faster, and no place of the loop made a difference). `placement-study` 53037295409 told them apart on two 6973P-C, medians over main for `dict_lookup_100000`: 1.095 and 1.067 with the shorter calls and the old index, 1.100 and 1.060 with every function back at its old place, so the place is not the cause; 1.006 and 0.986 with 256 nops per lookup, 1.087 and 1.054 with the same nops jumped over, so it is how far the processor looks ahead. "Halve the dictionary's index so that lookups in large tables wait less for memory" makes a slot 8 bytes instead of 16: on that Linux machine `dict_lookup_100000` takes 12 % less time, `dict_insert_100000` 33 %, `dict_iterate_100000` 13 %. On the two 6973P-C `dict_lookup_100000` has 0.953 and 0.933 of main's with it, in both places of the code, `dict_iterate_100000` 0.76 and 0.75, `dict_insert_100000` 0.82 and 0.79. `gate-replica` 53045736599 on 196bac6 against main: all eight machines within every limit (three EPYC 9V74, two 9V45, one 7763, a Xeon 8573C and a 6973P-C), geometric mean 0.756 to 0.796, `dict_lookup_100000` 0.78 to 0.92, `dict_insert_100000` 0.76 to 0.84. The Xeon 8370C was not among them. `placement-study` 53045739428 on two Xeon 8573C, where the place of the code once cost 8 to 11 %: `dict_lookup_100000` 0.95 and 0.96 with the old index and 0.82 with the new one, the same in both places of the code. Review of the index, the three tests and patches 53 and 54 (a063911, 4f83001, 3f3d5f7, 24e6a7d): ready, three nits (a line of patch 53 that repeats another, two faults of the index and one of the compiler's choice of an instruction that no test notices), all fixed in "Test the dictionary's cleared index, its counted memory and the instruction for one number". CI run 53047390858 on 431a45e is green: 55 of 55 on Linux, 63 and 64 on Windows, geometric mean 0.7872, hello.exe 4,714,496 bytes. The study's build options and order files are taken out again; they are in 14415cc. (The 20 failed jobs of that run are machines with another processor, which stop on purpose.)

CI run 53008684734 on 44405fb is green: 55 of 55 on Linux, 63 and 64 on Windows (EPYC 9V45), geometric mean 0.7731, hello.exe 4,714,496 bytes.

Review of 4ebb0fc, which fixes the three nits: no findings, ready. CI run 53058886097 on f60bbe3 is green: 55 of 55 on Linux, 63 and 64 on Windows, geometric mean 0.8010, hello.exe 4,714,496 bytes. What is left before the example game is the order in which a constructor makes its members, which waits for the owner.

Review of a36904f..44405fb: ready, nothing critical or important in the range. Native calls were right on both x86-64 conventions in every signature tried (the Windows one as clang's `ms_abi` on Linux), about 5700 random constructors made and destroyed everything once, and no script that was right before is wrong or refused now. To be fixed next:
- Important, older: a declared value that reads a member which the constructor's body assigns runs before that member exists. `class K{string n="x";string f=n+"!";K(string z){n=z;}}` throws "Null pointer access", and `int a=1;int b=a+1;K(){a=5;}` gives `b` 1 and not 2. The same with a member of the base class and an explicit `super(3)`.
- Minor, from the range: for the same reason a compound assignment to such a member throws now, or is refused in an `if` with a `super()` in each path; it gave a wrong value before.
- Minor, tests: nothing notices when the check for "@+" in the direct native calls, the state of `super()` in an else path or the external class in the deleted `opAssign` comparison is removed.
- Minor, older: in a `catch`, a member that only the `try` made counts as made; a native function that returns a handle of a type without reference counting and raises an exception calls release function 0; a method registered as `asCALL_THISCALL_OBJFIRST` or `_OBJLAST` with one `int` that returns a reference is called without its second object.

Of these the tests, the release function 0 and the missing second object are done (patches 53 and 54), to be checked by CI and reviewed. The constructor faults are fixed too, on a branch that is not taken in: each fix needs one more patch and leaves gaps, such as a declared value that reads a member through a method. All of them come from AngelScript's default since 2.38, in which the first assignment in a constructor makes the member. NVGT uses the older order (`asEP_MEMBER_INIT_MODE` 0): every member starts as it is declared, and the constructor's assignments are ordinary ones. A study of that order, with an exception for members that cannot start as declared (no default constructor, a deleted `opAssign`): right in all 2,949 random constructors that the same code run as a method accepts, where the branch with all fixes has 1,640 right, 27 wrong and 1,282 refused; patches 48 and 52 would go, for about 106 added lines. It costs time in constructors: none for int without a declared value, about 4 ns for one with it, 10 to 17 ns for each string, 80 to 90 ns for `m=part(5)`, which makes the object twice; copies of arrays, dictionaries and objects get 2 to 11 % faster. 2027-01-01, decided by the owner: Zodiac takes NVGT's order, with that exception. The branch with the separate fixes is not taken.

Built in "Make every member start as it is declared, and make assignments in a constructor ordinary ones" and "Document the order in which the members of an object are made" (patch 53 of 53; `docs/api/classes.md`). On the implementer's Linux machine: 55 of 55 in debug and release, 14 programs under AddressSanitizer, 12,300 random constructors with ordinary members all equal to the same body run as a method, and among 18,500 with members that cannot start as declared none has a wrong value where the old order was right. The 47 operations have a geometric mean of 0.995 of the base. A constructor that assigns a member takes longer: up to 5 ns for an int, 13 to 23 ns for a string, 90 to 95 ns for `m=part(5)`, about 280 ns for an empty array, 360 to 800 ns for a dictionary from a list, about 3 µs for an array of four objects that the collector tracks. The bytecode's format is unchanged. Not run on Windows yet. Seven expectations of `test_script_expressions` follow the new order. What a game developer can notice, as a consequence of the order: two classes that each make a new object of the other in the constructor that takes nothing recurse without end even when only the other constructor was called; a member that cannot be assigned and is made in one path of an `if` has to be made in the other too; a declared value that reads a member only the body can make throws "Null pointer access". Older, not fixed: calling a private or protected `opAssign` on a member stops on an assertion in AngelScript in debug builds.

CI run 53115773818 on 494db4a is green (55 on Linux, 63 and 64 on Windows, geometric mean 0.7896, hello.exe 4,723,200 bytes), and `gate-replica` 53123309953 has all eight machines within every limit, geometric mean 0.770 to 0.795.

Review of 9371767..494db4a: **not ready**. 2,400 random constructors with ordinary members and 3,000 with members that the first assignment makes were right, with an exception at every step. To be fixed:
- Important: `super()` inside a longer expression, such as `int l=p+gi(super(1));`, gives a wrong value or uses freed memory, as the values of the members take a temporary variable that is in use.
- Important, older: `@l=l;` with a local handle uses freed memory, as the old object is released before the new one is counted.
- Minor: a `return` before `super()` leaves members unmade without an error (2027-01-01, decided by the owner: it becomes a compile error; NVGT 0.89.1 and 0.90.0-dev compile it, and the game ends without a message when it reads such a string); a failed `super()` call brings false errors with it; three sentences missing in `classes.md`; parts of the new code that no test notices.
- Nits: an error in a declared value is reported once for each `super()`; older, two assertions in debug builds.

All of it is fixed in the six commits 3df9f6e to 9604259 (patch 53 changed, patches 54 to 57 new), still to be checked by CI and reviewed. `super()` has to be a statement of its own now; inside a member's declared value it made the compiler loop forever before. A handle counts the new object, is set, and releases the old one last, so a destructor that reads the handle being set sees the new object. A `return` before `super()` is a compile error. `if(c)a=4;` for a member `a` whose class has only `opAssign(int)` stays refused, since the compiler cannot know then whether another path makes the object. Older, fixed on the way: `other.super()` ran the constructor of the base class on the other object; a member read in one path of an `if` before both paths make it is a compile error and no null pointer; an `&out` argument that runs only sometimes no longer counts as making a member. On the implementer's Linux machine: 55 of 55 in debug and release, 14 programs under AddressSanitizer, about 11,000 random constructors with no difference but the calls refused on purpose. Against 494db4a a handle set to the object it has takes 4.3 ns instead of 19.8, other handles -12 to +1 %, the 47 operations together +0.9 % (two equal builds: +0.6 %). `random_bool`, `random_float` and `math_min_double` took 5 to 6 % longer in both runs though their code is unchanged; the place of the code is assumed and not proved, so the Windows numbers have to show it. Not run on Windows yet.

CI run 53153652802 on 26725f7 is green: 55 of 55 on Linux, 63 and 64 on Windows (EPYC 9V45), geometric mean 0.7718, hello.exe 4,719,104 bytes. The review of 4e0502b..9604259 is under way.

Measured on Windows: `gate-replica` 53153677856 on 26725f7 against main has six of eight machines within every limit, geometric mean 0.755 to 0.804. `random_bool`, `random_float` and `math_min_double` are 0.69 to 0.85 of main's. On both EPYC 7763 `array_find_string` is over its limit, 1.106 and 1.107 (limit 1.03); it was 0.946 and 0.954 there at 494db4a. The search has the same machine code in both builds and lies 192 bytes lower, since `ExecuteNext` shrank. That its address is the cause is assumed. "Give the string search of arrays a short loop per needle size" shortens the loop (0.72 of 494db4a's time on a Xeon under Linux); a placement study on the 7763 has to show the cause and whether the fix holds there. No limit is touched.

`placement-study` 53160826925 on two EPYC 7763, `array_find_string`, medians over main: 0.94 at 494db4a and 1.09 and 1.10 at 9604259. With the search alone moved by 64, 128 or 192 bytes it is 0.94 to 0.96 again, and moved by 4096 bytes it stays at 1.09, so the place of the search within its 4 KB page is the cause, not the changed handlers. It is not the whole of it: 494db4a, moved as a whole so that by the map's numbers its search gets the slow place within the page, has only 0.95 and 0.96, so the place of other code plays a part too. Why the processor minds is not known. With the short loops it is 0.72 to 0.73 in all three places tried, so the fix holds on that processor there. Still to be checked by CI and reviewed. (The 14 failed jobs of that run are machines with another processor, which stop on purpose.)

`gate-replica` 53164240342 on 17d689d against main: all eight machines within every limit, geometric mean 0.749 to 0.799, `array_find_string` 0.69 to 0.74, also on the two EPYC 7763 among them.

Review of 4e0502b..9604259: ready, nothing critical or important; all findings of the review before are fixed. 1,850 random constructors, 34,000 runs with an abort, a suspend or an exception at each line, and 43 forms of `super()` and `return` showed nothing wrong. Being fixed:
- Minor: a class that holds a member with a private `opAssign` still does not compile when it stands before the member's class in the file and that class loses its generated copy constructor.
- Minor, older: assigning a whole object uses freed memory when a destructor drops one of the two objects during the copy.
- Nits: the test of a module's end does not notice in release when the global handle is not cleared first; one line of patch 53 has no effect. Four of 250 random constructors were refused and the reviewer did not look at why.

All of it is fixed in d33569f, cf04a78, 8420497 and f569717 (patches 53, 55 and 57 changed, patch 58 new), still to be checked by CI and reviewed. Assigning a whole object holds both objects before a step that can run script code; most copies take 2 to 4 ns longer, one that holds an array of objects or whose handle loses its last object 15 to 23 ns. When nothing holds the object any longer after the copy, `g=i;` alone is fine and using its value, as in `(g=i).b`, is a "Null pointer access" exception. The four refused constructors were not found again: 5,000 generated ones with ordinary members were all accepted, and in 3,000 that break the rules on purpose each refusal was right. On the implementer's Linux machine 55 of 55 pass in debug and release.

CI run 53181965407 on adb699c is green: 55 of 55 on Linux, 63 and 65 on Windows (EPYC 9V74), geometric mean 0.8049, hello.exe 4,721,152 bytes. The run before it, 53164240507 on 17d689d, was green on Linux and in the debug build on Windows, but its job kit-windows reached its limit of 120 minutes in the release tests and left no log. The cause is not known; the same job took 46 minutes this time, and `test_find_string_layout`, new in that run, 0.09 s. The review of 9604259..adb699c is under way.

`gate-replica` 53181964377 on adb699c against main: seven of eight machines within every limit, geometric mean 0.7545 to 0.7990. On one EPYC 9V45 `string_byte_ascii` is 1.065 (limit 1.06). It rose on other machines too since 494db4a: on the 9V45 from 1.003 to between 1.033 and 1.065, on the 9V74 from 0.923 to between 1.00 and 1.05; `string_code_ascii` rose with it. No limit is touched.

Looked into: the 16 bytecode instructions that the loop runs have the same machine code at 494db4a and at adb699c. Three of them, `uTOi64`, `ADDi64` and `Thiscall1` (the call of `byte_at`), moved by half a line of 64 bytes, as patch 54 made code before them shorter. The way through `Thiscall1` covers six lines now and four before. That this costs the time on the EPYC is assumed, not proved. "Call a method with one number without a look at its convention" (patch 59) makes that way three lines long wherever it lies; on an Intel processor under Linux `string_byte_ascii` and `string_code_ascii` take 4 % less time. Two placement studies have to show the cause on the 9V45 and that no operation gets slower elsewhere. For them 14252e3 (adb699c with pads) and d097c57 (the fix with pads) are on the branch, each taken back by the commit after it or the one behind the fix; nothing of the pads stays.

`placement-study` 53194758339 on four EPYC 9V45, `string_byte_ascii`, medians over adb699c: 494db4a 0.972 to 0.986; adb699c with only `Thiscall1` moved back 0.969 to 0.984; with only the two number instructions moved back 0.983 to 1.007; with all three 0.971 to 0.990. So the place of `Thiscall1` is the cause, as assumed, but of about 2 % here, and the gate's numbers had risen by 3 to 6 %; the rest is not explained. The fix has 0.932 to 0.950, and 0.934 to 0.945 with its `Thiscall1` half a line further, so it no longer depends on its place. `string_code_ascii` behaves alike (0.948 to 0.963 with the fix), `string_length_ascii` takes 0 to 2.5 % longer with it. (The twelve failed jobs are machines with another processor.) In place of a second study, `gate-replica` 53194760874 on c0714a1 against main: all eight machines within every limit, geometric mean 0.752 to 0.790, `string_byte_ascii` 0.918 to 0.970, on the four 9V45 0.945 to 0.970.

CI run 53194759492 on c0714a1 is green: 55 of 55 on Linux, 63 and 65 on Windows, geometric mean 0.7794, hello.exe 4,721,152 bytes. Review of adb699c..c0714a1 (patch 59): ready, only nits. Every engine method that takes the direct way may take it, and nothing of the study's pads is left. Being fixed: the comment on `plainMethod` is not true for a method with one float, which the compiler never calls this way. Left: no test of correctness notices when the direct way is lost, only the speed gate does.

Review of 9604259..adb699c: ready, nothing critical or important. Being fixed:
- Minor, tests: five parts of patch 58 can be removed without a test noticing (a member handle to an array, a member whose base class has its own `opAssign`, members that are an array of script objects with handles, an array of arrays, a dictionary).
- Nit: `d["a"]=(g=i);` and `d.set("a",g=i);` raise "cannot copy a value of type" and not "Null pointer access" when the object is gone.
- The study option `ZODIAC_BENCH_FIND_PAD` may stay; it reaches no normal build.

Both are fixed in "Test every way in which a copy can lose its object" and "Name the null pointer when a dictionary is given an object that is gone", to be checked by CI and reviewed together with patch 59. Each of the five tests crashes in release without its part. One clause of patch 58, the look at `asOBJ_SCRIPT_OBJECT` for an array's elements, has no effect, as the call after it is true for every script class; it can go when the patch is next changed. On the implementer's Linux machine 55 of 55 pass in debug and release. CI run 53204075284 on 85c410b is green: 55 of 55 on Linux, 63 and 65 on Windows, geometric mean 0.7964, hello.exe 4,721,152 bytes. Review of 1872c40 and 617d92c: ready, no finding.

After it, in 6036519, 13c2fbd and 1bfe4b4, to be checked by CI and reviewed:
- The nit about `plainMethod` and the clause without effect in patch 58 are done. In the Windows release build of `bench_types` no function moved.
- `test_pack_mount`'s case of a delete racing writes could fail on a busy machine, as all deletes could run before the writing thread got the processor: 94 of 200 runs beside 8 busy loops, 0 of 200 alone. The deleting thread now waits for a write after a delete that found nothing: 0 of 200 in both. No required number is lower, and with the guard in `Vfs::decide` taken out the case fails in 46 and 43 of 200 runs, where it was 51 and 68 alone before.
- Left: the 30 s limit of "concurrent random reads" in the same file. Release needs about 1 s, AddressSanitizer took 23.8 s on the implementer's machine, so a slower one can reach the limit. It failed in CI once, in 51833542422. Gone since 862fe2f.

CI run 53218066724 on a1e3470 is green: 55 of 55 on Linux, 63 and 65 on Windows, geometric mean 0.7939, hello.exe 4,721,152 bytes. `gate-replica` 53218066686 has all eight machines within every limit, geometric mean 0.747 to 0.799. Review: ready, no finding.

The job that reached its limit: `test_find_string_layout` is not the cause, since it cannot run for more than about 42 s. ctest stops a test after 25 minutes, or 60 for `build_e2e`, so no single hanging test explains it either. The cause stays unknown. The step has a limit of 90 minutes of its own now, so that its logs are uploaded if it happens again.

Recorded without a fix, older and called rare here, which was wrong for the `&inout` case: with coroutines an ordinary game reaches it, see "The review of the whole branch". `h i(g);` and `h(g)` use freed memory when the copy constructor of a member drops `g`, and so does a function with an `h&inout` parameter that drops the caller's only handle; `f((@g=v(5)))` uses freed memory when the destructor of the replaced object sets `g` again; an object that a destructor puts into a global handle while its module unloads can leak; `if(c){super(1);return;} super(2);` is refused, as in 2.39.0.

Found by the implementer, part of the same question: the compiler forgets that the first path of an `if` with an `else` read a member, when neither path initializes it, so a later assignment is still taken for its initialization. `int k=5;` read there gives 0, an object ends in "Null pointer access". Not fixed, separate: with `if(c){return;}else{}` before the first assignment, a member is never made when `c` is true.

Seen on the way, older, not fixed yet: in a constructor, `if(c){s.v+=1;}else{...}` followed by `s=u;` compiles, though with `c` true it reads `s` before it exists, which ends in "Null pointer access" and not in the compiler's error.

Recorded without a fix: a member with a declared value and `if(c)return;` in the constructor is refused, as in 2.39.0; a C++ exception that leaves a native function which is not called directly ends the program on Linux.

Endless recursion in a script takes all memory and is no script error. 2026-12-30, decided by the owner: no limit on the script's stack. In `zodiac run` the watchdog's warning shows that the script does not get to `wait()`.

## Task 7: a small game, end to end

Written in 1c207a2, to be checked by CI and reviewed: `examples/loop_demo`, "Your first game loop" in `docs/api/index.md` with parts of the example that a test compares with it, `tests/e2e/test_loop_demo.py` (CTest `loop_demo_e2e`) and a play-through with keys in `tests/test_window.cpp`. The kit ships the example.

- No key reaches a game from outside on the dummy driver. The e2e test ends the example by a stop after the door has opened, and with its own exit code 1 when it gets no window; exit code 0 is checked only in the play-through, which runs inside the test.
- Sizes: the game cross-built for Windows 4,725,248 bytes, without the example module 4,723,712, its data 2,556. `zodiac` for Linux has 5,165,360 bytes, `zodiac.exe` cross-built 5,427,200.
- An empty `wait(5)` loop over 5 s takes 56 to 65 ms of processor time with a window and 46 to 59 ms without, start and end included (Linux, release).
- On the implementer's Linux machine 56 of 56 tests pass in debug and release. Not run on Windows yet.

What the example showed, for the owner to decide, nothing changed:
- While the game's window has the keyboard, a screen reader probably does not read new lines of the console. Not checked with NVDA. The screen reader module comes next after the checkers.
- `example_print` into a pipe arrives only when the game ends, as it is not flushed.
- `while(true)` at the end of a function that returns a value needs a `return` behind it, or it does not compile.
- Each game writes its own menu and text entry, and typed text needs `clear_input` before and after it. A ready menu and text field could take that over.
- The order of typed text and Backspace within one round is lost. At 5 ms a round that matters only when the game stalls.

CI run 53230594523 on 6464e93 is green: 56 of 56 on Linux, 64 and 66 on Windows, geometric mean 0.7722, hello.exe 4,721,152 bytes, loop_demo.exe 4,725,760 bytes. The idle `wait(5)` loop of 5 s took 21 ms of processor time on Linux, and on Windows 47 ms as a release and 16 ms with `zodiac run`.

Review of a1e3470..6464e93: ready, no critical or important finding. Two minor ones and two nits, fixed in b7030b1 to b9e65bc and not reviewed yet: the manual's command worked only in the kit's own folder; the play-through did not notice five changes to the example; a hung game would have blocked the Windows test for 25 minutes; the size shown on Linux was not that of a game.

## The review of the whole branch

Three reviewers, 8773efe..6464e93, each with one part.

- **Tests, documentation, CI, packaging:** ready. Seven minor findings and seven nits. Fixed in aed6390 to 6886f97, not reviewed yet: `releases.md` tells which licence texts a shipped game needs; the design has the later decisions; the list of patches in `THIRD_PARTY_LICENSES` has one line per patch; the order of global variables is documented; `test_on_exit` runs under AddressSanitizer in CI (18 of 18 clean before it was added). Left: actions are pinned by major tag; README and CONTRIBUTING do not say that a Linux build needs lld and the LLVM tools.
- **The engine's C++:** not ready. Important: an object passed by handle to an `&inout` parameter is not kept alive, so a `wait()` in the called function lets another coroutine drop it, and the game crashes. Minor: the same for the source of a copy from an `array<T>` while the script's `opAssign` or copy constructor waits. Nit: one relaxed read in `scheduler.cpp`. Clean: 160 stops at random times, each with exactly one `on_exit`; 5.7 million coroutines in 40 s without a window at 8.7 MB; all on Linux.
- **The AngelScript patches, read as one change:** they do not contradict each other, and nothing got worse. Important, older than the branch: calling what a virtual property gives crashes when the property has an index or stands in parentheses, as in `on[0](5)`.

The two important findings, the minor one and the nit about the engine are being fixed, together with two tests whose wall-clock limits fail on a busy machine ("concurrent random reads" in `test_pack_mount`, one in `test_watchdog`).

CI run 53245228612 on 89c5d4a is green: 56 of 56 on Linux, 64 and 66 on Windows, geometric mean 0.7880, hello.exe 4,721,152 bytes, loop_demo.exe 4,725,760 bytes. Review of 6464e93..89c5d4a: ready. Two nits and a gap in a test, all fixed and to be checked by CI on Windows: toml++ is in the kit's tools but not in the games, which CI now checks in `hello.exe`; three lines of the patch list left out a changed part; nothing played Down past the last menu entry.

CI run 53254883753 on 862fe2f, which has these three and the two tests below, is green: 56 of 56 on Linux, 64 and 66 on Windows, geometric mean 0.7780, hello.exe 4,721,152 bytes and no toml++ in it. All 100 threads of the watchdog's test were woken in time on Linux.

2027-01-02, the engine's findings are fixed in 862fe2f to 1ad98e2, four patches among them (63 in all), and go to CI, `gate-replica` and a review:

- An object from a handle is held for the whole call by `&inout`, and the source of a copy while the class's own `opAssign` or copy constructor runs.
- Arrays and dictionaries hold themselves while one of their methods runs script code. The destructors of a global array's elements find the array empty at the end of the game; before, they got elements that were gone.
- Calling what a virtual property gives works with an index, in parentheses, and for an object in a global variable or an array.
- An object as an output argument for a handle no longer leaves a temporary behind, which stopped a debug build.
- The two tests with wall-clock limits fail now when nothing moves on, not when the machine is busy.

Measured by the implementer on Linux, against 6464e93: 56 of 56 in debug and in release; 9752 ways of passing and copying under AddressSanitizer, one of them wrong. What the fix costs: `b = crowd[3]` with the class's own `opAssign` takes 53 ns instead of 34, with its own copy constructor 104 instead of 89, a call by `&inout` with `handles[3]` 40 instead of 27. Twelve other operations are within 6 %. Of three runs of the gate the first failed, above all with `string_code_ascii` at 1.46, and the other two passed with the same program; the cause is not known, and another program was running beside it.

CI run 53263756766 on e859de3 is green: 56 of 56 on Linux, 64 and 66 on Windows (EPYC 7763), geometric mean 0.7876, hello.exe 4,724,736 bytes, loop_demo.exe 4,729,344 bytes. Two reviews:

- The four patches: ready, no regression; 8702 functions of 453 scripts compared with the engine before. Minor, older, debug builds only: a property without a get accessor stops the compiler when it is called without parentheses. Nit: a member of a global object is held though it cannot go away.
- The C++, and what a game sees: not ready. The findings of the first review are cured, and 24,788 runs of array and dictionary methods whose script drops every handle or throws failed in one method only: `dictionary.get` reads the destroyed dictionary when the class's `opAssign` drops the last handle and then throws. Minor: an array that gets a new handle while it is destroyed is freed anyway, seen only at the end of a game; older: `array<array<T>>` with a `final` class is collected as garbage in a release but not in `zodiac run`. Nit: a comment in `array.hpp`.

All are being fixed, together with the funcdefs declared later and the two faults called known below.

Measured on Windows: `gate-replica` 53263755383 on e859de3 against main has all eight machines within every limit, geometric mean 0.746 to 0.795, and `string_code_ascii` at 0.92 to 1.00, so the slow run on Linux does not show here. On a Xeon 6973P-C `dict_lookup_100000` is 1.050 of main's (limit 1.08), where it was 0.92 to 0.95 before patch 59. `placement-study` 53264964306 on one such machine: patch 59, the direct way for methods with one number, makes it 1.09 and `dict_insert_100000` 1.14 of what they were; the commits after it change nothing. It looks like the effect known from the shorter native calls, how far that processor looks ahead while lookups wait for memory, but that was not checked again. Left as it is: it is within the limit, only tables that large on that processor show it, and on the EPYC machines the same lookup takes 0.78 to 0.82 of main's time. A CI run on that processor is closer to the limit now than others.

2027-01-02, all of these are fixed in cd6349d to f86db4d, with five more patches (68 in all), and go to CI, `gate-replica` and a review:

- A funcdef can name itself or one declared later in a released game too; before, such a game compiled but did not start.
- `f((@g=v(5)))` keeps the object alive until the value has been used. `(c?(@a=v()):(@b=v()))=d`, and such a condition as an `&out` or `&inout` handle argument, are compile errors now; they always crashed before.
- `E@ v=E((@loc=h));` and a property without a get accessor called without parentheses give their compile error in debug builds too.
- A member of a global object is copied without a handle to it.
- `dictionary.get` reads nothing of the dictionary after the copy. An array that a destructor of its own elements keeps stays alive, empty. `array<array<T>>` is garbage collected in a release exactly when it is in `zodiac run`.
- Added on the way: the global variables are cleared a second time at the end, because what a destructor put into one that was cleared already was never released.

Measured by the implementer on Linux at the last commit: 56 of 56 in debug and in release; 14 test programs, 467 generated scripts and the reviewers' scripts under AddressSanitizer without a fault, except 12 cases that stop on the older assertion below; the gate against 1ad98e2 passes, geometric mean 0.9901, which means no change; 150 s without a window flat at 17.1 to 17.2 MB. One commit earlier: 100 s of the same from bytecode, flat at 15.9 MB. The full set of 52,884 ways of passing and copying last ran on the third commit. Windows was compiled only.

`gate-replica` 53294864036 on 1755390 against main: all eight Windows machines (six EPYC 7763, two EPYC 9V45) within every limit, geometric mean 0.7533 to 0.7876. CI run 53294865584 on the same commit: 56 of 56 on Linux, one failure on Windows, so the release build was not tested. The game with funcdefs declared later was built and ran there as in `zodiac run`, but `test_identity_with_run` lists the fixtures that build, and the new one was missing in that list. Added in e0c1c71, whose CI run 53300334676 is green: 56 of 56 on Linux, 64 and 66 on Windows, geometric mean 0.7549, hello.exe 4,739,072 bytes, loop_demo.exe 4,744,192 bytes. Two reviews of 3499ac2..e0c1c71 begin: the patches, and the C++ with what a game sees; a third looks at the small changes 1a3bf04 and 9ec95d0.

Found on the way, all older, being fixed next: `c?(@a=l):(@b=l)` with local variables crashes; a crash at the end of a game when a member of a global object has a destructor that reads a member declared later; a member's destructor that takes a handle to its global owner while that is destroyed; `f() is g` with a void `f()` stops a debug build; three forms such as `(@h).id+1` are refused with misleading errors; `test_release_has_no_watchdog` fails with CMake 3.28.

2027-01-02, these are fixed too, with five more patches (73 in all), and go to CI and a review of their own:

- A member that was destroyed is gone for the destructors of the members before it: `Null pointer access`, where 232 of 304 test scripts crashed.
- A condition with a handle assignment on both sides gives the object. `(c?(@a=l):(@b=l))=d` is a compile error; it always failed when it ran.
- An object that a destructor of its members keeps stays, without its members, until the last handle to it goes.
- A comparison of handles ends after an error in it, so a debug build of the engine goes on.
- `(@h).n` is the member `n` and no handle. One result changes: `(@h).o==q.o` with members that are objects calls `opEquals`; it asked before whether both are the same object, and warned.
- The check scripts of the tests work with CMake 3.25 to 4.5.

Measured by the implementer on Linux at the last commit: 56 of 56 in debug and in release; 15 test programs, 53,820 ways of passing and copying and 467 generated scripts under AddressSanitizer with nothing new; the gate against f86db4d passes with geometric mean 1.0035, in one run; creating and destroying script objects within 3 % of 1ad98e2; 140 s without a window at 17.5 to 18.0 MB, no growth. Windows was compiled only.

Known and left: an object is never released when a member's destructor puts it, at the end of a game, into a handle of the same object that is declared later. It crashed before.

Reviews of 3499ac2..e0c1c71, the second round of fixes, and of the small changes before it: all three ready, nothing important. The findings of the earlier reviews are cured. 389 generated programs, 38,000 runs of array and dictionary methods whose script drops handles or throws, and 1066 random ends of games had no fault; two runs of 150 s without a window were flat at 7.2 to 8.0 MB with 78 million objects destroyed in the first. Fixed after them: one false sentence in `loop.md` about an array that a destructor keeps, a comment in `test_watchdog`, and `zodiacw.exe` in `THIRD_PARTY_LICENSES`.

Two reviewers found the same minor gap, which is closed now as well, with patch 74 and a new patch 68: what a destructor puts into a global variable at the end of a game was still lost when the garbage collector destroyed its object, for example one in a global dictionary, and longer chains of such objects were cut off. The engine clears the global variables and runs the collector by turns now until neither finds anything, and discards the module only then. For destructors that go on for ever it ends after 100 rounds, half a second, a round that leaves 4 MB more, or a collection that leaves more objects. The leak named above is cured too. These three commits are in the last review together with the older faults.

The hunt for older faults of AngelScript ends here, as the owner wants the plan to come to its end. What the last review finds is fixed before the merge only when it is serious: a crash or growing memory while a game runs, or something that this branch broke. The rest is written down.

CI run 53309921423 on 01c5a32, with the six older faults fixed, is green on Linux, on Windows, for the release build and on the clean machine. `gate-replica` 53309919490 on the same commit against main: all eight Windows machines within every limit, geometric mean 0.7229 to 0.7969, one of them a Xeon Platinum 8573C.

CI run 53319406826 on 8be43ef, with the end of a game as it is now, is green on all jobs, geometric mean 0.7560. `gate-replica` 53319404373 on the same commit: all eight Windows machines within every limit, 0.7348 to 0.7949.

The last review of e0c1c71..8be43ef: both reviewers say ready, nothing that this branch broke. 1,072 and about 6,700 random ends of games gave no crash and no destructor that ran twice; memory without a window stays at 7 to 8 MB over 150 s. One serious fault was found that is older than the branch: making a function handle to a method, as in `callback(target.hit)`, lets the garbage collector run a step before the object is held, and a destructor that clears `target` in that step leaves the handle with freed memory. It is fixed with patch 75, `angelscript-delegate-object.patch`: the function handle takes its object first and goes to the collector after that. Implementer's checks: ctest 56/56 in debug and release, the script tests under AddressSanitizer, the Windows cross-build; making and calling function handles takes as long as before (0.97 to 1.02 of the old times). The speed gate on that machine varied too much to say anything (the old build against itself came out 47 % slower), so CI and `gate-replica` decide.

Left as they are, both minor: a destructor that makes two new objects in two members each time it runs, without an end, keeps a game from closing (`loop.md` says so now); in about 1 of 600 random endings an object is left because the collector stops when a collection leaves more objects than the one before.

For the owner to decide, all older: `~T(){@own.t=null;}` at the end of a game uses freed memory when `t` in the global object `own` holds the object that is being destroyed. Clearing the handle first would cure it; a destructor that reads `own.t` there would then find null, as it does while the game runs, and not itself. `(@h).m=other` with a handle member `m` sets the handle, where `h.m=other` copies the object. `(c?(s="x"):(t="y"))="z"` with strings changes neither `s` nor `t`, without an error.

For the owner to decide: `c.cb(1)` on a const object calls a get accessor that is not const, while `(c.cb)(1)` is an error.

For the owner to decide: whether `zodiac build` should copy the licence texts into the release folder by itself.

## After the plan

After the whole game loop plan, decided by the owner on 2026-12-28: a small task of its own that adds more checkers to CI, to find memory and undefined behaviour faults early. Static analysis (such as clang-tidy or clang's analyzer), UndefinedBehaviorSanitizer, ThreadSanitizer, and libc++'s hardened mode in the tests. Hardening in shipped games only after its speed has been measured, and the owner decides. Today CI has `-Wall -Wextra` and AddressSanitizer.

2026-12-29, decided by the owner, what comes after that:

1. The next plan as the design has it: workers, threads, asynchronous operations, `verbose` and the crash handler.
2. Then sound: first played through a plugin, later built into the engine. The first plugin is one the owner already has, to be moved onto Zodiac's plugin interface; it stays a plugin. What is built into the engine uses miniaudio, as the design has it, or SDL's audio; the owner leaves that open for now.

2027-01-01, a new wish of the owner: Zodiac shall also run on servers with arm64 processors (Linux). The design has Linux x86-64 only and asks that arm64 stays buildable; it was never built nor run there. What is there: AngelScript's native calls for arm64, an arm64 path in the rounding functions and in the patched direct native calls. What is missing: `bootstrap.py` and `tools/toolchain.json` know no arm64 host, there is no CI job, the benchmark's limits are for x86-64, and the faster ChaCha20 and Poly1305 are for x86-64. Decided by the owner: it is done after the first release. Building a server for Linux from the kit on Windows is a plan of its own in the design, and arm64 would be a second target there.

2027-01-01, a newer order from the owner, which comes before the list of 2026-12-29: first the screen reader module (speech and braille, shipped with the kit, as the design has it), then the network module with ENet, then the rest of the owner's sound plugin. The checkers stay before these, right after this plan, and the background work comes behind them. The work on arm64 is put off until after the first release, decided by the owner later the same day.