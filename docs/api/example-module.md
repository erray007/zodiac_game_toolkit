# The example module

The kit ships one module, `example`: a small template for module authors, whose source is `modules/example/example.cpp` in the Zodiac source. A game that lists it in `zodiac.toml` gets three functions. Part of the [Zodiac reference](index.md).

## Contents

- [Using the example module](#using-the-example-module)
- [Example module functions](#example-module-functions)
  - [example_echo](#example_echo)
  - [example_add](#example_add)
  - [example_print](#example_print)

## Using the example module

List the module under [`[modules] static` or `dynamic`](project-file.md#modules-section) in the game's `zodiac.toml`:

```toml
[modules]
static = ["example"]
dynamic = []
```

A lone script without a `zodiac.toml` gets the core only, so it cannot call these functions. To write a module of your own, see [Plugins](plugins.md).

[Back to contents](#contents)

## Example module functions

The functions the module registers.

[Back to contents](#contents)

### example_echo

```declaration
string example_echo(const string&in)
```

Returns its argument unchanged: a function written with the C++ helper of [plugin.hpp](plugins.md#the-c-helper-layer).

- Parameters: any text.
- Returns: the same text.

```angelscript
void main()
{
string same = example_echo("merhaba"); // "merhaba"
}
```

[Back to contents](#contents)

### example_add

```declaration
int example_add(int, int)
```

Adds two integers, wrapping around on overflow: a native function registered with `register_native_function`, the fastest kind of call.

- Parameters: the two numbers.
- Returns: their sum.

```angelscript
void main()
{
int sum = example_add(2, 3); // 5
}
```

[Back to contents](#contents)

### example_print

```declaration
void example_print(const string&in)
```

Writes the text and a line break to standard output, the console the game was started from.

- Parameters: the text.

```angelscript
void main()
{
example_print("Hello from the example module");
}
```

[Back to contents](#contents)
