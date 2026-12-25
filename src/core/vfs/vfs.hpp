// zodiac::vfs::Vfs: the virtual file system scripts (and, through the plugin ABI, plugins) open files through. Paths follow
// core/vfs/path.hpp; sources (folders, the host, later packs) are mounted at a mount point such as "/" or "data:/".
//
// Resolution: a path is served by the mounts of its mount ("" or "data:") whose mount point is the path or one of its folders, compared
// by fold_name segment by segment; the part below the mount point, spelled as given, goes to the source. Mounts are tried newest
// first, so every mount made after the start-up folders is in front of them: stat, open_read, remove and delete_directory take
// the first mount that decides the name (a mount that lacks it, or meets a file where a folder should be, passes the request on).
// Mount folders: a mount point, and every folder above one, is a directory whatever any source holds there (stat, open_read,
// writes, remove and list agree), so no mount's file or deletion marker of that fold (a patch's included) ever hides a mount
// point: everything below it is served by its mount, and a script mounts its packs after the start-up mounts anyway.
// Deletion markers (EntryKind::deleted, a patch pack's, or one a writable pack leaves on remove) hide files: a marker found
// first means the file of that name is gone from every older mount (stat and open_read fail with not_found, remove and
// delete_directory too, and list leaves the name out), but a folder of that fold in an older mount is still found, and nothing
// below the name is hidden by it: deleting a file never hides an unrelated folder. A folder is deleted file by file (a patch
// leaves a marker for every file of it): folders of a source with implied folders (a pack, Source::implied_folders) exist only
// for the files below them, so such a folder is shown (by stat, open_read's is_directory, writes, remove, delete_directory and
// list, in its parent's listing and as the listed folder itself) only while one of its files is: a folder every file of which a
// newer marker hides is no folder at all, so the lookup goes on to older mounts. A mount's own folder (a pack's root) is always
// shown. The check (folder_shown) costs one count lookup per mount when the folder holds more files than the newer mounts hold
// markers below it (Source::count_below); only otherwise are those markers (Source::markers_below, that folder's only) matched
// against the folder's files.
// rename, copy and move take both sides (see rename).
// Writes (open_write, write_file, the to side of rename, copy and move, host_file for writing) go, newest first, to the first
// writable mount, unless a read-only mount before it has the name: then they fail with read_only_pack (a file or a deletion
// marker there; a shown folder is is_directory), since the write would be hidden under it. When only read-only mounts cover a
// write, it fails with read_only_pack. Opening "a" or "r+" on a name the mount written lacks but an older mount provides starts
// the new file with the older one's bytes, so the file continues what the path read (a copy that fails removes the file it made).
// A write target of a source without host files (a pack) stores its bytes only at commit. remove takes the file from the first
// mount that has it, asking that source to leave a deletion marker when an older mount still provides a file of that name (an
// older folder does not count: the marker would not hide it; a pack leaves one, a folder cannot). create_directory goes to the
// newest writable mount. list merges every covering mount's entries (every kind) and the mount folders below the path by fold:
// each fold once, decided by the newest mount that decides it as lookups do (a mount folder first, then each mount newest
// first: a shown folder or a file no newer marker hides; listed as that mount spells it, every spelling it has), listed only
// when that entry is of the kind asked for. list of a path that is no shown folder fails as stat would (not_found, or
// not_a_directory for a file). "host:" paths (only parsed when host paths are on) go to the HostSource, which opens them exactly
// as given.
//
// Failures: Failure::code is the FileError; Failure::message is set for the failures with a text of their own:
// - the path rules (bad_path): `"<path>" leaves its mount`, `"<path>" is a host path; set [files] host_paths = true to use it`,
//   `"<path>" is not a valid file name`;
// - ambiguous: `"<path>" matches both "<a>" and "<b>"; rename one of them`, a and b the two real paths in the script's form
//   ("sounds/a.txt", "data:/A.txt"), sorted by bytes, as the failed lookup itself saw them; a source that cannot name them gives
//   `"<path>" matches more than one name; rename one of them`, so an ambiguity is never worded as a read failure; a new name
//   that the file system itself takes for an existing entry of another fold (Windows: an 8.3 short name, or a letter NTFS's upcase
//   table folds otherwise than Unicode does), so no file of that name can be made, gives
//   `"<path>" matches the existing "<b>" on this file system; use another name or rename that one`, b that entry's real path;
// - not_empty has no text of its own: "directory not empty" (a folder removed without recursive that still holds entries);
// - read_only_pack: `"<path>" is in a read-only pack; save files in data:/ instead`.
// Every other failure leaves message empty; failure_text gives `cannot read|write|delete|create "<path>": <reason_text>` for
// those, the verb chosen by the caller (read_failure_text, write_failure_text).
// A file operation on a path in folder form ("", "sounds/") fails with is_directory before any mount is asked.
//
// Dev mode: a lookup whose spelling differs from the names on disk only by case (a FolderSource found it case-insensitively, or
// the file system itself ignores case) warns once per path through the log:
// `warning: "<path>" was found as "<real path>"; use the real name, other systems may not find it`. With a release pack check set
// (zodiac run, vfs/startup.hpp), the first write to each path of the root mount that the check names, and that lands in a folder
// source (FolderSource; not a writable pack the script mounted, where the release can write too), warns once:
// `warning: "<path>" is written in a folder here, but the release puts it in a read-only pack, where writing fails; save files in data:/ instead`.
// Release mode (the default) never checks spelling.
//
// No C++ exception leaves any Vfs entry point. Anything thrown inside a file operation (an allocation failure, a logic error)
// becomes FileError::io, and in dev mode the log gets one line: `error: internal error in <operation> of "<path>": <what>`
// ("unknown exception" when it is no std::exception). mount and mount_folder return false, unmount returns 0 and changes nothing,
// and parse returns an error. The advisory callbacks (the log, the release pack check) are run so that a throw from them is
// reported the same way and never turns a finished operation into a failure.
//
// Threads: the file operations, mount and unmount may be called from any thread at any time. The mount table is copy-on-write
// behind a shared_mutex: a lookup copies a shared_ptr<const Table> under the shared lock and resolves without holding it, so a
// lookup sees the table of one moment and an unmount never waits for (or breaks) a read in progress; a reader keeps its source
// alive. The setters run before the Vfs is shared with other threads.
// One moment: every lookup's answer is one the mounts gave together at one moment between its start and its end, as far as the
// sources with deletion markers (packs) go, whose changes are what can make one mount's entry hide or show another's. A lookup that
// asked several mounts or decided a folder checks their change counts (Source::change_generation) and starts over when one
// moved; after 4 tries it holds their changes (Source::hold_changes, in one order) and decides on the frozen state, so the
// guarantee needs no luck and no lookup waits forever. A host folder that another program changes is seen as the system shows it
// at each ask (no lock can freeze it); its changes alone never make another mount's entry look shown or hidden.
#pragma once
#include <core/vfs/path.hpp>
#include <zodiac/plugin.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace zodiac::vfs {
// Append-only: a new code goes at the end, so no value ever moves.
enum class FileError:int{not_found=1,access_denied,damaged,is_directory,not_a_directory,read_only_pack,bad_path,ambiguous,io,not_empty,disk_full};
// "file not found", "access denied", "damaged data", "is a directory", "not a directory", "in a read-only pack", "invalid path",
// "ambiguous name", "input/output error", "directory not empty", "disk full".
std::string_view reason_text(FileError error) noexcept;
// deleted is a deletion marker (a patch pack hiding an older entry): a Source's stat and list report it; the Vfs never does.
enum class EntryKind{none,file,directory,deleted};
struct EntryInfo{
EntryKind kind=EntryKind::none;
std::uint64_t size=0;
// Milliseconds since 1970-01-01T00:00:00 UTC, rounded down.
std::int64_t modified_utc_ms=0;
// From a listing, the entry's name as the source stores it; from stat, the last segment of the path as asked (on every platform,
// so a file system that ignores case answers like one that does not).
std::string name;
// From a listing: fold_name(name) when the source already has it (Vfs::list folds the name itself otherwise); empty from stat.
std::string fold;
// From stat, for a directory: a deletion marker of this name lies in the same source too (a pack folder that is also a
// deleted file's name), so the older files of the name stay hidden when the folder itself is not shown.
bool marked=false;
};
// truncate ("w"), append ("a") and update ("r+") are a script's modes. seed is the Vfs's own: the open of a file an older mount's
// copy will start (an "r+" of a file only an older mount has). It makes a new file, and opens a file it finds there after all
// (another writer made it meanwhile) as it is, without emptying it; WriteTarget::made tells which, so only a new file is seeded.
enum class WriteMode{truncate,append,update,seed};
enum class ListKind{files,directories};
// Reads one opened file. Used by one thread at a time; different readers may run concurrently, also on one file.
class Reader{
public:
virtual ~Reader()=default;
// Fills buffer from offset on: the bytes read (fewer only at the end), 0 at or past the end, or -int(FileError) on failure.
virtual std::int64_t read_at(std::uint64_t offset,std::span<std::byte> buffer)=0;
// The size when the file was opened.
virtual std::uint64_t size() const=0;
};
// Writes one opened file (open_write). Used by one thread at a time. read_at reads what the file holds now, written bytes included
// (the "r+" mode of the script file object). commit() ends the writing: a folder's file has every byte already; a pack's write
// target stores its entry there (Task 8). Nothing is promised about bytes written after a failed write_at. A failed write_at,
// truncate or commit says why (disk_full, access_denied, io, ...).
class WriteTarget{
public:
virtual ~WriteTarget()=default;
virtual std::int64_t read_at(std::uint64_t offset,std::span<std::byte> buffer)=0;
virtual std::expected<void,FileError> write_at(std::uint64_t offset,std::span<const std::byte> bytes)=0;
// Writes bytes at the end of the file and returns the offset just past them. A target opened with WriteMode::append on a host
// file (a folder or a host path) writes at the file's real end at that moment (platform::File::append), after whatever another
// writer appended since the open; any other target (the default) writes at its own size(), which is the whole file as this target
// sees it (a pack's write target, whose entry is replaced as a whole at commit).
virtual std::expected<std::uint64_t,FileError> append(std::span<const std::byte> bytes);
virtual std::uint64_t size() const=0;
virtual std::expected<void,FileError> truncate(std::uint64_t size)=0;
virtual std::expected<void,FileError> commit()=0;
// Flushes what has been written so far (and, after commit, the stored entry) to the device, so it survives a crash of the system:
// a folder's file is File::sync_data. A source must really flush here, or fail; it may never report a flush it did not make.
virtual std::expected<void,FileError> sync()=0;
// Undoes an open_write that made a new file, before anything was committed: the file this open made is removed, and only while
// its name still leads to it (a file another writer put under the name since is left alone; a file this open found, not made,
// is never removed). True when a name was removed. A target that stores nothing before commit (a pack's) has nothing to undo:
// the default returns false.
// POSIX: the name is compared and then unlinked (File::remove_name); a file another writer renames onto the name in between,
// without holding the file's lock (which folder writers never take), would go instead. The window is two system calls wide, and
// only a failed seed copy discards.
virtual bool discard();
// Whether this open made the file (WriteMode::seed: a new file) rather than opening one that was there. A target that cannot tell
// answers true, so its seed is copied as before.
virtual bool made() const;
};
// What lies at any depth below a folder of a source (Source::count_below).
struct EntriesBelow{
std::uint64_t files=0;
std::uint64_t markers=0;
};
// A failure about one of two paths (rename, copy, move): to is false for the first (from), true for the second (to).
struct MoveError{
FileError code=FileError::io;
bool to=false;
};
// Something mounted: relative paths are '/'-joined valid names (parse_path's relative), "" for the source's own root folder.
// Every function may be called from several threads at once. A source with deletion markers gives EntryKind::deleted from stat,
// a null reader from open_read and appends them (kind deleted) in list; the Vfs hides the name in older mounts for them.
class Source{
public:
virtual ~Source()=default;
virtual std::expected<EntryInfo,FileError> stat(std::string_view relative)=0;
// A null reader for a deletion marker.
virtual std::expected<std::shared_ptr<Reader>,FileError> open_read(std::string_view relative)=0;
// truncate creates or empties the file, append creates it or keeps its bytes, update needs an existing file. The folder it is in must exist.
virtual std::expected<std::unique_ptr<WriteTarget>,FileError> open_write(std::string_view relative,WriteMode mode)=0;
// Appends the entries of folder relative (names, kinds; sizes and times may be 0). Deletion markers are appended too, even
// when the listing then fails with not_found (a folder that holds only markers): they still hide older names.
virtual std::expected<void,FileError> list(std::string_view relative,std::vector<EntryInfo>& out)=0;
// leave_marker: an older mount still provides the name, so a source that holds deletion markers leaves one in the file's place
// (the name stays gone); a source without markers (a folder) ignores it.
virtual std::expected<void,FileError> remove(std::string_view relative,bool leave_marker)=0;
// Creates one folder; succeeds when it already exists. Its parent must exist.
virtual std::expected<void,FileError> make_directory(std::string_view relative)=0;
virtual std::expected<void,FileError> remove_directory(std::string_view relative,bool recursive)=0;
// Moves the file from over to (replacing a file there) at once: true when done; false when this source cannot, so the Vfs copies
// and removes instead (a source without renames, or two places the system cannot rename between). The default returns false.
// A source with host files compares from and to itself (Vfs::rename does not, within one source): one file under two names (links
// to one another, by identity) is a success that changes nothing, and one entry under two spellings at most takes to's spelling
// of its last segment (a case-only rename).
virtual std::expected<bool,MoveError> rename(std::string_view from,std::string_view to);
// The host file behind relative, for the Vfs's own renames and copies between sources: with for_write the place a write of
// relative would create or replace (its folder must exist; a source that makes its root on the first write makes it here),
// otherwise the existing file. nullopt from a source that is no host folder (the default), or when this one has no such file
// to hand out; a failure as open_write or open_read would report it. A source without host files must make a truncating
// open_write's bytes replace the entry only at commit (a pack does), so Vfs::copy and Vfs::write_file never leave a part.
virtual std::expected<std::optional<std::filesystem::path>,FileError> host_file(std::string_view relative,bool for_write);
// Tells the source that the file relative was made, replaced or removed behind its back (through host_file), so whatever it
// caches about its folder is dropped. The default does nothing.
virtual void forget(std::string_view relative);
// Around a change the Vfs makes to file relative through host_file that succeeded (write_file, copy, write_from, and a rename
// between two sources, whose from side is removed): before_change runs just before the change and changed just after it, with
// what before_change returned, so a source that caches its folders can update the cache in place (one name added, removed or
// kept) instead of dropping it, as forget does. A write that fails (its temporary file came and went, and the target may or may
// not have been replaced) gets forget instead; a rename that fails changed nothing and gets neither. The defaults return nullopt
// and call forget.
virtual std::optional<std::int64_t> before_change(std::string_view relative);
virtual void changed(std::string_view relative,std::optional<std::int64_t> before,bool removed);
// The most bytes one file of this source can hold (its write target refuses more with disk_full). The Vfs refuses an "a" or "r+"
// whose older file, which would start the new one, is larger before anything is opened or allocated. The default is no limit.
virtual std::uint64_t max_file_size() const noexcept;
virtual bool read_only() const noexcept=0;
// When an entry exists at relative and its real spelling differs from relative (only by case), sets real to that spelling and
// returns true. Sources without case folding keep the default.
virtual bool real_spelling(std::string_view relative,std::string& real);
// After a lookup of relative failed with ambiguous: the two real paths (below the source's root) that matched first, sorted by bytes;
// or, when relative names no entry of its own and only the file system takes it for one, an empty first and that entry's path.
virtual std::optional<std::pair<std::string,std::string>> ambiguous_names(std::string_view relative);
// True for a source whose folders exist only for the files below them (a pack): the Vfs shows such a folder only while one of
// those files is shown. The default (a host folder, whose folders exist on their own) is false.
virtual bool implied_folders() const noexcept;
// How many files and deletion markers lie at any depth below folder relative ("" the source's root), for folder_shown: asked of
// a source with implied folders (its files) and of the newer mounts above one (their markers), so it should cost one lookup.
// The default (a source without markers or implied folders) is none.
virtual EntriesBelow count_below(std::string_view relative);
// Appends the name (below the source's root, as stored) of every deletion marker at any depth below folder relative, visiting
// only that folder's markers. The default (a source without markers) appends nothing.
virtual void markers_below(std::string_view relative,std::vector<std::string>& out);
// True for a source that can hold deletion markers (a pack); the default (a host folder) is false.
virtual bool holds_markers() const noexcept;
// Appends the path below folder relative ("a.txt", "deep/b.txt") of every file at any depth below it, each source walking its
// subtree once. The default walks list() folder by folder (a host folder); a pack scans its entries once.
virtual void files_below(std::string_view relative,std::vector<std::string>& out);
// A recursive remove_directory of relative that, at once (no change of this source can come between), also stores a deletion
// marker for each of markers (names below the source's root, below relative) that has no entry here after the removal, so the
// older files of those names stay hidden and a file another thread writes later is never replaced by one. Every name is checked
// first: on any failure nothing has changed. Only asked of a source that holds_markers; the default is remove_directory.
virtual std::expected<void,FileError> remove_directory_leaving(std::string_view relative,const std::vector<std::string>& markers);
// For lookups that ask several sources (Vfs::decide), whose answers must be of one moment. A source with deletion markers (a pack):
// - change_generation counts every change of what its lookups see. It is raised inside the exclusive section that publishes the
//   change, so a lookup that saw the new state reads the new count afterwards, and it only grows, so two reads that agree mean
//   nothing changed between them (no A-B-A).
// - hold_changes shares a lock every such section takes exclusively, so nothing changes while it is held; release_changes lets go.
//   A holder may still make lookups of the source (they take another lock), but must not change it.
// - changes_owner is what the count and the lock belong to (one storage mounted twice gives one), for taking several in one order.
// The defaults (a source without markers, whose own changes can never make an older mount's folder or file look shown when it was
// not) are 0, nothing, nothing and this.
virtual std::uint64_t change_generation() const noexcept;
virtual void hold_changes() noexcept;
virtual void release_changes() noexcept;
virtual const void* changes_owner() const noexcept;
};
struct Failure{
FileError code=FileError::io;
// The whole one-line text for the failures that have their own (see above); empty otherwise.
std::string message;
};
// What failed, for the text: `cannot read`, `cannot write`, `cannot delete`, `cannot create`.
enum class FileAction{read,write,remove,create};
// message when set, else `cannot <action> "<path>": <reason_text(code)>`, path through one_line.
std::string failure_text(FileAction action,std::string_view path,const Failure& failure);
inline std::string read_failure_text(std::string_view path,const Failure& failure){return failure_text(FileAction::read,path,failure);}
inline std::string write_failure_text(std::string_view path,const Failure& failure){return failure_text(FileAction::write,path,failure);}
// The FileError of a failed Reader::read_at or WriteTarget::read_at result (-int(FileError)); io for a value that names none.
FileError read_error(std::int64_t result) noexcept;
// A two-path failure (rename, copy, move): to tells which path it is about.
struct MoveFailure{
Failure failure;
bool to=false;
// move only: the copy succeeded, and removing from failed (from is still there, and so is the copy).
bool removing=false;
};
class HostSource;
class Vfs{
public:
using LogHandler=std::function<void(zodiac_log_level,std::string_view)>;
using PackCheck=std::function<bool(std::string_view relative)>;
Vfs();
~Vfs();
Vfs(const Vfs&)=delete;
Vfs& operator=(const Vfs&)=delete;
// Why a mount was refused: at is no valid VFS folder path (a host path included) or source is null; owner already has a live
// mount there; memory (or another internal failure) ran out.
enum class MountError{bad_point,taken,out_of_memory};
// Mounts source at at, in front of every mount made before it; nothing is mounted on a failure. owner identifies the mount for
// unmount; nullptr makes it permanent.
std::expected<void,MountError> try_mount(std::string_view at,std::shared_ptr<Source> source,bool writable,const void* owner) noexcept;
// try_mount, false on any failure.
bool mount(std::string_view at,std::shared_ptr<Source> source,bool writable,const void* owner) noexcept{return try_mount(at,std::move(source),writable,owner).has_value();}
// Removes every live mount owner made (none for nullptr) and returns how many. It cannot fail: each mount is marked gone (one
// atomic store) in the table every lookup shares, so lookups through it stop at once, and is then dropped from the table when
// memory allows (a gone mount that stays is skipped by every lookup, by try_mount's check and by unmount, so an owner reusing
// the address never inherits it). Reads already open keep their sources.
std::size_t unmount(const void* owner) noexcept;
// mount(at, a FolderSource for host, writable, owner); the source is read-only unless writable.
bool mount_folder(std::string_view at,const std::filesystem::path& host,bool writable,const void* owner=nullptr);
std::expected<EntryInfo,Failure> stat(std::string_view path);
std::expected<std::shared_ptr<Reader>,Failure> open_read(std::string_view path);
std::expected<std::unique_ptr<WriteTarget>,Failure> open_write(std::string_view path,WriteMode mode);
std::expected<void,Failure> remove(std::string_view path);
// Moves the file from over to at once: from as remove finds it (the first mount that has it; a read-only one fails with
// read_only_pack), to as open_write finds it (the newest writable mount covering it). One source renames itself (Source::rename);
// two sources that are both host folders, or a host path and a host folder, are renamed by the system (replace_file), after
// which both sources update what they cache (Source::changed). Whenever both sides are host files their identities are compared
// first (links followed; within one source by the source itself, on the paths it resolves): true when moved, or when from and to
// are one file (the same identity, a link to the other, or one entry under two spellings): nothing changes then, except that one
// entry of a folder source whose last segment to spells otherwise takes that spelling (a case-only rename, FolderSource::rename).
// An identity that cannot be read fails with its side's error, never guessed. false
// when only a copy can do it (a source without host files, two volumes) and the two are known to be different files; nothing has
// changed then. A folder on either side is is_directory, named by MoveFailure::to.
std::expected<bool,MoveFailure> rename(std::string_view from,std::string_view to);
// Copies the bytes of file from over to (created or replaced), so that to is always either its old file or the complete copy:
// - to a host file (a folder or a host path): a new temporary file beside it (temp_prefix, never visible to scripts) is written,
//   by the system's copy (platform::copy_file with create_new) when from is a host file too, else from open_read in 256 KiB
//   pieces, and then renamed over to (through a link at to, to what it names); the temporary file is removed after any failure,
//   and the source of to forgets the path. A replaced file keeps its permission bits (POSIX).
// - to anything else: open_write (truncate) in 256 KiB pieces, then commit, which a source without host files makes the moment
//   the entry changes (Source::host_file).
// from and to being one file (by identity, when both are host files) is a success that changes nothing.
// With sync, the copy's bytes reach the device before the rename (and, POSIX, the folder's new entry after it), or before commit
// returns for a target without host files (WriteTarget::sync after commit). A failure of the folder's flush or of
// WriteTarget::sync comes after the replace: the new file is then in place, only perhaps not on the device yet.
std::expected<void,MoveFailure> copy(std::string_view from,std::string_view to,bool sync=false);
// Replaces file path with bytes as copy does: to a host file through a temporary file and a rename, else through open_write
// (truncate) and commit. Failures as open_write's. sync as for copy (a sync failure may come after the replace).
std::expected<void,Failure> write_file(std::string_view path,std::span<const std::byte> bytes,bool sync=false);
// Replaces file path with the bytes of from (read in 256 KiB pieces) as write_file does: to a host file through a temporary file
// and a rename, else through open_write (truncate) and commit; to stays its old file after any failure. MoveFailure::to is false
// for a failure of from, true for one of path. sync as for copy.
std::expected<void,MoveFailure> write_from(std::string_view path,Reader& from,bool sync=false);
// The host file behind path, for a client that opens it itself (a pack file): found as open_read finds it, or, with for_write,
// the place open_write would write (the newest writable mount covering it; the file need not exist). writable is the serving
// mount's writability (always true for a host path). nullopt when the source serving it has no host files (a pack). Failures as
// open_read's or open_write's, a folder form included (is_directory).
struct HostFile{
std::filesystem::path path;
bool writable=false;
};
std::expected<std::optional<HostFile>,Failure> host_file(std::string_view path,bool for_write);
// Tells every source covering path that its file was made or changed outside the Vfs (after host_file), so their cached
// listings are dropped. Never throws.
void forget(std::string_view path) noexcept;
// rename, else copy then remove(from). A copy that finds one file on both sides removes nothing. A failed remove after the copy
// is MoveFailure::removing (both files are then there).
// sync only concerns that copy: a rename moves no data.
std::expected<void,MoveFailure> move(std::string_view from,std::string_view to,bool sync=false);
// The names in folder path of the kind asked for that match pattern ('*' any run, '?' one character), name and pattern compared by
// fold_name; sorted by fold, then by bytes, without duplicates.
std::expected<std::vector<std::string>,Failure> list(std::string_view path,ListKind kind,std::string_view pattern="*");
// Creates the folder (and, when recursive, every missing folder above it). An existing folder is a success.
std::expected<void,Failure> create_directory(std::string_view path,bool recursive);
// Removes the folder (with everything in it when recursive; it must be empty otherwise). A mount's own folder is never removed (access_denied).
// Recursive, in a mount that holds deletion markers (a writable pack), it also leaves a marker, in the same change of that source
// (Source::remove_directory_leaving: all or nothing, and never over a file written meanwhile), for every file below the folder
// that an older mount still provides, as remove does for one file: the folder's files stay deleted, an
// older pack's folder goes too (D1), and an older host folder stays as an empty folder (its files hidden, the folder itself
// a host folder's own). In a host folder over older mounts their files show again (it cannot hold markers). Every marker's name
// is checked before anything changes, so when an older host folder holds a name below the folder that the pack cannot store as
// an entry name (pack_format.hpp, canonical_entry_name), the delete fails as a whole with bad_path and changes nothing.
std::expected<void,Failure> delete_directory(std::string_view path,bool recursive);
void set_host_paths(bool enabled) noexcept{host_paths_.store(enabled,std::memory_order_relaxed);}
bool host_paths() const noexcept{return host_paths_.load(std::memory_order_relaxed);}
void set_dev_mode(bool enabled) noexcept{dev_mode_.store(enabled,std::memory_order_relaxed);}
bool dev_mode() const noexcept{return dev_mode_.load(std::memory_order_relaxed);}
void set_log(LogHandler log){log_=std::move(log);}
const LogHandler& log() const noexcept{return log_;}
void set_release_pack_check(PackCheck check){release_pack_check_=std::move(check);}
// Parses path under this Vfs's host path setting. Never throws: an internal failure is reported as `"<path>" is not a valid file name`.
std::expected<VfsPath,std::string> parse(std::string_view path) const noexcept;
// Called from inside a catch block: in dev mode, logs the exception being handled for operation on path. Never throws.
void report_internal_error(std::string_view operation,std::string_view path) const noexcept;
private:
struct Mount{
std::string mount;
std::string at;
std::string at_fold;
std::size_t at_segments=0;
std::shared_ptr<Source> source;
bool writable=false;
const void* owner=nullptr;
// Cleared by unmount; shared by every table holding the mount.
mutable std::atomic<bool> live{true};
bool alive() const noexcept{return live.load(std::memory_order_acquire);}
};
struct Table{
// Oldest first; a table only ever shares mounts (copying it allocates no mount).
std::vector<std::shared_ptr<const Mount>> mounts;
};
// A mount serving a path, and the part of the path below its mount point.
struct Target{
const Mount* mount=nullptr;
std::string_view sub;
};
// One side of a rename or copy: its source and the path below it, and its mount (none for a host path, which host_ serves).
struct End{
Source* source=nullptr;
const Mount* mount=nullptr;
std::string_view sub;
};
std::shared_ptr<const Table> snapshot() const;
// Where a write of a path goes (see Writes above).
std::expected<Target,Failure> writing_route(const Table& table,std::string_view path,const VfsPath& p) const;
// The reader of p in the first mount older than newer that decides it (decide): null when none has it or a deletion marker hides
// it; is_directory for a shown folder.
std::expected<std::shared_ptr<Reader>,Failure> older_reader(const Table& table,std::string_view path,const VfsPath& p,const Mount* newer) const;
// Whether a mount older than newer provides a file p (before any deletion marker; folders are passed over, since a marker would not
// hide them); an older mount that fails to answer counts as providing it, so a marker is left rather than a file shown again.
static bool older_provides(const Table& table,const VfsPath& p,const Mount* newer);
// Writes every byte of in into out from offset 0 on, in 256 KiB pieces; MoveError::to false for a failed read, true for a write.
// append writes each piece with WriteTarget::append instead of write_at (for a target opened in append mode, whose positional
// writes would differ by system: Linux's pwrite appends on an O_APPEND descriptor, Windows writes at the offset).
static std::expected<void,MoveError> fill(Reader& in,WriteTarget& out,bool append=false);
// from's side, found as open_read finds it (as remove does when removing: a read-only mount then fails with read_only_pack), and
// to's side, found as open_write finds it. Both view p.
std::expected<End,Failure> reading_end(const Table& table,std::string_view path,const VfsPath& p,bool removing) const;
std::expected<End,Failure> writing_end(const Table& table,std::string_view path,const VfsPath& p) const;
Failure end_failure(std::string_view path,const End& end,FileError code) const;
// After to was written by a rename or copy: the dev-mode checks a write gets.
void written(std::string_view path,const VfsPath& p,const End& end) noexcept;
// copy; true when from and to turned out to be one file (nothing was written).
std::expected<bool,MoveFailure> copy_file(std::string_view from,std::string_view to,bool sync);
// Copies every byte of in into out in 256 KiB pieces, then commits (and syncs, with sync) it.
static std::expected<void,MoveFailure> pump(Reader& in,WriteTarget& out,bool sync);
// Calls visit(Target) for the mounts covering p, newest first, until it returns true; returns whether one did. Allocates nothing
// unless a mount point below the root has to be compared by fold.
template<class Visit>
static bool visit_covering(const Table& table,const VfsPath& p,Visit&& visit);
// True when p is a mount folder: a mount point of its mount, or a folder above one (always a directory). Allocates nothing.
static bool leads_to_mount(const Table& table,const VfsPath& p);
// What one mount answers in a lookup (decide): nothing there, a file, a folder, a deletion marker, or a failure (the caller's
// ask kept it) that ends the lookup.
// marked_directory is a folder of a source that also holds a marker of its name: decide gives it as directory when the folder is
// shown, and as a marker (the older files of the name hidden) when it is not.
enum class Seen{none,file,directory,marked_directory,marker,stop};
struct Decided{
Target target;
Seen seen=Seen::none;
};
// What a source's stat result is in a lookup.
static constexpr Seen seen_of(const EntryInfo& info) noexcept
{
const EntryKind kind=info.kind;
return kind==EntryKind::file?Seen::file:kind==EntryKind::directory?(info.marked?Seen::marked_directory:Seen::directory):kind==EntryKind::deleted?Seen::marker:Seen::none;
}
// What folder_shown decided during one lookup, by mount and folder (fold): a folder's decision looks up files below it, whose
// lookups decide the newer mounts' folders of their names, and so on down, so markers and folders nested d deep would otherwise
// decide the same folders again and again (about 2^d of them). Filled only past the count check, so the usual lookup allocates nothing.
struct ShownMemo;
// The lookup order of every reading operation (see Resolution): asks the mounts covering p newest first (only those older than
// after, when after is set) through ask(Target)->Seen, until one decides: a file that no newer marker hides, a folder that
// folder_shown shows, or stop. A marker hides the older mounts' files of the name; a folder not shown and everything else
// passes the lookup on. seen is none when no mount decided. memo is the lookup's (folder_shown's own lookups pass theirs);
// without one, decide keeps one for itself. decide may make several attempts (the one-moment rule, see Threads), asking the same
// mounts again: start() runs before each attempt, so an ask that keeps state across mounts (list_directory's met_file) starts
// it anew and a dropped attempt leaves nothing in the answer.
struct NoStart{
void operator()() const noexcept{}
};
template<class Ask,class Start=NoStart>
static Decided decide(const Table& table,const VfsPath& p,const Mount* after,Ask&& ask,ShownMemo* memo=nullptr,Start start=Start{});
// A source's folder that an open_read found (is_directory): marked_directory when a marker of its name lies there too (stat's
// EntryInfo::marked), else directory. Asked only for folders, so file reads cost nothing more.
static Seen folder_seen(Source& source,std::string_view sub);
// Whether the folder p that mount holds (sub below it) is shown: always for a source without implied folders and for a mount's own
// folder; otherwise when the folder holds more files than the newer mounts covering p hold markers below it, or, failing that,
// more files than there are distinct names among those markers that are files of the folder and that a lookup (decide, as stat
// does) does not give as this mount's file. Each (mount, folder) is decided once per memo; without one, it keeps one for itself.
static bool folder_shown(const Table& table,const VfsPath& p,const Mount* mount,std::string_view sub,ShownMemo* memo=nullptr);
std::expected<VfsPath,Failure> parse_failure(std::string_view path) const;
Failure ambiguous_failure(std::string_view path,const Target& target) const;
// Both are advisory and never throw: whatever their work or the callbacks throw is reported by report_internal_error.
void check_spelling(std::string_view path,const VfsPath& p,const Target& target) noexcept;
// written: the source the write went to; only a FolderSource is checked.
void check_release_pack(std::string_view path,const VfsPath& p,const Source* written) noexcept;
void warn(std::string_view line) const;
mutable std::shared_mutex table_mutex_;
std::shared_ptr<const Table> table_;
// Serializes mount and unmount, which build the next table outside table_mutex_ so lookups only ever wait for a pointer swap.
std::mutex writer_mutex_;
std::shared_ptr<HostSource> host_;
std::atomic<bool> host_paths_{false};
std::atomic<bool> dev_mode_{false};
LogHandler log_;
PackCheck release_pack_check_;
// Dev mode: 64-bit hashes of the paths whose spelling was checked, in a fixed open-addressed table of atomics, so the usual lookup
// (a path already checked) takes no lock and allocates nothing. Bounded: when a probe run is full its first slot is overwritten, and
// a forgotten path is only checked again (its warning, if any, is still given once: see spelling_warned_).
static constexpr std::size_t checked_slots=4096;
static constexpr std::size_t checked_probes=8;
std::unique_ptr<std::atomic<std::uint64_t>[]> checked_;
bool checked(std::uint64_t hash) const noexcept;
void remember_checked(std::uint64_t hash) noexcept;
// The paths warned about: misspelled ones (dev mode) and release pack writes. Only touched when there is something to warn about,
// and each holds at most max_warned paths (past that, a warning may repeat rather than the set grow).
static constexpr std::size_t max_warned=4096;
std::mutex warned_mutex_;
std::unordered_set<std::string> spelling_warned_;
std::unordered_set<std::string> pack_warned_;
};
#if defined(ZODIAC_TEST_HOOKS)
namespace testing {
// Test hook (a ZODIAC_TEST_HOOKS tree only): hook(context) runs in every optimistic attempt of a lookup that tracks sources, after
// the sources answered and before their change counts are read again, so a test can change a source exactly there (it must not
// make a lookup itself, and runs on the lookup's thread). nullptr removes it. decide_fallbacks counts the lookups that gave up on
// optimism and decided while holding every tracked source's changes.
void set_decide_hook(void (*hook)(void* context),void* context) noexcept;
std::uint64_t decide_fallbacks() noexcept;
// hook(context) runs in a fallback while it holds every tracked source's changes, before its attempt (on the lookup's thread; it
// may start other threads that change sources, which must then wait for the hold). nullptr removes it.
void set_held_hook(void (*hook)(void* context),void* context) noexcept;
}
#endif
}
