# Administrator rights

Checking whether the game runs with administrator rights, and starting it again with them. Few games need this; one that writes into its own folder under Program Files does. Part of the [Zodiac reference](index.md).

## Contents

- [About administrator rights](#about-administrator-rights)
- [Elevation functions](#elevation-functions)
  - [is_admin](#is_admin)
  - [restart_as_admin](#restart_as_admin)
- [Elevation and screen readers](#elevation-and-screen-readers)

## About administrator rights

On Windows a program runs either with the user's normal rights or "elevated", with administrator rights. Elevation needs the user's consent at the User Account Control (UAC) prompt. A game that always needs administrator rights can ask for them at every start instead: set [`[release] run_as_admin`](project-file.md#release-run_as_admin) in `zodiac.toml`.

On Linux and other POSIX systems, "administrator" means running as root. There is no portable way for a program to become root, so a game cannot restart itself as root: ask the player to start it that way.

Prefer saving into `data:/`, the player's own data folder, which never needs administrator rights (see [Files](files.md#the-data-folder)).

[Back to contents](#contents)

## Elevation functions

The two functions. Neither can throw.

[Back to contents](#contents)

### is_admin

```declaration
bool is_admin()
```

Whether the game runs with administrator rights: elevated on Windows (or an administrator with UAC turned off), root on POSIX. The answer is read once, since it never changes while the game runs.

- Returns: true when it does.

```angelscript
void main()
{
bool admin = is_admin();
}
```

[Back to contents](#contents)

### restart_as_admin

```declaration
bool restart_as_admin()
```

Starts the game again with administrator rights, and ends this copy when that worked.

- When the game is elevated already (root on POSIX), it returns true at once and does nothing, so `if(!restart_as_admin())` means "we could not get the rights" on every system.
- On Windows it shows the UAC prompt and starts the same executable with the same arguments, in the folder the game was started in. In `zodiac run`, the kit's `zodiac` command starts again and runs the script again. When the elevated copy has started, this copy ends normally, with exit code 0: `main()` stops at this call and never sees it return. Its [on_exit](loop.md#saving-at-the-end-with-on_exit) runs, its files are saved and its modules shut down as after any end of `main()`.
- When the player declines the prompt, or the start fails, it returns false and the game goes on.
- It acts only when called from `main()` itself or from a script function `main()` calls. It returns false, starting nothing, when called from a global variable's initializer (which `zodiac build` runs too, so building never elevates), from another thread, or from a callback a native function runs, such as a sort's compare function.
- On POSIX, when the game is not root, it returns false.
- Returns: true when the game has (or, for the copy, will have) administrator rights; false when it goes on without them.

Things to know:

- A game started from a mapped network drive or a `subst` drive cannot restart elevated: the elevated copy does not see the user's drive letters, so the start fails and the function returns false.
- Started from a console, the elevated copy opens a console of its own, since an elevated program cannot share its parent's console. This includes `zodiac run`.
- The new copy waits until the old one has finished writing its files, at most 10 seconds. In `zodiac run`, every game run with the same `zodiac` executable shares that wait: another `zodiac run` started at that moment may wait up to 10 seconds too.

```angelscript
void main()
{
if(!is_admin())
{
if(!restart_as_admin())
{
// The player said no, or elevation is not possible here: carry on without the rights.
}
}
}
```

[Back to contents](#contents)

## Elevation and screen readers

The UAC prompt appears on Windows' secure desktop, where only a screen reader installed on the computer can run. NVDA reads the prompt only when NVDA is installed, not when it runs as a portable copy; Narrator always reads it. A player using a portable NVDA hears nothing at the prompt: Alt with the underlined letter of the Yes button accepts it (Alt+Y on English Windows; the letter depends on the language of Windows), and Escape declines it. Tell your players this before the game asks for administrator rights.

[Back to contents](#contents)
