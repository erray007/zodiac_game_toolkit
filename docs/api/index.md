# Zodiac reference

The reference of Zodiac, the game kit for blind developers: the script functions and types every game has, the `zodiac` command, the project file, releases and patches, and the plugin interface. Every page is plain text with headings and lists: in NVDA, press H to move between headings, or Insert+F7 to list the headings and links of a page.

## Contents

- [Pages](#pages)
- [How to read this reference](#how-to-read-this-reference)
- [Getting started](#getting-started)

## Pages

The script library:

- [string](string.md): the text type, its methods, `join` and `format`.
- [array](array.md): `array<T>`, lists of values: indexing, growing, searching, sorting and slicing.
- [dictionary](dictionary.md): string keys to values of any type, kept in order, with saving as text.
- [Classes](classes.md): the order in which the members of an object are made, with and without a base class, and how to avoid making one twice.
- [Maths](math.md): `abs`, `min`, `max`, `clamp`, rounding, powers, logarithms, trigonometry and constants.
- [Random numbers](random.md): `random`, `random_float`, `random_bool`, `random_choice` and seeded `random_generator`.
- [Time](time.md): `ticks`, the `timer` stopwatch, and calendar dates with `date_time`.
- [The game loop](loop.md): waiting without freezing the game, with `wait` and `yield`, side jobs next to `main()`, with `coroutine`, ending the game, with `exit`, and saving on the way out, with `on_exit`.
- [The window](window.md): opening the game's window with `show_window`, closing on request, and the clipboard.
- [The keyboard](keyboard.md): `key_pressed`, `key_repeating`, `key_released` and `key_down`, typed text with `get_characters`, and the names of the keys.
- [Files](files.md): the virtual file system, paths, the data folder, host paths, the `file` object and the file helpers.
- [Packs](packs.md): encrypted packs of files, mounting them, writable and read-only packs, deletion markers.
- [Administrator rights](system.md): `is_admin` and `restart_as_admin`.
- [Exceptions](exceptions.md): `throw`, `exception_info` and what an uncaught exception reports.
- [The example module](example-module.md): the module the kit ships, `example_echo`, `example_add` and `example_print`.

The kit:

- [The zodiac command](command-line.md): every command and option, with its output and error texts.
- [zodiac.toml](project-file.md): every section and key of the project file.
- [Releases and patches](releases.md): what a release holds, the `.zodiac` folder and its backup, and shipping patches.
- [Plugins](plugins.md): writing modules in C or C++ with `plugin.h` and `plugin.hpp`, and reading game files from a module.

[Back to contents](#contents)

## How to read this reference

Each function, method, property and type has a heading of its own, named the way you call it: `string.find` is the method `find` of a string, `file.size` the property `size` of a file, and `random_float` a global function.

Under each heading:

- A block with the exact AngelScript declaration, as the engine itself writes it. `Type::name` is a method of `Type`, `const string&in` is a string passed in by reference, and `= value` gives a parameter's default. Overloads share a heading.
- A property is declared as its accessor, `get_size()`; you write `f.size`.
- An operator is declared as its method: `opAdd` is `+`, `opEquals` is `==`, `opCmp` the `<` family, `opIndex` is `[]`, `opAssign` is `=`. An initializer list is written `array<T> = { repeat T }`: an array may be written as a list of values in braces.
- What it does, its parameters, what it returns, and its errors.
- An example: a complete script you can save as a `.zs` file and run with `zodiac run`. The core has no output function, so examples keep results in variables, and comments give their values.

"Errors" are script exceptions with the exact text shown. Catch them with `try` and `catch`, and read the text with `exception_info()`; see [Exceptions](exceptions.md). `<path>` and similar words in a text stand for the actual value.

A test of the kit checks this reference against the kit on every change: every declaration the scripts can use is documented here, every declaration here exists, and every example compiles and runs.

[Back to contents](#contents)

## Getting started

```text
zodiac new mygame
zodiac run mygame
zodiac build mygame --no-window
```

`zodiac new` makes a project folder with `zodiac.toml` and `main.zs`; `zodiac run` runs it while you work; `zodiac build` makes the release in `mygame/release`. See [The zodiac command](command-line.md) and [zodiac.toml](project-file.md).

[Back to contents](#contents)
