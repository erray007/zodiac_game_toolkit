// Files and folders on Windows (see platform/file.hpp): CreateFileW with every share flag, positional ReadFile/WriteFile through an
// OVERLAPPED offset on a synchronous handle, FindFirstFileExW listings (basic information, large fetch), and Win32 error codes mapped to
// errno numbers, FileIdInfo identities and handle-to-handle copies. Paths of 248 characters and more get the \\?\ (or \\?\UNC\) prefix, which lifts MAX_PATH; callers pass absolute,
// lexically normal paths, which is what that prefix needs.
// Windows 10 is Zodiac's minimum; the toolchain's headers default to Windows 7 and hide FILE_ID_INFO (Windows 8).
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <platform/file.hpp>
#include <windows.h>
#include <winioctl.h>
#include <sddl.h>
#include <shlobj.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace zodiac::platform {
namespace {
namespace fs=std::filesystem;
constexpr DWORD share_all=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE;
// The largest single ReadFile/WriteFile request: well below 4 GiB, so the DWORD counts never wrap.
constexpr std::size_t io_chunk=0x40000000u;
HANDLE handle_of(std::intptr_t value) noexcept
{
return reinterpret_cast<HANDLE>(value);
}
int errno_of(DWORD error) noexcept
{
switch(error){
case ERROR_FILE_NOT_FOUND:
case ERROR_PATH_NOT_FOUND:
case ERROR_INVALID_NAME:
case ERROR_INVALID_DRIVE:
case ERROR_BAD_NETPATH:
case ERROR_BAD_NET_NAME:
case ERROR_BAD_PATHNAME:
case ERROR_NOT_READY:
case ERROR_DELETE_PENDING:
return ENOENT;
case ERROR_ACCESS_DENIED:
case ERROR_SHARING_VIOLATION:
case ERROR_LOCK_VIOLATION:
case ERROR_WRITE_PROTECT:
case ERROR_NETWORK_ACCESS_DENIED:
case ERROR_CANNOT_MAKE:
return EACCES;
case ERROR_DIRECTORY:
return ENOTDIR;
case ERROR_FILE_EXISTS:
case ERROR_ALREADY_EXISTS:
return EEXIST;
case ERROR_DIR_NOT_EMPTY:
return ENOTEMPTY;
case ERROR_DISK_FULL:
case ERROR_HANDLE_DISK_FULL:
return ENOSPC;
case ERROR_NOT_ENOUGH_MEMORY:
case ERROR_OUTOFMEMORY:
return ENOMEM;
case ERROR_FILENAME_EXCED_RANGE:
return ENAMETOOLONG;
case ERROR_INVALID_PARAMETER:
return EINVAL;
case ERROR_NOT_SAME_DEVICE:
return EXDEV;
default:
return EIO;
}
}
std::error_code errno_code(int value) noexcept
{
return std::error_code(value,std::generic_category());
}
std::error_code last_error() noexcept
{
return errno_code(errno_of(GetLastError()));
}
constexpr LONG status_delete_pending=static_cast<LONG>(0xC0000056);
// The NTSTATUS behind the thread's last Win32 error (RtlGetLastNtStatus, from ntdll, loaded in every process), or 0 when ntdll lacks
// it (never expected). Looked up on the first call, which only a failed call makes, so a game that never fails one pays nothing; the
// function-local static is initialized once, thread-safely. A successful GetModuleHandleW and GetProcAddress set no error or status,
// so the first call still reads the status of the failure before it.
LONG last_nt_status() noexcept
{
using LastNtStatus=LONG(WINAPI*)();
static const LastNtStatus get=reinterpret_cast<LastNtStatus>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetLastNtStatus")));
return get?get():0;
}
// GetLastError for a call that opens a name and just failed (CreateFileW, GetFileAttributesExW, FindFirstFileExW, CreateDirectoryW,
// DeleteFileW, RemoveDirectoryW: all go through NtCreateFile or NtOpenFile, and BaseSetLastNTError records the status):
// ERROR_DELETE_PENDING when the name leads to a file or folder that is deleted but still open somewhere (a delete without POSIX
// semantics: FAT, or a Windows 10 too old for them, keeps the name until the last handle closes), or when the name lies in such a
// folder. Win32 reports that as access denied, like a real refusal; only the NTSTATUS tells the two apart.
DWORD open_error() noexcept
{
const DWORD error=GetLastError();
if(error==ERROR_ACCESS_DENIED&&last_nt_status()==status_delete_pending)return ERROR_DELETE_PENDING;
return error;
}
std::error_code open_failure() noexcept
{
return errno_code(errno_of(open_error()));
}
// The identity of an open handle: FileIdInfo's volume serial number and 128-bit id, or, where the file system has none (FAT and
// some network file systems refuse FileIdInfo), GetFileInformationByHandle's serial number and 64-bit index.
std::expected<FileIdentity,std::error_code> identity_of(HANDLE handle) noexcept
{
FILE_ID_INFO id;
if(GetFileInformationByHandleEx(handle,FileIdInfo,&id,sizeof id)){
FileIdentity identity;
identity.volume=id.VolumeSerialNumber;
std::memcpy(&identity.high,id.FileId.Identifier+8,8);
std::memcpy(&identity.low,id.FileId.Identifier,8);
return identity;
}
BY_HANDLE_FILE_INFORMATION info;
if(!GetFileInformationByHandle(handle,&info))return std::unexpected(last_error());
FileIdentity identity;
identity.volume=info.dwVolumeSerialNumber;
identity.low=(static_cast<std::uint64_t>(info.nFileIndexHigh)<<32)|info.nFileIndexLow;
return identity;
}
// The text Win32 receives for a path: the path itself when short (Win32 accepts '/' there), else a \\?\ copy with '\' separators.
// It points into the path it was made from, which must outlive it.
class NativePath{
public:
explicit NativePath(const fs::path&&)=delete;
explicit NativePath(const fs::path& path)
{
const std::wstring& text=path.native();
text_=text.c_str();
// 248 is CreateDirectoryW's limit (MAX_PATH less room for an 8.3 name); every other call allows 260.
if(text.size()<248||text.starts_with(L"\\\\?\\")||text.starts_with(L"//?/"))return;
std::wstring preferred=text;
std::ranges::replace(preferred,L'/',L'\\');
if(preferred.starts_with(L"\\\\"))long_.append(L"\\\\?\\UNC\\").append(std::wstring_view(preferred).substr(2));
else if(preferred.size()>=3&&preferred[1]==L':'&&preferred[2]==L'\\')long_.append(L"\\\\?\\").append(preferred);
else return;
text_=long_.c_str();
}
NativePath(const NativePath&)=delete;
NativePath& operator=(const NativePath&)=delete;
const wchar_t* c_str() const noexcept{return text_;}
private:
std::wstring long_;
const wchar_t* text_;
};
// Whether the folder path lies in is itself delete pending: a create in it then fails with STATUS_DELETE_PENDING although nothing is
// at the name, and an open of the folder fails the same way. A folder with a name in it, delete pending or not, cannot be deleted,
// so a delete-pending name never lies in a delete-pending folder: the two cases never overlap.
bool parent_delete_pending(const fs::path& path)
{
const fs::path parent=path.parent_path();
if(parent.empty()||parent==path)return false;
const NativePath name(parent);
const HANDLE handle=CreateFileW(name.c_str(),0,share_all,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
if(handle!=INVALID_HANDLE_VALUE){
CloseHandle(handle);
return false;
}
return open_error()==ERROR_DELETE_PENDING;
}
// The errno number for a failed call that opens or creates path, error being open_error()'s. A delete-pending name in a live folder
// is taken to a create of a new name (create_new: EEXIST), no file to an open of an existing one or a removal (missing: ENOENT),
// and stays refused to anything else (refused: EACCES, as Windows reports). In a delete-pending folder nothing is at the name, so
// every call finds nothing (ENOENT), as it would once the folder is gone.
int pending_errno(DWORD error,const fs::path& path,int pending) noexcept
{
if(error!=ERROR_DELETE_PENDING)return errno_of(error);
if(pending==ENOENT)return ENOENT;
try{
return parent_delete_pending(path)?ENOENT:pending;
}
catch(...){
return pending;
}
}
std::int64_t unix_ns(FILETIME time) noexcept
{
// FILETIME counts 100 ns ticks since 1601-01-01; 116444736000000000 of them precede 1970.
const std::uint64_t ticks=(static_cast<std::uint64_t>(time.dwHighDateTime)<<32)|time.dwLowDateTime;
if(ticks>static_cast<std::uint64_t>(INT64_MAX))return INT64_MAX;
const std::int64_t since=static_cast<std::int64_t>(ticks)-116444736000000000;
constexpr std::int64_t limit=INT64_MAX/100;
if(since>limit)return INT64_MAX;
if(since< -limit)return INT64_MIN;
return since*100;
}
// A UTF-8 copy of a file name, or false when the name is not valid UTF-16 (a lone surrogate), which no UTF-8 path could name.
bool utf8_name(const wchar_t* name,std::string& out)
{
const int length=static_cast<int>(std::wcslen(name));
if(length==0)return false;
const int size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,name,length,nullptr,0,nullptr,nullptr);
if(size<=0)return false;
out.resize_and_overwrite(static_cast<std::size_t>(size),[name,length](char* buffer,std::size_t count){
return static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,name,length,buffer,static_cast<int>(count),nullptr,nullptr));
});
return out.size()==static_cast<std::size_t>(size);
}
// A symbolic link or a junction; other reparse points (cloud placeholders, deduplicated files) are ordinary files and folders.
bool is_link_entry(DWORD attributes,DWORD tag) noexcept
{
return (attributes&FILE_ATTRIBUTE_REPARSE_POINT)!=0&&(tag==IO_REPARSE_TAG_SYMLINK||tag==IO_REPARSE_TAG_MOUNT_POINT);
}
// FILE_RENAME_INFO as Windows 10 lays it out (the flags share a union with ReplaceIfExists), whatever the headers' target version.
struct RenameInfo{
DWORD flags;
HANDLE root;
DWORD length;
WCHAR name[1];
};
constexpr DWORD rename_replace_if_exists=0x1;
constexpr DWORD rename_posix_semantics=0x2;
constexpr auto file_rename_info_ex=static_cast<FILE_INFO_BY_HANDLE_CLASS>(22);
}

std::expected<File,std::error_code> File::open(const fs::path& path,FileAccess access)
{
const NativePath name(path);
DWORD desired=GENERIC_READ;
DWORD disposition=OPEN_EXISTING;
switch(access){
case FileAccess::read:
break;
case FileAccess::read_write:
desired|=GENERIC_WRITE;
break;
case FileAccess::create_truncate:
desired|=GENERIC_WRITE;
disposition=CREATE_ALWAYS;
break;
case FileAccess::create_or_open:
case FileAccess::create_or_append:
desired|=GENERIC_WRITE;
disposition=OPEN_ALWAYS;
break;
case FileAccess::create_new:
case FileAccess::create_new_append:
case FileAccess::create_private:
case FileAccess::create_secret:
desired|=GENERIC_WRITE;
disposition=CREATE_NEW;
break;
}
// A secret's own protected DACL: the owner, SYSTEM and Administrators only, nothing inherited from the folder.
PSECURITY_DESCRIPTOR descriptor=nullptr;
SECURITY_ATTRIBUTES attributes{};
if(access==FileAccess::create_secret){
if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;FA;;;OW)(A;;FA;;;SY)(A;;FA;;;BA)",SDDL_REVISION_1,&descriptor,nullptr))return std::unexpected(last_error());
attributes.nLength=sizeof attributes;
attributes.lpSecurityDescriptor=descriptor;
attributes.bInheritHandle=FALSE;
}
const HANDLE handle=CreateFileW(name.c_str(),desired,share_all,descriptor?&attributes:nullptr,disposition,FILE_ATTRIBUTE_NORMAL,nullptr);
// Read before anything else can change the thread's last error or NTSTATUS.
const DWORD error=handle==INVALID_HANDLE_VALUE?open_error():ERROR_SUCCESS;
if(descriptor)LocalFree(descriptor);
if(handle!=INVALID_HANDLE_VALUE)return File(reinterpret_cast<std::intptr_t>(handle));
// A name whose file is being deleted is still taken, but leads to no file that can be opened: the creates of a new file
// (CREATE_NEW) find it taken (EEXIST), an open of an existing file finds nothing (ENOENT), and the creates that may reuse a file
// stay refused (EACCES), as Windows reports. In a folder that is being deleted, every open finds nothing (ENOENT).
if(error==ERROR_DELETE_PENDING)return std::unexpected(errno_code(pending_errno(error,path,disposition==CREATE_NEW?EEXIST:disposition==OPEN_EXISTING?ENOENT:EACCES)));
// A folder cannot be opened without FILE_FLAG_BACKUP_SEMANTICS, which reports it as access denied.
if(error==ERROR_ACCESS_DENIED){
const DWORD attributes=GetFileAttributesW(name.c_str());
if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY))return std::unexpected(errno_code(EISDIR));
}
return std::unexpected(errno_code(errno_of(error)));
}

std::int64_t File::read_at(std::uint64_t offset,std::span<std::byte> buffer) const noexcept
{
std::size_t done=0;
while(done<buffer.size()){
const DWORD chunk=static_cast<DWORD>(std::min(buffer.size()-done,io_chunk));
const std::uint64_t at=offset+done;
OVERLAPPED overlapped{};
overlapped.Offset=static_cast<DWORD>(at);
overlapped.OffsetHigh=static_cast<DWORD>(at>>32);
DWORD got=0;
if(!ReadFile(handle_of(handle_),buffer.data()+done,chunk,&got,&overlapped)){
const DWORD error=GetLastError();
if(error==ERROR_HANDLE_EOF||done>0)break;
return -static_cast<std::int64_t>(errno_of(error));
}
if(got==0)break;
done+=got;
}
return static_cast<std::int64_t>(done);
}

std::expected<void,std::error_code> File::write_at(std::uint64_t offset,std::span<const std::byte> bytes) noexcept
{
std::size_t done=0;
while(done<bytes.size()){
const DWORD chunk=static_cast<DWORD>(std::min(bytes.size()-done,io_chunk));
const std::uint64_t at=offset+done;
OVERLAPPED overlapped{};
overlapped.Offset=static_cast<DWORD>(at);
overlapped.OffsetHigh=static_cast<DWORD>(at>>32);
DWORD put=0;
if(!WriteFile(handle_of(handle_),bytes.data()+done,chunk,&put,&overlapped))return std::unexpected(last_error());
if(put==0)return std::unexpected(errno_code(EIO));
done+=put;
}
return {};
}

std::expected<std::uint64_t,std::error_code> File::append(std::span<const std::byte> bytes) noexcept
{
const HANDLE handle=handle_of(handle_);
std::size_t done=0;
while(done<bytes.size()){
const DWORD chunk=static_cast<DWORD>(std::min(bytes.size()-done,io_chunk));
// Both halves 0xFFFFFFFF: the file system writes at the file's end as it is when the write runs (FILE_WRITE_TO_END_OF_FILE).
OVERLAPPED overlapped{};
overlapped.Offset=0xFFFFFFFFu;
overlapped.OffsetHigh=0xFFFFFFFFu;
DWORD put=0;
if(!WriteFile(handle,bytes.data()+done,chunk,&put,&overlapped))return std::unexpected(last_error());
if(put==0)return std::unexpected(errno_code(EIO));
done+=put;
}
LARGE_INTEGER end;
if(bytes.empty()){
if(!GetFileSizeEx(handle,&end))return std::unexpected(last_error());
}
else{
// A synchronous handle's file pointer is left just past the bytes a positional write wrote, the end it chose included. This is
// what the I/O manager and the local file system drivers do (NTFS, FAT and ReFS set CurrentByteOffset from the resolved end on
// synchronous handles); a network redirector is assumed to do the same, which is not verified. Were it wrong, only the caller's
// idea of the size and position would be (the bytes are at the real end either way). GetFileSizeEx after the write would be exact
// only when nobody else writes, so the pointer is the better answer.
const LARGE_INTEGER zero{};
if(!SetFilePointerEx(handle,zero,&end,FILE_CURRENT))return std::unexpected(last_error());
}
return static_cast<std::uint64_t>(end.QuadPart);
}

std::uint64_t File::size() const noexcept
{
LARGE_INTEGER size;
return GetFileSizeEx(handle_of(handle_),&size)?static_cast<std::uint64_t>(size.QuadPart):0;
}

std::expected<void,std::error_code> File::truncate(std::uint64_t size) noexcept
{
if(size>static_cast<std::uint64_t>(INT64_MAX))return std::unexpected(errno_code(EFBIG));
FILE_END_OF_FILE_INFO info;
info.EndOfFile.QuadPart=static_cast<LONGLONG>(size);
if(!SetFileInformationByHandle(handle_of(handle_),FileEndOfFileInfo,&info,sizeof info))return std::unexpected(last_error());
return {};
}

std::expected<FileIdentity,std::error_code> File::identity() const noexcept
{
return identity_of(handle_of(handle_));
}

std::expected<bool,std::error_code> File::lock_exclusive() noexcept
{
// The byte at 2^64 - 2: offsets past the end of a file may be locked, and no file ever has data there.
OVERLAPPED at{};
at.Offset=0xFFFFFFFEu;
at.OffsetHigh=0xFFFFFFFFu;
if(LockFileEx(handle_of(handle_),LOCKFILE_EXCLUSIVE_LOCK|LOCKFILE_FAIL_IMMEDIATELY,0,1,0,&at))return true;
if(GetLastError()==ERROR_LOCK_VIOLATION)return false;
return std::unexpected(last_error());
}

void File::unlock() noexcept
{
OVERLAPPED at{};
at.Offset=0xFFFFFFFEu;
at.OffsetHigh=0xFFFFFFFFu;
// Fails harmlessly (ERROR_NOT_LOCKED) when the byte is not locked.
UnlockFileEx(handle_of(handle_),0,1,0,&at);
}

bool File::sync() noexcept
{
return FlushFileBuffers(handle_of(handle_))!=0;
}

std::expected<void,std::error_code> File::sync_data() noexcept
{
if(!FlushFileBuffers(handle_of(handle_)))return std::unexpected(last_error());
return {};
}

std::error_code File::copy_mode(const fs::path&) noexcept
{
return {};
}

void File::close() noexcept
{
if(handle_==invalid_handle)return;
CloseHandle(handle_of(handle_));
handle_=invalid_handle;
}

std::expected<NodeInfo,std::error_code> stat_path(const fs::path& path)
{
const NativePath name(path);
WIN32_FILE_ATTRIBUTE_DATA data;
// A delete-pending name (or one in a delete-pending folder) leads to nothing: ENOENT.
if(!GetFileAttributesExW(name.c_str(),GetFileExInfoStandard,&data))return std::unexpected(open_failure());
DWORD attributes=data.dwFileAttributes;
FILETIME modified=data.ftLastWriteTime;
std::uint64_t size=(static_cast<std::uint64_t>(data.nFileSizeHigh)<<32)|data.nFileSizeLow;
// The attributes describe a link itself; its target is read through a handle, which follows it.
if(attributes&FILE_ATTRIBUTE_REPARSE_POINT){
const HANDLE handle=CreateFileW(name.c_str(),FILE_READ_ATTRIBUTES,share_all,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
if(handle==INVALID_HANDLE_VALUE)return std::unexpected(open_failure());
BY_HANDLE_FILE_INFORMATION info;
const BOOL got=GetFileInformationByHandle(handle,&info);
const std::error_code error=got?std::error_code():last_error();
CloseHandle(handle);
if(!got)return std::unexpected(error);
attributes=info.dwFileAttributes;
modified=info.ftLastWriteTime;
size=(static_cast<std::uint64_t>(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
}
NodeInfo node;
node.kind=(attributes&FILE_ATTRIBUTE_DIRECTORY)?NodeKind::directory:(attributes&FILE_ATTRIBUTE_DEVICE)?NodeKind::other:NodeKind::file;
node.size=node.kind==NodeKind::file?size:0;
node.modified_utc_ns=unix_ns(modified);
return node;
}

bool is_link(const fs::path& path)
{
const NativePath name(path);
const DWORD attributes=GetFileAttributesW(name.c_str());
if(attributes==INVALID_FILE_ATTRIBUTES||!(attributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
// The reparse tag is only reported by a directory search on the path itself.
WIN32_FIND_DATAW data;
const HANDLE find=FindFirstFileExW(name.c_str(),FindExInfoBasic,&data,FindExSearchNameMatch,nullptr,0);
if(find==INVALID_HANDLE_VALUE)return false;
FindClose(find);
return is_link_entry(data.dwFileAttributes,data.dwReserved0);
}

std::optional<std::string> stored_name(const fs::path& path)
{
const fs::path leaf=path.filename();
// The search's own wildcards ("*", "?" and the DOS ones '<', '>', '"') never stand in a file name Windows stores.
if(leaf.empty()||leaf.native().find_first_of(L"*?<>\"")!=std::wstring::npos)return std::nullopt;
const NativePath name(path);
WIN32_FIND_DATAW data;
const HANDLE find=FindFirstFileExW(name.c_str(),FindExInfoBasic,&data,FindExSearchNameMatch,nullptr,0);
if(find==INVALID_HANDLE_VALUE)return std::nullopt;
FindClose(find);
std::string stored;
if(!utf8_name(data.cFileName,stored))return std::nullopt;
return stored;
}

std::error_code list_directory(const fs::path& path,std::vector<DirectoryEntry>& out)
{
// NativePath keeps a pointer into the path it is given, so the pattern is a named object, never a temporary.
const fs::path pattern=path/L"*";
const NativePath name(pattern);
WIN32_FIND_DATAW data;
const HANDLE find=FindFirstFileExW(name.c_str(),FindExInfoBasic,&data,FindExSearchNameMatch,nullptr,FIND_FIRST_EX_LARGE_FETCH);
if(find==INVALID_HANDLE_VALUE){
const DWORD error=open_error();
// No entry at all (a drive's empty root has no "." either).
if(error==ERROR_FILE_NOT_FOUND)return {};
// A delete-pending folder (or one in such a folder) holds nothing and leads nowhere: ENOENT.
return errno_code(errno_of(error));
}
std::error_code result;
try{
do{
const std::wstring_view file(data.cFileName);
if(file==L"."||file==L"..")continue;
DirectoryEntry entry;
if(!utf8_name(data.cFileName,entry.name))continue;
entry.kind=(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)?NodeKind::directory:(data.dwFileAttributes&FILE_ATTRIBUTE_DEVICE)?NodeKind::other:NodeKind::file;
entry.link=is_link_entry(data.dwFileAttributes,data.dwReserved0);
out.push_back(std::move(entry));
}while(FindNextFileW(find,&data));
const DWORD error=GetLastError();
if(error!=ERROR_NO_MORE_FILES)result=errno_code(errno_of(error));
}
catch(...){
FindClose(find);
throw;
}
FindClose(find);
return result;
}

std::error_code make_directory(const fs::path& path)
{
const NativePath name(path);
if(CreateDirectoryW(name.c_str(),nullptr))return {};
// A delete-pending name is taken (EEXIST); in a delete-pending folder nothing can be made (ENOENT).
return errno_code(pending_errno(open_error(),path,EEXIST));
}

std::error_code remove_file(const fs::path& path)
{
const NativePath name(path);
if(DeleteFileW(name.c_str()))return {};
// A name already being deleted names no file any more: ENOENT.
const std::error_code error=open_failure();
// A link to a folder is itself a folder entry; RemoveDirectoryW removes the link and leaves its target alone.
const DWORD attributes=GetFileAttributesW(name.c_str());
if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY)&&(attributes&FILE_ATTRIBUTE_REPARSE_POINT)){
return RemoveDirectoryW(name.c_str())?std::error_code():last_error();
}
if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY))return errno_code(EISDIR);
return error;
}

std::error_code remove_directory(const fs::path& path)
{
const NativePath name(path);
// A folder already being deleted is gone to the caller: ENOENT.
return RemoveDirectoryW(name.c_str())?std::error_code():open_failure();
}

ErrorKind error_kind(const std::error_code& code) noexcept
{
int value=code.value();
if(code.category()==std::system_category())value=errno_of(static_cast<DWORD>(value));
else if(code.category()!=std::generic_category()){
const std::error_condition condition=code.default_error_condition();
if(condition.category()!=std::generic_category())return ErrorKind::other;
value=condition.value();
}
switch(value){
case ENOENT:
return ErrorKind::not_found;
case ENOTDIR:
return ErrorKind::not_a_directory;
case EISDIR:
return ErrorKind::is_directory;
case EACCES:
case EPERM:
return ErrorKind::access_denied;
case EEXIST:
return ErrorKind::exists;
case ENOTEMPTY:
return ErrorKind::not_empty;
case EXDEV:
return ErrorKind::cross_device;
case ENOSPC:
return ErrorKind::disk_full;
default:
return ErrorKind::other;
}
}

bool replace_file(const fs::path& from,const fs::path& to,std::error_code& error)
{
error.clear();
const NativePath source(from);
const NativePath target(to);
// The link itself, as POSIX rename moves it, never its target.
const HANDLE handle=CreateFileW(source.c_str(),DELETE|SYNCHRONIZE,share_all,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
if(handle!=INVALID_HANDLE_VALUE){
const std::size_t length=std::wcslen(target.c_str());
const std::size_t bytes=offsetof(RenameInfo,name)+(length+1)*sizeof(WCHAR);
// 8-byte units keep the HANDLE member aligned.
std::vector<std::uint64_t> buffer((bytes+7)/8);
auto* info=new(buffer.data()) RenameInfo{};
info->flags=rename_replace_if_exists|rename_posix_semantics;
info->root=nullptr;
info->length=static_cast<DWORD>(length*sizeof(WCHAR));
std::memcpy(reinterpret_cast<std::byte*>(buffer.data())+offsetof(RenameInfo,name),target.c_str(),(length+1)*sizeof(WCHAR));
const BOOL renamed=SetFileInformationByHandle(handle,file_rename_info_ex,info,static_cast<DWORD>(bytes));
CloseHandle(handle);
if(renamed)return true;
}
// A from being deleted (or in a folder being deleted) is no file to move: ENOENT, as for a missing one.
else if(open_error()==ERROR_DELETE_PENDING){
error=errno_code(ENOENT);
return false;
}
// File systems without POSIX renames (FAT, older Windows, some network shares).
if(MoveFileExW(source.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
// from opened above, so a delete-pending name here is to's: a name that is taken and cannot be replaced (EACCES, as Windows
// reports), or one in a folder being deleted (ENOENT).
error=errno_code(pending_errno(open_error(),to,EACCES));
return false;
}

bool rename_no_replace(const fs::path& from,const fs::path& to,std::error_code& error)
{
error.clear();
const NativePath source(from);
const NativePath target(to);
// Without MOVEFILE_REPLACE_EXISTING an existing target fails the move (ERROR_ALREADY_EXISTS, ERROR_FILE_EXISTS: EEXIST).
if(MoveFileExW(source.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH))return true;
const DWORD failure=open_error();
if(failure!=ERROR_DELETE_PENDING){
error=errno_code(errno_of(failure));
return false;
}
// Delete pending: from being deleted (or in a folder being deleted) is no file to move, ENOENT; otherwise the name to is taken,
// EEXIST, or lies in a folder being deleted, ENOENT.
const auto source_there=stat_path(from);
error=errno_code(!source_there&&source_there.error().value()==ENOENT?ENOENT:pending_errno(failure,to,EEXIST));
return false;
}

std::expected<FileIdentity,std::error_code> file_identity(const fs::path& path)
{
const NativePath name(path);
// No access rights: reading the id needs none, and a folder opens with FILE_FLAG_BACKUP_SEMANTICS.
const HANDLE handle=CreateFileW(name.c_str(),0,share_all,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
// A name whose file is being deleted leads to no file (ERROR_DELETE_PENDING: ENOENT).
if(handle==INVALID_HANDLE_VALUE)return std::unexpected(open_failure());
const auto identity=identity_of(handle);
CloseHandle(handle);
return identity;
}

namespace {
// Closes a handle on every exit.
struct OwnedHandle{
HANDLE handle;
~OwnedHandle(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
};
// The largest piece copy_file moves per read and write through a buffer of its own: past a few hundred KiB, cached reads and
// writes run at memory speed, and a bigger buffer only costs memory.
constexpr std::uint64_t copy_chunk=std::uint64_t{1}<<20;
// The piece one NtCopyFileChunk call moves, and how many run at once (copy_in_kernel). Measured on a cached 32 MiB file (Windows 11
// 24H2, NTFS): pieces of 256 KiB to 2 MiB, four at once, match CopyFileExW; one 64 MiB call takes four times as long, and one piece
// at a time about 40 % longer.
constexpr std::uint64_t kernel_chunk=std::uint64_t{1}<<20;
constexpr std::size_t kernel_depth=4;
// Without NtCopyFileChunk, from this much data on the buffered copy runs on two threads (copy_in_parallel). Cached reads and writes
// finish inside the call that starts them, overlapped handles included, so pieces in flight on one thread gain nothing (measured:
// 23 ms for a cached 32 MiB file, as one piece at a time); two threads, one reading while the other writes, take 16 ms, as
// CopyFileExW does, and a third or fourth adds nothing. The threads take pieces of parallel_chunk, so a file of a few pieces is
// shared too; below parallel_from the second thread costs more than it saves.
constexpr std::uint64_t parallel_chunk=std::uint64_t{256}<<10;
constexpr std::uint64_t parallel_from=std::uint64_t{512}<<10;
#if defined(ZODIAC_TEST_HOOKS)
// testing::set_copy_faults' settings (platform/file.hpp).
std::atomic<std::uint64_t> fault_kernel_limit{UINT64_MAX};
std::atomic<std::uint64_t> fault_size_bias{0};
std::atomic<bool> fault_no_target_streams{false};
std::atomic<bool> fault_target_refuses_streams{false};
std::atomic<bool> fault_no_memory{false};
std::atomic<bool> fault_no_pool{false};
std::atomic<bool> fault_no_copy_buffer{false};
std::atomic<bool> fault_new_target_plain{false};
#endif
// Copies the bytes of in to out at the same offsets, from at until a read finds the end (a file that grows meanwhile is followed to
// its end, as a copy by path would); at is left where the copy ended. A failed read sets from_failed.
std::error_code copy_bytes(HANDLE in,HANDLE out,std::span<std::byte> buffer,std::uint64_t& at,bool& from_failed) noexcept
{
for(;;){
OVERLAPPED source{};
source.Offset=static_cast<DWORD>(at);
source.OffsetHigh=static_cast<DWORD>(at>>32);
DWORD got=0;
if(!ReadFile(in,buffer.data(),static_cast<DWORD>(buffer.size()),&got,&source)){
const DWORD error=GetLastError();
if(error==ERROR_HANDLE_EOF)return {};
from_failed=true;
return errno_code(errno_of(error));
}
if(got==0)return {};
for(DWORD done=0;done<got;){
const std::uint64_t place=at+done;
OVERLAPPED target{};
target.Offset=static_cast<DWORD>(place);
target.OffsetHigh=static_cast<DWORD>(place>>32);
DWORD put=0;
if(!WriteFile(out,buffer.data()+done,got-done,&put,&target))return last_error();
if(put==0)return errno_code(EIO);
done+=put;
}
at+=got;
}
}
// Lowers reached to offset when offset is below it (several threads may lower it at once).
void lower(std::atomic<std::uint64_t>& reached,std::uint64_t offset) noexcept
{
std::uint64_t seen=reached.load(std::memory_order_relaxed);
while(offset<seen&&!reached.compare_exchange_weak(seen,offset,std::memory_order_relaxed)){}
}
// The buffered copy of copy_in_parallel: pieces of parallel_chunk claimed one after another from next, each read whole from in and
// written whole to out at its own offset, until the pieces run out or one is not copied whole (a read or write failure, or a short
// read where the source ended early), whose offset is then lowered into reached.
struct ParallelCopy{
HANDLE in;
HANDLE out;
std::uint64_t size;
std::atomic<std::uint64_t> next;
std::atomic<std::uint64_t> reached;
};
// A buffer of parallel_chunk bytes, or null when there is no memory for one.
std::unique_ptr<std::byte[]> piece_buffer() noexcept
{
#if defined(ZODIAC_TEST_HOOKS)
if(fault_no_memory.load(std::memory_order_relaxed))return nullptr;
#endif
return std::unique_ptr<std::byte[]>(new(std::nothrow) std::byte[parallel_chunk]);
}
// One thread's share of job through buffer: pieces claimed until none is left or one is not copied whole.
void copy_pieces(ParallelCopy& job,std::byte* buffer) noexcept
{
for(;;){
const std::uint64_t offset=job.next.fetch_add(parallel_chunk,std::memory_order_relaxed);
if(offset>=job.size||offset>=job.reached.load(std::memory_order_relaxed))return;
const DWORD length=static_cast<DWORD>(std::min(job.size-offset,parallel_chunk));
OVERLAPPED source{};
source.Offset=static_cast<DWORD>(offset);
source.OffsetHigh=static_cast<DWORD>(offset>>32);
DWORD got=0;
if(!ReadFile(job.in,buffer,length,&got,&source))got=0;
for(DWORD done=0;done<got;){
const std::uint64_t place=offset+done;
OVERLAPPED target{};
target.Offset=static_cast<DWORD>(place);
target.OffsetHigh=static_cast<DWORD>(place>>32);
DWORD put=0;
if(!WriteFile(job.out,buffer+done,got-done,&put,&target)||put==0){
got=done;
break;
}
done+=put;
}
if(got<length){
lower(job.reached,offset+got);
return;
}
}
}
// The pool thread's share: with no memory for a buffer it copies nothing, which is safe since the caller copies every piece left.
void CALLBACK copy_pieces_work(PTP_CALLBACK_INSTANCE,PVOID job,PTP_WORK) noexcept
{
if(const auto buffer=piece_buffer())copy_pieces(*static_cast<ParallelCopy*>(job),buffer.get());
}
// Copies the bytes of in to out from at up to size through buffers, on this thread and one of the process's thread pool, and
// returns how far the copied bytes reach without a gap (see copy_pieces); the caller goes on from there with copy_bytes, which
// then meets any failure again and reports it on its own side. Less than parallel_from bytes are left to the caller at once.
// Both threads use the handles as they are: on a synchronous handle the I/O manager runs one call at a time, so one thread reads
// in while the other writes out. This thread's buffer is made before the pool's work is started, and with none at returns at
// once: every piece the pool thread does not take is this thread's, so no piece is ever left uncopied below what is returned.
std::uint64_t copy_in_parallel(HANDLE in,HANDLE out,std::uint64_t at,std::uint64_t size) noexcept
{
if(at>=size||size-at<parallel_from)return at;
const auto buffer=piece_buffer();
if(!buffer)return at;
ParallelCopy job{in,out,size,at,size};
PTP_WORK work=nullptr;
#if defined(ZODIAC_TEST_HOOKS)
if(!fault_no_pool.load(std::memory_order_relaxed))
#endif
work=CreateThreadpoolWork(copy_pieces_work,&job,nullptr);
if(work)SubmitThreadpoolWork(work);
copy_pieces(job,buffer.get());
if(work){
// The pieces are all claimed by now: a callback that has not started has nothing left, so it is cancelled rather than waited
// for; one that runs is waited for.
WaitForThreadpoolWorkCallbacks(work,TRUE);
CloseThreadpoolWork(work);
}
return job.reached.load(std::memory_order_relaxed);
}
// The native API copy_file opens a file's named streams through: NtCreateFile relative to an open handle of the file, so a stream
// is reached through the very file that handle is, never by its path. Laid out as winternl.h lays them out, without its macros.
struct NtUnicodeString{
USHORT length;
USHORT maximum;
PWSTR buffer;
};
struct NtObjectAttributes{
ULONG length;
HANDLE root;
NtUnicodeString* name;
ULONG attributes;
PVOID descriptor;
PVOID quality;
};
struct NtIoStatus{
union{
LONG status;
PVOID pointer;
};
ULONG_PTR information;
};
constexpr ULONG nt_file_open=1;
constexpr ULONG nt_file_overwrite_if=5;
constexpr ULONG nt_synchronous_io_nonalert=0x20;
constexpr ULONG nt_non_directory_file=0x40;
constexpr ULONG nt_sequential_only=0x4;
constexpr ULONG nt_delete_on_close=0x1000;
// The statuses of a target that cannot hold a named stream (a file system or share without them, or a name it refuses): the
// stream is left out, as CopyFileExW leaves it out.
constexpr LONG status_invalid_parameter=static_cast<LONG>(0xC000000D);
constexpr LONG status_invalid_device_request=static_cast<LONG>(0xC0000010);
constexpr LONG status_object_name_invalid=static_cast<LONG>(0xC0000033);
constexpr LONG status_not_supported=static_cast<LONG>(0xC00000BB);
constexpr bool refuses_stream(LONG status) noexcept
{
return status==status_object_name_invalid||status==status_not_supported||status==status_invalid_parameter||status==status_invalid_device_request;
}
// No stream of that name.
constexpr LONG status_object_name_not_found=static_cast<LONG>(0xC0000034);
struct NtFiles{
using Create=LONG(NTAPI*)(PHANDLE,ACCESS_MASK,NtObjectAttributes*,NtIoStatus*,PLARGE_INTEGER,ULONG,ULONG,ULONG,ULONG,PVOID,ULONG);
using ToError=ULONG(NTAPI*)(LONG);
// NtCopyFileChunk (ntifs.h; Windows 11 24H2 and Windows Server 2025 on, what CopyFileExW itself uses there): copies Length bytes
// from SourceOffset of one open file to DestOffset of another inside the kernel, with no buffer of the caller's.
using CopyChunk=LONG(NTAPI*)(HANDLE,HANDLE,HANDLE,NtIoStatus*,ULONG,PLARGE_INTEGER,PLARGE_INTEGER,PULONG,PULONG,ULONG);
Create create=nullptr;
ToError to_error=nullptr;
CopyChunk copy_chunk=nullptr;
};
// Looked up on the first copy, once and thread-safely: a game that never copies a file pays nothing.
const NtFiles& nt_files() noexcept
{
static const NtFiles files=[]{
NtFiles found;
const HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
if(!ntdll)return found;
found.create=reinterpret_cast<NtFiles::Create>(reinterpret_cast<void*>(GetProcAddress(ntdll,"NtCreateFile")));
found.to_error=reinterpret_cast<NtFiles::ToError>(reinterpret_cast<void*>(GetProcAddress(ntdll,"RtlNtStatusToDosError")));
if(!found.to_error)found.create=nullptr;
found.copy_chunk=reinterpret_cast<NtFiles::CopyChunk>(reinterpret_cast<void*>(GetProcAddress(ntdll,"NtCopyFileChunk")));
return found;
}();
return files;
}
constexpr LONG status_pending=0x103;
// One NtCopyFileChunk call on the handles as they are: the length bytes at offset. How many bytes it copied (0 when refused).
std::uint64_t copy_piece(NtFiles::CopyChunk copy,HANDLE in,HANDLE out,std::uint64_t offset,std::uint64_t length) noexcept
{
LARGE_INTEGER from_offset;
from_offset.QuadPart=static_cast<LONGLONG>(offset);
LARGE_INTEGER to_offset=from_offset;
NtIoStatus io{};
const LONG status=copy(in,out,nullptr,&io,static_cast<ULONG>(length),&from_offset,&to_offset,nullptr,nullptr,0);
return status>=0?std::min<std::uint64_t>(io.information,length):0;
}
// An event of the overlapped copy below, closed on every exit.
struct OwnedEvent{
HANDLE handle=nullptr;
~OwnedEvent(){if(handle)CloseHandle(handle);}
};
// Copies the bytes of in to out from offset 0 up to size inside the kernel (NtCopyFileChunk), handle to handle, and returns how far
// the copied bytes reach without a gap: size, or less where the source ended early (it shrank meanwhile) or where the call is
// missing (Windows before 11 24H2) or refused (a file system that does not take it, any failure). The caller goes on from there
// through its own buffer, which reports a failure of its own on the side it happens.
// The first piece goes on the handles as they are, so a file system that refuses the call (FAT, many shares) costs one call. The
// rest is copied kernel_depth pieces at a time, as CopyFileExW does: through handles ReOpenFile makes for overlapped I/O from in
// and out themselves (the same files, never opened again by path), each piece with an event of its own.
std::uint64_t copy_in_kernel(HANDLE in,HANDLE out,std::uint64_t size) noexcept
{
const NtFiles::CopyChunk copy=nt_files().copy_chunk;
#if defined(ZODIAC_TEST_HOOKS)
size=std::min(size,fault_kernel_limit.load(std::memory_order_relaxed));
#endif
if(!copy||size==0)return 0;
const std::uint64_t first=std::min(size,kernel_chunk);
if(copy_piece(copy,in,out,0,first)<first)return 0;
if(size==first)return size;
const OwnedHandle source{ReOpenFile(in,GENERIC_READ,share_all,FILE_FLAG_OVERLAPPED|FILE_FLAG_SEQUENTIAL_SCAN)};
const OwnedHandle target{ReOpenFile(out,GENERIC_WRITE,share_all,FILE_FLAG_OVERLAPPED)};
struct Slot{
OwnedEvent event;
NtIoStatus io{};
LARGE_INTEGER from_offset{};
LARGE_INTEGER to_offset{};
std::uint64_t offset=0;
std::uint64_t length=0;
bool busy=false;
};
std::array<Slot,kernel_depth> slots;
bool overlapped=source.handle!=INVALID_HANDLE_VALUE&&target.handle!=INVALID_HANDLE_VALUE;
for(Slot& slot:slots)if(overlapped&&!(slot.event.handle=CreateEventW(nullptr,TRUE,FALSE,nullptr)))overlapped=false;
if(!overlapped){
// No overlapped handles or events: one piece after another on the handles as they are.
std::uint64_t at=first;
while(at<size){
const std::uint64_t length=std::min(size-at,kernel_chunk);
const std::uint64_t done=copy_piece(copy,in,out,at,length);
at+=done;
if(done<length)break;
}
return at;
}
// The lowest offset a piece did not reach (a refusal, a failure, or a short piece at a source's early end); every piece below it
// was copied whole.
std::uint64_t reached=size;
const auto finish=[&reached](Slot& slot,LONG status){
slot.busy=false;
const std::uint64_t done=status>=0?std::min<std::uint64_t>(slot.io.information,slot.length):0;
if(done<slot.length)reached=std::min(reached,slot.offset+done);
};
std::uint64_t next=first;
for(std::size_t index=0;;index=(index+1)%kernel_depth){
Slot& slot=slots[index];
if(slot.busy){
// Every started piece is waited for before anything here goes out of scope: the kernel writes slot.io when it ends.
WaitForSingleObject(slot.event.handle,INFINITE);
finish(slot,slot.io.status);
}
if(next>=size||reached<size){
if(std::ranges::none_of(slots,[](const Slot& other){return other.busy;}))break;
continue;
}
ResetEvent(slot.event.handle);
slot.io=NtIoStatus{};
slot.offset=next;
slot.length=std::min(size-next,kernel_chunk);
slot.from_offset.QuadPart=static_cast<LONGLONG>(next);
slot.to_offset=slot.from_offset;
const LONG status=copy(source.handle,target.handle,slot.event.handle,&slot.io,static_cast<ULONG>(slot.length),&slot.from_offset,&slot.to_offset,nullptr,nullptr,0);
// Pending: it ends later and sets the event; anything else ended (or was refused) in the call.
if(status==status_pending)slot.busy=true;
else finish(slot,status);
next+=slot.length;
}
return reached;
}
// How a stream of the file root is open on is opened: read, write (made or emptied) or remove (deleted when the handle closes).
enum class StreamUse{read,write,remove};
// Opens stream name (":extra:$DATA") of the file root is open on; the NTSTATUS on failure (INVALID_HANDLE_VALUE returned).
HANDLE open_stream(HANDLE root,std::wstring_view name,StreamUse use,LONG& status) noexcept
{
const NtFiles& nt=nt_files();
NtUnicodeString text{static_cast<USHORT>(name.size()*sizeof(WCHAR)),static_cast<USHORT>(name.size()*sizeof(WCHAR)),const_cast<PWSTR>(name.data())};
NtObjectAttributes attributes{sizeof(NtObjectAttributes),root,&text,0,nullptr,nullptr};
NtIoStatus io{};
HANDLE handle=nullptr;
const ACCESS_MASK access=use==StreamUse::read?GENERIC_READ:use==StreamUse::write?GENERIC_WRITE:DELETE;
const ULONG options=nt_synchronous_io_nonalert|nt_non_directory_file|(use==StreamUse::read?nt_sequential_only:use==StreamUse::remove?nt_delete_on_close:0);
status=nt.create(&handle,access|SYNCHRONIZE,&attributes,&io,nullptr,FILE_ATTRIBUTE_NORMAL,share_all,use==StreamUse::write?nt_file_overwrite_if:nt_file_open,options,nullptr,0);
return status>=0?handle:INVALID_HANDLE_VALUE;
}
std::error_code status_error(LONG status) noexcept
{
return errno_code(errno_of(nt_files().to_error(status)));
}
bool same_text_ignoring_case(std::wstring_view a,std::wstring_view b) noexcept
{
return CompareStringOrdinal(a.data(),static_cast<int>(a.size()),b.data(),static_cast<int>(b.size()),TRUE)==CSTR_EQUAL;
}
// A buffer made the first time it is asked for: a copy the kernel made whole, of a file without named streams, needs none.
class LazyBuffer{
public:
explicit LazyBuffer(std::size_t size) noexcept:size_(size){}
std::span<std::byte> get()
{
#if defined(ZODIAC_TEST_HOOKS)
if(!bytes_&&fault_no_copy_buffer.load(std::memory_order_relaxed))throw std::bad_alloc();
#endif
if(!bytes_)bytes_=std::make_unique_for_overwrite<std::byte[]>(size_);
return {bytes_.get(),size_};
}
private:
std::size_t size_;
std::unique_ptr<std::byte[]> bytes_;
};
// The FILE_STREAM_INFO list of the file handle is open on, in listing (8-byte aligned): a page on the stack holds the main stream
// and a few named ones, and a larger heap one (in spill) is made only when it does not. False with error set when the system
// refuses for another reason than having no stream list (FAT, a file without streams: an empty list, true).
bool stream_list(HANDLE handle,std::span<std::uint64_t>& listing,std::vector<std::uint64_t>& spill,DWORD& error)
{
error=ERROR_SUCCESS;
for(;;){
if(GetFileInformationByHandleEx(handle,FileStreamInfo,listing.data(),static_cast<DWORD>(listing.size_bytes())))return true;
error=GetLastError();
if(error==ERROR_MORE_DATA&&listing.size()<(std::size_t{1}<<20)){
spill.resize(listing.size()*4);
listing=spill;
continue;
}
if(error==ERROR_HANDLE_EOF||error==ERROR_INVALID_PARAMETER||error==ERROR_INVALID_FUNCTION||error==ERROR_NOT_SUPPORTED){
listing=listing.first(0);
error=ERROR_SUCCESS;
return true;
}
return false;
}
}
// Calls visit(name) for every named data stream in listing (stream_list's), the main one left out.
template<class Visit>
std::error_code each_named_stream(std::span<const std::uint64_t> listing,Visit&& visit)
{
if(listing.empty())return {};
const auto* entry=reinterpret_cast<const FILE_STREAM_INFO*>(listing.data());
for(;;){
const std::wstring_view name(entry->StreamName,entry->StreamNameLength/sizeof(WCHAR));
if(name!=L"::$DATA")if(const std::error_code error=visit(name))return error;
if(entry->NextEntryOffset==0)return {};
entry=reinterpret_cast<const FILE_STREAM_INFO*>(reinterpret_cast<const std::byte*>(entry)+entry->NextEntryOffset);
}
}
// Whether the stream list holds a stream of that name (the file system compares stream names ignoring case).
bool lists_stream(std::span<const std::uint64_t> listing,std::wstring_view name)
{
bool found=false;
each_named_stream(listing,[&](std::wstring_view other)->std::error_code{
found=found||same_text_ignoring_case(other,name);
return {};
});
return found;
}
// Removes every named stream of the existing target out is open on that the source (source_streams, its stream list) lacks, so
// the copy ends with the source's streams only, and always its old Zone.Identifier, which the copy never writes. The others
// copy_streams empties and rewrites. Each goes through a handle opened relative to out, deleted when it closes.
std::error_code clear_streams(HANDLE out,std::span<const std::uint64_t> source_streams)
{
alignas(8) std::array<std::uint64_t,512> page;
std::span<std::uint64_t> listing(page);
std::vector<std::uint64_t> spill;
DWORD failure;
if(!stream_list(out,listing,spill,failure))return errno_code(errno_of(failure));
return each_named_stream(listing,[out,source_streams](std::wstring_view name)->std::error_code{
if(!same_text_ignoring_case(name,L":Zone.Identifier:$DATA")&&lists_stream(source_streams,name))return {};
if(!nt_files().create)return errno_code(ENOSYS);
LONG status=0;
const OwnedHandle stream{open_stream(out,name,StreamUse::remove,status)};
if(stream.handle==INVALID_HANDLE_VALUE)return status_error(status);
return {};
});
}
// Copies the named data streams of the file in is open on into the file out is open on, each through handles opened relative to
// those two (never by path), except the Zone.Identifier stream: the mark of the web says where a download came from, and a copy
// the game makes was not downloaded. A file system without named streams (FAT) has none to copy. A target that cannot hold named
// streams (its volume lacks FILE_NAMED_STREAMS: FAT, exFAT, some shares) or refuses one (an invalid name, not supported) gets the
// bytes without them, as CopyFileExW leaves them out. listing is in's stream list (stream_list's). A failure on in's side sets
// from_failed.
std::error_code copy_streams(HANDLE in,HANDLE out,std::span<const std::uint64_t> listing,LazyBuffer& buffer,bool& from_failed)
{
// Asked once, at the first named stream to copy: whether out's volume keeps named streams at all.
int target_streams=-1;
return each_named_stream(listing,[&](std::wstring_view name)->std::error_code{
if(same_text_ignoring_case(name,L":Zone.Identifier:$DATA"))return {};
if(target_streams<0){
DWORD flags=0;
target_streams=GetVolumeInformationByHandleW(out,nullptr,0,nullptr,nullptr,&flags,nullptr,0)&&!(flags&FILE_NAMED_STREAMS)?0:1;
#if defined(ZODIAC_TEST_HOOKS)
if(fault_no_target_streams.load(std::memory_order_relaxed))target_streams=0;
#endif
}
if(!target_streams)return {};
if(!nt_files().create)return errno_code(ENOSYS);
LONG status=0;
const OwnedHandle source{open_stream(in,name,StreamUse::read,status)};
if(source.handle==INVALID_HANDLE_VALUE){
from_failed=true;
return status_error(status);
}
bool refused=false;
#if defined(ZODIAC_TEST_HOOKS)
refused=fault_target_refuses_streams.load(std::memory_order_relaxed);
if(refused)status=status_object_name_invalid;
#endif
const OwnedHandle target{refused?INVALID_HANDLE_VALUE:open_stream(out,name,StreamUse::write,status)};
if(target.handle==INVALID_HANDLE_VALUE){
if(!refuses_stream(status))return status_error(status);
// Left out. An existing target keeps its own stream of a name the source has (clear_streams), for this copy to rewrite, so one
// it still has now goes too, never left holding its old bytes.
const OwnedHandle stale{open_stream(out,name,StreamUse::remove,status)};
if(stale.handle!=INVALID_HANDLE_VALUE||status==status_object_name_not_found||refuses_stream(status))return {};
return status_error(status);
}
std::uint64_t at=0;
return copy_bytes(source.handle,target.handle,buffer.get(),at,from_failed);
});
}
}

namespace {
// FILE_DISPOSITION_INFO_EX and its flags as Windows 10 defines them (the read-only flag since 1809), whatever the headers' target
// version.
struct DispositionInfoEx{
DWORD flags;
};
constexpr DWORD disposition_delete=0x1;
constexpr DWORD disposition_posix_semantics=0x2;
constexpr DWORD disposition_ignore_readonly=0x10;
constexpr auto file_disposition_info_ex=static_cast<FILE_INFO_BY_HANDLE_CLASS>(21);
}

std::expected<bool,std::error_code> File::remove_name(const fs::path& path)
{
const NativePath name(path);
// The name itself (a link is not followed; a folder opens too, and then differs by identity), with the right to delete it.
const OwnedHandle named{CreateFileW(name.c_str(),DELETE|FILE_READ_ATTRIBUTES|SYNCHRONIZE,share_all,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr)};
if(named.handle==INVALID_HANDLE_VALUE){
// A name whose file is being deleted already (ERROR_DELETE_PENDING: ENOENT) names no file.
const std::error_code error=open_failure();
if(error.value()==ENOENT||error.value()==ENOTDIR)return false;
return std::unexpected(error);
}
const auto held=identity_of(handle_of(handle_));
if(!held)return std::unexpected(held.error());
const auto there=identity_of(named.handle);
if(!there)return std::unexpected(there.error());
if(*there!=*held)return false;
DispositionInfoEx posix{disposition_delete|disposition_posix_semantics|disposition_ignore_readonly};
if(SetFileInformationByHandle(named.handle,file_disposition_info_ex,&posix,sizeof posix))return true;
// Windows 10 before 1809 lacks the read-only flag and refuses the request for it (invalid parameter): POSIX semantics alone,
// where they exist.
if(GetLastError()==ERROR_INVALID_PARAMETER){
posix.flags=disposition_delete|disposition_posix_semantics;
if(SetFileInformationByHandle(named.handle,file_disposition_info_ex,&posix,sizeof posix))return true;
}
// File systems and Windows versions without POSIX deletes (FAT, the first Windows 10 releases): the name then stays, delete
// pending, until the file's last handle closes; until then a create finds it taken and an open finds no file (File::open).
FILE_DISPOSITION_INFO marked{TRUE};
if(SetFileInformationByHandle(named.handle,FileDispositionInfo,&marked,sizeof marked))return true;
return std::unexpected(last_error());
}

std::error_code discard_file(const fs::path& path)
{
const NativePath name(path);
// DeleteFileW refuses a read-only file (CopyFileExW copies the attribute from its source).
const DWORD attributes=GetFileAttributesW(name.c_str());
if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_READONLY))SetFileAttributesW(name.c_str(),attributes&~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY));
// A file already being deleted is gone to the caller: ENOENT.
if(!DeleteFileW(name.c_str()))return open_failure();
return {};
}

std::error_code sync_directory(const fs::path&)
{
return {};
}

CopyResult copy_file(const fs::path& from,const fs::path& to,const CopyOptions& options)
{
const bool create_new=options.create_new;
CopyResult result;
const NativePath source(from);
const NativePath target(to);
// Both opened (links followed) and compared by identity before anything is written, and the bytes then go from the one handle to
// the other: nothing is opened again by path, so a file swapped in at either name after the check is never read or written. Every
// share flag is given, so the copy blocks no other reader, writer, rename or delete.
const OwnedHandle in{CreateFileW(source.c_str(),GENERIC_READ,share_all,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_SEQUENTIAL_SCAN,nullptr)};
if(in.handle==INVALID_HANDLE_VALUE){
result.error=open_failure();
result.from_failed=true;
return result;
}
// One query gives the size, the folder flag and the encrypted and compressed attributes the copy keeps (FileStandardInfo would
// need FileBasicInfo besides).
BY_HANDLE_FILE_INFORMATION about;
if(!GetFileInformationByHandle(in.handle,&about)){
result.error=last_error();
result.from_failed=true;
return result;
}
if(about.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY){
result.error=errno_code(EISDIR);
result.from_failed=true;
return result;
}
const auto from_identity=identity_of(in.handle);
if(!from_identity){
result.error=from_identity.error();
result.from_failed=true;
return result;
}
// A new file (CREATE_NEW: never through a link) needs no comparison, since it cannot be from. Otherwise to is opened, or made,
// and compared before anything is written to it; an existing hidden or system file opens as any other (only a replacing
// create checks those attributes), and a read-only one refuses the write access, as it refuses a write in place. Read access
// is asked for too, which a compressed copy needs (FSCTL_SET_COMPRESSION).
constexpr DWORD out_access=GENERIC_READ|GENERIC_WRITE;
// A new target of an encrypted source (EFS) is made encrypted, so its bytes are never in the clear and it is never closed and
// opened again; an existing one keeps its attributes (see below).
const bool encrypted=(about.dwFileAttributes&FILE_ATTRIBUTE_ENCRYPTED)!=0;
OwnedHandle out{CreateFileW(target.c_str(),out_access,share_all,nullptr,create_new?CREATE_NEW:OPEN_ALWAYS,encrypted?FILE_ATTRIBUTE_ENCRYPTED:FILE_ATTRIBUTE_NORMAL,nullptr)};
// Read before any other call can change it.
const bool existed=!create_new&&out.handle!=INVALID_HANDLE_VALUE&&GetLastError()==ERROR_ALREADY_EXISTS;
if(out.handle==INVALID_HANDLE_VALUE){
const DWORD error=open_error();
if(error==ERROR_ACCESS_DENIED&&!create_new){
// A folder cannot be opened for writing: is_directory, as File::open says.
const DWORD attributes=GetFileAttributesW(target.c_str());
if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY)){
result.error=errno_code(EISDIR);
return result;
}
}
result.error=errno_code(pending_errno(error,to,create_new?EEXIST:EACCES));
return result;
}
if(create_new&&options.made)*options.made=true;
if(existed){
const auto to_identity=identity_of(out.handle);
if(!to_identity){
result.error=to_identity.error();
return result;
}
if(*to_identity==*from_identity){
result.same=true;
return result;
}
}
// An encrypted source (EFS) never leaves a copy of its bytes in the clear, as CopyFileExW refuses to. A new target the file
// system made plain (it cannot encrypt) refuses the copy (access denied). An existing plain target is encrypted first
// (EncryptFileW, which needs the file closed: it is opened again by its path and must still be the file this copy opened), and
// the copy is refused with EncryptFileW's own reason when that fails.
if(encrypted){
BY_HANDLE_FILE_INFORMATION target_about;
if(!GetFileInformationByHandle(out.handle,&target_about)){
result.error=last_error();
return result;
}
#if defined(ZODIAC_TEST_HOOKS)
if(fault_new_target_plain.load(std::memory_order_relaxed)&&!existed)target_about.dwFileAttributes&=~DWORD{FILE_ATTRIBUTE_ENCRYPTED};
#endif
if(!(target_about.dwFileAttributes&FILE_ATTRIBUTE_ENCRYPTED)){
if(!existed){
// The file this copy made goes again, as CopyFileExW removes a target it made: deleted when its handles close, through one
// reopened from this copy's own (never by path, so no file swapped in at the name is removed).
// Then the caller has no file of its own left at the name.
const OwnedHandle made{ReOpenFile(out.handle,DELETE,share_all,0)};
FILE_DISPOSITION_INFO marked{TRUE};
if(made.handle!=INVALID_HANDLE_VALUE&&SetFileInformationByHandle(made.handle,FileDispositionInfo,&marked,sizeof marked)&&options.made)*options.made=false;
result.error=errno_code(EACCES);
return result;
}
const auto made=identity_of(out.handle);
if(!made){
result.error=made.error();
return result;
}
CloseHandle(out.handle);
out.handle=INVALID_HANDLE_VALUE;
if(!EncryptFileW(target.c_str())){
result.error=last_error();
return result;
}
out.handle=CreateFileW(target.c_str(),out_access,share_all,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
if(out.handle==INVALID_HANDLE_VALUE){
result.error=open_failure();
return result;
}
const auto again=identity_of(out.handle);
if(!again||*again!=*made){
result.error=again?errno_code(EACCES):again.error();
return result;
}
}
}
// The source's stream list, read once for clearing and for copying: a page on the stack holds the main stream and a few named
// ones.
alignas(8) std::array<std::uint64_t,512> stream_page;
std::span<std::uint64_t> streams(stream_page);
std::vector<std::uint64_t> stream_spill;
if(DWORD failure;!stream_list(in.handle,streams,stream_spill,failure)){
result.error=errno_code(errno_of(failure));
result.from_failed=true;
return result;
}
// An existing target loses the named streams the source lacks (a stale Zone.Identifier always): the copy has the source's only.
if(existed)if(const std::error_code cleared=clear_streams(out.handle,streams)){
result.error=cleared;
return result;
}
// A compressed source gives a compressed copy, as CopyFileExW does; a file system that cannot compress keeps it plain.
if(about.dwFileAttributes&FILE_ATTRIBUTE_COMPRESSED){
USHORT format=COMPRESSION_FORMAT_DEFAULT;
DWORD returned=0;
DeviceIoControl(out.handle,FSCTL_SET_COMPRESSION,&format,sizeof format,nullptr,0,&returned,nullptr);
}
std::uint64_t size=(static_cast<std::uint64_t>(about.nFileSizeHigh)<<32)|about.nFileSizeLow;
#if defined(ZODIAC_TEST_HOOKS)
// As if the source shrank by the bias between the size query and the copy.
size+=fault_size_bias.load(std::memory_order_relaxed);
#endif
// The target takes the source's size before any byte goes in (an existing one is cut to it, only now that the identities differ):
// the file system then places it at once instead of growing it write by write, and the writes never move its end. A failed copy
// may leave it at that size; nothing is promised about to after a failure. A new empty file needs no call.
const auto set_end=[&out](std::uint64_t end){
FILE_END_OF_FILE_INFO info;
info.EndOfFile.QuadPart=static_cast<LONGLONG>(end);
return SetFileInformationByHandle(out.handle,FileEndOfFileInfo,&info,sizeof info)!=0;
};
if((size>0||!create_new)&&!set_end(size)){
result.error=last_error();
return result;
}
// The kernel copies handle to handle where it can (NtCopyFileChunk), else two threads copy through buffers (copy_in_parallel).
// What is left, a source that grew meanwhile or a failure to report included, goes through one buffer on this thread, as large
// as what is left (at least 64 KiB, which the named streams use too) up to copy_chunk, made only when needed.
std::uint64_t at=copy_in_kernel(in.handle,out.handle,size);
at=copy_in_parallel(in.handle,out.handle,at,size);
LazyBuffer buffer(static_cast<std::size_t>(std::clamp<std::uint64_t>(size-std::min(at,size),65536,copy_chunk)));
bool more=at<size;
if(!more){
// A whole copy: one byte read past the end tells whether the source grew meanwhile.
OVERLAPPED probe{};
probe.Offset=static_cast<DWORD>(at);
probe.OffsetHigh=static_cast<DWORD>(at>>32);
std::byte byte;
DWORD got=0;
// A failed read other than the end goes to copy_bytes too, which meets it again and reports it on from's side.
more=ReadFile(in.handle,&byte,1,&got,&probe)?got>0:GetLastError()!=ERROR_HANDLE_EOF;
}
if(more)if(const std::error_code copied=copy_bytes(in.handle,out.handle,buffer.get(),at,result.from_failed)){
result.error=copied;
return result;
}
// A source that shrank meanwhile: the copy ends where it ended.
if(at<size&&!set_end(at)){
result.error=last_error();
return result;
}
if(const std::error_code copied=copy_streams(in.handle,out.handle,streams,buffer,result.from_failed)){
result.error=copied;
return result;
}
if(options.sync&&!FlushFileBuffers(out.handle))result.error=last_error();
return result;
}

fs::path user_data_folder()
{
std::wstring value(MAX_PATH,L'\0');
DWORD got=GetEnvironmentVariableW(L"APPDATA",value.data(),static_cast<DWORD>(value.size()));
if(got>=value.size()){
value.resize(got);
got=GetEnvironmentVariableW(L"APPDATA",value.data(),static_cast<DWORD>(value.size()));
}
if(got>0&&got<value.size()){
value.resize(got);
fs::path folder(std::move(value));
if(folder.is_absolute())return folder.lexically_normal();
}
// The shell's roaming application data folder (FOLDERID_RoamingAppData, {3EB685DB-65F9-4CF6-A03A-E3EF65729F3D}, spelled here so
// no uuid library is linked), at any length. It goes through the folder's item ID list, which shell32 frees itself (ILFree):
// SHGetKnownFolderPath's text would need CoTaskMemFree, and so ole32 in every game.
static constexpr KNOWNFOLDERID roaming_app_data{0x3EB685DB,0x65F9,0x4CF6,{0xA0,0x3A,0xE3,0xEF,0x65,0x72,0x9F,0x3D}};
PIDLIST_ABSOLUTE list=nullptr;
if(FAILED(SHGetKnownFolderIDList(roaming_app_data,KF_FLAG_DEFAULT,nullptr,&list))||!list)return {};
// The longest path Win32 takes (32 767 characters and the terminator).
std::wstring folder(32768,L'\0');
const BOOL found=SHGetPathFromIDListEx(list,folder.data(),static_cast<DWORD>(folder.size()),GPFIDL_DEFAULT);
ILFree(list);
if(!found)return {};
folder.resize(std::wcslen(folder.c_str()));
fs::path path(std::move(folder));
if(!path.is_absolute())return {};
return path.lexically_normal();
}

#if defined(ZODIAC_TEST_HOOKS)
void testing::set_copy_faults(const CopyFaults& faults) noexcept
{
fault_kernel_limit.store(faults.kernel_limit,std::memory_order_relaxed);
fault_size_bias.store(faults.size_bias,std::memory_order_relaxed);
fault_no_target_streams.store(faults.target_without_streams,std::memory_order_relaxed);
fault_target_refuses_streams.store(faults.target_refuses_streams,std::memory_order_relaxed);
fault_no_memory.store(faults.no_piece_buffers,std::memory_order_relaxed);
fault_no_pool.store(faults.no_thread_pool,std::memory_order_relaxed);
fault_no_copy_buffer.store(faults.no_copy_buffer,std::memory_order_relaxed);
fault_new_target_plain.store(faults.new_target_plain,std::memory_order_relaxed);
}
#endif
}
