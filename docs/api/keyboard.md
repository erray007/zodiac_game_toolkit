# The keyboard

Reading the keys the player presses, holds and releases, and the text they type. Part of the [Zodiac reference](index.md).

## Contents

- [About the keyboard](#about-the-keyboard)
- [How long a key press waits for you](#how-long-a-key-press-waits-for-you)
- [One key](#one-key)
  - [key_pressed](#key_pressed)
  - [key_repeating](#key_repeating)
  - [key_released](#key_released)
  - [key_down](#key_down)
  - [key_up](#key_up)
- [All keys at once](#all-keys-at-once)
  - [keys_pressed](#keys_pressed)
  - [keys_repeating](#keys_repeating)
  - [keys_released](#keys_released)
  - [keys_down](#keys_down)
- [Typed text](#typed-text)
  - [get_characters](#get_characters)
- [Starting afresh](#starting-afresh)
  - [clear_input](#clear_input)
- [Things to know](#things-to-know)
- [Coming from NVGT](#coming-from-nvgt)
- [key_code](#key_code)
  - [Letters](#letters)
  - [Digits](#digits)
  - [Enter, Escape, Space and signs](#enter-escape-space-and-signs)
  - [Arrows and the keys above them](#arrows-and-the-keys-above-them)
  - [Shift, Ctrl, Alt and Windows](#shift-ctrl-alt-and-windows)
  - [Function keys](#function-keys)
  - [The number pad](#the-number-pad)
  - [Media and browser keys](#media-and-browser-keys)
  - [Rare keys](#rare-keys)
- [Leaving the keyboard out](#leaving-the-keyboard-out)

## About the keyboard

Keys come through [the window](window.md), so a game opens one with [show_window](window.md#show_window) first. They reach your script while it waits: every loop that looks at keys needs a [wait](loop.md#wait).

There are two kinds of questions:

- What is held right now? [key_down](#key_down) answers it, for walking as long as an arrow is held.
- What happened? [key_pressed](#key_pressed), [key_repeating](#key_repeating) and [key_released](#key_released) answer it, once for each time, for jumping, shooting and menus. A key that was pressed and let go between two of your waits is not missed.

```angelscript
void main()
{
show_window("My game");
int x = 0;
for(int i = 0; i < 10; i++)
{
wait(5);
if(key_down(KEY_LEFT)) x--;
if(key_down(KEY_RIGHT)) x++;
if(key_pressed(KEY_SPACE))
{
// Jump here.
}
if(key_pressed(KEY_ESCAPE)) exit();
}
}
```

To read text, such as the player's name, use [get_characters](#get_characters) and not the keys: only the text knows the player's keyboard layout.

Without an open window every key is up, nothing has been pressed, and the text is empty. None of these functions ever throws because of that.

[Back to contents](#contents)

## How long a key press waits for you

A press, a repeat, a release and a typed character wait until your script reads them. Two rules say how long:

- The first rule: reading uses it up. When `key_pressed(KEY_SPACE)` was true, it is false until the player presses Space again. This holds for the whole game: when two [coroutines](loop.md#coroutines) ask for the same key, the first one to ask gets it.
- The second rule: what nobody reads is dropped after half a second (500 milliseconds). It is never dropped before your script has had one chance to read it: a press during `wait(2000)` is there when the wait ends. If your script then waits again without asking for it, it is gone. The chance is one for the whole game too: when another coroutine goes on running during that `wait(2000)`, it had the chance, and the press is dropped after half a second.

The first rule is what makes a menu simple. The Enter that chooses an entry is used up by the menu, so it does nothing in the loop behind it:

```angelscript
int menu()
{
int entry = 0;
for(int i = 0; i < 20; i++)
{
wait(5);
if(key_repeating(KEY_UP) && entry > 0) entry--;
if(key_repeating(KEY_DOWN) && entry < 2) entry++;
if(key_pressed(KEY_RETURN)) return entry;
}
return -1;
}
void main()
{
show_window("My game");
int chosen = menu();
for(int i = 0; i < 10; i++)
{
wait(5);
if(key_pressed(KEY_RETURN))
{
// A new press of Enter, never the one that closed the menu.
}
}
}
```

The second rule keeps old keys from surprising the player. If the player presses F1 where your game does nothing with it, and opens a menu that knows F1 ten seconds later, nothing happens by itself.

Between those two, a press can still reach the next part of your game within the half second. Where that matters, as after a cutscene the player tried to skip, call [clear_input](#clear_input).

[Back to contents](#contents)

## One key

Each function takes the number of a key. Write its [name](#key_code), such as `KEY_SPACE`, which becomes the number by itself. To keep a key in a variable, an array or a dictionary, use `int`. A number that is no key is allowed: it is never down, pressed, repeated or released.

[Back to contents](#contents)

### key_pressed

```declaration
bool key_pressed(int key)
```

Whether the key was pressed since you last asked. Asking uses the press up.

- Holding the key is one press, however long. For a menu that goes on while an arrow is held, use [key_repeating](#key_repeating).
- Two quick presses before you ask count as one. With a short `wait` in the loop no player is that fast.
- When it returns true, repeats of the key that are waiting are used up as well.

```angelscript
void main()
{
show_window("My game");
int shots = 0;
for(int i = 0; i < 10; i++)
{
wait(5);
if(key_pressed(KEY_LCTRL)) shots++;
}
}
```

[Back to contents](#contents)

### key_repeating

```declaration
bool key_repeating(int key)
```

Whether the key was pressed, or repeated because it is held, since you last asked. It is true at the press, again after the first pause, and then many times a second, in the rhythm the player has chosen in the system's settings. Made for moving through menus and lists.

- It uses up the press and the repeats, so `key_pressed` for the same key is false behind it. Ask for a key with one of the two in the same loop.
- Only the key pressed last repeats, as in every program.

```angelscript
void main()
{
show_window("My game");
int entry = 0;
for(int i = 0; i < 10; i++)
{
wait(5);
if(key_repeating(KEY_DOWN)) entry++;
if(key_repeating(KEY_UP)) entry--;
}
}
```

[Back to contents](#contents)

### key_released

```declaration
bool key_released(int key)
```

Whether the player let go of the key since you last asked. Asking uses the release up.

- It is false when the player left the window with the key held: they did not let go of it to do something in your game.
- Asking for a release does not use up the press, and the other way round.

A shot that gets stronger the longer Space is held:

```angelscript
void main()
{
show_window("My game");
timer held;
for(int i = 0; i < 10; i++)
{
wait(5);
if(key_pressed(KEY_SPACE)) held.restart();
if(key_released(KEY_SPACE))
{
int strength = int(min(held.elapsed, 2000));
}
}
}
```

[Back to contents](#contents)

### key_down

```declaration
bool key_down(int key)
```

Whether the key is held at this moment. Asking changes nothing, so any number of places can ask.

- The answer changes only while your script waits. A key that is tapped between two waits is never seen as held; [key_pressed](#key_pressed) sees it.

Shift with an arrow:

```angelscript
void main()
{
show_window("My game");
int x = 0;
for(int i = 0; i < 10; i++)
{
wait(5);
bool running = key_down(KEY_LSHIFT) || key_down(KEY_RSHIFT);
if(key_down(KEY_RIGHT)) x += running ? 2 : 1;
}
}
```

[Back to contents](#contents)

### key_up

```declaration
bool key_up(int key)
```

Whether the key is not held at this moment: the opposite of [key_down](#key_down). It is true without a window, and for a number that is no key.

```angelscript
void main()
{
show_window("My game");
// Wait until the player has let go of Enter.
while(!key_up(KEY_RETURN))
{
wait(5);
}
}
```

[Back to contents](#contents)

## All keys at once

Each function returns a new array with the numbers of the keys the question of the same name is true for, lowest number first.

`keys_pressed`, `keys_repeating` and `keys_released` use up what they return, exactly as if you had asked for each of those keys by itself. Behind `keys_pressed()`, `key_pressed` is false for every key until the player presses one again. So ask for the keys you know first, and for all the others last. `keys_down` uses nothing up.

You need not take the answer: a line with only `keys_pressed();` throws away all presses nobody has read. To throw away everything at once, use [clear_input](#clear_input).

They are made for questions such as "press any key" and "which key do you want for jumping?". To ask for a key you know, use the functions for [one key](#one-key), which are faster.

[Back to contents](#contents)

### keys_pressed

```declaration
array<int>@ keys_pressed()
```

The keys that were pressed and not read yet. It uses up their presses, and with them the repeats of the same keys that are waiting, as [key_pressed](#key_pressed) does.

Letting the player choose a key:

```angelscript
void main()
{
show_window("My game");
int jump = KEY_SPACE; // 44
clear_input();
for(int i = 0; i < 10; i++)
{
wait(5);
array<int>@ keys = keys_pressed();
if(keys.length() > 0)
{
jump = keys[0];
break;
}
}
if(key_down(jump))
{
// The player still holds the key they chose.
}
}
```

The number in `jump` is all you need to save the choice.

[Back to contents](#contents)

### keys_repeating

```declaration
array<int>@ keys_repeating()
```

The keys that were pressed or repeated, and not read yet. It uses up both.

[Back to contents](#contents)

### keys_released

```declaration
array<int>@ keys_released()
```

The keys the player let go of, which were not read yet. It uses up the releases.

[Back to contents](#contents)

### keys_down

```declaration
array<int>@ keys_down()
```

The keys that are held at this moment. It uses nothing up.

```angelscript
void main()
{
show_window("My game");
wait(5);
int held = keys_down().length(); // 0
}
```

[Back to contents](#contents)

## Typed text

What the player's keyboard layout makes of the keys.

[Back to contents](#contents)

### get_characters

```declaration
string get_characters()
```

The text the player has typed since you last asked, and empties it. It is empty when they typed nothing.

- Letters come as the player's layout writes them, with Shift, Caps Lock, AltGr and the keys that put an accent on the next letter. `ğ`, `ş` and `İ` are one character each.
- Repeats of a held key are in it.
- Enter, Tab, Escape, Backspace, the arrows and Ctrl with a letter write nothing. Ask for them with [key_repeating](#key_repeating) and [key_pressed](#key_pressed).
- Typing does not use up the keys, and asking for keys does not use up the text: the letter `a` is there as `KEY_A` and as text. So call [clear_input](#clear_input) before and behind a place where the player types.
- The first 4096 bytes nobody has read are kept, up to a whole character. What is typed beyond that is lost, until the text is read or dropped.

A line of text:

```angelscript
string type_line()
{
string line = "";
clear_input();
for(int i = 0; i < 10; i++)
{
wait(5);
line += get_characters();
if(key_repeating(KEY_BACK) && line.length() > 0) line = line.left(line.length() - 1);
if(key_pressed(KEY_RETURN)) break;
}
clear_input();
return line;
}
void main()
{
show_window("My game");
string name = type_line(); // ""
}
```

[Back to contents](#contents)

## Starting afresh

[Back to contents](#contents)

### clear_input

```declaration
void clear_input()
```

Forgets every press, repeat, release and character nobody has read. Keys that are held stay held for [key_down](#key_down), and letting go of them later is a release.

Behind a scene the player may have tried to skip:

```angelscript
void main()
{
show_window("My game");
wait(100); // The scene.
clear_input();
wait(5);
if(key_pressed(KEY_RETURN))
{
// Pressed behind the scene.
}
}
```

[Back to contents](#contents)

## Things to know

- When the player leaves the window, as with Alt+Tab, every key counts as let go, everything unread is dropped, and [key_released](#key_released) stays false. So nobody runs on into a wall while the player is elsewhere. The same happens when the window closes.
- A key that was already held when the player came to the window does nothing until it is pressed again. The Enter that starts your game from the desktop does not choose the first entry of your menu. On Linux this holds for a short press only: a key held long enough to repeat counts as pressed then, and Shift, Ctrl and Alt count as pressed at once.
- A key code is a place on the keyboard, named after what the US layout writes there. `KEY_SEMICOLON` is the key right of L on every keyboard, which writes `ş` on a Turkish one, and `KEY_I` on a Turkish keyboard writes `ı`. This keeps W, A, S and D together whatever the layout.
- Your game gets the keys the screen reader leaves alone. NVDA keeps its own key, which is Insert (the one on the number pad too, while Num Lock is off) or Caps Lock, as the player has set it, and every combination that is one of its commands, such as Insert+T. A combination that is no command reaches your game without the Insert: of Insert and a letter NVDA has no use for, the game sees the letter alone. Add-ons and the player's own settings can add commands, so do not use Insert or Caps Lock in a game. In NVDA, Insert+F2 passes the next key on to the game.
- Ctrl silences the screen reader and Shift pauses it, and both reach your game as well.
- AltGr is `KEY_RALT`. On layouts that have it, Windows can report `KEY_LCTRL` together with it.
- Alt alone does not open the window's menu, so it can be a key of the game. Alt+Tab and the Windows key belong to the system, and Alt+F4 asks to close; see [window_close_requested](window.md#window_close_requested).
- Many keyboards cannot report every group of three or more keys held at once. Keep what a player holds together to two keys, with Shift, Ctrl and Alt on top.
- Text in Chinese, Japanese and Korean is put together by the system's own input window, and arrives when the player has chosen it.

[Back to contents](#contents)

## Coming from NVGT

The functions of this page have the names, the parameters and the key numbers they have in NVGT, and reading uses things up in the same way, so the keyboard code of a game you bring over mostly works as it is. What differs:

- A short tap is kept. In NVGT, letting go of a key erases its press, so a tap that begins and ends within one `wait` is never seen. Here [key_pressed](#key_pressed) sees it.
- What nobody reads goes after half a second; see [How long a key press waits for you](#how-long-a-key-press-waits-for-you). In NVGT typed text, and the press of a key that is still held, wait until they are read.
- [key_pressed](#key_pressed) and [keys_pressed](#keys_pressed) use up the waiting repeats of the key too. In NVGT these stay for `key_repeating`.
- A new press does not erase a release that waits to be read. When a key is pressed, let go and pressed again before your script looks, [key_released](#key_released) is true here although the key is down again. In NVGT the new press erases the release.
- A script that uses one of the functions in the list below does not compile.
- [keys_repeating](#keys_repeating) and [clear_input](#clear_input) are new. Lines such as `keys_pressed();` and `get_characters();` that only throw away old input still work.

What NVGT has for the keyboard and Zodiac does not:

- `get_key_name`, `get_key_code` and `set_key_name`, which turn a key into its name and back. A game that lets the player choose keys needs a list of names of its own.
- `total_keys_down`. Ask `keys_down().length()` instead.
- `simulate_key_down` and `simulate_key_up`, which press and let go of a key from the script, and `insure_key_up`, which makes a held key count as let go.
- `reset_keyboard`, which makes every held key count as let go. [clear_input](#clear_input) drops what is unread, but keys that are held stay held.
- `keyboard_modifiers` with the enum `key_modifier` and its names `KEYMOD_SHIFT`, `KEYMOD_CTRL` and so on. Ask for the keys themselves: `key_down(KEY_LSHIFT) || key_down(KEY_RSHIFT)`.
- `start_text_input`, `stop_text_input` and `text_input_active`. Text is taken in as long as the window is open, so take the calls out.
- `KEYBOARD_AVAILABLE`, `get_keyboards` and `get_keyboard_name`, which tell of the keyboards that are connected, and `is_screen_keyboard_shown` and `SCREEN_KEYBOARD_SUPPORTED`.
- `install_keyhook` and `uninstall_keyhook`. Take the calls out.

[Back to contents](#contents)

## key_code

The names of the keys. Each becomes its number wherever an `int` is wanted. The number behind each name never changes, so you can save it. Which keys a keyboard has is up to its maker: most have the first groups, and few have the last.

A key without a name here can still show up in [keys_down](#keys_down) and the other lists as a bare number.

```declaration
enum key_code
```

`KEY_UNKNOWN` is no key, and is never held or pressed. It can stand for "no key chosen".

```declaration
key_code::KEY_UNKNOWN = 0
```

[Back to contents](#contents)

### Letters

```declaration
key_code::KEY_A = 4
key_code::KEY_B = 5
key_code::KEY_C = 6
key_code::KEY_D = 7
key_code::KEY_E = 8
key_code::KEY_F = 9
key_code::KEY_G = 10
key_code::KEY_H = 11
key_code::KEY_I = 12
key_code::KEY_J = 13
key_code::KEY_K = 14
key_code::KEY_L = 15
key_code::KEY_M = 16
key_code::KEY_N = 17
key_code::KEY_O = 18
key_code::KEY_P = 19
key_code::KEY_Q = 20
key_code::KEY_R = 21
key_code::KEY_S = 22
key_code::KEY_T = 23
key_code::KEY_U = 24
key_code::KEY_V = 25
key_code::KEY_W = 26
key_code::KEY_X = 27
key_code::KEY_Y = 28
key_code::KEY_Z = 29
```

[Back to contents](#contents)

### Digits

The digits above the letters. Those of the number pad are [keys of their own](#the-number-pad).

```declaration
key_code::KEY_1 = 30
key_code::KEY_2 = 31
key_code::KEY_3 = 32
key_code::KEY_4 = 33
key_code::KEY_5 = 34
key_code::KEY_6 = 35
key_code::KEY_7 = 36
key_code::KEY_8 = 37
key_code::KEY_9 = 38
key_code::KEY_0 = 39
```

[Back to contents](#contents)

### Enter, Escape, Space and signs

`KEY_RETURN` is Enter and `KEY_BACK` is Backspace. `KEY_GRAVE` is the key left of 1. `KEY_NONUSBACKSLASH` is the key between the left Shift and Z, which US keyboards do not have, and `KEY_BACKSLASH` the one next to Enter.

```declaration
key_code::KEY_RETURN = 40
key_code::KEY_ESCAPE = 41
key_code::KEY_BACK = 42
key_code::KEY_TAB = 43
key_code::KEY_SPACE = 44
key_code::KEY_MINUS = 45
key_code::KEY_EQUALS = 46
key_code::KEY_LEFTBRACKET = 47
key_code::KEY_RIGHTBRACKET = 48
key_code::KEY_BACKSLASH = 49
key_code::KEY_NONUSHASH = 50
key_code::KEY_SEMICOLON = 51
key_code::KEY_APOSTROPHE = 52
key_code::KEY_GRAVE = 53
key_code::KEY_COMMA = 54
key_code::KEY_PERIOD = 55
key_code::KEY_SLASH = 56
key_code::KEY_NONUSBACKSLASH = 100
```

[Back to contents](#contents)

### Arrows and the keys above them

```declaration
key_code::KEY_RIGHT = 79
key_code::KEY_LEFT = 80
key_code::KEY_DOWN = 81
key_code::KEY_UP = 82
key_code::KEY_INSERT = 73
key_code::KEY_HOME = 74
key_code::KEY_PAGEUP = 75
key_code::KEY_DELETE = 76
key_code::KEY_END = 77
key_code::KEY_PAGEDOWN = 78
key_code::KEY_PRINTSCREEN = 70
key_code::KEY_SCROLLLOCK = 71
key_code::KEY_PAUSE = 72
```

[Back to contents](#contents)

### Shift, Ctrl, Alt and Windows

The left and the right key are two keys. `KEY_LGUI` and `KEY_RGUI` are the Windows keys, and `KEY_APPLICATION` is the one that opens the context menu.

```declaration
key_code::KEY_LCTRL = 224
key_code::KEY_LSHIFT = 225
key_code::KEY_LALT = 226
key_code::KEY_LGUI = 227
key_code::KEY_RCTRL = 228
key_code::KEY_RSHIFT = 229
key_code::KEY_RALT = 230
key_code::KEY_RGUI = 231
key_code::KEY_CAPSLOCK = 57
key_code::KEY_APPLICATION = 101
```

[Back to contents](#contents)

### Function keys

```declaration
key_code::KEY_F1 = 58
key_code::KEY_F2 = 59
key_code::KEY_F3 = 60
key_code::KEY_F4 = 61
key_code::KEY_F5 = 62
key_code::KEY_F6 = 63
key_code::KEY_F7 = 64
key_code::KEY_F8 = 65
key_code::KEY_F9 = 66
key_code::KEY_F10 = 67
key_code::KEY_F11 = 68
key_code::KEY_F12 = 69
key_code::KEY_F13 = 104
key_code::KEY_F14 = 105
key_code::KEY_F15 = 106
key_code::KEY_F16 = 107
key_code::KEY_F17 = 108
key_code::KEY_F18 = 109
key_code::KEY_F19 = 110
key_code::KEY_F20 = 111
key_code::KEY_F21 = 112
key_code::KEY_F22 = 113
key_code::KEY_F23 = 114
key_code::KEY_F24 = 115
```

[Back to contents](#contents)

### The number pad

These are places too, whether Num Lock is on or off: the 4 of the number pad is `KEY_NUMPAD_4` even where it moves to the left. NVDA uses most of them for its own commands while Num Lock is off.

```declaration
key_code::KEY_NUMLOCKCLEAR = 83
key_code::KEY_NUMPAD_DIVIDE = 84
key_code::KEY_NUMPAD_MULTIPLY = 85
key_code::KEY_NUMPAD_MINUS = 86
key_code::KEY_NUMPAD_PLUS = 87
key_code::KEY_NUMPAD_ENTER = 88
key_code::KEY_NUMPAD_1 = 89
key_code::KEY_NUMPAD_2 = 90
key_code::KEY_NUMPAD_3 = 91
key_code::KEY_NUMPAD_4 = 92
key_code::KEY_NUMPAD_5 = 93
key_code::KEY_NUMPAD_6 = 94
key_code::KEY_NUMPAD_7 = 95
key_code::KEY_NUMPAD_8 = 96
key_code::KEY_NUMPAD_9 = 97
key_code::KEY_NUMPAD_0 = 98
key_code::KEY_NUMPAD_PERIOD = 99
```

[Back to contents](#contents)

### Media and browser keys

The system may keep these for itself.

```declaration
key_code::KEY_MUTE = 127
key_code::KEY_VOLUMEUP = 128
key_code::KEY_VOLUMEDOWN = 129
key_code::KEY_MEDIA_PLAY = 262
key_code::KEY_MEDIA_FAST_FORWARD = 265
key_code::KEY_MEDIA_REWIND = 266
key_code::KEY_MEDIA_NEXT_TRACK = 267
key_code::KEY_MEDIA_PREVIOUS_TRACK = 268
key_code::KEY_MEDIA_STOP = 269
key_code::KEY_MEDIA_EJECT = 270
key_code::KEY_MEDIA_SELECT = 272
key_code::KEY_AC_SEARCH = 280
key_code::KEY_AC_HOME = 281
key_code::KEY_AC_BACK = 282
key_code::KEY_AC_FORWARD = 283
key_code::KEY_AC_STOP = 284
key_code::KEY_AC_REFRESH = 285
key_code::KEY_AC_BOOKMARKS = 286
```

[Back to contents](#contents)

### Rare keys

Keys of Japanese and Korean keyboards, of office machines, telephones and special number pads.

```declaration
key_code::KEY_POWER = 102
key_code::KEY_EXECUTE = 116
key_code::KEY_HELP = 117
key_code::KEY_MENU = 118
key_code::KEY_SELECT = 119
key_code::KEY_STOP = 120
key_code::KEY_AGAIN = 121
key_code::KEY_UNDO = 122
key_code::KEY_CUT = 123
key_code::KEY_COPY = 124
key_code::KEY_PASTE = 125
key_code::KEY_FIND = 126
key_code::KEY_INTERNATIONAL1 = 135
key_code::KEY_INTERNATIONAL2 = 136
key_code::KEY_INTERNATIONAL3 = 137
key_code::KEY_INTERNATIONAL4 = 138
key_code::KEY_INTERNATIONAL5 = 139
key_code::KEY_INTERNATIONAL6 = 140
key_code::KEY_INTERNATIONAL7 = 141
key_code::KEY_INTERNATIONAL8 = 142
key_code::KEY_INTERNATIONAL9 = 143
key_code::KEY_LANG1 = 144
key_code::KEY_LANG2 = 145
key_code::KEY_LANG3 = 146
key_code::KEY_LANG4 = 147
key_code::KEY_LANG5 = 148
key_code::KEY_LANG6 = 149
key_code::KEY_LANG7 = 150
key_code::KEY_LANG8 = 151
key_code::KEY_LANG9 = 152
key_code::KEY_ALTERASE = 153
key_code::KEY_SYSREQ = 154
key_code::KEY_CANCEL = 155
key_code::KEY_CLEAR = 156
key_code::KEY_SDL_PRIOR = 157
key_code::KEY_RETURN2 = 158
key_code::KEY_SEPARATOR = 159
key_code::KEY_OUT = 160
key_code::KEY_OPER = 161
key_code::KEY_CLEARAGAIN = 162
key_code::KEY_CRSEL = 163
key_code::KEY_EXSEL = 164
key_code::KEY_THOUSANDSSEPARATOR = 178
key_code::KEY_DECIMALSEPARATOR = 179
key_code::KEY_CURRENCYUNIT = 180
key_code::KEY_CURRENCYSUBUNIT = 181
key_code::KEY_MODE = 257
key_code::KEY_SLEEP = 258
key_code::KEY_SOFTLEFT = 287
key_code::KEY_SOFTRIGHT = 288
key_code::KEY_CALL = 289
key_code::KEY_ENDCALL = 290
key_code::KEY_NUMPAD_EQUALS = 103
key_code::KEY_NUMPAD_COMMA = 133
key_code::KEY_NUMPAD_EQUALSAS400 = 134
key_code::KEY_NUMPAD_00 = 176
key_code::KEY_NUMPAD_000 = 177
key_code::KEY_NUMPAD_LEFTPAREN = 182
key_code::KEY_NUMPAD_RIGHTPAREN = 183
key_code::KEY_NUMPAD_LEFTBRACE = 184
key_code::KEY_NUMPAD_RIGHTBRACE = 185
key_code::KEY_NUMPAD_TAB = 186
key_code::KEY_NUMPAD_BACKSPACE = 187
key_code::KEY_NUMPAD_A = 188
key_code::KEY_NUMPAD_B = 189
key_code::KEY_NUMPAD_C = 190
key_code::KEY_NUMPAD_D = 191
key_code::KEY_NUMPAD_E = 192
key_code::KEY_NUMPAD_F = 193
key_code::KEY_NUMPAD_XOR = 194
key_code::KEY_NUMPAD_POWER = 195
key_code::KEY_NUMPAD_PERCENT = 196
key_code::KEY_NUMPAD_LESS = 197
key_code::KEY_NUMPAD_GREATER = 198
key_code::KEY_NUMPAD_AMPERSAND = 199
key_code::KEY_NUMPAD_DBLAMPERSAND = 200
key_code::KEY_NUMPAD_VERTICALBAR = 201
key_code::KEY_NUMPAD_DBLVERTICALBAR = 202
key_code::KEY_NUMPAD_COLON = 203
key_code::KEY_NUMPAD_HASH = 204
key_code::KEY_NUMPAD_SPACE = 205
key_code::KEY_NUMPAD_AT = 206
key_code::KEY_NUMPAD_EXCLAM = 207
key_code::KEY_NUMPAD_MEMSTORE = 208
key_code::KEY_NUMPAD_MEMRECALL = 209
key_code::KEY_NUMPAD_MEMCLEAR = 210
key_code::KEY_NUMPAD_MEMADD = 211
key_code::KEY_NUMPAD_MEMSUBTRACT = 212
key_code::KEY_NUMPAD_MEMMULTIPLY = 213
key_code::KEY_NUMPAD_MEMDIVIDE = 214
key_code::KEY_NUMPAD_PLUSMINUS = 215
key_code::KEY_NUMPAD_CLEAR = 216
key_code::KEY_NUMPAD_CLEARENTRY = 217
key_code::KEY_NUMPAD_BINARY = 218
key_code::KEY_NUMPAD_OCTAL = 219
key_code::KEY_NUMPAD_DECIMAL = 220
key_code::KEY_NUMPAD_HEXADECIMAL = 221
```

[Back to contents](#contents)

## Leaving the keyboard out

A game with a window but without keys can leave the functions of this page out with [`exclude = ["keyboard"]`](project-file.md#core-exclude) in the section `[core]` of `zodiac.toml`. They and `key_code` do not exist then, and a script that uses one does not compile. [Leaving the window out](window.md#leaving-the-window-out) leaves the keyboard out too.

[Back to contents](#contents)
