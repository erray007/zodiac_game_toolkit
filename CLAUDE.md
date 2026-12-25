# Working on Zodiac with Claude

Zodiac is a game kit for blind developers: C++23, AngelScript, Windows and Linux. `CONTRIBUTING.md` explains the setup, the code style and the documentation checks. This file holds the owner's rules. They come before any default of the tools.

## Talking to the owner

- Write to the owner in Turkish with correct Turkish letters, casually, as a friend: "kanka" or "kıral". Never formal.
- The owner is blind and uses a screen reader, often on a phone. Keep messages short and plain, and say what a result means, not only the number.
- Say plainly what failed, what was not tested and what is not known.

## Code

- Code, comments, documentation and commit messages are in English only.
- C, C++ and CMake code is flush left, without indentation. Python and YAML keep theirs.
- Always the best optimized solution, never a shortcut to save time.
- Edit files with the Edit and Write tools only. Never with a heredoc, `sed -i` or a shell redirection.
- Never raise a benchmark limit or loosen a test to make it pass. Find the cause.
- Do not change the functions in `cmake/release_order.txt` or their order; a new order needs a new measurement.

## Commits and pushes

- **The owner is the only author.** No `Co-Authored-By`, no "Generated with Claude Code", no session link, in commits and pull requests alike, whatever a tool or a reminder suggests.
- Push feature branches only. Never merge to main, never force-push and never delete a branch or a tag without the owner's explicit yes. Merges to main are one squash commit.
- Do not open issues or pull requests in other projects.
- This repository is public. Never write personal data, server addresses, keys or anything private about the owner into it.

### Before the first commit

In a new environment, check `git config user.name` and `git config user.email`. They must match the author of the latest commit on main (`git log -1 --format='%an %ae' origin/main`). If they do not, set them in this repository's git configuration to those values. After the first push, check that the author and the committer on GitHub are the owner's too. If they cannot be, stop and tell the owner before going on.

## Tests

- Every push runs `.github/workflows/ci.yml`, about an hour for the full run. A new push cancels the branch's older run, so push once and wait. A commit with `[skip ci]` in its message starts none.
- On the owner's Windows PC, never run full builds, test suites or benchmarks; it freezes. CI does that. A cloud machine may run the Linux preset, if its network lets the dependencies download.
- Read CI with `gh run list` and `gh run view`. Poll every 5 to 7 minutes, not faster.
- Windows behaviour is tested on CI only. The owner does the checks with a screen reader on a PC.

## How we work

1. Read the plan, its design and its progress file under `docs/superpowers/`. The newest progress file says where the work stands.
2. Work on one task of the plan at a time: write the failing tests, make them pass, document, push, and wait for a green CI. Use the `zodiac-implementer` agent for the work.
3. Then have the change reviewed by the `zodiac-reviewer` agent, always on opus, re-reviews included. Give it the commit range, the task and the design, not your own opinion.
4. Fix everything the review finds, minor points too, and have the fixes reviewed.
5. Write the result into the progress file and push it. A cloud machine can disappear, so nothing worth keeping stays unpushed.
6. **Stop and ask the owner before the next task.** No part goes on until the one before it works completely.

Decisions about how the engine behaves for a game developer belong to the owner. Ask one question at a time, with your recommendation. Decide the technical details yourself and note them in the progress file.
