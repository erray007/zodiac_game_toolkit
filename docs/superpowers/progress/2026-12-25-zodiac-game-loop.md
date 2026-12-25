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

1. Wait for CI 51762983532, then have 15a728b..422785b reviewed, fix every finding and review the fixes.
2. Ask the owner before starting Task 2.
