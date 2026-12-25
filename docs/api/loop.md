# The game loop

Waiting without freezing the game, with `wait` and `yield`, and side jobs that run next to `main()`, with `coroutine`. Part of the [Zodiac reference](index.md).

## Contents

- [About the game loop](#about-the-game-loop)
- [Waiting](#waiting)
  - [wait](#wait)
  - [yield](#yield)
- [Coroutines](#coroutines)
  - [class coroutine](#class-coroutine)
  - [coroutine constructors](#coroutine-constructors)
  - [coroutine.running](#coroutinerunning)
  - [coroutine.error](#coroutineerror)
  - [coroutine.cancel](#coroutinecancel)
  - [When a coroutine crashes](#when-a-coroutine-crashes)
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

While `main()` waits, Zodiac runs the rest of the game, such as your [coroutines](#coroutines). When nothing is due it sleeps, so waiting uses almost no processor time, and it goes on with your script at the line after the `wait` when the time has come.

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

## Coroutines

A coroutine is a side job: a function that runs next to `main()` and waits on its own. A door that opens after three seconds, footsteps that come nearer or an enemy that thinks twice a second can each be one, and the loop in `main()` stays as it is:

```angelscript
bool door_open = false;
void open_door()
{
wait(30);
door_open = true;
}
void open_door_named(dictionary@ args)
{
wait(10);
args.set("opened", "the " + string(args["name"]) + " door");
}
void main()
{
coroutine c(open_door);
dictionary args = {{"name", "cellar"}};
coroutine d(open_door_named, args);
while(c.running || d.running)
{
wait(5);
}
bool open = door_open; // true
string opened = string(args["opened"]); // "the cellar door"
}
```

- Only one of them runs at any moment. Another one gets its turn only when the running one calls [wait](#wait) or [yield](#yield), or ends. Between two waits nothing changes behind your back, so coroutines can share global variables and objects freely.
- For the same reason, a coroutine that works for a long time without waiting stops everything else, `main()` too.
- A turn begins with `main()`, when its wait is over, and goes on with the coroutines whose waits are over, in the order you started them.
- When `main()` ends, the game ends: every coroutine still running is cancelled, in the order they were started, as [cancel](#coroutinecancel) does it. A job that must be finished first needs a loop like the one above.
- Starting many short coroutines is fine. One that has ended keeps nothing but its [error](#coroutineerror) text.

[Back to contents](#contents)

### class coroutine

```declaration
class coroutine
funcdef void coroutine_function()
funcdef void coroutine_args_function(dictionary@ args)
```

One side job. Pass it on and store it as a handle, `coroutine@`; two handles to one coroutine mean the same job. `coroutine_function` and `coroutine_args_function` are the two kinds of function it can run.

- You need no handle to keep a job going: letting go of the last one does not stop it. `coroutine(play_intro);` alone on a line starts a job and forgets it.
- To keep one in a global variable, declare only the handle there and start the job in `main()`, because no coroutine can start before the game does.

```angelscript
coroutine@ music;
int beats = 0;
void play()
{
while(true)
{
beats++;
wait(10);
}
}
void main()
{
@music = coroutine(play);
wait(35);
music.cancel();
bool played = beats > 0; // true
}
```

[Back to contents](#contents)

### coroutine constructors

```declaration
coroutine@ coroutine(coroutine_function@ func)
coroutine@ coroutine(coroutine_args_function@ func, dictionary@ args)
```

Starts a function as a coroutine. The function does not run inside this call. Its first turn is the next turn of the loop, so the lines after the call run first, up to the next `wait`. (After a `yield` too: `main()` comes first in every turn.)

- Parameters: `func`, a function without parameters and without a result, or one that takes a dictionary; `args`, the dictionary it gets. It is the same dictionary, not a copy: what the coroutine changes in it, you see too. It may be `null`.
- To run a method of an object, write `coroutine_function(object.method)`, or `coroutine_args_function(object.method)` for one that takes a dictionary. The job keeps the object alive while it runs.
- Errors: `the function of the coroutine is null`; `coroutine() cannot be used before main() starts` in the first value of a global variable; `coroutine() cannot be used after main() has ended` in the destructor of an object that goes when the game ends.

```angelscript
class Door
{
string state = "closed";
void open()
{
state = "opening";
wait(10);
state = "open";
}
}
void main()
{
Door door;
coroutine c(coroutine_function(door.open));
string first = door.state; // "closed"
wait(1);
string second = door.state; // "opening"
wait(100);
string third = door.state; // "open"
}
```

[Back to contents](#contents)

### coroutine.running

```declaration
bool coroutine::get_running() const
```

The property `running`: `true` from the start until the coroutine has ended, also before its first turn. Read it as `c.running`. It has ended when its function has returned, when an exception nobody caught stopped it, or when it was cancelled.

```angelscript
void job()
{
wait(10);
}
void main()
{
coroutine c(job);
bool at_first = c.running; // true
wait(100);
bool later = c.running; // false
}
```

[Back to contents](#contents)

### coroutine.error

```declaration
string coroutine::get_error() const
```

The property `error`: the text of the exception that ended the coroutine. It is empty while the coroutine runs, and when it returned or was cancelled. An exception with an empty text gives `unknown exception`, so an ended coroutine whose `error` is empty did not crash. That also holds when a coroutine crashes and the destructor of one of its objects cancels it as it is cleaned up: `error` says how it crashed.

```angelscript
void load_map()
{
wait(5);
throw("the map is damaged");
}
void main()
{
coroutine c(load_map);
while(c.running)
{
wait(5);
}
string reason = c.error; // "the map is damaged"
}
```

[Back to contents](#contents)

### coroutine.cancel

```declaration
void coroutine::cancel()
```

Stops the coroutine where it waits. It never runs again, and its local variables and objects go as when a function ends, before `cancel` returns.

- Cancelling a coroutine that has already ended does nothing. One that has not had its first turn yet never runs at all.
- A coroutine may cancel itself, through a handle to itself. It stops at that call: apart from the destructors of its objects, nothing else of it runs, and `try` cannot catch it. When a destructor makes the call, the coroutine stops once the cleaning up it belongs to is done, before a `catch` block would begin.
- When an exception is what runs that destructor, it depends on whether a `try` around it would have caught the exception. If so, the coroutine just ends as cancelled, and `error` stays empty. If not, the coroutine has crashed: the exception is reported and `error` holds its text.
- The destructors of its objects run during the call. They may start and cancel other coroutines (the objects of one they cancel go a moment later, still during the first `cancel`), but they cannot wait; see [Where waiting is impossible](#where-waiting-is-impossible).

```angelscript
int steps = 0;
void walk()
{
while(true)
{
steps++;
wait(10);
}
}
void main()
{
coroutine c(walk);
wait(35);
c.cancel();
int before = steps;
wait(50);
bool stopped = steps == before; // true
bool running = c.running; // false
}
```

[Back to contents](#contents)

### When a coroutine crashes

An exception nobody catches ends only the coroutine it happens in. `main()` and the other coroutines go on. The error is reported at that moment, with its file, its line and the functions that led there, whether or not your script ever looks at [error](#coroutineerror). So a job you started and forgot cannot fail without a trace. Reading the first line of an empty file might give:

```text
main.zs:5: runtime error: index out of range
  at load_map (main.zs:5)
```

[zodiac run](command-line.md#zodiac-run) counts it as an error of the run and shows it again when the game has ended. The exit code is still the one of `main()`.

An exception nobody catches in `main()` ends the game; see [About exceptions](exceptions.md#about-exceptions).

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
