// zodiac::pack::PackStorage: one open pack file (layout in pack_format.hpp, spec 8.2 and 8.3 of the library-and-packs design),
// shared by every pack object, mount and reader of it in the process.
//
// Keys: KeySource is a password (Argon2id with the header's settings and salt, kdf 1) or a raw 256-bit key (kdf 0); either is
// the master key. Every chunk is sealed under the file key crypto::derive_file_key(master, salt), every index under the index
// key crypto::derive_index_key(file key). A key of the other kind than the header's is a wrong key. open wipes its master and
// key copies (the KeySource it is given included); the storage wipes its file and index keys when it closes (close, or the last
// release, which closes it: so when its last mount goes and at shutdown) and again when it is freed, and a reader its own copy
// when the reader is freed.
//
// Opening (open):
// - A new pack (create, and nothing at host; never with a window) gets a random salt, PackOptions' settings (std::invalid_argument
//   outside the header's limits) and its header, an empty index and a footer, made durable as flush does, in "<file>.create.tmp"
//   (created new and locked first), which then takes the pack's name only when nothing is there (platform::rename_no_replace;
//   another program's pack made meanwhile is opened instead, once), and its folder is flushed (POSIX) so the new name is durable
//   too. A crash during a create therefore leaves no pack at host, only the temporary file, which the next create removes when no
//   one holds its lock (a create in progress elsewhere holds it: in_use). A failure before the rename removes the temporary file.
//   Creates racing each other remove or rename the temporary name only while holding the lock of the file it names and having
//   checked that it names that file, and a create goes on only once its own file is locked and still named: so (where the file
//   system can lock) the pack's name only ever goes to a whole pack, and a create never succeeds with a file no name leads to; a
//   create that loses such a race fails with in_use. That holds where deletes are not POSIX-style too (FAT, the first Windows 10
//   releases): a removed temporary file keeps its name, delete pending, while the losing create holds it open, and that name
//   leads to no file for the loser (in_use) while a create meeting it finds it taken round after round (in_use as well, though
//   it would have won once the loser let go). An identity that cannot be read fails the open with the system's error. Anything at
//   the temporary name that is no regular file (a link, a folder, a device) is never removed, since no create made it: the open
//   fails with PackError::create_blocked (text `"<host path>.create.tmp"` kCreateBlockedText; the script names its own path).
//   A create in a folder that is itself being deleted (Windows: delete pending, its last handle still open) fails at once with
//   not_found, as it will once the folder is gone (platform::File::open says so of every name in such a folder), never in_use.
// - An existing pack is opened for reading and writing, or for reading only when the system refuses writing (access denied, or
//   a read-only file system: read_only() is then true). With window the pack lies at window->offset for window->size bytes of
//   the file (a pack inside an executable): it is read only, every offset in it is relative to window->offset, and nothing
//   outside the window is read.
// - A writable storage holds the file's exclusive lock (platform::File::lock_exclusive) for its writable life: from the open
//   (PackLock::at_open, and every new pack) or its first change (PackLock::at_first_change: claim, which every change makes) to
//   close (or the last release), released then with File::unlock even while readers keep the file open, and moved to the new
//   file by compact (the old one is unlocked). When another program (another process's storage) holds it, the open, or the
//   claim, fails with PackError::in_use (text `"<host path>" is in use by another program`; the script names its own path; a
//   change that claims for itself fails with access_denied). A storage that read the pack unlocked refuses its claim the same
//   way when the file changed since (another identity, size or last kFooterSize bytes: another program wrote it meanwhile), so
//   it never writes over an index it has not read. A lock taken at the open is checked against the file host names (another
//   program's compact may replace the file between the open and the lock): a replaced file is opened once more, else in_use.
//   Taking the lock also removes a "<file>.compact.tmp" a crashed compact left. A file system that cannot lock is used
//   unlocked. Read-only opens, and at_first_change opens until their first change, take no lock and are never refused for one.
//   On Linux NFS, flock is emulated with POSIX record locks, which belong to the process, so two opens in one process may not
//   conflict there (the registry already keeps one storage per file per process); other processes still do.
// - The header is decoded first: a newer version is PackError text kNewerFormatText, anything else wrong kWrongKeyText, before
//   any key is derived. A key derivation that throws (settings out of range, std::bad_alloc) is kWrongKeyText too.
// - The footer is the window's last kFooterSize bytes when they are complete (inspect_footer). A footer whose whole magic is
//   there but which is not complete (marked) was changed, since the magic is written only once the rest is durable (see
//   flush): the open fails with kWrongKeyText. Only when no whole magic ends the window (none: a truncated file, an interrupted
//   append or flush) is the window scanned backwards for the footer magic; the first whole magic found must be a complete
//   footer whose index authenticates, else kWrongKeyText: a marked or failing footer is never skipped, so nothing short of a
//   plain truncation or an unfinished flush ever opens a pack at an older generation. No footer at all is kWrongKeyText. The
//   index is opened with the header as its aad, decoded and validated (validate_index, with the data region ending where it
//   starts); any failure is kWrongKeyText. Header flags that are set are kNewerFormatText, checked only now, so a damaged
//   flags byte reads as damage while a real newer pack under the right key is named.
// - After a recovery, the first write truncates the file to the end of the recovered footer and flushes that to the device.
// - A process-wide registry, keyed by the canonical host path (std::filesystem::weakly_canonical) and the window (none, or its
//   offset and size), returns the storage already open there: the key is checked by deriving the file key from key and that
//   storage's header and comparing it in constant time (kWrongKeyText on a mismatch), create and options are ignored, and an
//   at_open request claims the lock of a storage that lacks it. The
//   registry's lock is not held while a storage loads (or a key is derived): a slot being loaded is waited for, as is a storage
//   being closed or freed, so two storages of one process never write one file. A storage leaves the registry when it closes.
// - Failures: PackError's action and failure give the text through vfs::failure_text: failure.message is set for the pack's
//   own texts (kWrongKeyText, kNewerFormatText, the in-use text); otherwise the system's FileError, action read for opening
//   and reading, write for creating.
//
// Durability (flush, the creation's index, compact's index): the index and the footer's first 32 bytes are written, then
// flushed to the device (sync_data, which also makes every chunk written before them durable), then the footer's 8-byte magic
// is written and flushed. A crash before the second flush leaves no whole magic, so the pack opens at its previous flush; a
// whole magic means the index and every chunk it names reached the device first.
//
// Entry ids and nonces (the binding rule: a (key, nonce) pair is never used twice):
// - A chunk's nonce is chunk_nonce(chunk index, entry id) under the file key, and a pack file keeps its salt, so its file key,
//   for life, compact() included. So every write of chunk bytes takes an id never used before in the file: a new id per add
//   (a replacement and a re-add after remove included) and per entry in compact(), drawn from crypto::random_bytes and drawn
//   again until it is non-zero and not among the ids this storage has seen (every id of the index it opened and every id it
//   has handed out since, kept for its whole life). Entries lost in a crash, and those of older indexes, are never known to
//   the storage, so for them the guarantee is the 64-bit random draw's (a collision chance of about n * m / 2^64 for n new and
//   m unknown ids). No chunk is ever rewritten in place under its old id.
// - Every index is sealed under the index key with a fresh random 12-byte nonce, never derived from the generation. The index
//   key is a key of its own, so an index nonce and a chunk nonce never share a key whatever their bytes.
//
// Changing (each needs an open, writable storage: io when closed, access_denied when read only):
// - add appends the entry's chunks after the last footer (or the chunks added since). A name that canonical_entry_name does not
//   give back unchanged is bad_path; an entry of more than 2^32 chunks is io. A replacement adds the old entry's stored bytes to
//   wasted_bytes. add_reader takes the bytes from a vfs::Reader in batches instead of from memory (MoveError::to false for a
//   failure of the reader, true for one of the pack). A failed add leaves the index as it was. A name below a file entry (any
//   of its folders is a file: "a.txt/x" while "a.txt" is one) is not_a_directory, and a name that is a folder of the pack (a
//   file lies below it) is is_directory, so a pack never holds a file and a folder of one fold (rename's to likewise).
// - add_deletion_marker stores a marker (stat's EntryKind::deleted; list and count leave it out; it hides older packs' entry in
//   patch order, Task 11). A later add of the name replaces it.
// - remove: false when there is no such file; a deletion marker is no file, so it is false for one too (and the marker stays).
//   The entry's stored bytes become wasted. With leave_marker the file is replaced by a marker (spelled as the file was), so the
//   name stays hidden in older mounts below a mount of the pack.
// - set_metadata replaces the metadata (key=value lines; Tasks 10 and 11), written by the next flush.
// - flush appends a new index (generation + 1) and footer, durable as above; the index and footer it supersedes are added to
//   wasted_bytes. Nothing to write is a success that writes nothing.
// - compact writes "<file>.compact.tmp" beside the file: the same header (salt, so the file key), every entry re-sealed under a
//   new id, and an index with wasted_bytes 0, durable as above; gives it the file's POSIX mode and lock, replaces the file with
//   it (platform::replace_file) and flushes the folder (POSIX). Readers already open keep reading the old file. A failure before
//   the replace removes the temporary file and changes nothing; a failure of the folder's flush after it is reported, with the
//   new file already in use. A chunk that fails authentication fails it with damaged.
// - close flushes, stops every lookup (stat and open_reader fail with not_found, list is empty), lets go of the file (its lock
//   is released at once, even while readers keep the file open) and leaves the registry; its flush's failure is returned. The
//   last holder's release closes the storage too, sending a failure to the log (set_log).
// - rename moves a file entry to another name (a file there is replaced, its stored bytes wasted) without touching its chunks:
//   they keep their id, so no nonce is used again. from missing (or a marker) is not_found (MoveError::to false); to a folder
//   of the pack is is_directory, an invalid to is bad_path (to true).
// - remove_folder removes every file entry below a folder (markers stay) and returns how many; none is not_found.
// - remove_folder_leaving does the same and, in that one change (under the writer mutex, published at once), stores a marker
//   for every name of markers (canonical entry names below the folder, else bad_path) that has no entry left after the
//   removal: a removed file's entry becomes the marker in place; an existing marker stays. Every name is checked, and every
//   node made, before anything changes, so a failure changes nothing; a file another thread adds later replaces its marker as
//   any add does, never the other way round. Its folder being a file is not_a_directory, no file below it not_found.
// Lookups: names are compared by fold_name, as VFS paths are. stat gives the entry (EntryInfo::name its last segment as asked),
// or a directory for a folder of the pack: a name that some file entry's name continues with '/' (folders hold no markers of
// their own, and a folder holding only markers is none). A marker is a file's (it hides older files of its name, never a
// folder: vfs.hpp), so a name that is both a marker and a folder with files is that folder. list gives the names of the files
// sorted by bytes; count is the number of files. count_below gives the files and markers at any depth below a folder ("" the
// whole pack; a marker of the folder's own name is not below it) from the folder counts, in one lookup; markers_below appends
// the stored names of the markers below a folder from an ordered index of the markers' folds, visiting only that folder's
// range (the index changes with the markers, its nodes made and freed outside the exclusive lock). For a mount (pack_source.hpp):
// - open_mounted is open_reader that gives a null reader for a deletion marker (the name is hidden below it) and is_directory
//   for a folder; the reader holds holder (the storage, so a mounted file keeps it) for its life.
// - stored_name is a file entry's name as stored.
// - place is what a new file named name would meet: not_a_directory when one of its folders is a file entry, else the kind of
//   name itself (none, file, deleted or directory).
// - list_folder appends the entries directly in a folder ("" the root): files and markers (EntryKind::deleted) with their
//   stored last segment, size and time, and each folder below with files once, spelled as the smallest (by bytes) of its
//   spellings, every one with its fold. A folder holding only markers gets them appended and then not_found; a file is
//   not_a_directory, anything else not_found. It reads every entry (lists are rare; lookups are what is fast).
// - Folders are counted per fold, so stat and open_mounted find one in one hash lookup, kept current by every change.
// - A lookup folds the name into a stack buffer (kStackFold bytes, every usual name; a longer one into a string) and finds it by
//   that view (heterogeneous lookup), so a lookup that finds an entry allocates nothing but what it returns.
// open_reader takes, at open, the current
// file, the entry's id, size and offset, the chunk size and the file key, and never looks at the storage again: a compact or a
// replacement cannot change what it reads. It reads only the chunks a read touches, verifying each, and keeps one decrypted
// chunk; a chunk that fails authentication (or is cut short) is damaged, and no unauthenticated byte is ever returned. Readers
// are used by one thread at a time each, any number at once.
//
// Exceptions: std::bad_alloc from open, add, add_reader, flush and compact when memory runs out (open leaves a pack it was making
// removed, and a failed add leaves the index as it was); std::invalid_argument from open for PackOptions outside the header's
// limits when it creates a pack. Every other failure is returned.
//
// Threads: every function may be called from any thread. Changes are serialized by a writer mutex, held for the whole write (a
// large add or a compact); what lookups read is behind a std::shared_mutex, which lookups share and a change takes exclusively
// only to publish its result (a record, a swapped file), so a lookup never waits for a write's I/O or encryption. A change makes
// the nodes it adds before taking it exclusively and frees the ones it drops after releasing it: inside, it links and unlinks
// nodes and counts, and allocates only when a hash table's bucket array must grow (a reserve, amortized like a vector's
// growth and rare). The scans of list_folder and remove_folder read without the exclusive lock. Every publish also takes the
// changes mutex exclusively first and raises the change count before releasing both (change_generation, hold_changes: the Vfs's
// one-moment lookups). Lock order: the registry's mutex, then a storage's writer mutex, then its changes mutex, then its shared
// mutex; none is held while taking an earlier one. A Vfs lookup holds several storages' changes mutexes (shared, in address order)
// and takes their shared mutexes inside; a publish never takes another storage's lock.
#pragma once
#include <core/pack/crypto.hpp>
#include <core/pack/pack_format.hpp>
#include <core/vfs/vfs.hpp>
#include <platform/file.hpp>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

namespace zodiac::pack {
inline constexpr char kWrongKeyText[]="wrong key or damaged pack";
inline constexpr char kNewerFormatText[]="unsupported pack (newer format)";
// After `"<path>"`.
inline constexpr char kInUseText[]=" is in use by another program";
// After `"<path>.create.tmp"`: something that is no regular file there blocks creating the pack at <path>.
inline constexpr char kCreateBlockedText[]=" is not a file, so the pack cannot be created; remove it";
struct PackOptions{
std::uint32_t kdf_kib=crypto::kDefaultKdfKib;
std::uint32_t kdf_passes=crypto::kDefaultKdfPasses;
std::uint8_t chunk_log2=kDefaultChunkLog2;
};
struct PackLocation{
std::uint64_t offset;
std::uint64_t size;
};
// When a writable storage takes the file's exclusive lock: at the open (a writer that must hold the pack from the start: the
// release's writable pack, zodiac build), or at its first change (a script's pack.open: two copies of a game read one pack
// side by side, and only a writer is refused). A new pack is locked at its creation either way.
enum class PackLock{at_open,at_first_change};
using KeySource=std::variant<std::string,crypto::Key>;
struct PackError{
vfs::FileAction action=vfs::FileAction::read;
vfs::Failure failure;
// Another program holds the pack open for writing (failure.message names the host path).
bool in_use=false;
// A create found something that is no regular file at "<host path>.create.tmp" (failure.message names it); it is left there.
bool create_blocked=false;
};
#if defined(ZODIAC_TEST_HOOKS)
class PackStorage;
namespace testing {
// Test hook: true when every byte of storage's file key and index key is zero (close wiped them). A test reads it after a close,
// while the storage object itself is still alive (a shared_ptr held).
bool pack_keys_wiped(const PackStorage& storage) noexcept;
}
#endif
class PackStorage{
public:
using Log=std::function<void(std::string_view line)>;
static std::expected<std::shared_ptr<PackStorage>,PackError> open(const std::filesystem::path& host,KeySource key,bool create,const PackOptions& options={},std::optional<PackLocation> window={},PackLock lock=PackLock::at_open);
// Takes the write lock now, for a storage opened with PackLock::at_first_change (nothing when it holds it already): what the
// first change would do, with its text, so a caller can name the failure. Every change claims by itself too (failing with
// access_denied when it cannot). in_use (`"<host path>" is in use by another program`) when another program holds the lock or
// changed the file since this storage read it; io when closed, access_denied when read only.
std::expected<void,PackError> claim();
~PackStorage();
PackStorage(const PackStorage&)=delete;
PackStorage& operator=(const PackStorage&)=delete;
std::expected<void,vfs::FileError> add(std::string_view name,std::span<const std::byte> bytes,std::int64_t modified_utc_ms);
std::expected<void,vfs::MoveError> add_reader(std::string_view name,vfs::Reader& from,std::int64_t modified_utc_ms);
std::expected<void,vfs::FileError> add_deletion_marker(std::string_view name);
std::expected<bool,vfs::FileError> remove(std::string_view name,bool leave_marker=false);
std::expected<vfs::EntryInfo,vfs::FileError> stat(std::string_view name) const;
std::expected<vfs::EntryKind,vfs::FileError> place(std::string_view name) const;
// Names up to this many bytes are folded on the stack by lookups.
static constexpr std::size_t kStackFold=256;
std::vector<std::string> list() const;
std::size_t count() const;
std::uint64_t wasted_bytes() const;
std::expected<std::shared_ptr<vfs::Reader>,vfs::FileError> open_reader(std::string_view name) const;
std::expected<std::shared_ptr<vfs::Reader>,vfs::FileError> open_mounted(std::string_view name,std::shared_ptr<const void> holder) const;
std::optional<std::string> stored_name(std::string_view name) const;
std::expected<void,vfs::FileError> list_folder(std::string_view folder,std::vector<vfs::EntryInfo>& out) const;
// The file entries and markers at any depth below a folder.
struct Below{
std::uint64_t files=0;
std::uint64_t markers=0;
};
Below count_below(std::string_view folder) const;
void markers_below(std::string_view folder,std::vector<std::string>& out) const;
void files_below(std::string_view folder,std::vector<std::string>& out) const;
std::expected<std::size_t,vfs::FileError> remove_folder_leaving(std::string_view folder,const std::vector<std::string>& markers);
std::expected<void,vfs::MoveError> rename(std::string_view from,std::string_view to);
std::expected<std::size_t,vfs::FileError> remove_folder(std::string_view folder);
std::expected<void,vfs::FileError> flush();
std::expected<void,vfs::FileError> compact();
std::string metadata() const;
std::expected<void,vfs::FileError> set_metadata(std::string metadata);
std::expected<void,vfs::FileError> close();
bool is_open() const;
bool read_only() const noexcept{return read_only_;}
// For Vfs lookups (vfs::Source::change_generation, hold_changes): a count raised by every change of what lookups read (inside the
// exclusive section that publishes it), and a shared hold under which nothing changes. A holder may look up but must not change
// the storage (its own change would wait for its own hold).
std::uint64_t change_generation() const noexcept{return changes_.load(std::memory_order_acquire);}
void hold_changes() const noexcept{changes_mutex_.lock_shared();}
void release_changes() const noexcept{changes_mutex_.unlock_shared();}
// Where a failure of the closing flush on release is reported: once set, later calls change nothing. The line is
// `error: cannot write "<name>": <reason>`.
void set_log(std::string name,Log log);
private:
struct Entry{
IndexEntry record;
// Bytes on disk (stored_size), 0 for a marker.
std::uint64_t stored=0;
};
// The file entries and markers below a folder, at any depth.
struct FolderCount{
std::size_t files=0;
std::size_t markers=0;
};
struct FoldHash{
using is_transparent=void;
std::size_t operator()(std::string_view fold) const noexcept{return std::hash<std::string_view>{}(fold);}
};
// By fold_name, looked up by string_view without allocating.
using Entries=std::unordered_map<std::string,Entry,FoldHash,std::equal_to<>>;
using EntryNode=Entries::node_type;
// By the folder's fold ("a" and "a/b" for an entry "a/b/c"), looked up by string_view without allocating.
using Folders=std::unordered_map<std::string,FolderCount,FoldHash,std::equal_to<>>;
using FolderNodes=std::vector<Folders::node_type>;
// The folds of the markers, ordered, so the markers below a folder are one range ("<fold>/" and on).
using Markers=std::set<std::string,std::less<>>;
using MarkerNode=Markers::node_type;
PackStorage()=default;
static std::expected<std::unique_ptr<PackStorage>,PackError> load(const std::filesystem::path& host,const KeySource& key,bool create,const PackOptions& options,std::optional<PackLocation> window,PackLock lock);
static std::shared_ptr<PackStorage> share(std::unique_ptr<PackStorage> storage);
PackError in_use_error() const;
std::expected<void,PackError> lock_file(platform::File& file) const;
// Whether file is still the file host_ names (links followed): a compact of another program may replace it between an open and
// its lock. See file_at.
std::expected<bool,std::error_code> names_file(const platform::File& file) const;
// Whether path names file (links followed): false when it names another file or nothing; the system's error when an identity
// cannot be read (the caller reports that as the failure it is, never as "in use").
static std::expected<bool,std::error_code> file_at(const platform::File& file,const std::filesystem::path& path);
// Makes a new pack at host_ through "<file>.create.tmp", renamed into place only once complete (see open). True with the storage
// made; false when another program made the pack meanwhile (the caller opens that one).
std::expected<bool,PackError> create_file(const PackOptions& options,const KeySource& key);
// With the lock just taken: removes a "<file>.compact.tmp" a crash left (the lock proves no compact of the file is running).
void discard_compact_leftover() const noexcept;
// claim with writer_mutex_ held.
std::expected<void,PackError> claim_writing();
std::expected<void,PackError> create_new(const PackOptions& options,const KeySource& key);
std::expected<void,PackError> read_existing(const KeySource& key);
std::expected<void,PackError> try_footer(std::uint64_t footer_offset,const Footer& footer);
void take_keys(crypto::Key& file_key) noexcept;
// Zeroes file_key_ and index_key_ (crypto::wipe): close, with every lock held, and the destructor.
void wipe_keys() noexcept;
#if defined(ZODIAC_TEST_HOOKS)
friend bool testing::pack_keys_wiped(const PackStorage& storage) noexcept;
#endif
// The *_writing functions need writer_mutex_. writable_writing claims the lock (claim_writing) when the storage lacks it.
std::expected<void,vfs::FileError> writable_writing();
std::expected<void,vfs::FileError> prepare_append_writing();
std::uint64_t new_id_writing();
// Seals size bytes as an entry's chunks at end_ under a new id: fill(offset, room) returns the plaintext of the size(room) bytes
// at offset of the entry (room itself, filled, or other memory). Returns the record (offset, id, size), or the failure.
template<class Fill>
std::expected<IndexEntry,vfs::MoveError> append_entry(std::uint64_t size,Fill&& fill);
// Publishes record under fold (the shared mutex taken exclusively inside).
void insert_writing(std::string fold,IndexEntry record);
// The folders of fold that folders_ lacks, made as nodes before the shared mutex is taken, so that publishing them (after a
// reserve) allocates nothing and cannot fail halfway.
FolderNodes new_folders_writing(std::string_view fold) const;
// With the shared mutex held exclusively (or before the storage is shared): adds the nodes (folders_ reserved for them first,
// so nothing below throws), then counts an entry of fold in (or out of) each of its folders. A folder counted down to nothing
// is extracted into dropped (its capacity reserved by the caller: at most one per folder of fold), to be freed after unlocking.
void add_folders_locked(FolderNodes& nodes) noexcept;
void count_locked(std::string_view fold,bool marker) noexcept;
void uncount_locked(std::string_view fold,bool marker,FolderNodes& dropped) noexcept;
// The kind (file, deleted, directory) of fold, or none; with the shared mutex held (or writer_mutex_).
vfs::EntryKind kind_locked(std::string_view fold,const Entry** entry) const;
// not_a_directory when a folder of fold is a file entry; with the shared mutex held (or writer_mutex_).
bool below_file_locked(std::string_view fold) const;
// What add, add_reader and rename's to need of a new file's fold (see add); with writer_mutex_.
std::expected<void,vfs::FileError> name_free_writing(std::string_view fold) const;
std::expected<void,vfs::FileError> flush_writing();
std::expected<void,vfs::FileError> compact_writing();
// Writes the index of generation, wasted and entries and its footer at offset at of file, durable as the Durability rule says.
// Returns the index's length.
std::expected<std::uint64_t,vfs::FileError> write_index(platform::File& file,std::uint64_t at,std::uint64_t generation,std::uint64_t wasted,const std::vector<const IndexEntry*>& entries);
void unregister() noexcept;
void record_seal(const crypto::Nonce& nonce,bool index) const;

// Immutable once loaded.
std::filesystem::path host_;
std::uint64_t base_=0;
std::uint64_t window_size_=0;
bool windowed_=false;
bool read_only_=false;
HeaderBytes header_bytes_{};
Header header_{};
crypto::Key file_key_{};
crypto::Key index_key_{};
std::uint64_t chunk_size_=0;
// Serializes the changes; what it alone guards is below it.
std::mutex writer_mutex_;
std::unordered_set<std::uint64_t> used_ids_;
std::uint64_t generation_=0;
// Relative to base_: where the next append goes, and the current index (its footer follows it).
std::uint64_t end_=0;
std::uint64_t index_offset_=0;
std::uint64_t index_length_=0;
bool dirty_=false;
// The file holds bytes past end_ (a recovered crash, a failed write): the next append truncates it first.
bool truncate_pending_=false;
// The storage holds the file's exclusive lock (or the system cannot lock). Set at load, or by the first claim.
bool lock_held_=false;
// The file's size and last kFooterSize bytes when it was read, so a claim after the open finds another program's changes.
std::uint64_t opened_size_=0;
FooterBytes opened_tail_{};
// set_log's, behind a mutex of its own (an open never waits for a write in progress).
std::mutex log_mutex_;
std::string log_name_;
Log log_;
// Every change of what lookups read is published by a Publish (pack_storage.cpp): changes_mutex_ exclusively, then mutex_
// exclusively, and changes_ raised before both are released. hold_changes shares changes_mutex_ (never mutex_, so its holder can
// still look up), which no publish can then take.
mutable std::shared_mutex changes_mutex_;
mutable std::atomic<std::uint64_t> changes_{0};
class Publish;
// What lookups read: changed only with writer_mutex_ held and this taken exclusively, so a writer reads it without this.
mutable std::shared_mutex mutex_;
std::shared_ptr<platform::File> file_;
// By fold_name.
Entries entries_;
Folders folders_;
Markers markers_;
std::size_t files_=0;
std::uint64_t wasted_=0;
std::string metadata_;
bool closed_=false;
// The registry slot: the canonical path's text (and base_, window_size_, windowed_). Guarded by the registry's mutex.
std::filesystem::path::string_type registry_path_;
bool registered_=false;
#if defined(ZODIAC_TEST_HOOKS)
std::array<std::uint8_t,32> key_tag_{};
std::array<std::uint8_t,32> index_tag_{};
#endif
};
#if defined(ZODIAC_TEST_HOOKS)
namespace testing {
// Test hook: one seal a PackStorage made, under the key whose BLAKE2b-256 hash is key_tag: a chunk's (index false, the file key)
// or an index's (index true, the index key).
struct SealRecord{
std::array<std::uint8_t,32> key_tag;
crypto::Nonce nonce;
bool index;
};
// Starts recording every seal of every PackStorage into log (nullptr stops). Thread-safe; log must outlive the recording.
void pack_record_seals(std::vector<SealRecord>* log) noexcept;
// After the next after successful writes of chunks (any storage), the one after fails with EIO, once; UINT64_MAX disarms.
void pack_fail_chunk_write(std::uint64_t after) noexcept;
// Where set_pack_hook's hook runs, once, in the next call (of any storage) that gets there:
// - open_compare: PackStorage::open, an open of a pack already open, after it left the registry's lock and derived its key and
//   before it takes the open storage's lock to compare keys (where a close of that storage may come);
// - reader_snapshot: open_reader and open_mounted, after they copied what the reader needs under the lock and before they make it
//   (where a close may come).
enum class PackHookPoint{open_compare,reader_snapshot};
// Runs hook(context) once at point (nullptr clears it).
void set_pack_hook(PackHookPoint point,void(*hook)(void*),void* context) noexcept;
// How many times PackStorage::open found the open storage it was to share closing meanwhile, and so waited and loaded again.
std::uint64_t pack_open_closing_count() noexcept;
}
#endif
}
