# Files

Reading and writing the game's files: the virtual file system and its paths, the player's data folder, host paths, the `file` object and the file helper functions. Packs, which put files inside one encrypted file, have a page of their own: [Packs](packs.md). Part of the [Zodiac reference](index.md).

## Contents

- [The virtual file system](#the-virtual-file-system)
- [Paths](#paths)
- [The data folder](#the-data-folder)
- [Host paths](#host-paths)
- [Upper and lower case in names](#upper-and-lower-case-in-names)
- [Failures and their texts](#failures-and-their-texts)
- [Things to know about files](#things-to-know-about-files)
- [The file object](#the-file-object)
  - [class file](#class-file)
  - [file factory](#file-factory)
  - [file.open](#fileopen)
  - [file.read](#fileread)
  - [file.read_line](#fileread_line)
  - [file.write](#filewrite)
  - [file.size](#filesize)
  - [file.position](#fileposition)
  - [file.eof](#fileeof)
  - [file.seek](#fileseek)
  - [file.sync](#filesync)
  - [file.close](#fileclose)
  - [file.is_open](#fileis_open)
  - [file.error](#fileerror)
- [File helpers](#file-helpers)
  - [file_exists](#file_exists)
  - [directory_exists](#directory_exists)
  - [read_file](#read_file)
  - [write_file](#write_file)
  - [append_file](#append_file)
  - [delete_file](#delete_file)
  - [copy_file](#copy_file)
  - [move_file](#move_file)
  - [file_size](#file_size)
  - [file_modified](#file_modified)
  - [create_directory](#create_directory)
  - [delete_directory](#delete_directory)
  - [list_files](#list_files)
  - [list_directories](#list_directories)
  - [app_data_folder](#app_data_folder)
  - [last_file_error](#last_file_error)

## The virtual file system

Scripts never open files of the computer directly. They open paths of the game's virtual file system (VFS), which joins several sources into one tree:

- `/`, the root, is the game's own folder: the project folder in `zodiac run`, the folder of the executable in a release. A path without a mount, such as `sounds/door.ogg`, is a path of the root.
- `data:/` is the player's own data folder for this game, for saves and settings. See [The data folder](#the-data-folder).
- A release's packed assets, the patches, and the packs a script mounts with [mount_pack](packs.md#mount_pack) sit in front of the folders. A name is looked up in the newest mount first, so a pack mounted at `/` hides a file of the same name in the game folder. See [Packs](packs.md).
- With [`[files] host_paths`](project-file.md#files-host_paths) on, as by default, a script may also open any file of the computer by its full path. See [Host paths](#host-paths).

The same script opens the same bytes in `zodiac run` and in the release: in `zodiac run` the assets are files of the project folder, in a release they come from its pack, under the same names.

Many threads may use the file functions at the same time, and read files through the same mounts. One `file` object belongs to one thread at a time.

[Back to contents](#contents)

## Paths

A path names a file or a folder of the VFS. The rules are the same on every system:

- `\` counts as `/`, so BGT-style `sounds\door.ogg` works. Repeated separators count as one.
- A `.` segment is dropped, and `..` removes the segment before it. A `..` above the top of its mount fails with `"<path>" leaves its mount`.
- `data:` at the start (any case) names the data folder: `data:/save.txt` or `data:save.txt`. A leading `/` only marks the root.
- Every name in a path must be valid, or the path fails with `"<path>" is not a valid file name`. A valid name is not empty, is well-formed UTF-8, holds no control character and none of `< > : " | ? *`, does not end in `.` or a space, and is not a Windows device name (CON, PRN, AUX, NUL, CONIN$, CONOUT$, CLOCK$, COM0 to COM9, LPT0 to LPT9, with any extension and in any case). So a save named after player input never opens a device on Windows, and behaves the same on Linux.
- A path that ends in `/`, or is a mount's top (`""`, `"/"`, `"data:/"`), names a folder. A file function given such a path fails with `is a directory`.
- Names beginning with `.zodiac-tmp-` are reserved for the temporary files of safe saves: no script, listing or lookup ever sees one.

In error texts, `<path>` is the path as the script gave it, with control characters shown escaped (a line break as `\n`).

[Back to contents](#contents)

## The data folder

`data:/` is the folder where a game keeps the player's own files: saves, settings, downloaded patches. It lies in the player's application data folder, which [app_data_folder](#app_data_folder) gives:

- on Windows, `%APPDATA%`, such as `C:\Users\Ada\AppData\Roaming`;
- elsewhere, `$XDG_DATA_HOME`, or `~/.local/share` when `XDG_DATA_HOME` is not set to a full path.

Inside it, `data:/` is the folder [[game] data_folder](project-file.md#game-data_folder) names, such as `Erray Games/Space Rescue`, or, without that key, the folder named after the game (`[game] name` of `zodiac.toml`, or the project folder's name). Set `data_folder` so that no other program's folder of the same name becomes the game's `data:/`. The folder, with the folders above it, is made by the first write into `data:/` (a file or a folder), never at start-up, so a game that saves nothing leaves nothing behind. Until then `data:/` reads as an empty folder. Writing there never needs administrator rights.

When there is no application data folder, or the folder name cannot be used, `data:/` is not available, and the game reports `warning: data:/ is not available: <reason>` at start-up.

```angelscript
void main()
{
write_file("data:/settings.txt", "volume=80\n");
string settings = read_file("data:/settings.txt");
}
```

[Back to contents](#contents)

## Host paths

A host path is a full path of the computer: one starting with a drive letter (`C:/games/x.ogg`, `c:\x`), a network share (`//server/share/x`), or `host:` (any case, as in `host:/etc/hosts`, the way to write Linux paths).

Host paths are on by default ([`[files] host_paths`](project-file.md#files-host_paths)), so a game can keep files beside its data folder, in a folder of its studio, or open what the player names. A game that must never touch anything outside its own folders sets `[files] host_paths = false`: a host path then fails with `"<path>" is a host path; set [files] host_paths = true to use it`. A relative host path is resolved against the game folder. Host paths are not looked up case-insensitively: they open exactly the file the system names, and a release's packs never hold them.

[app_data_folder](#app_data_folder) gives the player's application data folder as a host path, so `app_data_folder() + "Erray Games/scores.zpk"` names a file there.

```angelscript
void main()
{
string folder = app_data_folder();
if(folder != "")
{
bool there = directory_exists(folder);
string shared_pack = folder + "Erray Games/scores.zpk";
}
}
```

[Back to contents](#contents)

## Upper and lower case in names

Names are matched without regard to case, on Windows and Linux alike, so a game made on Windows runs on Linux. The comparison folds each character to its Unicode upper case, as Windows' NTFS does: `IŞIK.ogg` on disk is found as `ışık.ogg` and as `işik.ogg`, but not as `İŞİK.ogg`. Text in different Unicode normal forms (a precomposed `ç` against `c` with a combining cedilla) does not match. On Windows, 8.3 short names (`LONGFI~1.OGG`) are not found either, exactly as on Linux.

Writing a name that exists in another case writes that file: writing `SAVE.TXT` changes an existing `save.txt`.

When a folder on Linux holds two names that differ only in case, a lookup that matches both fails with `"<path>" matches both "<a>" and "<b>"; rename one of them` (`"<path>" matches more than one name; rename one of them` when the source cannot name them).

On Windows, the file system itself may take a new name for an existing file whose name differs: an 8.3 short name such as `LONGFI~1.OGG`, or a letter that NTFS folds differently from Unicode. Creating a file or folder under such a name fails with `"<path>" matches the existing "<b>" on this file system; use another name or rename that one`, and the existing file is left untouched.

In `zodiac run`, a name spelled in another case than on disk works but warns once per path: `warning: "<path>" was found as "<real path>"; use the real name, other systems may not find it`. A release does not check spelling.

[Back to contents](#contents)

## Failures and their texts

The file functions follow one rule: a normal failure returns false (or -1, or an empty list) and records its text, while reading something that must exist throws.

- The helper functions that return a bool, and the lists, put the failure's text in [last_file_error](#last_file_error) and clear it on success.
- A `file` object keeps the text of its last failure in [file.error](#fileerror).
- [read_file](#read_file), [file_modified](#file_modified), a failing read of an open `file`, and [pack.read](packs.md#packread) throw.

The texts:

- A path rule's own text: `"<path>" leaves its mount`, `"<path>" is a host path; set [files] host_paths = true to use it`, `"<path>" is not a valid file name`, or an ambiguity's `"<path>" matches both "<a>" and "<b>"; rename one of them` (`"<path>" matches the existing "<b>" on this file system; use another name or rename that one` for a name Windows takes for another file).
- `"<path>" is in a read-only pack; save files in data:/ instead`: a write to a name that a read-only pack (a release's pack, a patch) holds or covers.
- Otherwise `cannot <verb> "<path>": <reason>`. The verb is `read` (reading, opening with `r`, `r+` of a missing file, the source of a copy or move), `write` (opening with `w` or `a`, `r+` otherwise, writing, syncing, the save when a file closes, write_file, append_file, the target of a copy or move), `delete` (delete_file, delete_directory, and the source of a move made by copying) or `create` (create_directory).
- The reasons: `file not found`, `access denied`, `damaged data`, `is a directory`, `not a directory`, `directory not empty`, `disk full`, `input/output error`, and, where no text of its own applies (such as a pack entry name that is too long), `invalid path`, `in a read-only pack` and `ambiguous name`.

```angelscript
void main()
{
if(!delete_file("missing.txt"))
{
string reason = last_file_error(); // "cannot delete \"missing.txt\": file not found"
}
}
```

[Back to contents](#contents)

## Things to know about files

- Saves are safe: [write_file](#write_file) and [copy_file](#copy_file) write a temporary file and rename it over the old one, so a failed save never leaves half a file. By default the new file survives a crash of the game, but not necessarily a crash of the whole system or a power cut. In a writable pack mount (see [Packs](packs.md#writable-and-read-only-packs)), a save survives a crash of the game only after [file.sync](#filesync), `sync = true`, `pack.flush` or a close of the pack; a writable release pack is flushed by itself only when the game exits, sooner only when the game syncs or compacts it (see [Writable release packs](releases.md#writable-release-packs)). Pass `sync = true` to flush it to the disk first, at the cost of a slower save. With `sync = true`, a false result may come after the new file has already replaced the old one (the flush after the rename failed): false then means the new bytes may not have reached the disk, not that the old bytes are still there. [file.sync](#filesync) flushes a file you write with the `file` object.
- Replacing a file makes a new file: it is no longer a hard link of any other name the old one had (those keep the old bytes). A symbolic link to an existing file is followed, and that file is replaced; a link whose target is gone is replaced by the file itself.
- A crash can leave a temporary file behind. It is removed later, once its name is more than a day old by the clock of the machine that finds it. On a folder shared between machines whose clocks differ by more than a day, one machine may remove another's live temporary file; that save then fails and keeps the old file, so no data is lost.
- Another program's changes to a folder may appear up to 2 seconds late in lookups and listings. On a FAT drive, they may not appear until the game's next write in that folder.
- A `file` opened with `w` is a stream you write, seek in and read back while it is open; it is emptied when it opens. To replace a file in one step, use [write_file](#write_file).
- `zodiac run` warns when a script writes a file of the game folder that the release puts into its read-only pack, where the write would fail: `warning: "<path>" is written in a folder here, but the release puts it in a read-only pack, where writing fails; save files in data:/ instead`.
- A copy made by [copy_file](#copy_file) gets the time of the copy, never the source's, and none of its read-only, hidden or system attributes. On Windows it keeps the source's alternate data streams but not its mark of the web (the Zone.Identifier stream), and leaves them out where the target's drive cannot hold them (FAT, exFAT). A copy of an encrypted file (EFS) is encrypted too, and fails with `access denied` where it cannot be.

[Back to contents](#contents)

## The file object

A `file` reads and writes one file step by step: a line at a time, a number of bytes at a time, or at a position.

[Back to contents](#contents)

### class file

```declaration
class file
```

The file type, a reference type. `file f;` makes one; `file@ f = file();` too. A file closes itself when the last handle to it goes. It belongs to one thread at a time.

```angelscript
void main()
{
file log_file;
if(log_file.open("data:/log.txt", "a"))
{
log_file.write("game started\n");
log_file.close();
}
}
```

[Back to contents](#contents)

### file factory

```declaration
file@ file()
```

Makes a closed file object.

- Returns: a handle to it.
- Errors: `out of memory`.

```angelscript
void main()
{
file@ f = file();
bool open_now = f.is_open; // false
}
```

[Back to contents](#contents)

### file.open

```declaration
bool file::open(const string&in path, const string&in mode)
```

Opens a file. An open file is closed first.

- Modes:
  - `r`: read an existing file.
  - `w`: create the file, or empty an existing one, then write (and read back).
  - `a`: create the file, or keep an existing one; every write goes to the end. In a folder, the end is the file's real end at the moment of the write, so bytes that [append_file](#append_file), another `file` or another program added meanwhile are kept, and [file.position](#fileposition) and [file.size](#filesize) move past them. In a writable pack mount, the file object writes a copy that replaces the pack's file when it closes, so its writes go to the end of what it saw when it opened.
  - `r+`: read and write an existing file, keeping its bytes.
  - Add `b` for binary mode: `rb`, `wb`, `ab`, `r+b` or `rb+`. Without `b`, the file is in text mode: reading turns `\r\n` into `\n` and skips a UTF-8 byte order mark at the start. Writing never converts anything, in either mode, so the bytes are the same on every system.
- Parameters:
  - `path`: the file's path.
  - `mode`: one of the modes above.
- Returns: true when the file is open; false, with [file.error](#fileerror) set, otherwise.
- Errors: `"<mode>" is not a file mode` for any other mode; an open file is then left as it was.

```angelscript
void main()
{
file f;
if(!f.open("sounds/missing.ogg", "rb"))
{
string reason = f.error; // "cannot read \"sounds/missing.ogg\": file not found"
}
}
```

[Back to contents](#contents)

### file.read

```declaration
string file::read()
string file::read(int64 count)
```

Reads from the position on: everything to the end, or `count` bytes (fewer at the end). The position moves past what was read. In text mode `\r\n` comes back as `\n`, and a `\r\n` is never cut in two by the count.

- Parameters: `count`, the bytes to read; 0 or less reads nothing.
- Returns: what was read; `""` at the end of the file.
- Errors: `file is not open`; `cannot read "<path>": <reason>`, such as `damaged data` for a damaged pack.

```angelscript
void main()
{
write_file("data:/notes.txt", "first line\r\nsecond line\r\n");
file f;
if(f.open("data:/notes.txt", "r"))
{
string start = f.read(5); // "first"
string rest = f.read(); // " line\nsecond line\n"
}
}
```

[Back to contents](#contents)

### file.read_line

```declaration
string file::read_line()
```

Reads up to the next line break, `\n` or `\r\n`, and moves past it. The line break is not part of the result.

- Returns: the line; `""` at the end of the file (check [file.eof](#fileeof) to tell an empty line from the end).
- Errors: `file is not open`; `cannot read "<path>": <reason>`.

```angelscript
void main()
{
write_file("data:/scores.txt", "Ada 120\nGrace 95\n");
file f;
array<string> lines;
if(f.open("data:/scores.txt", "r"))
{
while(!f.eof)
{
lines.insert_last(f.read_line());
}
}
// lines is "Ada 120", "Grace 95"
}
```

[Back to contents](#contents)

### file.write

```declaration
bool file::write(const string&in data)
```

Writes the bytes at the position (at the end in mode `a`), growing the file as needed, and moves the position past them.

- Parameters: `data`, the bytes to write.
- Returns: true when written; false, with [file.error](#fileerror) set, otherwise.
- Errors: `file is not open`; `file is not open for writing` for a file opened with `r`.

```angelscript
void main()
{
file f;
if(f.open("data:/game.log", "w"))
{
f.write("level 1\n");
f.write("level 2\n");
f.close();
}
}
```

[Back to contents](#contents)

### file.size

```declaration
int64 file::get_size() const
```

The property `size`: the file's size in bytes, growing as you write. 0 when the file is closed.

- Returns: the size.

```angelscript
void main()
{
write_file("data:/a.txt", "12345");
file f;
f.open("data:/a.txt", "rb");
int64 bytes = f.size; // 5
}
```

[Back to contents](#contents)

### file.position

```declaration
int64 file::get_position() const
```

The property `position`: the bytes from the start of the file to where the next read or write happens. 0 when the file is closed. In text mode a byte order mark at the start counts once anything has been read.

- Returns: the position.

```angelscript
void main()
{
write_file("data:/a.txt", "hello");
file f;
f.open("data:/a.txt", "rb");
f.read(2);
int64 at = f.position; // 2
}
```

[Back to contents](#contents)

### file.eof

```declaration
bool file::get_eof() const
```

The property `eof`: true when the position is at or past the end of the file, or the file is closed.

- Returns: whether nothing is left to read.

```angelscript
void main()
{
write_file("data:/a.txt", "x");
file f;
f.open("data:/a.txt", "r");
f.read();
bool done = f.eof; // true
}
```

[Back to contents](#contents)

### file.seek

```declaration
bool file::seek(int64 position)
```

Moves the position to a byte offset from the start of the file.

- Parameters: `position`, 0 to `size`.
- Returns: true when it moved; false, changing nothing, outside 0 to `size`.
- Errors: `file is not open`.

```angelscript
void main()
{
write_file("data:/a.txt", "abcdef");
file f;
f.open("data:/a.txt", "rb");
f.seek(4);
string tail = f.read(); // "ef"
bool moved = f.seek(100); // false
}
```

[Back to contents](#contents)

### file.sync

```declaration
bool file::sync()
```

Flushes what has been written so far to the disk, so it survives a crash of the system or a power cut. A file opened with `r` has nothing to flush and returns true. A file written into a writable pack mount is added to the pack again, whole, on each sync, so syncing after every line costs time that grows with the square of the file's size: sync once, or close the file, when the data must be safe.

- Returns: true when flushed; false, with [file.error](#fileerror) set (`cannot write "<path>": <reason>`), otherwise.
- Errors: `file is not open`.

```angelscript
void main()
{
file save;
if(save.open("data:/save.dat", "wb"))
{
save.write("checkpoint 3");
save.sync();
save.close();
}
}
```

[Back to contents](#contents)

### file.close

```declaration
void file::close()
```

Closes the file. A file written through a pack is saved into the pack here; when that fails, [file.error](#fileerror) holds the reason. Closing a closed file does nothing.

```angelscript
void main()
{
file f;
f.open("data:/a.txt", "w");
f.write("done");
f.close();
string problem = f.error; // "" when the save worked
}
```

[Back to contents](#contents)

### file.is_open

```declaration
bool file::get_is_open() const
```

The property `is_open`: whether the file is open.

- Returns: true while it is open.

```angelscript
void main()
{
file f;
bool before = f.is_open; // false
f.open("data:/a.txt", "w");
bool after = f.is_open; // true
}
```

[Back to contents](#contents)

### file.error

```declaration
string file::get_error() const
```

The property `error`: the text of the object's last failure (see [Failures and their texts](#failures-and-their-texts)). Every successful open, write, sync and seek clears it.

- Returns: the text, or `""`.

```angelscript
void main()
{
file f;
if(!f.open("no/such/folder/a.txt", "r"))
{
string reason = f.error; // "cannot read \"no/such/folder/a.txt\": file not found"
}
}
```

[Back to contents](#contents)

## File helpers

Functions that do one whole thing with a file or folder. The ones that return a bool or a list set [last_file_error](#last_file_error).

[Back to contents](#contents)

### file_exists

```declaration
bool file_exists(const string&in path)
```

Whether the path names a file (not a folder). An invalid path is simply false. It never touches [last_file_error](#last_file_error).

- Parameters: `path`, the path.
- Returns: true for a file.

```angelscript
void main()
{
bool saved = file_exists("data:/save.dat");
}
```

[Back to contents](#contents)

### directory_exists

```declaration
bool directory_exists(const string&in path)
```

Whether the path names a folder. It never touches [last_file_error](#last_file_error).

- Parameters: `path`, the path.
- Returns: true for a folder. The top of a mount (`""`, `"data:/"`) is always one.

```angelscript
void main()
{
bool root = directory_exists("/"); // true
bool music = directory_exists("music");
}
```

[Back to contents](#contents)

### read_file

```declaration
string read_file(const string&in path)
```

The whole file, its bytes exactly as they are (no text-mode conversion).

- Parameters: `path`, the file.
- Returns: the bytes.
- Errors: `cannot read "<path>": <reason>`, or a path rule's own text; `out of memory`.

```angelscript
void main()
{
write_file("data:/name.txt", "Ada");
string name = read_file("data:/name.txt"); // "Ada"
}
```

[Back to contents](#contents)

### write_file

```declaration
bool write_file(const string&in path, const string&in data, bool sync = false)
```

Writes a whole file, replacing any file of that name in one step: afterwards the file is either the old one or the complete new one, never a part. The folder must exist.

- Parameters:
  - `path`: the file.
  - `data`: its new bytes.
  - `sync`: true flushes the new file to the disk before it replaces the old one (see [Things to know about files](#things-to-know-about-files)).
- Returns: true when written; false, with [last_file_error](#last_file_error) set, otherwise.

```angelscript
void main()
{
dictionary save = {{"level", 4}};
if(!write_file("data:/save.txt", save.serialize(), true))
{
string reason = last_file_error();
}
}
```

[Back to contents](#contents)

### append_file

```declaration
bool append_file(const string&in path, const string&in data)
```

Adds bytes to the end of a file, creating it when it does not exist. A failure may leave part of the added bytes.

- Parameters:
  - `path`: the file.
  - `data`: the bytes to add.
- Returns: true when added; false, with [last_file_error](#last_file_error) set, otherwise.

```angelscript
void main()
{
append_file("data:/log.txt", "first\n");
append_file("data:/log.txt", "second\n");
string log_text = read_file("data:/log.txt"); // "first\nsecond\n"
}
```

[Back to contents](#contents)

### delete_file

```declaration
bool delete_file(const string&in path)
```

Deletes a file, from the newest mount that has it. When that is a writable pack and an older mount has the name too, the pack keeps a deletion marker, so [file_exists](#file_exists) is false afterwards; see [Packs](packs.md#deletion-markers).

- Parameters: `path`, the file.
- Returns: true when deleted; false, with [last_file_error](#last_file_error) set, otherwise.

```angelscript
void main()
{
write_file("data:/old.txt", "x");
bool removed = delete_file("data:/old.txt"); // true
bool again = delete_file("data:/old.txt"); // false: file not found
}
```

[Back to contents](#contents)

### copy_file

```declaration
bool copy_file(const string&in from, const string&in to, bool sync = false)
```

Copies a file, replacing any file at `to` in one step, as [write_file](#write_file) does. Copying a file onto itself (the same file under two spellings or two mounts) succeeds and changes nothing.

- Parameters:
  - `from`: the file to copy.
  - `to`: the copy's path; its folder must exist.
  - `sync`: true flushes the copy to the disk before it replaces the old file.
- Returns: true when copied; false, with [last_file_error](#last_file_error) set, otherwise. A failure to read names `from` (`cannot read`), a failure to write names `to` (`cannot write`).

```angelscript
void main()
{
write_file("data:/save.txt", "level 4");
copy_file("data:/save.txt", "data:/save.bak");
}
```

[Back to contents](#contents)

### move_file

```declaration
bool move_file(const string&in from, const string&in to, bool sync = false)
```

Moves or renames a file, replacing any file at `to`. Within one folder source it is a rename; between sources (a pack and a folder, two drives) it copies the file and then deletes the original. Moving a file onto itself succeeds and changes nothing, except that a `to` whose file name differs only in case renames the file on disk to that spelling (the folders above it keep theirs): this is how a name that `zodiac run` warns about is fixed from a script. On Linux, in a folder that itself ignores case (an ext4 folder with case folding, a FAT drive), the system keeps the old spelling, and the file keeps its name.

- Parameters:
  - `from`: the file to move.
  - `to`: its new path; the folder must exist.
  - `sync`: true flushes the copy to the disk, when the move has to copy.
- Returns: true when moved; false, with [last_file_error](#last_file_error) set, otherwise (`cannot delete "<from>": <reason>` when the copy worked but the original could not be deleted).

```angelscript
void main()
{
write_file("data:/new.txt", "x");
move_file("data:/new.txt", "data:/renamed.txt");
bool moved = file_exists("data:/renamed.txt"); // true
}
```

[Back to contents](#contents)

### file_size

```declaration
int64 file_size(const string&in path)
```

The size of a file in bytes.

- Parameters: `path`, the file.
- Returns: the size, or -1 when the path is not a file.

```angelscript
void main()
{
write_file("data:/a.txt", "1234");
int64 bytes = file_size("data:/a.txt"); // 4
int64 none = file_size("data:/missing.txt"); // -1
}
```

[Back to contents](#contents)

### file_modified

```declaration
date_time file_modified(const string&in path)
```

When a file or folder was last changed, in local time (the clock [date_time::now](time.md#date_timenow) reads). A file in a release's pack keeps the time its asset had when it was built.

- Parameters: `path`, the file or folder.
- Returns: the time.
- Errors: `cannot read "<path>": <reason>`, or a path rule's own text.

```angelscript
void main()
{
write_file("data:/save.txt", "x");
date_time saved = file_modified("data:/save.txt");
string when = saved.to_string("{dd}.{MM}.{yyyy} {HH}:{mm}");
}
```

[Back to contents](#contents)

### create_directory

```declaration
bool create_directory(const string&in path, bool recursive = true)
```

Creates a folder. With `recursive`, the missing folders above it are created too. An existing folder is a success.

- Parameters:
  - `path`: the folder.
  - `recursive`: false fails when the folder above does not exist.
- Returns: true when the folder exists afterwards; false, with [last_file_error](#last_file_error) set (`cannot create "<path>": <reason>`), otherwise.

```angelscript
void main()
{
create_directory("data:/saves/slot1");
write_file("data:/saves/slot1/game.txt", "level 2");
}
```

[Back to contents](#contents)

### delete_directory

```declaration
bool delete_directory(const string&in path, bool recursive = false)
```

Deletes a folder. Without `recursive` the folder must be empty; with it, everything inside goes too.

- Parameters:
  - `path`: the folder.
  - `recursive`: true deletes the contents as well.
- Returns: true when deleted; false, with [last_file_error](#last_file_error) set, otherwise: `cannot delete "<path>": directory not empty` for a full folder without `recursive`. In a writable pack mounted over an older folder, see [Packs](packs.md#deletion-markers).

```angelscript
void main()
{
create_directory("data:/temp/cache");
write_file("data:/temp/cache/a.bin", "x");
bool empty_only = delete_directory("data:/temp"); // false: not empty
bool all = delete_directory("data:/temp", true); // true
}
```

[Back to contents](#contents)

### list_files

```declaration
array<string>@ list_files(const string&in path, const string&in pattern = "*")
```

The names of the files in a folder (not in its subfolders), merged from every mount that covers it. The pattern may hold `*` (any run of characters) and `?` (one character); it is matched without regard to case.

- Parameters:
  - `path`: the folder.
  - `pattern`: which names to list.
- Returns: the names, sorted without regard to case. An empty array, with [last_file_error](#last_file_error) set, when the folder cannot be listed.
- Errors: `out of memory`.

```angelscript
void main()
{
create_directory("data:/saves");
write_file("data:/saves/b.sav", "");
write_file("data:/saves/A.sav", "");
write_file("data:/saves/notes.txt", "");
array<string>@ saves = list_files("data:/saves", "*.sav"); // "A.sav", "b.sav"
}
```

[Back to contents](#contents)

### list_directories

```declaration
array<string>@ list_directories(const string&in path)
```

The names of the folders in a folder, merged from every mount, sorted as [list_files](#list_files) sorts.

- Parameters: `path`, the folder.
- Returns: the names. An empty array, with [last_file_error](#last_file_error) set, when the folder cannot be listed.
- Errors: `out of memory`.

```angelscript
void main()
{
create_directory("data:/profiles/ada");
create_directory("data:/profiles/grace");
array<string>@ profiles = list_directories("data:/profiles"); // "ada", "grace"
}
```

[Back to contents](#contents)

### app_data_folder

```declaration
string app_data_folder()
```

The player's application data folder, the one [`data:/`](#the-data-folder) lies in, as a [host path](#host-paths): `%APPDATA%` on Windows (`C:/Users/Ada/AppData/Roaming/`), `$XDG_DATA_HOME` or `~/.local/share` elsewhere (`host:/home/ada/.local/share/`, with the `host:` prefix that Linux paths need). It always ends in `/`, so a file name can follow directly. Use it, with host paths on as by default, for files several games of one studio share, or to reach another game's folder.

- Returns: the folder; `""`, with [last_file_error](#last_file_error) set to `no per-user application data folder was found`, when the system has none.

```angelscript
void main()
{
string folder = app_data_folder();
if(folder == "")
{
string reason = last_file_error();
return;
}
// A pack all games of a studio share: create_directory(folder + "Erray Games") makes its folder first.
string shared_pack = folder + "Erray Games/scores.zpk";
}
```

[Back to contents](#contents)

### last_file_error

```declaration
string last_file_error()
```

The text of the last failure of a file helper on this thread (see [Failures and their texts](#failures-and-their-texts)). Every helper that returns a bool, the lists and [`app_data_folder`](#app_data_folder) set it on failure and clear it on success; `file_exists` and `directory_exists` never touch it.

- Returns: the text, or `""`.

```angelscript
void main()
{
if(!write_file("data:/no/such/folder/x.txt", "x"))
{
string reason = last_file_error(); // "cannot write \"data:/no/such/folder/x.txt\": file not found"
}
}
```

[Back to contents](#contents)
