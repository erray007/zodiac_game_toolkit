# The window

Opening the game's window with `show_window`, noticing that the player wants to close it, and reading and writing the clipboard. Part of the [Zodiac reference](index.md).

## Contents

- [About the window](#about-the-window)
- [The window functions](#the-window-functions)
  - [show_window](#show_window)
  - [close_window](#close_window)
  - [is_window_active](#is_window_active)
  - [window_close_requested](#window_close_requested)
- [The clipboard](#the-clipboard)
  - [clipboard_get_text](#clipboard_get_text)
  - [clipboard_set_text](#clipboard_set_text)
- [Things to know](#things-to-know)
- [Leaving the window out](#leaving-the-window-out)

## About the window

A game has one window. It is small and empty, because Zodiac games are played by ear, but it is what makes a program a game for the computer: it has a title the screen reader reads out, a place in the Alt+Tab list, and the keyboard's attention.

Open it once at the start of `main()`. A game that opens none runs just as well, and pays nothing for the window.

What happens to the window reaches your script while it waits, so a game with a window needs a [wait](loop.md#wait) in every loop that goes on until something happens. Most games put that `wait`, and everything else that must go on in every loop, into one function, often called `ui_frame`, and call it from the game's loop, from every menu and from every other loop:

```angelscript
void ui_frame()
{
wait(5);
if(window_close_requested())
{
exit();
}
}
void main()
{
show_window("My game");
int steps = 0;
while(steps < 10)
{
ui_frame();
steps++;
}
}
```

Now the player can close the game anywhere in it, and [exit](loop.md#exit) lets your [on_exit](loop.md#saving-at-the-end-with-on_exit) run, which can save the game on the way out.

[Back to contents](#contents)

## The window functions

Opening and closing the window, and what the player does with it.

[Back to contents](#contents)

### show_window

```declaration
bool show_window(const string&in title)
```

Opens the window with a title and gives it the keyboard's attention, so that [the keys](keyboard.md) reach your game. When the window is open already, it only changes the title.

- Parameters: `title`, the text of the title bar, which screen readers read. A title is one line: line breaks and other control characters become spaces.
- Returns: true when the window is open. False when the system cannot open one, for example on a Linux machine without a display. The game goes on, and the log gets the line `warning: show_window() cannot open the window: <reason>`, once as long as the reason stays the same.
- Changing the title does not call the player back to your game when they are in another program.
- Errors: `show_window() cannot be used before main() starts` in the first value of a global variable.
- When the game is over and its last objects go, a destructor that calls it gets false, with the reason `the game has ended`.

```angelscript
void main()
{
if(!show_window("My game"))
{
// No window here: the game can still play sounds and save files.
}
wait(20);
show_window("My game, level 2");
}
```

[Back to contents](#contents)

### close_window

```declaration
void close_window()
```

Closes the window. The game goes on without one, and [show_window](#show_window) can open it again.

- You need not call it at the end: however a game ends, its window closes after its [local objects and coroutines](loop.md#what-happens-at-the-end-of-a-game) are gone.
- A request to close that you have not read yet is forgotten.
- Without a window it does nothing.

```angelscript
void main()
{
show_window("My game");
wait(20);
close_window();
bool active = is_window_active(); // false
}
```

[Back to contents](#contents)

### is_window_active

```declaration
bool is_window_active()
```

Whether the window has the keyboard's attention. It is false while the player is in another program, and without a window.

- The answer changes only while your script waits.

A game that goes quiet while the player is elsewhere:

```angelscript
void main()
{
show_window("My game");
bool paused = false;
for(int i = 0; i < 10; i++)
{
wait(5);
if(is_window_active() == paused)
{
paused = !paused;
// Pause or continue your sounds here.
}
}
}
```

[Back to contents](#contents)

### window_close_requested

```declaration
bool window_close_requested()
```

Whether the player has asked to close the window since you last called this. Alt+F4, the close button and Close in the taskbar all count, and so does Windows when it shuts down or signs the player out.

- Asking is all it is: the window stays open and the game goes on until your script ends it. You decide whether to save first, or to ask "do you really want to quit?".
- Calling it answers the request, so it returns true once, however many times the player asked before the call.
- When Windows shuts down, your game has about 4 seconds from the request to save and [exit](loop.md#exit). They last until [the whole game has ended](loop.md#what-happens-at-the-end-of-a-game), so [on_exit](loop.md#saving-at-the-end-with-on_exit) and the destructor of an object in a global variable can save too, and so can lines after `close_window`. `on_exit` runs once your script has seen the request and left; the shutdown alone does not call it. After that Windows may end the game at any moment. A game that never opened a window gets no such time.
- A game that has closed its window and has none open when Windows shuts down gets the 4 seconds, but no request, so it does not know. Such a game should save now and then.
- A game that works for longer than the 4 seconds without a [wait](loop.md#wait) while Windows shuts down can get the request twice.
- The shutdown can still be called off, by the player or another program. Your game is not told: it has had its request, and its window goes on working.
- A game that never calls it cannot be closed with Alt+F4.
- Ctrl+C in the console, closing the console window and the signals of Linux are no request of this kind. They end the game without asking your script; see [When a game is stopped from outside](loop.md#when-a-game-is-stopped-from-outside).

```angelscript
void main()
{
show_window("My game");
for(int i = 0; i < 10; i++)
{
wait(5);
if(window_close_requested())
{
write_file("data:/save.txt", "level 2");
exit();
}
}
}
```

[Back to contents](#contents)

## The clipboard

The text the player copies and pastes with Ctrl+C and Ctrl+V in every program. Both functions work only while the window is open.

[Back to contents](#contents)

### clipboard_get_text

```declaration
string clipboard_get_text()
```

The text on the clipboard.

- Returns: the text; empty when there is none, when something else, such as a file, was copied, and without a window.
- Lines end in `\n`, whatever the other program wrote. Bytes that are not valid text become the character U+FFFD.

[Back to contents](#contents)

### clipboard_set_text

```declaration
bool clipboard_set_text(const string&in text)
```

Puts a text on the clipboard, in place of what was there. An empty text empties it.

- Returns: true when it worked. False without a window, when another program holds the clipboard, and for a text with a zero character (`\0`) or with bytes that are not valid UTF-8, as text read from a file can have. The clipboard then keeps what it had.
- On Windows the text stays when the game has ended. On Linux it goes with the game's window, unless the desktop keeps it.

```angelscript
void main()
{
show_window("My game");
if(clipboard_set_text("My score: 1200"))
{
string back = clipboard_get_text(); // "My score: 1200"
}
}
```

[Back to contents](#contents)

## Things to know

- While the player holds the title bar with the mouse, Windows keeps the whole game waiting. It goes on when they let go.
- A script that works for a long time without a [wait](loop.md#wait) holds up the window too. After about 5 seconds Windows calls the game "not responding".
- The game does not keep the screen from turning off, and leaving it with Alt+Tab does not minimize it.
- On Linux the window uses X11 and, where there is none, Wayland. A Wayland desktop decides for itself which window gets the keyboard, so a new window there may have to be chosen first. When the display itself goes away, an X11 game ends at once, and a game on Wayland gets a request to close.

[Back to contents](#contents)

## Leaving the window out

A tool or a server needs no window. [`exclude = ["window"]`](project-file.md#core-exclude) in the section `[core]` of `zodiac.toml` leaves it out of the release, which becomes smaller. The functions of this page and those of [the keyboard](keyboard.md) do not exist then, and a script that uses one does not compile.

[Back to contents](#contents)
