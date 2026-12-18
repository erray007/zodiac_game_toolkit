# Packs

A pack is one encrypted file that holds many files, such as a mod, a level set or a downloaded asset bundle. A script can make packs, read and change them, and mount one into the [virtual file system](files.md#the-virtual-file-system) so that every file function reads through it. A release keeps the game's own assets in a pack too; see [Releases and patches](releases.md). Part of the [Zodiac reference](index.md).

## Contents

- [About packs](#about-packs)
- [Entry names](#entry-names)
- [Mounting a pack](#mounting-a-pack)
- [Writable and read-only packs](#writable-and-read-only-packs)
- [Deletion markers](#deletion-markers)
- [Speed of packs](#speed-of-packs)
- [The pack object](#the-pack-object)
  - [class pack](#class-pack)
  - [pack factory](#pack-factory)
  - [pack.open](#packopen)
  - [pack.close](#packclose)
  - [pack.is_open](#packis_open)
  - [pack.error](#packerror)
  - [pack.exists](#packexists)
  - [pack.list](#packlist)
  - [pack.count](#packcount)
  - [pack.size](#packsize)
  - [pack.add_file](#packadd_file)
  - [pack.add](#packadd)
  - [pack.remove](#packremove)
  - [pack.read](#packread)
  - [pack.extract](#packextract)
  - [pack.flush](#packflush)
  - [pack.compact](#packcompact)
  - [pack.wasted_bytes](#packwasted_bytes)
- [Mount functions](#mount-functions)
  - [mount_pack](#mount_pack)
  - [unmount_pack](#unmount_pack)
- [Release pack functions](#release-pack-functions)
  - [compact_release_pack](#compact_release_pack)
  - [release_pack_wasted_bytes](#release_pack_wasted_bytes)

## About packs

Every file in a pack is encrypted and authenticated with ChaCha20-Poly1305. The key is a password, stretched with Argon2id (8 MiB of memory, 3 passes), so opening a pack with a password takes a moment. A wrong password and a damaged pack look the same: `wrong key or damaged pack`. A read never returns bytes that fail their check; it fails with `damaged data` instead.

A pack is a plain file of a folder (the game folder, `data:/`, or a host path): it cannot lie inside another pack. A pack with the `.zpk` extension in a release's assets stays a plain file, so a script opens it with its own key in `zodiac run` and in the release alike.

The encryption keeps casual readers out: anyone who has both the pack and the password your game holds can read it. Do not treat a pack as protection against a determined player.

Pack objects belong to one thread at a time. The pack file under them, and every mount of it, may be read from many threads at once, also while one thread adds files.

[Back to contents](#contents)

## Entry names

A file in a pack has an entry name: a relative file path such as `sounds/door.ogg`. Names follow the [path rules](files.md#paths): `\` counts as `/`, and names are matched without regard to case. A name may not be a folder form, start with `data:`, be a host path or leave the top with `..`; such a name fails with `"<name>" is not a valid entry name`. A pack never holds a file and a folder of the same name.

[Back to contents](#contents)

## Mounting a pack

[mount_pack](#mount_pack) puts a pack's files into the virtual file system at a folder: mounted at `mods/`, the entry `music/intro.ogg` is read as `mods/music/intro.ogg`. A mount sits in front of everything mounted before it there, the game folder and the release's own pack included, so a mod pack mounted at `/` replaces the game's files of the same names. Lookups through a mount stop as soon as it is unmounted, while files already open read on.

A pack can be mounted at any folder of the root or of `data:/`, but never at a host path.

`zodiac build` warns about script paths that name no declared asset ([Literal path warnings](releases.md#literal-path-warnings)). One `mount_pack` at `/`, or at a folder computed at run time, anywhere in the scripts turns those warnings off, since such a pack may hold any name.

[Back to contents](#contents)

## Writable and read-only packs

A pack opened from a folder the game may write to is writable: [pack.add](#packadd), [pack.remove](#packremove) and the other changes work, and it may be mounted writable. A pack found through a read-only mount, or one the system will not let the game write, is read-only: every change fails with `cannot write "<path>": access denied`.

Through a writable mount, every file function writes into the pack: `write_file`, a `file` opened for writing, `delete_file`, `create_directory`. A file written this way is kept in memory and stored as one entry when it closes, so it holds at most 2 GiB: a bigger write fails with `cannot write "<path>": disk full` before anything is allocated. Each [file.sync](files.md#filesync) of such a file stores the whole file again, so syncing after every line costs time that grows with the square of the file's size: sync once, or close the file, when the data must be safe.

Through a read-only mount (a release's own pack, or a patch), writing a name the pack holds fails with `"<path>" is in a read-only pack; save files in data:/ instead`.

Any number of programs, two copies of your game among them, may open and read one pack at once. Only one at a time may write it: the first change (an add, a remove, a compact or a writable mount) takes the pack for the program that makes it until it closes the pack. While another program holds it, that change fails with `"<path>" is in use by another program`, and so does a change after another program wrote the pack since this one opened it (open it again to see what the other wrote). Opening and reading are never refused. A program that only reads sees the pack as it was when it opened it.

A write into a pack mount, such as `write_file` or a `file` closed after writing, is added to the pack at once but survives a crash of the game only once the pack is flushed: by [file.sync](files.md#filesync), [pack.flush](#packflush), or the pack's close (a game that ends normally closes every pack). A crash before that leaves the pack as it was at its last flush.

[Back to contents](#contents)

## Deletion markers

A pack mounted over other mounts can hide their files. When a writable pack holds a file that an older mount (the game folder, an older pack) also has, [delete_file](files.md#delete_file) removes the pack's file and leaves a deletion marker in its place: [file_exists](files.md#file_exists) is false for that name afterwards, and the older file stays where it is, hidden. A later write of the name replaces the marker. A name only an older mount has is deleted from that mount, as without the pack. Patches use markers to remove files of a release.

- A marker hides a file, never a folder: deleting a file never hides an unrelated folder of the same name.
- A folder of a pack exists only while one of its files is visible: a pack folder every file of which a newer marker hides is gone.
- A recursive [delete_directory](files.md#delete_directory) in a writable pack leaves a marker for every file below the folder that an older mount still provides, all in one change. An older pack's folder then goes too, but an older host folder stays as an empty folder: its files are hidden, while the folder itself is the host's own.
- When an older host folder holds a name below that folder which the pack cannot store as an entry name (one longer than 65,535 bytes), that recursive `delete_directory` fails as a whole with the reason `invalid path`, and changes nothing.

[Back to contents](#contents)

## Speed of packs

Packs store files in 16 KiB pieces, each checked on its own, so a seek reads and checks only the pieces it touches. Reading a whole file costs a little more than from a plain folder, and seeking within a file is about three times faster than it would be with larger pieces. Audio streamed from a pack works well.

[Back to contents](#contents)

## The pack object

A `pack` opens one pack file, to read it, change it or mount it.

[Back to contents](#contents)

### class pack

```declaration
class pack
```

The pack type, a reference type. `pack p;` makes one; `pack@ p = pack();` too. When its last handle goes, it closes itself: it saves its changes and removes the mounts it made.

```angelscript
void main()
{
pack mods;
if(mods.open("data:/mods.zpk", "secret", true))
{
mods.add("readme.txt", "My first mod");
mods.close();
}
}
```

[Back to contents](#contents)

### pack factory

```declaration
pack@ pack()
```

Makes a pack object that is not open yet.

- Returns: a handle to it.
- Errors: `out of memory`.

```angelscript
void main()
{
pack@ p = pack();
bool open_now = p.is_open; // false
}
```

[Back to contents](#contents)

### pack.open

```declaration
bool pack::open(const string&in path, const string&in key, bool create = false)
```

Opens the pack file at a VFS path with a password. An open pack is closed first.

- Parameters:
  - `path`: the pack file, a plain file of a folder mount or a host path.
  - `key`: the password.
  - `create`: true makes a new, empty pack when nothing is at `path` (in the newest writable mount covering it).
- Returns: true when the pack is open; false, with [pack.error](#packerror) set, otherwise:
  - `cannot read "<path>": file not found` when there is no file and `create` is false;
  - `wrong key or damaged pack`;
  - `unsupported pack (newer format)` for a pack made by a newer Zodiac;
  - `"<path>" is inside a pack; a pack file must be a plain file`;
  - `"<path>" is in use by another program`;
  - `"<path>.create.tmp" is not a file, so the pack cannot be created; remove it` when `create` makes a new pack and a folder or a link sits at the name a new pack is written under first;
  - `cannot read "<path>": <reason>` or `cannot write "<path>": <reason>` for a failure of the system.

```angelscript
void main()
{
pack levels;
if(!levels.open("data:/levels.zpk", "level key"))
{
string reason = levels.error; // "cannot read \"data:/levels.zpk\": file not found"
levels.open("data:/levels.zpk", "level key", true);
}
}
```

[Back to contents](#contents)

### pack.close

```declaration
void pack::close()
```

Saves the pack's changes (a failure sets [pack.error](#packerror)), removes every mount this object made and lets go of the file. Other pack objects of the same file, their mounts and files already opened through any mount keep the file open until the last of them goes.

```angelscript
void main()
{
pack p;
p.open("data:/a.zpk", "k", true);
p.add("note.txt", "hello");
p.close();
bool open_now = p.is_open; // false
}
```

[Back to contents](#contents)

### pack.is_open

```declaration
bool pack::get_is_open() const
```

The property `is_open`: whether the pack is open.

- Returns: true while it is open.

```angelscript
void main()
{
pack p;
bool before = p.is_open; // false
}
```

[Back to contents](#contents)

### pack.error

```declaration
string pack::get_error() const
```

The property `error`: the text of the object's last failure. Every success clears it.

- Returns: the text, or `""`.

```angelscript
void main()
{
pack p;
p.open("data:/a.zpk", "k", true);
if(!p.add("../outside.txt", "x"))
{
string reason = p.error; // "\"../outside.txt\" is not a valid entry name"
}
}
```

[Back to contents](#contents)

### pack.exists

```declaration
bool pack::exists(const string&in name) const
```

Whether the pack holds a file of that name. A deletion marker, an invalid name and a closed pack give false.

- Parameters: `name`, the entry name.
- Returns: true for a file.

```angelscript
void main()
{
pack p;
p.open("data:/a.zpk", "k", true);
p.add("Sounds/Door.ogg", "...");
bool found = p.exists("sounds\\door.ogg"); // true
}
```

[Back to contents](#contents)

### pack.list

```declaration
array<string>@ pack::list() const
```

The names of every file in the pack, sorted by their bytes. Deletion markers are left out.

- Returns: the names; empty for a closed pack.
- Errors: `out of memory`.

```angelscript
void main()
{
pack p;
p.open("data:/a.zpk", "k", true);
p.add("b.txt", "2");
p.add("a.txt", "1");
array<string>@ names = p.list(); // "a.txt", "b.txt"
}
```

[Back to contents](#contents)

### pack.count

```declaration
int pack::get_count() const
```

The property `count`: the number of files in the pack. 0 for a closed pack.

- Returns: the count.

```angelscript
void main()
{
pack p;
p.open("data:/a.zpk", "k", true);
p.add("one.txt", "1");
int files = p.count; // 1
}
```

[Back to contents](#contents)

### pack.size

```declaration
int64 pack::size(const string&in name) const
```

The size of one file in the pack, in bytes.

- Parameters: `name`, the entry name.
- Returns: the size, or -1 when there is no such file (or the pack is closed).

```angelscript
void main()
{
pack p;
p.open("data:/a.zpk", "k", true);
p.add("note.txt", "hello");
int64 bytes = p.size("note.txt"); // 5
}
```

[Back to contents](#contents)

### pack.add_file

```declaration
bool pack::add_file(const string&in vfs_path, const string&in name)
```

Adds a file of the virtual file system to the pack under an entry name, with its modification time. An entry of that name is replaced. The file is read in pieces, never held whole in memory.

- Parameters:
  - `vfs_path`: the file to add.
  - `name`: its entry name in the pack.
- Returns: true when added; false, with [pack.error](#packerror) set, otherwise: `pack is not open`, `"<name>" is not a valid entry name`, `cannot read "<vfs_path>": <reason>`, `cannot write "<path>": <reason>` (`access denied` for a read-only pack).

```angelscript
void main()
{
write_file("data:/score.txt", "120");
pack p;
p.open("data:/a.zpk", "k", true);
bool added = p.add_file("data:/score.txt", "saves/score.txt"); // true
}
```

[Back to contents](#contents)

### pack.add

```declaration
bool pack::add(const string&in name, const string&in data)
```

Adds a file with the given bytes, and the current time, to the pack. An entry of that name is replaced; its old bytes become [wasted bytes](#packwasted_bytes).

- Parameters:
  - `name`: the entry name.
  - `data`: the file's bytes.
- Returns: true when added; false, with [pack.error](#packerror) set, otherwise: `pack is not open`, `"<name>" is not a valid entry name`, `cannot write "<path>": <reason>`.

```angelscript
void main()
{
pack p;
p.open("data:/a.zpk", "k", true);
p.add("config.txt", "difficulty=hard");
}
```

[Back to contents](#contents)

### pack.remove

```declaration
bool pack::remove(const string&in name)
```

Removes a file from the pack; its bytes become [wasted bytes](#packwasted_bytes).

- Parameters: `name`, the entry name.
- Returns: true when removed; false, with [pack.error](#packerror) set, otherwise: `cannot delete "<name>" from the pack: file not found` (also for a deletion marker), `pack is not open`, `"<name>" is not a valid entry name`, `cannot write "<path>": <reason>`.

```angelscript
void main()
{
pack p;
p.open("data:/a.zpk", "k", true);
p.add("old.txt", "x");
bool removed = p.remove("old.txt"); // true
bool again = p.remove("old.txt"); // false
}
```

[Back to contents](#contents)

### pack.read

```declaration
string pack::read(const string&in name)
```

The bytes of one file of the pack.

- Parameters: `name`, the entry name.
- Returns: the bytes.
- Errors: `pack is not open`; `"<name>" is not a valid entry name`; `cannot read "<name>" from the pack: <reason>`, such as `file not found` or `damaged data`; `out of memory`.

```angelscript
void main()
{
pack p;
p.open("data:/a.zpk", "k", true);
p.add("story.txt", "Once upon a time");
string story = p.read("story.txt"); // "Once upon a time"
try
{
p.read("missing.txt");
}
catch
{
string reason = exception_info(); // "cannot read \"missing.txt\" from the pack: file not found"
}
}
```

[Back to contents](#contents)

### pack.extract

```declaration
bool pack::extract(const string&in name, const string&in vfs_path)
```

Writes one file of the pack to a file of the virtual file system, replacing it in one step as [write_file](files.md#write_file) does: afterwards that file is its old self or the whole entry.

- Parameters:
  - `name`: the entry name.
  - `vfs_path`: where to write it.
- Returns: true when written; false, with [pack.error](#packerror) set, otherwise: `cannot read "<name>" from the pack: <reason>`, `cannot write "<vfs_path>": <reason>`, `pack is not open`, `"<name>" is not a valid entry name`.

```angelscript
void main()
{
pack p;
p.open("data:/a.zpk", "k", true);
p.add("manual.txt", "Press space to jump.");
p.extract("manual.txt", "data:/manual.txt");
}
```

[Back to contents](#contents)

### pack.flush

```declaration
bool pack::flush()
```

Makes every change so far durable on the disk. Changes are flushed anyway when the pack closes; flush in between when a crash must not lose them. A crash before a flush leaves the pack as it was at its last flush.

- Returns: true when flushed (also when there was nothing to write); false, with [pack.error](#packerror) set, otherwise.

```angelscript
void main()
{
pack p;
p.open("data:/a.zpk", "k", true);
p.add("progress.txt", "chapter 2");
p.flush();
}
```

[Back to contents](#contents)

### pack.compact

```declaration
bool pack::compact()
```

Rewrites the pack without its [wasted bytes](#packwasted_bytes): every file is copied into a new pack file, which then replaces the old one. Files already open through a mount keep reading the old file. A failure changes nothing.

- Returns: true when compacted; false, with [pack.error](#packerror) set, otherwise (`cannot write "<path>": access denied` for a read-only pack; `damaged data` when a file fails its check).

```angelscript
void main()
{
pack p;
p.open("data:/a.zpk", "k", true);
p.add("a.txt", "first");
p.add("a.txt", "second");
if(p.wasted_bytes > 0)
{
p.compact();
}
int64 left = p.wasted_bytes; // 0
}
```

[Back to contents](#contents)

### pack.wasted_bytes

```declaration
int64 pack::get_wasted_bytes() const
```

The property `wasted_bytes`: the bytes of the pack file that hold nothing in use any more, such as replaced or removed files and old indexes. [pack.compact](#packcompact) gives them back. 0 for a closed pack.

- Returns: the wasted bytes.

```angelscript
void main()
{
pack p;
p.open("data:/a.zpk", "k", true);
p.add("big.txt", "x".repeat(1000));
p.remove("big.txt");
bool worth_compacting = p.wasted_bytes > 0; // true
}
```

[Back to contents](#contents)

## Mount functions

Putting a pack into the virtual file system, and taking it out.

[Back to contents](#contents)

### mount_pack

```declaration
bool mount_pack(pack@ p, const string&in at = "/", bool writable = false)
```

Mounts an open pack at a folder of the virtual file system, in front of everything mounted there before (see [Mounting a pack](#mounting-a-pack)). One pack object may mount its pack at several folders, but only once at each.

- Parameters:
  - `p`: the open pack.
  - `at`: the folder, of the root (`"/"`, `"mods/"`) or of `data:/`; never a host path.
  - `writable`: true lets file functions write into the pack through this mount (see [Writable and read-only packs](#writable-and-read-only-packs)).
- Returns: true when mounted; false, with `p.error` set, otherwise: `pack is not open`, a path rule's text for `at`, `cannot write "<path>": access denied` (writable on a pack that cannot change), `already mounted there`, `out of memory`.
- Errors: `Null pointer access` for a null handle.

```angelscript
void main()
{
pack mod;
mod.open("data:/mod.zpk", "secret", true);
mod.add("music/intro.ogg", "not really music");
if(mount_pack(mod, "mods/"))
{
bool found = file_exists("mods/music/intro.ogg"); // true
string bytes = read_file("mods/music/intro.ogg");
}
}
```

[Back to contents](#contents)

### unmount_pack

```declaration
void unmount_pack(pack@ p)
```

Removes every mount the pack object made. Lookups through them stop at once; files already open read on. It cannot fail. Closing the pack, opening another one with it, or its last handle going does the same.

- Parameters: `p`, the pack object.
- Errors: `Null pointer access` for a null handle.

```angelscript
void main()
{
pack mod;
mod.open("data:/mod.zpk", "secret", true);
mod.add("a.txt", "x");
mount_pack(mod, "mods/");
unmount_pack(mod);
bool found = file_exists("mods/a.txt"); // false
}
```

[Back to contents](#contents)

## Release pack functions

The release's own pack, when [[pack] writable](project-file.md#pack-writable) makes it writable, has no pack object: the game mounts it before any script runs, under a key the scripts never see. These functions reach it. See [Writable release packs](releases.md#writable-release-packs).

[Back to contents](#contents)

### compact_release_pack

```declaration
bool compact_release_pack()
```

Rewrites the writable release pack without its [wasted bytes](#release_pack_wasted_bytes), as [pack.compact](#packcompact) does, while it stays mounted and in use: files already open from it read on, and writes go on into the compacted pack. It never happens by itself; the game decides when. A failure changes nothing.

- Returns: true when compacted; false, with [last_file_error](files.md#last_file_error) set, otherwise: `no writable release pack is mounted` (in `zodiac run`, or a release whose pack is not writable), `cannot write "<game>.zpk": <reason>` (`damaged data` when a file fails its check), `out of memory`.

```angelscript
void main()
{
if(!compact_release_pack())
{
string reason = last_file_error(); // "no writable release pack is mounted"
}
}
```

[Back to contents](#contents)

### release_pack_wasted_bytes

```declaration
int64 release_pack_wasted_bytes()
```

The bytes of the writable release pack that hold nothing in use any more: replaced or deleted files and old indexes. [compact_release_pack](#compact_release_pack) gives them back.

- Returns: the wasted bytes; 0 without a writable release pack.

```angelscript
void main()
{
int64 wasted = release_pack_wasted_bytes(); // 0
}
```

[Back to contents](#contents)
