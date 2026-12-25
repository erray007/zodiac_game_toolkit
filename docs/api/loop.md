# The game loop

Waiting without freezing the game, with `wait` and `yield`. Part of the [Zodiac reference](index.md).

## Contents

- [About the game loop](#about-the-game-loop)
- [Waiting](#waiting)
  - [wait](#wait)
  - [yield](#yield)
- [Where waiting is impossible](#where-waiting-is-impossible)

## About the game loop

A game is a loop that never stops on its own: it looks at what has changed, reacts, waits a moment and starts again. You write that loop yourself, in `main()`, with a [wait](#wait) in it:

```angelscript
void main()
{
int steps = 0;
while(true)
{
wait(5);
steps++;
if(steps == 20)
{
break;
}
}
}
```

While your script waits, Zodiac runs the rest of the game: it sleeps until something is due, so the wait uses almost no processor time, and it goes on with your script at the line after the `wait` when the time has come.

Loops can be nested. A menu can have a `while(true)` loop of its own, with its own `wait(5)`, in a function the game's loop calls; when the menu returns, the game's loop goes on.

- Put `wait(5)` in every loop that runs until something happens. That is 200 passes a second at most, faster than anyone can notice, and the processor rests in between.
- A loop without any `wait` that never ends stops the whole game: nothing else can run until your script waits or ends.
- A script that never waits simply runs from start to end.

[Back to contents](#contents)

## Waiting

The two functions that give the rest of the game its turn.

[Back to contents](#contents)

### wait

```declaration
void wait(int ms)
```

Waits for a number of milliseconds; the rest of the game goes on meanwhile. Your script continues after the call.

- Parameters: `ms`, how long to wait. The time counts from the call. 0 or less does not wait: it is the same as [yield](#yield).
- A wait never ends early. It may end a little late: well under a millisecond when the computer has nothing else to do, longer when it is busy or when another part of the game is still working. Windows 10 before version 1803 has only a coarser timer, which moves in steps of about 15.6 milliseconds, so a wait there may end up to about that much late. For things that must keep an exact pace, measure the time that has really passed with [ticks](time.md#ticks) or a [timer](time.md#timer).
- The time goes on while the computer sleeps: a wait whose time ran out meanwhile ends within a second of waking up.
- Errors: `wait() cannot be used inside a callback called by native code` and `wait() cannot be used before main() starts`; see [Where waiting is impossible](#where-waiting-is-impossible).

```angelscript
void main()
{
int64 start = ticks();
wait(50);
int64 passed = ticks() - start; // 50 or a little more
}
```

[Back to contents](#contents)

### yield

```declaration
void yield()
```

Lets the rest of the game have its turn and goes on as soon as possible, without any pause. It is the same as `wait(0)`.

- A loop that only yields keeps one processor core fully busy, because it asks to run again at once, every time. That drains a laptop's battery and makes its fan loud. In a game loop use `wait(5)` instead.
- `yield` is for long work: call it now and then in a loop that calculates for a long time, so that the game does not stand still meanwhile.
- Errors: `yield() cannot be used inside a callback called by native code` and `yield() cannot be used before main() starts`; see [Where waiting is impossible](#where-waiting-is-impossible).

```angelscript
void main()
{
double sum = 0;
for(int i = 1; i <= 10000; i++)
{
sum += sqrt(i);
if(i % 1000 == 0)
{
yield();
}
}
}
```

[Back to contents](#contents)

## Where waiting is impossible

In two places a script cannot wait. `wait` and `yield` throw an exception there, which you can catch, and nothing waits.

`wait() cannot be used inside a callback called by native code`, or the same with `yield()`: Zodiac itself is calling your function and needs its answer before it can go on. For example, this is so in the compare function you give to an array's `sort`, in a class's `opEquals` or `opCmp` when an array's `find` or `sort` calls it, and in a class's destructor. Do the waiting before or after.

Sometimes the text you catch is `An exception occurred in a nested call` instead, although the reason is the same. That happens when Zodiac creates or copies objects of your class and its constructor, its copy constructor or its `opAssign` waits, for example with `array<Enemy> enemies(2)`, `resize`, `insert_last` or an assignment from one array to another. Creating a single object yourself, as in `Enemy enemy;`, is no such place: its constructor may wait.

```angelscript
bool smaller(const int&in a, const int&in b)
{
wait(5);
return a < b;
}
void main()
{
array<int> numbers = {3, 1, 2};
try
{
numbers.sort(smaller);
}
catch
{
string reason = exception_info(); // "wait() cannot be used inside a callback called by native code"
}
}
```

`wait() cannot be used before main() starts`, or the same with `yield()`: a global variable's first value is worked out before the game begins, and `zodiac build` works it out too. When nothing catches the exception, the game does not start, and the report names the variable and then the reason:

```text
main.zs:6:5: error: Failed to initialize global variable 'lives'
main.zs:3: runtime error: wait() cannot be used before main() starts
```

Give the variable a simple value and do the rest at the start of `main()`.

[Back to contents](#contents)
