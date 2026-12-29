# zodiac.toml

`zodiac.toml` is a game's project file, written in TOML. It names the game and its main script, lists the modules the game uses, and holds the settings of the build and of the release. `zodiac new` writes one; this page lists every section and key. Part of the [Zodiac reference](index.md).

## Contents

- [About the project file](#about-the-project-file)
- [A complete example](#a-complete-example)
- [Errors of the project file](#errors-of-the-project-file)
- [[game] section](#game-section)
  - [[game] name](#game-name)
  - [[game] main](#game-main)
  - [[game] data_folder](#game-data_folder)
- [[modules] section](#modules-section)
  - [[modules] static](#modules-static)
  - [[modules] dynamic](#modules-dynamic)
- [[core] section](#core-section)
  - [[core] exclude](#core-exclude)
- [[diagnostics] section](#diagnostics-section)
  - [[diagnostics] console](#diagnostics-console)
  - [[diagnostics] dialog](#diagnostics-dialog)
  - [[diagnostics] file](#diagnostics-file)
- [[build] section](#build-section)
  - [[build] assets](#build-assets)
  - [[build] strip_debug_info](#build-strip_debug_info)
- [[build.sign] section](#buildsign-section)
  - [[build.sign] command](#buildsign-command)
- [[files] section](#files-section)
  - [[files] host_paths](#files-host_paths)
- [[pack] section](#pack-section)
  - [[pack] enabled](#pack-enabled)
  - [[pack] external](#pack-external)
  - [[pack] writable](#pack-writable)
  - [[pack] exclude](#pack-exclude)
- [[release] section](#release-section)
  - [[release] run_as_admin](#release-run_as_admin)
- [[runtime] section](#runtime-section)
  - [[runtime] watchdog_ms](#runtime-watchdog_ms)
- [[workers] section](#workers-section)
  - [[workers] scripts](#workers-scripts)

## About the project file

The folder that holds `zodiac.toml` is the project root, and every path in the file is relative to it, written with `/`. Only `[game] main` is required; every other key has a default. A section must be a table, so write it as `[section]` with its keys below.

A key or section the kit does not know does nothing, but `zodiac run` and `zodiac build` warn about it, so a misspelt key, such as `writeable` for `writable`, is noticed: `zodiac.toml: warning: unknown key "[pack] writeable"`. A key outside every section gives `zodiac.toml: warning: unknown key "<key>"`, and an unknown section `zodiac.toml: warning: unknown section "[<section>]"`. With `--config`, the warnings start with that file's name.

[Back to contents](#contents)

## A complete example

```toml
[game]
name = "Space Rescue"
main = "main.zs"
data_folder = "Erray Games/Space Rescue"

[modules]
static = ["example"]
dynamic = []

[diagnostics]
file = "game.log"

[build]
assets = ["sounds/**", "music/*.ogg", "readme.txt"]
strip_debug_info = true

[build.sign]
command = ["signtool", "sign", "/fd", "SHA256", "/a", "{file}"]

[files]
host_paths = false

[pack]
enabled = true
external = false
writable = false
exclude = ["readme.txt"]

[release]
run_as_admin = false

[runtime]
watchdog_ms = 250
```

[Back to contents](#contents)

## Errors of the project file

Every error is one line. Errors about the file's content start with its name, `zodiac.toml` (or the `--config` file's name), and a wrong value names its section and key:

- `zodiac.toml:<line>:<column>: error: <reason>`: the file is not valid TOML.
- `zodiac.toml: error: [<section>] must be a table`
- `zodiac.toml: error: [<section>] <key> must be a boolean`
- `zodiac.toml: error: [<section>] <key> must be an array of strings`
- `zodiac.toml: error: [<section>] <key> must be a whole number from 0 to 2147483647`
- `zodiac.toml: error: no zodiac.toml in "<folder>"`; `zodiac.toml: error: cannot read "<file>"`; `zodiac.toml: error: invalid project directory "<folder>"`
- `error: config file "<file>" does not exist` for a `--config` file.
- The unknown-key warnings of [About the project file](#about-the-project-file), which never stop the game.

The errors of single keys are listed with each key below.

[Back to contents](#contents)

## [game] section

The game's name and its main script.

[Back to contents](#contents)

### [game] name

- Type: string.
- Default: the name of the project folder.
- The game's name: the release is `<name>.exe`, its external pack `<name>.zpk`, and, unless [[game] data_folder](#game-data_folder) is set, the player's data folder `data:/` is named after it. Use a name that can be a file name.
- Without [[game] data_folder](#game-data_folder), `data:/` is the folder of this name directly in the player's application data folder, so a name another program already uses there (`Code`, `Python`) would make the game read, write and delete that program's files: set `data_folder` to a folder of your own.
- Errors: `zodiac.toml: error: [game] name must be a string`; at build time, `error: the game name "<name>" cannot be used as a file name; change [game] name in zodiac.toml`.

```toml
[game]
name = "Space Rescue"
```

[Back to contents](#contents)

### [game] main

- Type: string, a path inside the project.
- Default: none; it is required.
- The main script, the one whose `void main()` or `int main()` starts the game.
- Errors: `zodiac.toml: error: [game] main is required`; `zodiac.toml: error: [game] main must be a string`; `zodiac.toml: error: main script "<path>" must be inside the project`; `zodiac.toml: error: main script "<path>" does not exist`.

```toml
[game]
main = "scripts/main.zs"
```

[Back to contents](#contents)

### [game] data_folder

- Type: string, a relative folder path; it may name subfolders, with `/` or `\` between them.
- Default: none; `data:/` is then the folder named after the game, `[game] name`.
- The player's data folder: `data:/` is exactly this folder inside the player's application data folder (`%APPDATA%` on Windows, `$XDG_DATA_HOME` or `~/.local/share` elsewhere; see [The data folder](files.md#the-data-folder)). A folder of your studio's, such as `Erray Games/Space Rescue`, keeps the game's saves apart from every other program's and next to your other games. `zodiac run` and the release use the same folder. The executable and pack names stay `[game] name`'s.
- Every name in it must be a valid file name on every system, as for [paths](files.md#paths): no empty name (so no leading, trailing or doubled `/`), no `.` or `..`, no `:` (so no drive letter, `host:` or `data:`).
- Errors: `zodiac.toml: error: [game] data_folder must be a string`; `zodiac.toml: error: [game] data_folder "<text>" must be a relative folder path whose every name can be a file name`.

```toml
[game]
name = "Space Rescue"
data_folder = "Erray Games/Space Rescue"
```

[Back to contents](#contents)

## [modules] section

The modules the game uses. A module adds functions and types to the scripts: see [The example module](example-module.md) and [Plugins](plugins.md).

[Back to contents](#contents)

### [modules] static

- Type: array of strings, module names made of `a` to `z`, `0` to `9` and `_`.
- Default: empty.
- Modules linked into the game's executable by `zodiac build`. In `zodiac run` they load from the module folders like dynamic ones. A module may forbid static linking (its license, such as LGPL); `zodiac build` then refuses it. The name `core` is ignored, and a name given twice counts once.
- Errors: `zodiac.toml: error: module name "<name>" is invalid`; `zodiac.toml: error: module "<name>" is listed as both static and dynamic`.

```toml
[modules]
static = ["example"]
```

[Back to contents](#contents)

### [modules] dynamic

- Type: array of strings, module names.
- Default: empty.
- Modules shipped as DLLs next to the game's executable. The build copies each one, with the third-party DLLs it needs that lie next to it, into the release folder.
- Errors: as for [[modules] static](#modules-static).

```toml
[modules]
dynamic = ["example"]
```

[Back to contents](#contents)

## [core] section

Parts of the core a game leaves out.

[Back to contents](#contents)

### [core] exclude

- Type: array of strings.
- Allowed values: `window`, `keyboard`.
- Default: empty.
- `window` leaves out [the window and the clipboard](window.md): their functions do not exist, so a script that uses one does not compile, and the release is smaller by the code behind them. It leaves out the keyboard as well, since keys come through the window.
- `keyboard` leaves out [the keyboard](keyboard.md): its functions and `key_code` do not exist, and the game keeps no account of the keys. The window and the clipboard stay, and the release stays the same size.
- It counts for `zodiac run` and `zodiac build` alike.
- Errors: `zodiac.toml: error: unknown [core] exclude entry "<value>"; valid: window, keyboard`.

```toml
[core]
exclude = ["window"]
```

[Back to contents](#contents)

## [diagnostics] section

Where the game's messages (errors, warnings, module log lines) go.

[Back to contents](#contents)

### [diagnostics] console

- Type: string.
- Allowed values: `auto`, `always`, `never`.
- Default: `auto`.
- `never` keeps a release from writing messages to its console; `auto` and `always` write them.
- Errors: `zodiac.toml: error: [diagnostics] console must be "auto", "always" or "never"`.

```toml
[diagnostics]
console = "never"
```

[Back to contents](#contents)

### [diagnostics] dialog

- Type: string.
- Allowed values: `auto`, `always`, `never`.
- Default: `auto`.
- Reserved for an error message box of a later version: the value is checked and stored, but has no effect yet.
- Errors: `zodiac.toml: error: [diagnostics] dialog must be "auto", "always" or "never"`.

```toml
[diagnostics]
dialog = "never"
```

[Back to contents](#contents)

### [diagnostics] file

- Type: string, a path inside the project.
- Default: none, no log file.
- A file that receives every message as well, added to its end: in `zodiac run` (unless `--log-file` is given) and in the release, where the path is relative to the game's folder. The file and its folders are created when missing; when the file cannot be opened, the game stops with `error: cannot open log file "<path>": <reason>`.
- Errors: `zodiac.toml: error: [diagnostics] file must be a string`; `zodiac.toml: error: [diagnostics] file "<path>" must be inside the project`.

```toml
[diagnostics]
file = "game.log"
```

[Back to contents](#contents)

## [build] section

What `zodiac build` puts into a release.

[Back to contents](#contents)

### [build] assets

- Type: array of strings, glob patterns.
- Default: empty, no assets.
- The files the release ships, matched against each file's path relative to the project root, with `/`, ignoring case as scripts' file names do (`sounds/**` takes a folder `Sounds`): `*` matches any run of characters within one folder name, `?` one character, and a `**` segment any number of folders, none included. A pattern that matches nothing is no error. `zodiac.toml`, the project file, and everything in `release/` and `.zodiac/` are never assets.
- Packed assets go into the release's pack, the others are copied next to the executable; see [[pack] section](#pack-section) and [Releases and patches](releases.md#what-a-release-holds).
- Errors: `zodiac.toml: error: [build] assets "<pattern>" must use / and stay inside the project` for a pattern with `\`, a leading `/`, a drive letter or a `..` segment.

```toml
[build]
assets = ["sounds/**", "maps/*.map", "credits.txt"]
```

[Back to contents](#contents)

### [build] strip_debug_info

- Type: boolean.
- Default: false.
- True leaves the script names and line numbers out of the release. Its error reports then cannot name lines: a runtime error ends with ` (line unknown)`.
- Errors: `zodiac.toml: error: [build] strip_debug_info must be a boolean`.

```toml
[build]
strip_debug_info = true
```

[Back to contents](#contents)

## [build.sign] section

Code signing of the release.

[Back to contents](#contents)

### [build.sign] command

- Type: array of strings: the program, then its arguments.
- Default: empty, no signing.
- A command `zodiac build` runs on the executable, and on each module DLL and third-party DLL it ships, before they replace the files of an earlier build. `{file}` in any argument becomes the file to sign. The program is a full path, a path relative to the project root, or a name searched on the PATH. A failure stops the build with `error: signing "<file>" failed` and the tool's output.
- Errors: `zodiac.toml: error: [build.sign] must be a table`; `zodiac.toml: error: [build.sign] command must be an array of strings`; `zodiac.toml: error: [build.sign] command must contain {file}`.

```toml
[build.sign]
command = ["signtool", "sign", "/fd", "SHA256", "/a", "{file}"]
```

[Back to contents](#contents)

## [files] section

What scripts may open.

[Back to contents](#contents)

### [files] host_paths

- Type: boolean.
- Default: true.
- True lets scripts open any file of the computer by its full path, such as `C:/Users/Ada/Music/song.ogg`, `host:/home/ada/song.ogg`, or a file in the player's application data folder by [app_data_folder](files.md#app_data_folder); see [Host paths](files.md#host-paths). False keeps the game inside its own folders (the game folder, `data:/` and its packs): a host path then fails with `"<path>" is a host path; set [files] host_paths = true to use it`.
- Errors: `zodiac.toml: error: [files] host_paths must be a boolean`.

```toml
[files]
host_paths = false
```

[Back to contents](#contents)

## [pack] section

How a release stores its assets. See [Releases and patches](releases.md).

[Back to contents](#contents)

### [pack] enabled

- Type: boolean.
- Default: true.
- True packs the assets into one encrypted pack. False copies every asset next to the executable, as plain files (and then no patches can be made).
- Errors: `zodiac.toml: error: [pack] enabled must be a boolean`.

```toml
[pack]
enabled = false
```

[Back to contents](#contents)

### [pack] external

- Type: boolean.
- Default: false.
- False appends the pack to the executable, so the game is one file plus its DLLs. True writes it next to the executable as `<game>.zpk`. The executable and its external pack belong together: a pack from another build is refused.
- Errors: `zodiac.toml: error: [pack] external must be a boolean`.

```toml
[pack]
external = true
```

[Back to contents](#contents)

### [pack] writable

- Type: boolean.
- Default: false.
- True mounts the release's pack writable at `/`, so every write to a name outside `data:/` goes into the pack. A running executable cannot be changed, so writable forces [[pack] external](#pack-external) to true. Only one copy of the game can run at a time: a second start fails with `error: "<game>.zpk" is in use by another program`. A name a patch holds cannot be written any more, since the patch is in front of the pack. Saving into `data:/` is usually the better choice.
- Errors: `zodiac.toml: error: [pack] writable must be a boolean`.

```toml
[pack]
writable = true
```

[Back to contents](#contents)

### [pack] exclude

- Type: array of strings, glob patterns as in [[build] assets](#build-assets).
- Default: empty.
- Assets that stay plain files next to the executable instead of going into the pack, such as a readme the player should open, or a `.zpk` (which never goes into the pack anyway). Moving a packed asset to `exclude` later needs a full release build, not a patch.
- Errors: `zodiac.toml: error: [pack] exclude "<pattern>" must use / and stay inside the project`.

```toml
[pack]
exclude = ["readme.txt", "manual/**"]
```

[Back to contents](#contents)

## [release] section

Settings of the built executable itself.

[Back to contents](#contents)

### [release] run_as_admin

- Type: boolean.
- Default: false.
- True makes the release ask for administrator rights at every start (Windows' User Account Control prompt). A game that only sometimes needs them can call [restart_as_admin](system.md#restart_as_admin) instead. Read [Elevation and screen readers](system.md#elevation-and-screen-readers) first.
- Errors: `zodiac.toml: error: [release] run_as_admin must be a boolean`.

```toml
[release]
run_as_admin = true
```

[Back to contents](#contents)

## [runtime] section

Settings for running the game while you work on it.

[Back to contents](#contents)

### [runtime] watchdog_ms

- Type: whole number from 0 to 2147483647, in milliseconds.
- Default: 250.
- `zodiac run` warns where a script works for longer than this without waiting, so that the rest of the game stands still: `<file>:<line>: warning: the script ran for more than <n> ms without wait()`. `<n>` is this limit, or up to 1000 times as much for a script that goes on for so long. 0 turns the warning off. What it means and how to fix what it finds: [The warning about a missing wait](loop.md#the-warning-about-a-missing-wait).
- A release has no such warning, whatever this key says.
- Errors: `zodiac.toml: error: [runtime] watchdog_ms must be a whole number from 0 to 2147483647`.

```toml
[runtime]
watchdog_ms = 1000
```

[Back to contents](#contents)

## [workers] section

Scripts that run on threads of their own.

[Back to contents](#contents)

### [workers] scripts

- Type: array of strings, `.zs` files inside the project.
- Default: empty.
- Reserved for worker threads of a later version: the files are checked, but do not run yet.
- Errors: `zodiac.toml: error: worker script "<path>" must be inside the project`; `zodiac.toml: error: worker script "<path>" does not exist`; `zodiac.toml: error: worker script "<path>" must be a .zs file`.

```toml
[workers]
scripts = ["ai.zs"]
```

[Back to contents](#contents)
