# The game loop

Waiting without freezing the game, with `wait` and `yield`, side jobs that run next to `main()`, with `coroutine`, ending the game from anywhere, with `exit`, and saving on the way out, with `on_exit`. Part of the [Zodiac reference](index.md).

## Contents

- [About the game loop](#about-the-game-loop)
- [The warning about a missing wait](#the-warning-about-a-missing-wait)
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
- [When objects go](#when-objects-go)
- [Ending the game](#ending-the-game)
  - [exit](#exit)
  - [Saving at the end with on_exit](#saving-at-the-end-with-on_exit)
  - [When a game is stopped from outside](#when-a-game-is-stopped-from-outside)
  - [The exit code of a game](#the-exit-code-of-a-game)
  - [What happens at the end of a game](#what-happens-at-the-end-of-a-game)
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
- A loop without any `wait` that never ends stops the whole game: nothing else can run until your script waits or ends. `zodiac run` tells you where it is; see [The warning about a missing wait](#the-warning-about-a-missing-wait).
- A script that never waits simply runs from start to end.

[Back to contents](#contents)

## The warning about a missing wait

While your script works, everything else stands still: no other coroutine runs, and no key reaches the game. When that lasts for more than a quarter of a second in `zodiac run`, a warning names the file and the line to look at:

```text
main.zs:14: warning: the script ran for more than 250 ms without wait()
```

The line is where the loop begins that your script is in. When that loop calls a function with a loop of its own, the outer one is named, because that is where a `wait` belongs. When there is no loop, it is the line your script is at.

It comes while the script is still working, so you also find a loop that never ends. It only tells you: nothing is stopped, and your script does exactly what it would do without it.

What to do about it:

- The loop runs until something happens, and has no `wait` in it, or one it never comes to, for example behind a `continue`. Put `wait(5)` into it.
- The loop ends by itself, but takes long, such as a long calculation or the loading of many files: call [yield](#yield) in it now and then, so that the game goes on meanwhile.
- The loop ends by itself and is a short one: something around it calls it again and again without a `wait`, and one round of that takes long. Look at the functions that call it, for the loop that has no `wait`. If that one never ends, a second warning with a longer time usually names it.
- One single call that takes long, such as one that reads a very large file: the warning comes once the call is done, and names the line your script goes on at. So look at the lines before it, too, above all when the line it names is a `wait`. Load such things at the start, or in smaller parts.
- The work is short enough for you, for example while the game starts and nothing can be heard yet: ignore the warning, or change the limit with [`[runtime] watchdog_ms`](project-file.md#runtime-watchdog_ms) in `zodiac.toml`. 0 turns the warning off.

Good to know:

- A loop that never ends gives up to three lines: after about a quarter of a second, 3 seconds and 30 seconds. Something that is only slow is named once for each of these times it reaches, not in every turn.
- When the lines differ, trust the one with the longest time, because Zodiac has watched for longest then. It is the loop without a `wait` or, when a single round of that loop takes longer than about 5 ms for the first line, 35 ms for the second or 200 ms for the third, a line inside it.
- The time counts anew after every `wait` and `yield`, and for `main()` and each coroutine separately.
- The first values of global variables, [on_exit](#saving-at-the-end-with-on_exit) and the cleaning up at the end of the game cannot wait and are not watched.
- A release never gives this warning; nothing of it is in there.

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
- When `main()` ends, or your script calls [exit](#exit), the game ends: every coroutine still running is cancelled, in the order they were started, as [cancel](#coroutinecancel) does it. A job that must be finished first needs a loop like the one above.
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
- Errors: `the function of the coroutine is null`; `coroutine() cannot be used before main() starts` in the first value of a global variable; `coroutine() cannot be used after main() has ended` in the destructor of an object that goes once `main()` has returned or [exit](#exit) was called.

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

Stops the coroutine where it waits. It never runs again, and its local variables and objects go as when a function ends, before `cancel` returns. Objects that Zodiac has to look for go a little later; see [When objects go](#when-objects-go).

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

[zodiac run](command-line.md#zodiac-run) counts it as an error of the run and shows it again when the game has ended. It does not change the [exit code](#the-exit-code-of-a-game).

An exception nobody catches in `main()` ends the game; see [About exceptions](exceptions.md#about-exceptions).

[Back to contents](#contents)

## When objects go

An object goes when nothing in your game refers to it any more, and its destructor runs then. You never have to free anything, and a game that runs for days does not use more and more memory because of objects it no longer uses.

Most objects go at once: at the end of the function whose variable held the object, or when you put something else into its last handle. This is so for every class that only has members such as numbers, strings and arrays of them.

Other objects can hold each other in a ring. If a player has a handle to its enemy and the enemy has one to the player, each keeps the other, even when the rest of your game has forgotten both. Zodiac looks for such rings while your game waits, and lets them go:

- Every object that could be part of a ring goes this way, also when it is not in one. Its class has a member that can lead back to it: a handle to its own class or to another class that is not `final`, an array of such handles, or a `dictionary`.
- A `dictionary` in a variable goes this way too, with what only it holds.

When they go:

- An object of this kind that is in no ring and was made not long ago usually goes in the next moment in which your game waits.
- A ring, or an object that has been there for a while, usually goes within a second or two. In a game with many thousands of such objects it can take longer, up to about a minute.
- Zodiac uses the time in which your game has nothing to do, so your waits end on time. In a loop that never has such time, it takes up to a fifth of the time for this, and only while there is something to look for.
- During one long wait in which no part of your script runs, Zodiac does not begin to look for rings. It goes on once something runs again.
- A script that never waits is taken care of as well, while it makes new objects.

How much memory they can take until then:

- Zodiac looks sooner when many such objects have been added, or when your objects, arrays, strings and dictionaries have grown by many megabytes.
- Until then, some thousands of forgotten objects or some tens of megabytes can still be there. In a game that uses much memory, it can be about as much again as it uses, or one and a half times as much if it never waits.
- With 100 000 objects in use it can be 100 megabytes and more, and if millions of handles are in use as well, a few hundred.
- To let large data go at once, hold it with a handle, such as `array<uint8>@ picture`, and set that to `null`. `clear` is not enough, as it keeps the memory.

When their destructors make new objects:

- When a destructor makes such objects, they count as well. If each enemy makes 20 sparks as it dies, there can be 21 times as many forgotten objects as without them, for a while.
- So make few of them in a destructor, and none that go on making others of their kind without an end: those never run out.
- The same goes for large arrays, because the destructors of many objects may run at about the same time: of about half as many as are in use, of about as many as are in use if your game never has idle time, or of a thousand if that is more. A megabyte from each of a thousand is a gigabyte.
- While your destructors go on making so much, Zodiac looks for forgotten objects sooner, so this happens mostly the first time.

In which order they go, and what a destructor can keep:

- An object goes before the ones that only it holds. In a ring, any object may go first, so in its destructor the others may already have run theirs.
- A destructor may keep something that its object holds: a dying enemy can put the item it carries into a global array. The item stays whole, with everything it holds, and its destructor runs once you no longer use it.
- If the item is in a ring with the enemy, for example because it has a handle to its owner, its destructor may already have run before the enemy's. It stays whole then too, but its destructor does not run a second time. In rare cases this happens to other items as well, when many destructors keep something and soon let it go again.
- The same goes for an object that keeps itself from inside its own destructor: it stays whole, but its destructor has run and does not run again. Better do not rely on this.
- Arrays are different. When an array goes and takes its objects with it, the destructor of one of them can keep the array, but it is empty from then on, except for what destructors put into it. If the array and the object are in a ring, the array stays whole. It also keeps its other objects when only that one object was taken out of it, for example with `remove_at`.
- The object in a global variable goes before its members, and those go from the last one declared to the first. When the destructor of a member uses that variable, a string, array or object declared after the member is gone already, and using it gives the exception `Null pointer access`. Numbers are still there. What it puts into a handle declared after the member goes right after the members.
- If the destructor of a member keeps the object that it is in, the object stays, but without its members: only its numbers are as they were. Zodiac prints an error about an object that is `being resurrected illegally` then.
- When each destructor in a line of objects keeps the next one for a moment, the line goes one object at a time, so a long line takes long.

What their destructors can do:

- They run between two turns, or when your script makes a new object of this kind.
- They may start and cancel coroutines and call [exit](#exit), but they cannot wait.
- While a destructor runs, the rest of the game stands still, so keep it short.
- The objects that are left when the game ends go then, and [their destructors run](#what-happens-at-the-end-of-a-game).

When a turn can take longer because of them:

- The work is done in small pieces, but the handles of one array are one piece, and so are all entries of one `dictionary`, also when they are only numbers. With 100 000 of them in a single one, a turn or the making of an object can now and then take some milliseconds longer.
- The same goes for the list Zodiac keeps of these objects, which it has to move when it becomes too long: with a million objects in use, a turn can take some tens of milliseconds longer, a few times while their number grows.
- A game with more to do than it has time for can stand still for a moment when many objects die whose destructors make others. Zodiac then has no idle time for them, so the making of one object may have to wait for tens of thousands of destructors.
- With 100 000 objects in use, single turns took 100 to 200 milliseconds when each destructor made up to five objects, and up to a second when it made twenty. Without destructors that make objects it was about five milliseconds. So make few objects in a destructor, or make them in your game loop instead.

When something has to happen at a certain moment, such as saving, do it in a function that you call yourself instead of in the destructor of such an object. You can also end a ring yourself when you no longer need it, by setting one of its handles to `null`. Then nothing has to look for it, and its objects usually go sooner:

```angelscript
class Player
{
Player@ enemy;
int points = 0;
}
void fight()
{
Player hero;
Player villain;
@hero.enemy = villain;
@villain.enemy = hero;
// The two hold each other. This ends it, and nothing has to look for a ring.
@hero.enemy = null;
}
void main()
{
for(int i = 0; i < 100; i++)
{
fight();
wait(5);
}
}
```

An exception in a constructor can leave an object without some of its members. When a string, an array or another object is among the missing ones, the destructor does not run, as it could not use it. When only numbers and handles are missing, the destructor does run, and finds `0` and `null` in them. For a class with a base class, each of the two destructors runs or does not run by this rule, for all members its class has, the inherited ones included. If the constructor has stored a handle to the object somewhere, the object can still be used, but using a missing string, array or other object in it, also by copying the object, throws `Null pointer access`. So does comparing such a member with `null`, as in `o.items is null` for an array: `is null` tells you something only about members that are handles. A method that is called while the object is made, and uses such a member before it is there, gets the same exception; [Classes](classes.md#the-order-in-which-members-are-made) tells the order in which members are made.

[Back to contents](#contents)

## Ending the game

A game ends when `main()` returns. With [exit](#exit) you can end it from anywhere else, for example from the one place that asks "Do you want to quit?", however deep in your menus that is. What must be done however the game ends, such as saving, goes into [on_exit](#saving-at-the-end-with-on_exit).

[Back to contents](#contents)

### exit

```declaration
void exit(int code = 0)
```

Ends the game at once. The call never returns: nothing after it runs, in this function or in the ones that called it.

- Parameters: `code`, the game's [exit code](#the-exit-code-of-a-game), 0 when you leave it out. 0 says that all went well.
- It works everywhere while the game runs: in `main()`, in a function called deep inside others, in a [coroutine](#coroutines), in the compare function you give to an array's `sort`, and in a destructor.
- `try` cannot catch it, and no `catch` block begins because of it. The coroutines get no further turn either. Only the destructors of your objects and your [on_exit](#saving-at-the-end-with-on_exit) still run; see [What happens at the end of a game](#what-happens-at-the-end-of-a-game).
- Errors: `exit() cannot be used before main() starts` in the first value of a global variable. It is an exception like any other there, and the game does not end by the call.

```angelscript
void quit_game()
{
exit();
}
void menu(string choice)
{
if(choice == "quit")
{
quit_game();
}
}
void main()
{
while(true)
{
wait(5);
menu("quit");
}
}
```

From a coroutine, with a code of your own, while `main()` waits:

```angelscript
void time_limit()
{
wait(20);
exit(3);
}
void main()
{
coroutine(time_limit);
while(true)
{
wait(5);
}
}
```

[Back to contents](#contents)

### Saving at the end with on_exit

If your script has a function `void on_exit()`, Zodiac calls it once when the game ends. It is the one place for what must be done however that happens, such as saving:

```angelscript
int level = 1;
bool loaded = false;
void on_exit()
{
if(loaded)
{
write_file("data:/save.txt", "" + level);
}
}
void main()
{
if(file_exists("data:/save.txt"))
{
level = int(read_file("data:/save.txt").to_int());
}
loaded = true;
level++;
wait(20);
exit();
}
```

The variable `loaded` protects the old save: if the game ends before `main()` has read it, `level` is still 1, and that must not be saved.

You never call `on_exit` yourself, and you do not have to write one. It runs:

- when `main()` returns;
- after [exit](#exit), wherever that was called;
- after an exception nobody caught has ended `main()`; the error is reported first;
- when the game is [stopped from outside](#when-a-game-is-stopped-from-outside), for example with Ctrl+C.

It can use:

- your global variables, which are all still there. So keep what you want to save in global variables. The local variables of `main()` are gone by then, and so are the [coroutines](#coroutines);
- [files](files.md), the functions of your modules, and the [window and the clipboard](window.md) if the window is open.

It cannot use:

- [wait](#wait) and [yield](#yield): `wait() cannot be used in on_exit()`;
- a new [coroutine](#coroutines): `coroutine() cannot be used after main() has ended`.

Some more things to know:

- Keep it short. Whoever stopped the game is waiting for it, and the system may lose patience: Windows gives a game a few seconds when it shuts down.
- An exception nobody catches in it is reported like one in `main()`, and `exit` in it ends only `on_exit`. Neither changes the [exit code](#the-exit-code-of-a-game).
- After a crash of `main()` or a stop from outside, your global variables can be half changed, because either can come between any two statements. A stop can even come before `main()` has loaded the save. If that could spoil a good save, keep a global variable such as `bool loaded` or `bool in_battle` and look at it before you save.
- It must be written exactly as `void on_exit()`, outside every class and namespace. A global `on_exit` with a result or with parameters alone is an error, so you notice before a save is lost: `main.zs:5:1: error: on_exit() must be declared as "void on_exit()"`. Methods of that name are yours to use as you like.
- It does not run when the game never began: when the script does not compile, when an exception stops the first value of a global variable, or when a stop from outside comes before `main()` has begun.

`on_exit` cannot run when the game has no chance to do anything any more:

- when the power goes or the whole system crashes;
- when the game is ended by force: with "End task" in the Windows Task Manager, or with the signal SIGKILL (`kill -9`) on Linux;
- when someone stops the game a second time while it is still ending;
- when Zodiac itself or a module crashes.

So in a long game, save now and then as well, for example at every new level or every few minutes. Then a power cut costs the player minutes and not hours.

[Back to contents](#contents)

### When a game is stopped from outside

A game can be asked to end by someone who does not use its window or its menu. It then ends as if your script had called [exit](#exit) where it is just now: a [wait](#wait) ends at once, a loop stops, also one that never waits, no `catch` block takes it, your destructors run, and so does [on_exit](#saving-at-the-end-with-on_exit). You have to do nothing for it.

- On Linux the signals SIGTERM, SIGINT and SIGHUP do this. They come from `kill`, from a service manager that stops a game server, from Ctrl+C in the terminal, and when the terminal is closed.
- On Linux the game is also stopped when it writes to a program that is gone, for example `head` in `zodiac run game | head`, which ends once it has its lines. The signal for this is SIGPIPE. A module that writes to a closed network connection can cause it too. It never counts as the second stop described below. Once the game is ending, for whatever reason, such a write just fails and `on_exit` goes on, so Ctrl+C is safe in `zodiac run game | tee log.txt`, where it ends `tee` as well.
- On Windows, Ctrl+C and Ctrl+Break in the console window the game was started from do this, and closing that console window. After that last one, Windows ends the game about 5 seconds later, whether it is done or not. A game that was started without a console is not concerned.
- When Windows shuts down or the player closes the game's own window, your script is asked instead, and decides; see [window_close_requested](window.md#window_close_requested).
- If the game does not end, stop it again: the second time ends it at once, without `on_exit` and destructors. Two requests within one second count as one, because some programs send two in a row.
- A game that is ending already, for whatever reason, goes on ending as it was.
- A single call that takes long, such as one of a module that loads a large file, is not interrupted. The game ends when the call is done.
- A signal the game was told to ignore when it was started stays ignored. So a game started with `nohup` goes on when the terminal closes, and one started by systemd, which ignores SIGPIPE for its services, goes on when nobody reads what it writes.
- While your script is still being compiled and the global variables get their first values, a stop ends the program at once.

[Back to contents](#contents)

### The exit code of a game

A program leaves a number behind when it ends, which the program that started it, such as a script of yours, can read. The first of these that happens decides it:

- `main()` returns: the value of an `int main()`, and 0 for a `void main()`. It has returned only once its local objects are gone, so an `exit` in the destructor of one of them comes first, and its code counts.
- Your script calls [exit](#exit): the code you gave.
- An exception nobody catches ends `main()`: 1. That stays so when the destructor of an object that goes because of the exception calls `exit(0)`: a crash is always reported and never looks like a normal end.
- The game is [stopped from outside](#when-a-game-is-stopped-from-outside): the program then ends the way it would have without Zodiac, once everything is cleaned up. On Linux the signal itself ends it, which a shell shows as 128 and the number of the signal: 143 for SIGTERM, 130 for Ctrl+C, 129 for SIGHUP and 141 for SIGPIPE. On Windows the code is 3221225786, which is C000013A in hexadecimal, the code of every program ended by Ctrl+C.

What comes later changes nothing. An `exit` in [on_exit](#saving-at-the-end-with-on_exit) or in the destructor of an object that goes after that, such as one in a global variable, only stops that function. On Linux, a game that has ended by itself also keeps its code when nobody reads its last lines any more.

- A code must be from 0 to 255. Any other gives 1 and a warning, which names `main()` also when the code came from `exit`: `warning: main() returned 300; exit codes must be 0-255, using 1`.
- An exception nobody catches in a [coroutine](#when-a-coroutine-crashes) does not end the game and has no exit code. When a destructor that runs because of it calls `exit`, the exception is reported and the game ends with that code.
- [zodiac run](command-line.md#exit-codes) itself uses 1 and 2 when a game cannot start.

```angelscript
int main()
{
int errors = 0;
wait(10);
if(errors > 0)
{
exit(4);
}
return 0;
}
```

[Back to contents](#contents)

### What happens at the end of a game

However a game ends, it cleans up in this order:

- When `main()` returns, its local objects go first, as in any function. Those that Zodiac has to [look for](#when-objects-go) go later, at the latest in the last step but one. The game has not ended yet while their destructors run: `exit` in one of them still decides the [exit code](#the-exit-code-of-a-game), and a coroutine started there causes no error, but it never gets a turn.
- Every coroutine still running is cancelled, in the order they were started, and its objects go.
- When `main()` was stopped by [exit](#exit), by an exception or from outside, its local objects go now.
- Your [on_exit](#saving-at-the-end-with-on_exit) runs, if you have one.
- [The window](window.md) closes.
- The objects in global variables go, and what is left besides.
- The modules shut down, and the log is written to the end.

The destructors of these objects run, so an object can also save what it holds in its destructor. None of them can wait. In all but the first step they cannot start a coroutine any more either, and `exit` stops only the destructor that calls it. A destructor should not use the global array or dictionary that its own object is in: when the objects in global variables go, such an array is empty or gone already, and a dictionary is gone. Using one that is gone throws `Null pointer access`.

What such a destructor puts into a global variable goes as well, after the others, and its own destructor runs. That may put something there in turn, up to about a hundred times. Zodiac gives up earlier if this takes longer than half a second, or if the destructors make more and more objects. What is left then is never destroyed. It can only give up between two rounds: a destructor that creates two or more new objects each time it runs, without an end, can keep the game from closing. Zodiac can print a warning about `an external reference to an object` or an error that it `cannot destroy an object`, but the exit code stays as it is.

```angelscript
class Session
{
~Session()
{
write_file("data:/last_session.txt", "ended normally");
}
}
void play()
{
Session session;
while(true)
{
wait(5);
}
}
void main()
{
coroutine(play);
wait(20);
exit();
}
```

[Back to contents](#contents)

## Where waiting is impossible

In three places a script cannot wait. `wait` and `yield` throw an exception there, which you can catch, and nothing waits.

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

Give the variable a simple value and do the rest at the start of `main()`. This also avoids a `Null pointer access` from a variable that is not there yet; see [The order in which global variables are made](classes.md#the-order-in-which-global-variables-are-made).

`wait() cannot be used in on_exit()`, or the same with `yield()`: the game is over by then; see [Saving at the end with on_exit](#saving-at-the-end-with-on_exit).

[Back to contents](#contents)
