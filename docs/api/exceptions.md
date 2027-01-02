# Exceptions

Throwing your own script exceptions, and reading the text of the one you caught. Every error this reference lists under "Errors" is such an exception. Part of the [Zodiac reference](index.md).

## Contents

- [About exceptions](#about-exceptions)
- [Exception functions](#exception-functions)
  - [throw](#throw)
  - [exception_info](#exception_info)
  - [getExceptionInfo](#getexceptioninfo)

## About exceptions

A function that fails throws a script exception with a one-line text. Catch it with `try` and `catch`, and read the text with [exception_info](#exception_info) inside the `catch` block:

```angelscript
void main()
{
array<int> empty_list;
try
{
empty_list.remove_last();
}
catch
{
string reason = exception_info(); // "index out of range"
}
}
```

When a `catch` block begins, the variables of the `try` block are gone: their objects are destroyed, unless something elsewhere still holds one. Objects that Zodiac has to look for, such as those that hold each other in a ring, go a little later; see [When objects go](loop.md#when-objects-go). The variables declared before the `try` block and the function's parameters stay as they are.

[exit](loop.md#exit) is no exception: `try` cannot catch it, and no `catch` block begins because of it.

An exception nobody catches ends `main()`. The game then reports `<script>:<line>: runtime error: <text>`, followed by one line per function on the call stack, `  at <function> (<script>:<line>)`, and exits with code 1. When a class's constructor throws while Zodiac creates an array with a length, as in `array<Enemy> enemies(2)`, the first line names only the main script, without a line number, and the call stack below it shows where the array was created. That call stack then begins with the line `  at $fact`, which names no place in your script: it is Zodiac's own step that makes the object. The line below it is the one to look at. A release built with `[build] strip_debug_info` cannot name lines: it reports ` (line unknown)` after the text.

In a [coroutine](loop.md#when-a-coroutine-crashes), an exception nobody catches is reported in the same way, but ends only that coroutine; the game goes on.

An exception nobody catches while a global variable gets its first value stops the game before `main()` starts. The report is `<script>:<line>:<column>: error: Failed to initialize global variable '<name>'`, then `<script>:<line>: runtime error: <text>` with the line that threw. When the constructor of `Enemy` throws while Zodiac creates an array's objects, the text is `An exception occurred in a nested call` and the line is not the constructor's: for an array created with a length, as in `array<Enemy> enemies(2)`, it is the variable's own line, and for `enemies.resize(2)` it is the line of that call.

[Back to contents](#contents)

## Exception functions

Throwing and reading exceptions.

[Back to contents](#contents)

### throw

```declaration
void throw(const string&in)
```

Throws a script exception with your own text. Code after it does not run; the nearest `catch` gets it.

- Parameters: the text of the exception.

```angelscript
int parse_level(const string&in text)
{
if(!text.is_digits())
{
throw("the level must be a whole number");
}
return int(text.to_int());
}
void main()
{
int level = 1;
try
{
level = parse_level("two");
}
catch
{
string reason = exception_info(); // "the level must be a whole number"
}
}
```

[Back to contents](#contents)

### exception_info

```declaration
string exception_info()
```

The text of the exception being handled. Call it inside a `catch` block.

- Returns: the text, or `""` when there is none.

```angelscript
void main()
{
dictionary settings;
const dictionary@ fixed = settings;
try
{
int64 volume = int64(fixed["volume"]);
}
catch
{
string reason = exception_info(); // "key \"volume\" not found"
}
}
```

[Back to contents](#contents)

### getExceptionInfo

```declaration
string getExceptionInfo()
```

Another name for [exception_info](#exception_info), kept for scripts written for AngelScript's sample add-ons.

- Returns: the same text as `exception_info()`.

```angelscript
void main()
{
try
{
throw("old style");
}
catch
{
string reason = getExceptionInfo(); // "old style"
}
}
```

[Back to contents](#contents)
