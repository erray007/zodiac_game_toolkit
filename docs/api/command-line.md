# The zodiac command

`zodiac` is the kit's command line tool: it creates projects, runs games while you work on them, builds releases and patches, and lists modules. Every message is one plain line, so a screen reader reads it cleanly. Part of the [Zodiac reference](index.md).

## Contents

- [Running zodiac](#running-zodiac)
- [zodiac help output](#zodiac-help-output)
- [Exit codes](#exit-codes)
- [Command line errors](#command-line-errors)
- [zodiac new](#zodiac-new)
- [zodiac run](#zodiac-run)
- [zodiac build](#zodiac-build)
- [zodiac build --patch](#zodiac-build---patch)
- [zodiac modules](#zodiac-modules)
- [zodiac help](#zodiac-help)
- [zodiac --version](#zodiac---version)
- [Options](#options)
  - [--module-dir](#--module-dir)
  - [--log-file](#--log-file)
  - [--config](#--config)
  - [--no-window](#--no-window)
  - [--output](#--output)
  - [--patch](#--patch)

## Running zodiac

Write the command first, then its arguments and options in any order:

```text
zodiac <command> [arguments] [options]
```

The setup adds `zodiac` to the PATH; with the portable zip, add its `bin` folder yourself. Normal output (help, listings, the build's summary) goes to standard output; errors and warnings go to standard error.

[Back to contents](#contents)

## zodiac help output

`zodiac help` prints exactly these lines:

```text
zodiac new <dir>: create a new game project in an empty directory
zodiac run [project_dir|file.zs]: build and run the game in project_dir or a single script (default: the current directory)
zodiac build [project_dir|file.zs]: build a release of the game (default output: <project>/release)
zodiac modules: list the modules found in the module directories
zodiac help: show this list
zodiac --version: show the version
options for run, build and modules: --module-dir <dir> adds a module directory (repeatable), --log-file <path> also writes messages to a file
options for run and build: --config <file> (or --config=<file>) names the project file, of any name; its folder is the project root, and a script given with it replaces main
options for run and build: --no-window reports on the console only (without it, build always and run after an error also show the result in a window when a desktop is available)
options for build: --output <dir> writes the release there
options for build: --patch writes <output>/patches/patch_<n>.zpk with the packed assets changed since the last full release build (no script changes)
exit codes: 0 success, 1 script error, 2 usage/project/module error, otherwise the value returned by int main() or given to exit() (0-255)
```

[Back to contents](#contents)

## Exit codes

- 0: success.
- 1: a script error: the scripts did not compile, `main()` is missing, or an exception nobody caught ended the game.
- 2: a usage, project, module, link or file error.
- Otherwise, for `zodiac run`, the value `int main()` returned or the code the script gave [exit](loop.md#the-exit-code-of-a-game). A value outside 0 to 255 gives 1 and the warning `warning: main() returned <value>; exit codes must be 0-255, using 1`.
- A game that is [stopped from outside](loop.md#when-a-game-is-stopped-from-outside), such as with Ctrl+C, cleans up first, and the program then ends as any other would: by the signal on Linux, which a shell shows as 143, 130, 129 or 141, and with code 3221225786 on Windows.

[Back to contents](#contents)

## Command line errors

These come before any command runs, and exit with code 2:

- `error: no command given; run zodiac help`
- `error: unknown command "<command>"; run zodiac help`
- `error: unknown option "<option>"; run zodiac help`
- `error: --module-dir needs a value`, and the same for `--log-file` and `--output`
- `error: --config needs a value`; `error: --config given twice`
- `error: --config applies to run and build only; run zodiac help`
- `error: --no-window applies to run and build only; run zodiac help`
- `error: --output applies to build only; run zodiac help`
- `error: --patch applies to build only; run zodiac help`
- `error: cannot open log file "<path>": <reason>` for `--log-file`
- `error: internal error: <what>`, exit code 1, for a fault of the kit itself; please report it.

[Back to contents](#contents)

## zodiac new

```text
zodiac new <dir>
```

Creates a game project in `<dir>`: a `zodiac.toml` with the game's name (the folder's name), `main = "main.zs"` and empty module lists, and a `main.zs` holding an empty `void main()`. The folder is created when it does not exist; an existing one must be empty. It prints `created project "<dir>"`.

Errors (exit code 2):

- `error: new needs a directory; run zodiac help`; `error: new takes one directory; run zodiac help`
- `error: "<dir>" is not a directory`
- `error: directory "<dir>" is not empty`
- `error: cannot read directory "<dir>": <reason>`; `error: cannot create directory "<dir>": <reason>`
- `error: cannot write "<file>"`

```text
zodiac new mygame
```

[Back to contents](#contents)

## zodiac run

```text
zodiac run [project_dir|file.zs] [--config <file>] [--no-window] [--module-dir <dir>] [--log-file <path>]
```

Compiles and runs a game while you work on it, in dev mode:

- With a folder (the current folder by default), it runs that project's main script. With a `.zs` file, it runs that file as the main script of the project it belongs to: the nearest folder at or above it with a `zodiac.toml`.
- A `.zs` file with no `zodiac.toml` in its folder or above runs alone, with the core only: no module is loaded. When it then fails to compile, the errors are followed by `note: no zodiac.toml; only the core is available, so module functions are not declared (create a project file to add modules)`.
- The project folder becomes the working directory, `/` is the project folder and `data:/` the player's data folder (see [Files](files.md#the-virtual-file-system)). Dev mode warns about names spelled in another case than on disk, and about writes to files that the release puts into its read-only pack.
- Modules load from the `--module-dir` folders, then the kit's `modules` folder, then the project's `plugins` folder.
- When the run reports an error and a desktop is available, the result window `Zodiac run - <game>` opens with every message, and `Run failed: <N> errors` is the last line on standard output. A lone script's window offers "Create project file" (Alt+P), which writes a `zodiac.toml` next to the script, never over an existing one. `--no-window` keeps everything on the console.

Errors (exit code 2 unless noted):

- `error: run takes at most one project directory or script; run zodiac help`
- `error: --config cannot be combined with a project folder`
- `error: script "<path>" does not exist`
- A project file error, `zodiac.toml: error: ...` (see [zodiac.toml](project-file.md#errors-of-the-project-file)), or `error: config file "<file>" does not exist` with `--config`. The project file's warnings, such as `zodiac.toml: warning: unknown key "[pack] writeable"`, never stop the run; `zodiac build` reports them too.
- `<file>:<line>: warning: the script ran for more than <n> ms without wait()`, while the game goes on: see [The warning about a missing wait](loop.md#the-warning-about-a-missing-wait). `warning: the watchdog cannot start: <reason>` when the system gives no thread for it; the game runs without that warning then.
- `error: script "<script>" is outside the project folder "<root>"` for a script given with `--config`.
- `error: cannot use "<root>" as the working directory: <reason>`
- A module error, such as `module "<name>" not found in: <folders>` or `module "<name>" failed to register: <reason>`.
- Compile errors, exit code 1: `<script>:<line>:<column>: error: <message>`, and warnings the same way. `<script>: error: no main() function`, or `<script>:<line>:<column>: error: main() must be declared as "void main()" or "int main()"`. The same goes for `on_exit() must be declared as "void on_exit()"`; see [on_exit](loop.md#saving-at-the-end-with-on_exit).
- An exception nobody caught in `main()`, exit code 1: see [Exceptions](exceptions.md#about-exceptions). In a [coroutine](loop.md#when-a-coroutine-crashes) it is reported too, but the game goes on and keeps its exit code.

```text
zodiac run mygame
zodiac run test.zs --no-window
```

[Back to contents](#contents)

## zodiac build

```text
zodiac build [project_dir|file.zs] [--output <dir>] [--config <file>] [--no-window] [--module-dir <dir>] [--log-file <path>]
```

Builds a release of the game into `<project>/release` (or the `--output` folder): `<game>.exe`, the DLLs of the dynamic modules, `<game>.zpk` when the pack is external, and the plain assets. Release builds work on Windows only; elsewhere the command reports `error: release builds are not supported on this host yet`. See [Releases and patches](releases.md) for what a release holds and how to ship it.

The last line on standard output is the summary: `Build succeeded: <path of the exe>` or `Build failed: <N> errors`. With a desktop, the result window `Zodiac build - <game>` then opens, and the command waits until you close it: use `--no-window` in a terminal. The window has "Open output folder" after a success, and "Create project file" for a lone script.

Errors and warnings (exit code 2 unless noted):

- `error: build takes at most one project directory or script; run zodiac help`
- `error: zodiac.toml not found; create a project with zodiac new`
- `warning: no zodiac.toml; only the core is available (create a project file to add modules)` for a lone script, which builds with the core only.
- `error: the game name "<name>" cannot be used as a file name; change [game] name in zodiac.toml` (`rename the script` for a lone script).
- Compile errors, exit code 1, as in [zodiac run](#zodiac-run).
- `error: module "<name>" (<license>) cannot be linked statically; list it under dynamic`
- `warning: module "<name>" is linked statically under license <license>; check its terms`, for a license other than Zlib, MIT, BSD-2-Clause, BSD-3-Clause, Apache-2.0, BSL-1.0, ISC, Unlicense and CC0-1.0.
- `error: module "<name>" has no static library in the kit or in plugins/static; list it under dynamic`; `error: plugin "<name>" was not built with this kit's toolchain; list it under dynamic`
- `error: module "<name>" needs "<dll>", which is not next to "<module dll>"`; `error: "<dll>" is shipped by "<module a>" and "<module b>" with different contents`
- `error: signing "<file>" failed`, followed by the signing tool's output, each line indented by two spaces.
- `error: cannot replace "<file>": it is in use (is the game still running?)`; `error: cannot replace "<file>": <reason>`
- `created .zodiac/pack.key; back it up, later builds and patches need it` on standard output the first time a build packs assets.
- The pack's errors: `error: .zodiac/pack.key is damaged (expected 64 hex digits); restore it from your backup`, `error: .zodiac/release.manifest is damaged; restore it from your backup or delete it`, `error: "<path>" is not a valid file name`, `error: "<path>" matches both "<a>" and "<b>"; rename one of them`, `error: cannot read "<file>": <reason>`, `error: cannot write "<file>": <reason>`.
- Literal path warnings: `warning: <script>:<line>: "<path>" is not among the declared assets, so the release cannot open it`; see [Releases and patches](releases.md#literal-path-warnings).

A build replaces the files it writes and never deletes anything else in the output folder.

```text
zodiac build mygame --no-window
```

[Back to contents](#contents)

## zodiac build --patch

```text
zodiac build [project_dir] --patch [--output <dir>] [--config <file>] [--no-window]
```

Writes `<output>/patches/patch_<n>.zpk`: a patch pack holding every packed asset changed, added or deleted since the last full release build. Nothing is compiled or linked; scripts and modules never change in a patch. After a success it prints `patches carry asset files only; script changes need a full build`, and, when nothing changed, `no files changed since the last release build; no patch written`. See [Releases and patches](releases.md#patches) for how patches work.

Errors and warnings (exit code 2):

- `error: --patch needs [pack] enabled`
- `error: no release manifest in .zodiac; build a full release first`
- `error: .zodiac/release.manifest is damaged; restore it from your backup or delete it`
- `error: cannot read ".zodiac/pack.key": <reason>`; the key is never made by a patch build.
- `error: "<path>" moved out of the pack; that needs a full release build`
- `warning: "<path>" is not packed; patches carry packed assets only, so ship it with the patch or build a full release`, a warning only.
- `error: cannot read "<file>": <reason>`; `error: cannot write "<file>": <reason>`

```text
zodiac build mygame --patch --no-window
```

[Back to contents](#contents)

## zodiac modules

```text
zodiac modules [--module-dir <dir>] [--log-file <path>]
```

Lists every module found in the module folders (the `--module-dir` folders, then the kit's `modules` folder), one line each, sorted by name: `<name> <version> <license> (<file>)`. Only the first file of a name counts, as when a game loads it.

Errors (the listing goes on with the next module):

- `error: modules takes no arguments; run zodiac help` (exit code 2)
- `error: cannot read module "<file>": <reason>`; `... : it has no zodiac_module_get_info entry`; `... : it returned no module info`; `... : it has an invalid info structure`

```text
zodiac modules
```

[Back to contents](#contents)

## zodiac help

```text
zodiac help
```

Prints the list of commands and options shown in [zodiac help output](#zodiac-help-output). `zodiac --help` and `zodiac -h` do the same.

[Back to contents](#contents)

## zodiac --version

```text
zodiac --version
```

Prints `zodiac <version>`, such as `zodiac 0.1.0`.

[Back to contents](#contents)

## Options

Options may come anywhere after the command.

[Back to contents](#contents)

### --module-dir

```text
--module-dir <dir>
```

For `run`, `build` and `modules`: adds a folder to search for modules, before the kit's own `modules` folder. Give it several times for several folders; they are searched in that order.

[Back to contents](#contents)

### --log-file

```text
--log-file <path>
```

For `run`, `build` and `modules`: also writes every message to the end of the file, which is created, with its folders, when missing. Without it, `zodiac run` uses [`[diagnostics] file`](project-file.md#diagnostics-file) when the project sets one.

[Back to contents](#contents)

### --config

```text
--config <file>
--config=<file>
```

For `run` and `build`: the project file to use, of any name. Its folder is the project root, and every path in it is relative to that folder. A `.zs` given with it replaces the file's `main`, and the file's own `main` must still exist. It cannot be combined with a project folder. Errors in that file start with its own name instead of `zodiac.toml`.

[Back to contents](#contents)

### --no-window

```text
--no-window
```

For `run` and `build`: reports on the console only, without the result window. Use it in terminals and scripts: without it, `zodiac build` waits until its window is closed.

[Back to contents](#contents)

### --output

```text
--output <dir>
```

For `build`: the folder the release (or, with `--patch`, the `patches` folder) goes into, instead of `<project>/release`.

[Back to contents](#contents)

### --patch

```text
--patch
```

For `build`: writes a patch instead of a release; see [zodiac build --patch](#zodiac-build---patch).

[Back to contents](#contents)
