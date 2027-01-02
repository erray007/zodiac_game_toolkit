# Releases and patches

How `zodiac build` packs a game for players, what to ship, what to back up, and how to ship asset updates as patches. The commands themselves are on [The zodiac command](command-line.md); the settings on [zodiac.toml](project-file.md). Part of the [Zodiac reference](index.md).

## Contents

- [What a release holds](#what-a-release-holds)
- [Shipping a game](#shipping-a-game)
- [Licence texts to ship](#licence-texts-to-ship)
- [The .zodiac folder and its backup](#the-zodiac-folder-and-its-backup)
- [How safe the pack is](#how-safe-the-pack-is)
- [Starting a release](#starting-a-release)
- [Writable release packs](#writable-release-packs)
- [Patches](#patches)
  - [Making a patch](#making-a-patch)
  - [Shipping a patch](#shipping-a-patch)
  - [What a patch cannot change](#what-a-patch-cannot-change)
  - [Patch messages at start-up](#patch-messages-at-start-up)
- [Literal path warnings](#literal-path-warnings)

## What a release holds

`zodiac build` compiles the scripts and writes the release folder, `<project>/release` by default:

- `<game>.exe`: the game, with the compiled scripts and the static modules inside it.
- The game's packed assets: every file [[build] assets](project-file.md#build-assets) declares, except the [[pack] exclude](project-file.md#pack-exclude) ones and `.zpk` files, in one encrypted pack. By default the pack is appended to the executable; with [[pack] external](project-file.md#pack-external) it is `<game>.zpk` next to it.
- The plain assets: the excluded ones and `.zpk` files, copied with their paths relative to the project (`sounds/readme.txt` goes to `release/sounds/readme.txt`). With [[pack] enabled](project-file.md#pack-enabled) false, every asset is plain.
- The DLL of each dynamic module, and the third-party DLLs those need that lie next to them.

The release finds its files exactly as `zodiac run` does: a packed asset is read by its project-relative path, without regard to case, so `read_file("Sounds/Door.ogg")` opens the asset `sounds/door.ogg` in both. Each packed asset keeps its file's modification time, so [file_modified](files.md#file_modified) agrees too.

A build replaces the files it writes and never deletes anything else in the release folder. Delete the folder before building when you want a clean one.

[Back to contents](#contents)

## Shipping a game

Ship the whole release folder, not only `<game>.exe`: the DLLs, the plain assets and an external pack belong to it. The game runs on any Windows computer without the kit.

A module may need a library that exists only as a DLL, such as BASS or FMOD: put that DLL next to the module's DLL (the kit's `modules` folder or the project's `plugins` folder), and the build ships it. DLLs of Windows itself are never shipped; that includes Microsoft's C++ runtime, so ship the matching Visual C++ Redistributable with your game, or put that DLL next to the module. Check each library's licence before you release a game.

With [[build.sign] command](project-file.md#buildsign-command), the build signs the executable (pack included) and every DLL it ships.

On Windows 10 version 2004 and later, a release (and the kit's `zodiac` command) uses Windows' Segment Heap, a faster memory manager for programs that make many small allocations. Older Windows silently keeps its classic heap, and the game runs on it unchanged.

[Back to contents](#contents)

## Licence texts to ship

Every game built with the kit has software by others inside its executable. Some of their licences allow that only when their text comes along with the game.

So copy the file `THIRD_PARTY_LICENSES` from the kit's own folder into the release folder, next to `<game>.exe`, and ship it unchanged. `zodiac build` does not do this for you. A later build leaves the file there, unless you delete the release folder yourself.

- The file holds the licence texts of the software that the kit puts into a game, and its first list says what is in every game.
- Licences that ask for their text in every copy of the program are, for example, those of Monocypher, toml++ and the MinGW-w64 runtime, which are in every game.
- SDL is in every game that has the window. It brings code by others, such as yuv2rgb, whose licence asks for the same. A game that [leaves the window out](window.md#leaving-the-window-out) has no SDL in it, but still needs the file for the rest.
- The file also names software that is only in the kit's tools, such as the linker. That does no harm in your game.
- Zodiac's own licence, in the file `LICENSE`, does not ask you to ship its text or to name Zodiac in your game.

Modules are not covered by that file:

- [zodiac modules](command-line.md#zodiac-modules) lists the licence each module states for itself. Look up what it asks for.
- A module can use other libraries, inside it or as a DLL next to it. Each has a licence of its own, which says what you may do and which texts to ship. Read it before you release the game.

[Back to contents](#contents)

## The .zodiac folder and its backup

The first build that packs assets makes the folder `.zodiac` in the project root, and prints `created .zodiac/pack.key; back it up, later builds and patches need it`. It holds:

- `pack.key`: the key that seals the game's packs. Every release and every patch of the game is sealed with it.
- `release.manifest`: what the last full release build packed. Patches are made against it.
- `.gitignore`: keeps the folder out of git.

Back up the whole `.zodiac` folder, and keep `pack.key` secret. Without `pack.key` and `release.manifest`, no patch the shipped game accepts can ever be made again: only a new full release. A git repository is no backup of them, since `.gitignore` keeps them out.

A damaged key is never replaced, since a new key would orphan every patch: the build stops with `error: .zodiac/pack.key is damaged (expected 64 hex digits); restore it from your backup`. A damaged manifest stops it with `error: .zodiac/release.manifest is damaged; restore it from your backup or delete it`. Deleting the manifest is safe for a full build, but then no patch can be made for the release it described.

[Back to contents](#contents)

## How safe the pack is

The pack keeps casual players from reading or changing the game's assets, but it is obfuscation, not protection: in this version the key is inside every packed executable, so anyone who has the game can extract it, and read or change its packs and patches. Keeping `pack.key` secret only keeps out people who do not have the game. A later version will hide the key better.

[Back to contents](#contents)

## Starting a release

A release starts in its own folder, which becomes `/`, with the player's data folder at `data:/` and its pack and patches in front of the folder. When its data does not fit together, it reports one of these and exits with code 2:

- `error: the game data is damaged (pack: wrong key or damaged pack)`: the pack is damaged or does not belong to this executable.
- `error: the game data is damaged (pack: unsupported pack (newer format))`
- `error: the game data is damaged (pack "<game>.zpk" is missing)`
- `error: the game data is damaged (pack "<game>.zpk" is from another build)`: an external pack must come from the same build as the executable. Ship the two together.
- `error: the game data is damaged (invalid build id)`, `error: the game data is damaged (invalid pack key)` or `error: the game data is damaged (invalid pack or file setting)`: the executable itself is damaged.
- `error: "<game>.zpk" is in use by another program`: see [Writable release packs](#writable-release-packs).
- `error: cannot read "<file>": <reason>`
- `error: cannot mount the game data: out of memory`
- `error: the game data does not match the modules it was built with`: a module DLL next to the game was replaced by one with another interface.

[Back to contents](#contents)

## Writable release packs

With [[pack] writable](project-file.md#pack-writable), the release mounts its external pack writable at `/`: every write to a name outside `data:/` goes into the pack. Only one copy of the game can hold the pack: a second start fails with `error: "<game>.zpk" is in use by another program`. When the system will not let the game write the pack (a read-only folder), it is mounted read-only instead. A name that a patch holds cannot be written any more (`"<path>" is in a read-only pack; save files in data:/ instead`), since the patch lies in front of the pack. For saves and settings, `data:/` is the better place.

The pack is flushed by itself only when the game exits; the game flushes it sooner by syncing or compacting. A file written into it survives a crash of the game only once the pack is flushed: by [file.sync](files.md#filesync) on that file, a [write_file](files.md#write_file) with `sync = true`, or a [compact_release_pack](packs.md#compact_release_pack), which writes the whole pack anew. A game that crashes loses whatever it wrote into the pack since then, while `data:/` keeps every save that `write_file` finished.

Every save into the pack adds the whole file again, and the old copy stays in the pack as wasted space, so the pack grows with every save and never shrinks by itself. [compact_release_pack](packs.md#compact_release_pack) rewrites it without that space, while the game runs: files open from the pack read on, and writes go on into the compacted pack. The game decides when, for instance at start-up or after a save, when [release_pack_wasted_bytes](packs.md#release_pack_wasted_bytes) is large. Compacting copies the whole pack, so it takes a moment for a large one.

```angelscript
void main()
{
// 16 MiB of old copies is worth a compact; without a writable release pack (zodiac run) there is nothing to do.
if(release_pack_wasted_bytes() > 16 * 1024 * 1024 && !compact_release_pack())
{
string reason = last_file_error();
}
}
```

[Back to contents](#contents)

## Patches

A patch is a small pack with the assets changed since the last full release build, so players can update a game without downloading it again.

[Back to contents](#contents)

### Making a patch

Change, add or delete assets in the project, then run `zodiac build --patch`. It writes `release/patches/patch_<n>.zpk`, numbering patches from 1, without compiling or linking anything. See [zodiac build --patch](command-line.md#zodiac-build---patch) for its messages.

Every patch is made against the last full release build, never against the previous patch: patch n holds every packed asset that changed, was added or was deleted since that release. So patch n re-ships every path changed since the release, and patches grow until the next full build, which starts again from nothing. When nothing changed, no patch is written.

[Back to contents](#contents)

### Shipping a patch

Since each patch holds every change since its release, players need only the newest one. Ship it in a `patches` folder next to the game's executable, or let the game's own updater save it in `data:/patches/`. At start-up the game mounts every patch it finds in both folders, the highest number in front; a gap in the numbers is fine.

A patch belongs to one full release: its pack records which build it was made for (`base_build`), and the game refuses a patch of another release, so an old patch never overrides a newer full release. This check guards against stale or mismatched patches, not against attackers, who can make patches with the key from the executable anyway.

[Back to contents](#contents)

### What a patch cannot change

- Scripts and modules: a patch carries asset files only, so any script change needs a full build.
- Plain assets: a new or changed plain asset (excluded from the pack) is in no patch. The build warns `warning: "<path>" is not packed; patches carry packed assets only, so ship it with the patch or build a full release`; ship the file by hand next to the patch, or build a full release.
- Moving a packed asset out of the pack (into [[pack] exclude](project-file.md#pack-exclude), or turning packing off) needs a full release build: `error: "<path>" moved out of the pack; that needs a full release build`.
- Without [[pack] enabled](project-file.md#pack-enabled) there are no patches: `error: --patch needs [pack] enabled`. Without a full release build first: `error: no release manifest in .zodiac; build a full release first`.

[Back to contents](#contents)

### Patch messages at start-up

A patch that cannot be used is left out, and the game goes on:

- `warning: ignoring "<path>": patch packs are named patch_<n>.zpk`: any other file or folder in a `patches` folder.
- `warning: ignoring "<path>": it was made as another patch number`: a patch renamed by hand.
- `warning: patch "<path>" belongs to another release of the game; it is not used`
- `error: cannot use patch "<path>": wrong key or damaged pack`, or another reason, such as `unsupported pack (newer format)`, the system's reason, or `out of memory`.
- `error: cannot use patch "<folder>": <reason>`: a `patches` folder that cannot be listed.

[Back to contents](#contents)

## Literal path warnings

`zodiac build` reads every compiled script for file paths written as string literals in calls that read files (`read_file`, `file_exists`, `file_size`, `file_modified`, `list_files`, the source of `copy_file` and `move_file`, a `file` opened with `r` or `rb`, a pack's `open` and `add_file`), and warns about each one the release cannot open:

```text
warning: main.zs:12: "sounds/door.ogg" is not among the declared assets, so the release cannot open it
```

The warning means the path matches no declared asset, no folder of one, and no file the build ships. It is never an error. A path is fine when some script writes it as a literal too (a save read back), or when it lies below a literal folder some script mounts a pack at. One `mount_pack` at `/`, or at a folder computed at run time, anywhere in the scripts turns every warning off, since that pack may hold any name. Paths in `data:/`, host paths and computed paths are never checked.

[Back to contents](#contents)
