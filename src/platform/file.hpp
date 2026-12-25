// The operating system's files and folders for the virtual file system (core/vfs), implemented per platform in
// src/platform/<os>/file.cpp. Paths are std::filesystem paths (built from UTF-8 with path_from_utf8); names come back as UTF-8.
// - File: one open file, move-only. Reads and writes are positional (pread/pwrite, ReadFile/WriteFile with an OVERLAPPED offset),
//   so the file position is never used: read_at is safe from several threads on one File, and different Files are independent.
//   Windows opens every file with FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE, so an open file never blocks another reader,
//   a writer, a rename or a delete (POSIX never blocks those). Long Windows paths (248 characters and more) get the \\?\ prefix.
// - Errors: open, stat_path, list_directory and the folder functions report std::error_code values of std::generic_category (errno
//   numbers; Windows maps its own codes to them), and read_at returns the negated errno number. error_kind() classifies any code,
//   std::filesystem's system_category ones included. A Windows name whose file is deleted but still open somewhere (delete pending,
//   which Win32 reports as access denied, as it does a real refusal; only the NTSTATUS tells them apart) is: ENOENT to the read
//   and read_write opens, file_identity, stat_path, list_directory, remove_file, remove_directory, discard_file, replace_file's from
//   and copy_file's from, rename_no_replace's from; EEXIST to the creates of a new name (create_new, create_new_append,
//   create_private, create_secret, make_directory, copy_file with create_new) and to rename_no_replace's to; EACCES to
//   create_truncate, create_or_open, create_or_append, copy_file's existing target and replace_file's to, as Windows reports; and
//   remove_name returns false for it. A name inside a folder that is itself delete pending is ENOENT to all of them, as it will be
//   once the folder is gone.
// - stat_path follows links (on Windows a reparse point is opened to read its target). Times are nanoseconds since
//   1970-01-01T00:00:00 UTC, clamped to the int64 range.
// - replace_file: moves from over to, replacing it at once; readers of the old file keep reading it (POSIX rename semantics,
//   SetFileInformationByHandle(FileRenameInfoEx, REPLACE_IF_EXISTS|POSIX_SEMANTICS) on Windows, MoveFileExW(REPLACE_EXISTING|
//   WRITE_THROUGH) where the file system lacks it). A link at from is moved itself, never what it leads to (the handle is opened
//   with FILE_FLAG_OPEN_REPARSE_POINT on Windows, as POSIX rename does).
// - user_data_folder: where per-user game data lives: %APPDATA% when it is absolute (so it can be pointed elsewhere, as tests and
//   portable setups do), else the shell's roaming application data folder (FOLDERID_RoamingAppData, at any length), on Windows;
//   $XDG_DATA_HOME when it is absolute, else $HOME/.local/share when $HOME is absolute, elsewhere. Empty when there is none.
//   Nothing is created.
// Every function is thread-safe; a File object is used by one thread at a time except for read_at and size.
#pragma once
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace zodiac::platform {
// read and read_write open an existing file; create_truncate creates it or empties it; create_or_open creates it or keeps its bytes;
// create_or_append is create_or_open for File::append (POSIX: O_APPEND, so every write of the file goes to its end, pwrite's offset
// included on Linux; Windows: the same handle as create_or_open, append() asking for the end itself); create_new creates it and
// fails with EEXIST when anything is there (O_EXCL, CREATE_NEW: never through a link); create_new_append is create_new for
// File::append (O_EXCL|O_APPEND), so a caller knows it made the file it appends to; create_private is create_new with POSIX mode
// 0600 (a temporary file that takes another file's mode with copy_mode only once it is complete).
// create_secret is create_new for a secret (the release pack key): POSIX mode 0600; on Windows a protected DACL (inherited entries
// dropped) granting full access only to the owner, SYSTEM and the Administrators group ("D:P(A;;FA;;;OW)(A;;FA;;;SY)(A;;FA;;;BA)").
// A rename or a hard link keeps it, since the descriptor belongs to the file.
// Every mode but read opens the file for writing too. Opening a folder fails with EISDIR in every mode.
enum class FileAccess{read,read_write,create_truncate,create_or_open,create_or_append,create_new,create_private,create_secret,create_new_append};
// Equal for two paths or handles of one file (links and other spellings included), different for different files.
struct FileIdentity{
std::uint64_t volume=0;
std::uint64_t high=0;
std::uint64_t low=0;
friend bool operator==(const FileIdentity&,const FileIdentity&)=default;
};
class File{
public:
File() noexcept=default;
File(File&& other) noexcept:handle_(std::exchange(other.handle_,invalid_handle)){}
File& operator=(File&& other) noexcept
{
if(this!=&other){
close();
handle_=std::exchange(other.handle_,invalid_handle);
}
return *this;
}
~File(){close();}
File(const File&)=delete;
File& operator=(const File&)=delete;
static std::expected<File,std::error_code> open(const std::filesystem::path& path,FileAccess access);
bool is_open() const noexcept{return handle_!=invalid_handle;}
// Fills buffer from offset on as far as the file goes: the bytes read (fewer only at the end), 0 at or past the end, or a
// negated errno number when nothing could be read.
std::int64_t read_at(std::uint64_t offset,std::span<std::byte> buffer) const noexcept;
// Writes every byte at offset (growing the file as needed); the system's error when it fails (ENOSPC for a full disk, EIO when
// the system reports no progress without an error).
std::expected<void,std::error_code> write_at(std::uint64_t offset,std::span<const std::byte> bytes) noexcept;
// Writes every byte at the file's real end at the moment of the write, whatever another File or process wrote there since this one
// opened it (a file opened create_or_append or create_new_append only): POSIX write() on the O_APPEND descriptor, Windows
// WriteFile with the OVERLAPPED offset 0xFFFFFFFF:0xFFFFFFFF (write at end of file). Each system write (at most 1 GiB) lands
// whole at the end; a larger append is several, so another writer's append may come between them. Returns the offset just past
// the last byte this call wrote.
std::expected<std::uint64_t,std::error_code> append(std::span<const std::byte> bytes) noexcept;
// The file's current size; 0 when the system cannot tell.
std::uint64_t size() const noexcept;
std::expected<void,std::error_code> truncate(std::uint64_t size) noexcept;
// The file's identity: the volume and the file's number on it (st_dev and st_ino; the volume serial number and the 128-bit file
// id of FileIdInfo, or the 64-bit file index where the file system has no 128-bit id).
std::expected<FileIdentity,std::error_code> identity() const noexcept;
// Takes an advisory exclusive lock that lasts until this File closes, without waiting: true when taken, false when another open
// of the file (another File, in this process or another) holds it, the system's error otherwise. POSIX: flock(LOCK_EX|LOCK_NB),
// which belongs to the open file description, so two Files conflict even in one process. Windows: LockFileEx(exclusive, fail
// immediately) on the one byte at offset 2^64 - 2, far past any data, so the lock never blocks a read or a write of the file's
// bytes through any handle (Windows byte-range locks are mandatory for the bytes they cover).
std::expected<bool,std::error_code> lock_exclusive() noexcept;
// Releases a lock lock_exclusive took (nothing when there is none), while the File stays open: flock(LOCK_UN), UnlockFileEx.
void unlock() noexcept;
// Removes the name path when it names this File's file, and only then: true when removed; false when path names nothing or
// something else, which is left as it is; the system's error otherwise. path itself is compared, never a link's target. Windows
// opens path with DELETE access, compares that handle's identity with this one's and deletes through that very handle
// (FileDispositionInfoEx with POSIX semantics, so the name goes at once; FileDispositionInfo where the file system lacks those,
// and the name then goes when the file's last handle closes: meanwhile it is delete pending, see Errors above), so the name
// compared is the name removed. POSIX compares lstat(path) with fstat, then unlinks path: nothing can give path to another file
// in between only while whoever removes or renames path does so holding the lock of the file it names, and the caller holds this
// one's (pack_storage.cpp's create keeps to that).
std::expected<bool,std::error_code> remove_name(const std::filesystem::path& path);
// Flushes the file's data and metadata to the device.
bool sync() noexcept;
// Flushes the file's written data (and what reading it back needs) to the device: fdatasync (fsync on macOS, whose fdatasync
// is not a flush), FlushFileBuffers on Windows.
std::expected<void,std::error_code> sync_data() noexcept;
// POSIX: gives the file the permission bits of model (fchmod); nothing when model does not exist. Windows: nothing (a new file
// takes its folder's inherited ACL).
std::error_code copy_mode(const std::filesystem::path& model) noexcept;
void close() noexcept;
private:
static constexpr std::intptr_t invalid_handle=-1;
explicit File(std::intptr_t handle) noexcept:handle_(handle){}
// A HANDLE on Windows, a file descriptor elsewhere.
std::intptr_t handle_=invalid_handle;
};
enum class NodeKind{none,file,directory,other};
struct NodeInfo{
NodeKind kind=NodeKind::none;
std::uint64_t size=0;
std::int64_t modified_utc_ns=0;
};
std::expected<NodeInfo,std::error_code> stat_path(const std::filesystem::path& path);
struct DirectoryEntry{
// UTF-8 on Windows; the bytes as stored elsewhere. A Windows name that is not valid UTF-16 is left out, since no UTF-8 path can name it.
std::string name;
// The kind of what the entry leads to (links followed on POSIX; on Windows the entry's own attributes, which name a link to a folder a directory).
NodeKind kind=NodeKind::none;
// A symbolic link or other reparse point: removing it removes the link, never what it leads to.
bool link=false;
};
// True when path itself is a symbolic link or a junction (not followed); false when it is not or the system cannot tell.
bool is_link(const std::filesystem::path& path);
// The name path's folder stores for its last segment, as a search of that folder finds it (UTF-8): on Windows FindFirstFileExW,
// which matches the segment as the file system compares names (NTFS's own upcase table) and as an 8.3 short name too, and gives
// the long name as stored. nullopt when nothing is there. Only the Windows lookup uses it (FolderSource tries every POSIX name
// exactly first); the POSIX one gives the segment as asked when lstat finds it, which a POSIX file system that ignores case may
// store otherwise.
std::optional<std::string> stored_name(const std::filesystem::path& path);
// Appends the entries of folder path to out, without "." and "..", in the system's order.
std::error_code list_directory(const std::filesystem::path& path,std::vector<DirectoryEntry>& out);
// Creates one folder; EEXIST when something is already there.
std::error_code make_directory(const std::filesystem::path& path);
// Removes a file or a link (a link to a folder included, never its target).
std::error_code remove_file(const std::filesystem::path& path);
// Removes an empty folder; ENOTEMPTY otherwise.
std::error_code remove_directory(const std::filesystem::path& path);
// cross_device: a rename between volumes (EXDEV, ERROR_NOT_SAME_DEVICE), which only a copy can do. disk_full: ENOSPC
// (ERROR_DISK_FULL, ERROR_HANDLE_DISK_FULL).
enum class ErrorKind{not_found,not_a_directory,is_directory,access_denied,exists,not_empty,cross_device,disk_full,other};
ErrorKind error_kind(const std::error_code& code) noexcept;
bool replace_file(const std::filesystem::path& from,const std::filesystem::path& to,std::error_code& error);
// Moves from to to only when nothing is at to: EEXIST (error_kind exists) otherwise, and nothing changes. MoveFileExW without
// MOVEFILE_REPLACE_EXISTING (and with MOVEFILE_WRITE_THROUGH) on Windows; renameat2(RENAME_NOREPLACE) on Linux, renamex_np(RENAME_EXCL)
// on macOS, and elsewhere (or where the file system refuses those) link() then unlink(), which never replaces either. A system
// that can do none of them fails with its error, never with a replacing rename. Returns true exactly when to now names the file;
// error is then clear, except after the fallback's link when its unlink of from failed: true with error set to that failure,
// from still a second name of the file (the caller removes it, or keeps both names).
bool rename_no_replace(const std::filesystem::path& from,const std::filesystem::path& to,std::error_code& error);
// The identity of the file at path (links followed); a folder has one too.
std::expected<FileIdentity,std::error_code> file_identity(const std::filesystem::path& path);
struct CopyResult{
// The copy failed; from_failed tells whether it was from (it cannot be opened or read) rather than to.
std::error_code error;
bool from_failed=false;
// from and to are one file (their open handles have one identity): nothing was written. An identity that cannot be read is an
// error, never taken for "different", so the source is never truncated on a guess.
bool same=false;
};
// Copies the bytes of the regular file from over to (created or replaced). Both files are opened first and compared by identity,
// to is emptied (POSIX) or cut to from's size (Windows) only after that, and the bytes then go from the one open file to the
// other: neither is opened again by its path, so a file swapped in at either name after the check is never read or written.
// - Windows sets the target's size first, then has the kernel copy from the one handle to the other (NtCopyFileChunk, Windows 11
//   24H2 and Server 2025 on, as CopyFileExW does there), or, where that call is missing or refused, reads and writes the two
//   handles, in pieces of 256 KiB on two threads from 512 KiB on, else of up to 1 MiB on this one. It copies the source's named
//   data streams through handles opened relative to the two files, except Zone.Identifier (the mark of the web); an existing
//   target loses the named streams the source lacks, so the copy has the source's only. A target that cannot hold named streams
//   (FAT, exFAT, a share without them, a name it refuses) gets the bytes without them, as CopyFileExW leaves them out, and loses
//   its own stream of a refused name. An encrypted source (EFS) is copied only into an encrypted target: a new one is made
//   encrypted, an existing plain one is encrypted first (EncryptFileW, the one step that opens the target by its path again,
//   checked to be the same file), and the copy is refused when that fails (with EncryptFileW's reason, or access denied where
//   the file system made the new target plain, which is then removed). A compressed source gives a compressed target where the
//   file system can. Extended attributes are not copied.
// - Elsewhere copy_file_range (then sendfile, then read and write, where the kernel or file system declines or stops early; only
//   the last decides that the file has ended).
// Only the bytes are meant to carry over, as with a copy written byte by byte: to gets the current time as its modification time
// and no attribute of from (read only, hidden, system). An existing hidden or system target is written as any other; a read-only
// one refuses the copy (access denied), as it refuses a write. Nothing is promised about to after a failure.
struct CopyOptions{
// to is made by the copy itself and must not exist (EEXIST otherwise): O_EXCL (mode 0600 when mode_of exists), CREATE_NEW. No
// identity is compared then, since a file the copy made cannot be from. This is how the Vfs writes the temporary file it then
// renames over the target.
bool create_new=false;
// POSIX: once the bytes are written, to takes this file's permission bits (fchmod; a failure fails the copy); nothing when it
// does not exist. Windows: ignored.
const std::filesystem::path* mode_of=nullptr;
// Flushes to's data to the device before returning (File::sync_data's calls).
bool sync=false;
// With create_new: set to true as soon as the copy has made to, so a caller can tell, after any failure or throw (no memory),
// whether a file at to is its own to remove. Set back to false when the copy removes that file itself (Windows, an encrypted
// source whose new target came out plain).
bool* made=nullptr;
};
CopyResult copy_file(const std::filesystem::path& from,const std::filesystem::path& to,const CopyOptions& options={});
#if defined(ZODIAC_TEST_HOOKS)
namespace testing {
// For tests only: faults copy_file runs into on Windows, so its other paths run where the system would not take them. Nothing
// elsewhere. Each stays set until the next call.
struct CopyFaults{
// NtCopyFileChunk copies below this offset only and is refused there (0: as if Windows lacked it), so the buffered copy goes on.
std::uint64_t kernel_limit=UINT64_MAX;
// The source's size is taken as this many bytes larger than it is, as when it shrank between the size query and the copy.
std::uint64_t size_bias=0;
// The target's volume reports no named streams.
bool target_without_streams=false;
// Every named stream of the target is refused as an invalid name (STATUS_OBJECT_NAME_INVALID).
bool target_refuses_streams=false;
// The two-thread copy finds no memory for its piece buffers (it then leaves the bytes to the one-thread copy).
bool no_piece_buffers=false;
// The thread pool's work item cannot be made (the two-thread copy then runs on this thread alone).
bool no_thread_pool=false;
// The one-thread copy's buffer cannot be made: std::bad_alloc, as when memory runs out.
bool no_copy_buffer=false;
// A new target of an encrypted source is taken as made plain, as on a file system that cannot encrypt (the copy then removes it).
bool new_target_plain=false;
};
void set_copy_faults(const CopyFaults& faults) noexcept;
// Sets faults for its scope, and the defaults again at its end, a failed REQUIRE's included.
class CopyFaultScope{
public:
explicit CopyFaultScope(const CopyFaults& faults) noexcept{set_copy_faults(faults);}
~CopyFaultScope(){set_copy_faults({});}
CopyFaultScope(const CopyFaultScope&)=delete;
CopyFaultScope& operator=(const CopyFaultScope&)=delete;
};
}
#endif
// Removes a file even when it is read-only (Windows clears FILE_ATTRIBUTE_READONLY first; POSIX needs nothing).
std::error_code discard_file(const std::filesystem::path& path);
// POSIX: fsyncs folder path, so a rename or a new name in it reaches the device. Windows: nothing (NTFS journals its metadata, and
// a folder handle cannot be flushed without the backup privilege).
std::error_code sync_directory(const std::filesystem::path& path);
std::filesystem::path user_data_folder();
}
