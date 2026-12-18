# Random numbers

Random integers, decimals and coin flips; `random_generator` for sequences you can repeat from a seed; and `random_choice` for picking an element of an array. Part of the [Zodiac reference](index.md).

## Contents

- [About random numbers](#about-random-numbers)
- [The global random functions](#the-global-random-functions)
  - [random](#random)
  - [random_float](#random_float)
  - [random_bool](#random_bool)
  - [random_choice](#random_choice)
- [random_generator](#random_generator)
  - [class random_generator](#class-random_generator)
  - [random_generator factories](#random_generator-factories)
  - [random_generator assignment](#random_generator-assignment)
  - [random_generator.seed](#random_generatorseed)
  - [random_generator.random](#random_generatorrandom)
  - [random_generator.random_float](#random_generatorrandom_float)
  - [random_generator.random_bool](#random_generatorrandom_bool)

## About random numbers

Every random number comes from the `xoshiro256**` generator, which is fast and statistically sound, but not secret: never use it for passwords or keys.

The global functions use a generator of the calling thread, seeded from the operating system's random source the first time the thread uses it, so every run of a game differs. A `random_generator` you seed yourself gives the same sequence for the same seed on every system and in every run, for level layouts that must repeat or for replays.

Integers are drawn without bias: every value of a range is equally likely.

[Back to contents](#contents)

## The global random functions

These use the calling thread's generator.

[Back to contents](#contents)

### random

```declaration
int random(int min, int max)
```

A random integer from `min` to `max`, both included. When `min` is greater than `max`, the two are swapped.

- Parameters: `min` and `max`, the bounds.
- Returns: the number.

```angelscript
void main()
{
int die = random(1, 6);
int same = random(6, 1); // also 1 to 6
}
```

[Back to contents](#contents)

### random_float

```declaration
double random_float()
double random_float(double min, double max)
```

A random decimal number. Without bounds it is from 0 up to, but not including, 1. With bounds it is from `min` up to, but not including, `max`; the bounds are swapped when `min` is greater than `max`.

- Parameters: `min` and `max`, the bounds.
- Returns: the number. Equal bounds give `min`. A `NaN` bound gives `NaN`, and so does an infinite bound unless both bounds are equal.

```angelscript
void main()
{
double chance = random_float(); // 0 up to 1
double pitch = random_float(0.9, 1.1); // 0.9 up to 1.1
}
```

[Back to contents](#contents)

### random_bool

```declaration
bool random_bool()
```

True or false, each half the time.

- Returns: the coin flip.

```angelscript
void main()
{
string side = random_bool() ? "left" : "right";
}
```

[Back to contents](#contents)

### random_choice

```declaration
const T& array<T>::random_choice() const
const T& array<T>::random_choice(random_generator&inout generator) const
```

A random element of an array, every element equally likely. Without an argument it uses the calling thread's generator; with one, the given [random_generator](#random_generator).

- Parameters: `generator`, the generator to draw from.
- Returns: the element (read-only).
- Errors: `random_choice on an empty array`.

```angelscript
void main()
{
array<string> footsteps = {"step1.ogg", "step2.ogg", "step3.ogg"};
string next_step = footsteps.random_choice();
random_generator level(7);
string fixed = footsteps.random_choice(level);
}
```

[Back to contents](#contents)

## random_generator

A generator of its own, for sequences you can repeat.

[Back to contents](#contents)

### class random_generator

```declaration
class random_generator
```

A random number generator with its own state. It behaves like a value: `=` copies its state, and the copy goes on with the same numbers as the original. A generator belongs to one thread at a time.

```angelscript
void main()
{
random_generator dice(2024);
int first_roll = dice.random(1, 6);
random_generator replay(2024);
bool same = replay.random(1, 6) == first_roll; // true
}
```

[Back to contents](#contents)

### random_generator factories

```declaration
random_generator@ random_generator()
random_generator@ random_generator(uint64 seed)
random_generator@ random_generator(const random_generator&in other)
```

Make a generator: seeded from the operating system's random source, from a seed, or as a copy of another generator's state.

- Parameters:
  - `seed`: any number; each seed gives its own sequence.
  - `other`: the generator to copy.
- Returns: the generator.
- Errors: `out of memory`.

```angelscript
void main()
{
random_generator anything;
random_generator seeded(42);
random_generator copy(seeded);
}
```

[Back to contents](#contents)

### random_generator assignment

```declaration
random_generator& random_generator::opAssign(const random_generator&in other)
```

`a = b` copies the state of `b` into `a`: both then give the same numbers. Use it to save a generator and go back to it later.

- Parameters: `other`, the generator to copy.
- Returns: the generator itself.

```angelscript
void main()
{
random_generator world(99);
random_generator saved;
saved = world;
int a = world.random(1, 100);
int b = saved.random(1, 100); // the same as a
}
```

[Back to contents](#contents)

### random_generator.seed

```declaration
void random_generator::seed(uint64 value)
```

Restarts the generator from a seed, as `random_generator(value)` would make it.

- Parameters: `value`, the seed.

```angelscript
void main()
{
random_generator maze;
maze.seed(12345);
int first = maze.random(0, 9);
maze.seed(12345);
bool again = maze.random(0, 9) == first; // true
}
```

[Back to contents](#contents)

### random_generator.random

```declaration
int random_generator::random(int min, int max)
```

A random integer from `min` to `max`, both included, as [random](#random) gives it.

- Parameters: `min` and `max`, the bounds.
- Returns: the number.

```angelscript
void main()
{
random_generator loot(5);
int gold = loot.random(10, 50);
}
```

[Back to contents](#contents)

### random_generator.random_float

```declaration
double random_generator::random_float()
double random_generator::random_float(double min, double max)
```

A random decimal number, as [random_float](#random_float) gives it.

- Parameters: `min` and `max`, the bounds.
- Returns: the number.

```angelscript
void main()
{
random_generator weather(3);
double rain = weather.random_float();
double wind = weather.random_float(0, 30);
}
```

[Back to contents](#contents)

### random_generator.random_bool

```declaration
bool random_generator::random_bool()
```

True or false, each half the time.

- Returns: the coin flip.

```angelscript
void main()
{
random_generator coin(1);
bool heads = coin.random_bool();
}
```

[Back to contents](#contents)
