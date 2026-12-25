// The platform file layer under the VFS (platform/file.hpp): replace_file over an existing and an open target, long Windows paths
// (\\?\), positional reads from several threads on one File, File::remove_name's identity check, a Windows name that is delete
// pending, and the per-user data folder's fallbacks.
#include "scoped_env.hpp"
#include <core/path_utf8.hpp>
#include <core/vfs/folder_source.hpp>
#include <platform/file.hpp>
#include <doctest/doctest.h>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <stdlib.h>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <aclapi.h>
#else
#include <sys/stat.h>
#endif

namespace {
namespace fs=std::filesystem;
using zodiac::platform::File;
using zodiac::platform::FileAccess;
using zodiac_test::ScopedEnv;
// A fresh folder under the system temp folder, removed (long paths included) on destruction.
class TempDir{
public:
TempDir()
{
static std::atomic<unsigned> counter{0};
dir_=fs::temp_directory_path()/zodiac::path_from_utf8("zodiac platform file \xC5\x9F "+std::to_string(counter.fetch_add(1))+"_"+std::to_string(reinterpret_cast<std::uintptr_t>(this)));
fs::create_directories(dir_);
}
~TempDir(){zodiac::vfs::detail::remove_tree(dir_);}
TempDir(const TempDir&)=delete;
TempDir& operator=(const TempDir&)=delete;
const fs::path& dir() const{return dir_;}
private:
fs::path dir_;
};
void write_disk(const fs::path& path,std::string_view text)
{
std::ofstream out(path,std::ios::binary);
out.write(text.data(),static_cast<std::streamsize>(text.size()));
}
std::string read_disk(const fs::path& path)
{
std::ifstream in(path,std::ios::binary);
return std::string(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
}
std::string read_all(const File& file)
{
std::string text(static_cast<std::size_t>(file.size()),'\0');
const std::int64_t got=file.read_at(0,std::as_writable_bytes(std::span(text)));
REQUIRE(got>=0);
text.resize(static_cast<std::size_t>(got));
return text;
}
}

TEST_CASE("replace_file replaces an existing target at once")
{
const TempDir temp;
const fs::path from=temp.dir()/"new.bin";
const fs::path to=temp.dir()/"pack.bin";
write_disk(from,"new bytes");
write_disk(to,"old bytes, longer");
std::error_code error;
REQUIRE(zodiac::platform::replace_file(from,to,error));
CHECK_FALSE(error);
CHECK(read_disk(to)=="new bytes");
CHECK_FALSE(fs::exists(from));
// A missing source fails and says why.
CHECK_FALSE(zodiac::platform::replace_file(from,to,error));
CHECK(zodiac::platform::error_kind(error)==zodiac::platform::ErrorKind::not_found);
}

TEST_CASE("rename_no_replace moves to a free name and never over an existing one")
{
const TempDir temp;
const fs::path from=temp.dir()/"pack.key.tmp";
const fs::path to=temp.dir()/"pack.key";
write_disk(from,"new key");
write_disk(to,"the game's key");
std::error_code error;
CHECK_FALSE(zodiac::platform::rename_no_replace(from,to,error));
CHECK(zodiac::platform::error_kind(error)==zodiac::platform::ErrorKind::exists);
CHECK(read_disk(to)=="the game's key");
CHECK(read_disk(from)=="new key");
fs::remove(to);
REQUIRE(zodiac::platform::rename_no_replace(from,to,error));
CHECK_FALSE(error);
CHECK(read_disk(to)=="new key");
CHECK_FALSE(fs::exists(from));
CHECK_FALSE(zodiac::platform::rename_no_replace(from,to,error));
CHECK(zodiac::platform::error_kind(error)==zodiac::platform::ErrorKind::not_found);
}

TEST_CASE("remove_name removes a name only while it leads to the File's own file")
{
const TempDir temp;
const fs::path name=temp.dir()/"pack.zpk.create.tmp";
auto first=File::open(name,FileAccess::create_new);
REQUIRE(first);
REQUIRE(*first->lock_exclusive());
// Its own name goes at once, while it is still open and locked; the file stays readable through the File.
REQUIRE(first->write_at(0,std::as_bytes(std::span("first",5))));
const auto removed=first->remove_name(name);
REQUIRE(removed);
CHECK(*removed);
CHECK_FALSE(fs::exists(name));
CHECK(read_all(*first)=="first");
// The name now leads nowhere: false, and nothing is touched.
const auto absent=first->remove_name(name);
REQUIRE(absent);
CHECK_FALSE(*absent);
// Another file under the same name (another create's) is left as it is.
auto second=File::open(name,FileAccess::create_new);
REQUIRE(second);
REQUIRE(second->write_at(0,std::as_bytes(std::span("second",6))));
const auto other=first->remove_name(name);
REQUIRE(other);
CHECK_FALSE(*other);
CHECK(read_disk(name)=="second");
// A folder is never the File's file: it is left as it is.
const auto folder=second->remove_name(temp.dir());
REQUIRE(folder);
CHECK_FALSE(*folder);
CHECK(fs::is_directory(temp.dir()));
const auto own=second->remove_name(name);
REQUIRE(own);
CHECK(*own);
CHECK_FALSE(fs::exists(name));
}

#ifdef _WIN32
TEST_CASE("a name whose file is deleted but still open is taken to a create and no file to an open, unlike a real refusal")
{
// A legacy delete (FileDispositionInfo, what FAT and the first Windows 10 releases are left with) keeps the name, delete pending,
// until the file's last handle closes. Win32 reports every open of it as access denied.
using zodiac::platform::ErrorKind;
using zodiac::platform::error_kind;
const TempDir temp;
const fs::path name=temp.dir()/"pending.bin";
auto held=File::open(name,FileAccess::create_new);
REQUIRE(held);
{
const HANDLE marker=CreateFileW(name.c_str(),DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
REQUIRE(marker!=INVALID_HANDLE_VALUE);
FILE_DISPOSITION_INFO marked{TRUE};
const BOOL set=SetFileInformationByHandle(marker,FileDispositionInfo,&marked,sizeof marked);
CloseHandle(marker);
REQUIRE(set);
}
const auto created=File::open(name,FileAccess::create_new);
REQUIRE_FALSE(created);
CHECK(error_kind(created.error())==ErrorKind::exists);
const auto read=File::open(name,FileAccess::read);
REQUIRE_FALSE(read);
CHECK(error_kind(read.error())==ErrorKind::not_found);
const auto identity=zodiac::platform::file_identity(name);
REQUIRE_FALSE(identity);
CHECK(error_kind(identity.error())==ErrorKind::not_found);
// The other calls that open the name map the state alike: the ones that look at or remove a file find none, a new name is
// taken, and the creates that may reuse a file stay refused, as Windows reports.
const auto node=zodiac::platform::stat_path(name);
REQUIRE_FALSE(node);
CHECK(error_kind(node.error())==ErrorKind::not_found);
CHECK(error_kind(zodiac::platform::remove_file(name))==ErrorKind::not_found);
CHECK(error_kind(zodiac::platform::discard_file(name))==ErrorKind::not_found);
CHECK(error_kind(zodiac::platform::make_directory(name))==ErrorKind::exists);
for(const FileAccess access:{FileAccess::read_write}){
const auto opened=File::open(name,access);
REQUIRE_FALSE(opened);
CHECK(error_kind(opened.error())==ErrorKind::not_found);
}
for(const FileAccess access:{FileAccess::create_new_append,FileAccess::create_private,FileAccess::create_secret}){
const auto opened=File::open(name,access);
REQUIRE_FALSE(opened);
CHECK(error_kind(opened.error())==ErrorKind::exists);
}
for(const FileAccess access:{FileAccess::create_truncate,FileAccess::create_or_open,FileAccess::create_or_append}){
const auto opened=File::open(name,access);
REQUIRE_FALSE(opened);
CHECK(error_kind(opened.error())==ErrorKind::access_denied);
}
{
std::error_code error;
CHECK_FALSE(zodiac::platform::replace_file(name,temp.dir()/"moved.bin",error));
CHECK(error_kind(error)==ErrorKind::not_found);
const auto copied=zodiac::platform::copy_file(name,temp.dir()/"copied.bin");
CHECK(error_kind(copied.error)==ErrorKind::not_found);
CHECK(copied.from_failed);
CHECK_FALSE(fs::exists(temp.dir()/"copied.bin"));
// A rename without replacing: from being deleted is no file to move, and a to being deleted is a name that is taken.
CHECK_FALSE(zodiac::platform::rename_no_replace(name,temp.dir()/"renamed.bin",error));
CHECK(error_kind(error)==ErrorKind::not_found);
write_disk(temp.dir()/"other.bin","other");
CHECK_FALSE(zodiac::platform::rename_no_replace(temp.dir()/"other.bin",name,error));
CHECK(error_kind(error)==ErrorKind::exists);
CHECK(read_disk(temp.dir()/"other.bin")=="other");
}
const auto removed=held->remove_name(name);
REQUIRE(removed);
CHECK_FALSE(*removed);
// Once the last handle closes, the name is free.
held->close();
CHECK_FALSE(fs::exists(name));
REQUIRE(File::open(name,FileAccess::create_new));
// A real refusal stays access denied: a read-only file opened for writing.
const fs::path locked=temp.dir()/"read only.bin";
write_disk(locked,"x");
REQUIRE(SetFileAttributesW(locked.c_str(),FILE_ATTRIBUTE_READONLY));
const auto refused=File::open(locked,FileAccess::read_write);
SetFileAttributesW(locked.c_str(),FILE_ATTRIBUTE_NORMAL);
REQUIRE_FALSE(refused);
CHECK(error_kind(refused.error())==ErrorKind::access_denied);
}

TEST_CASE("a name inside a folder that is deleted but still open is not found to every call, a create of a new name included")
{
// The folder's own delete is legacy (FileDispositionInfo) and its handle stays open, so it is delete pending: nothing can be made
// in it, and Win32 reports each attempt as access denied. Every call says not found, as once the folder is gone; a create of a
// new name never says the name is taken (a pack create would spin on that until in_use).
using zodiac::platform::ErrorKind;
using zodiac::platform::error_kind;
const TempDir temp;
const fs::path folder=temp.dir()/"going";
fs::create_directory(folder);
const HANDLE held=CreateFileW(folder.c_str(),DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
REQUIRE(held!=INVALID_HANDLE_VALUE);
FILE_DISPOSITION_INFO marked{TRUE};
const BOOL set=SetFileInformationByHandle(held,FileDispositionInfo,&marked,sizeof marked);
if(!set)CloseHandle(held);
REQUIRE(set);
const fs::path name=folder/"x.bin";
for(const FileAccess access:{FileAccess::read,FileAccess::read_write,FileAccess::create_truncate,FileAccess::create_or_open,FileAccess::create_or_append,FileAccess::create_new,FileAccess::create_new_append,FileAccess::create_private,FileAccess::create_secret}){
CAPTURE(static_cast<int>(access));
const auto opened=File::open(name,access);
CHECK_FALSE(opened);
if(!opened)CHECK(error_kind(opened.error())==ErrorKind::not_found);
}
CHECK(error_kind(zodiac::platform::make_directory(name))==ErrorKind::not_found);
const auto copied=zodiac::platform::copy_file(temp.dir()/"missing.bin",name,{true,nullptr,false});
CHECK(error_kind(copied.error)==ErrorKind::not_found);
write_disk(temp.dir()/"source.bin","bytes");
const auto into=zodiac::platform::copy_file(temp.dir()/"source.bin",name,{true,nullptr,false});
CHECK(error_kind(into.error)==ErrorKind::not_found);
CHECK_FALSE(into.from_failed);
const auto over=zodiac::platform::copy_file(temp.dir()/"source.bin",name);
CHECK(error_kind(over.error)==ErrorKind::not_found);
CHECK_FALSE(over.from_failed);
std::error_code renamed;
CHECK_FALSE(zodiac::platform::rename_no_replace(temp.dir()/"source.bin",name,renamed));
CHECK(error_kind(renamed)==ErrorKind::not_found);
CHECK(error_kind(zodiac::platform::remove_directory(folder))==ErrorKind::not_found);
// The folder itself: no listing, no stat.
std::vector<zodiac::platform::DirectoryEntry> entries;
CHECK(error_kind(zodiac::platform::list_directory(folder,entries))==ErrorKind::not_found);
const auto node=zodiac::platform::stat_path(folder);
CHECK_FALSE(node);
if(!node)CHECK(error_kind(node.error())==ErrorKind::not_found);
CloseHandle(held);
CHECK_FALSE(fs::exists(folder));
REQUIRE(File::open(temp.dir()/"after.bin",FileAccess::create_new));
}
#endif

TEST_CASE("create_secret makes a new file only its owner, SYSTEM and Administrators can open")
{
const TempDir temp;
const fs::path path=temp.dir()/"secret.key";
{
auto file=File::open(path,FileAccess::create_secret);
REQUIRE(file);
REQUIRE(file->write_at(0,std::as_bytes(std::span(std::string_view("key")))));
}
CHECK(read_disk(path)=="key");
// Like create_new, never over an existing file.
CHECK_FALSE(File::open(path,FileAccess::create_secret));
#ifdef _WIN32
PSECURITY_DESCRIPTOR descriptor=nullptr;
PACL dacl=nullptr;
REQUIRE(GetNamedSecurityInfoW(path.c_str(),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,nullptr,nullptr,&dacl,nullptr,&descriptor)==ERROR_SUCCESS);
SECURITY_DESCRIPTOR_CONTROL control=0;
DWORD revision=0;
REQUIRE(GetSecurityDescriptorControl(descriptor,&control,&revision));
// Protected: nothing inherited from the folder (whose entries grant Users or Authenticated Users access).
CHECK((control&SE_DACL_PROTECTED)!=0);
REQUIRE(dacl!=nullptr);
const auto sid_of=[](WELL_KNOWN_SID_TYPE type){
std::vector<BYTE> sid(SECURITY_MAX_SID_SIZE);
DWORD size=static_cast<DWORD>(sid.size());
REQUIRE(CreateWellKnownSid(type,nullptr,sid.data(),&size));
return sid;
};
const std::vector<BYTE> users=sid_of(WinBuiltinUsersSid);
const std::vector<BYTE> authenticated=sid_of(WinAuthenticatedUserSid);
const std::vector<BYTE> everyone=sid_of(WinWorldSid);
CHECK(dacl->AceCount==3);
for(DWORD index=0;index<dacl->AceCount;++index){
void* ace=nullptr;
REQUIRE(GetAce(dacl,index,&ace));
const auto* header=static_cast<const ACE_HEADER*>(ace);
CHECK(header->AceType==ACCESS_ALLOWED_ACE_TYPE);
PSID sid=&static_cast<ACCESS_ALLOWED_ACE*>(ace)->SidStart;
CHECK_FALSE(EqualSid(sid,const_cast<BYTE*>(users.data())));
CHECK_FALSE(EqualSid(sid,const_cast<BYTE*>(authenticated.data())));
CHECK_FALSE(EqualSid(sid,const_cast<BYTE*>(everyone.data())));
}
LocalFree(descriptor);
// A hard link is the same file, so it has the same descriptor.
const fs::path link=temp.dir()/"link.key";
fs::create_hard_link(path,link);
PSECURITY_DESCRIPTOR linked=nullptr;
PACL linked_dacl=nullptr;
REQUIRE(GetNamedSecurityInfoW(link.c_str(),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,nullptr,nullptr,&linked_dacl,nullptr,&linked)==ERROR_SUCCESS);
CHECK(linked_dacl->AceCount==3);
LocalFree(linked);
#else
struct stat info{};
REQUIRE(::stat(path.c_str(),&info)==0);
CHECK((info.st_mode&0777)==0600);
#endif
}

TEST_CASE("replace_file works while the target is open for reading, which keeps the old bytes")
{
// Task 8's compact() replaces a pack that file objects still read.
const TempDir temp;
const fs::path from=temp.dir()/"compacted.bin";
const fs::path to=temp.dir()/"game.zpk";
write_disk(to,"the old pack");
write_disk(from,"the new pack, compacted");
auto reader=File::open(to,FileAccess::read);
REQUIRE(reader);
std::error_code error;
REQUIRE(zodiac::platform::replace_file(from,to,error));
CHECK_FALSE(error);
CHECK(read_all(*reader)=="the old pack");
auto fresh=File::open(to,FileAccess::read);
REQUIRE(fresh);
CHECK(read_all(*fresh)=="the new pack, compacted");
reader->close();
CHECK(read_disk(to)=="the new pack, compacted");
}

TEST_CASE("paths of 248 characters and more work in every call")
{
const TempDir temp;
fs::path deep=temp.dir();
const std::string segment(60,'d');
for(int i=0;i<5;++i){
deep/=zodiac::path_from_utf8(segment+std::to_string(i));
const std::error_code made=zodiac::platform::make_directory(deep);
REQUIRE_FALSE(made);
}
REQUIRE(deep.native().size()>=300);
const fs::path file=deep/"long.bin";
{
auto out=File::open(file,FileAccess::create_truncate);
REQUIRE(out);
const std::string_view text="far away";
REQUIRE(out->write_at(0,std::as_bytes(std::span(text))));
REQUIRE(out->sync());
}
const auto node=zodiac::platform::stat_path(file);
REQUIRE(node);
CHECK(node->kind==zodiac::platform::NodeKind::file);
CHECK(node->size==8);
auto in=File::open(file,FileAccess::read);
REQUIRE(in);
CHECK(read_all(*in)=="far away");
in->close();
std::vector<zodiac::platform::DirectoryEntry> entries;
REQUIRE_FALSE(zodiac::platform::list_directory(deep,entries));
REQUIRE(entries.size()==1);
CHECK(entries[0].name=="long.bin");
const fs::path moved=deep/"moved.bin";
std::error_code error;
REQUIRE(zodiac::platform::replace_file(file,moved,error));
REQUIRE_FALSE(zodiac::platform::remove_file(moved));
const fs::path top=temp.dir()/zodiac::path_from_utf8(segment+"0");
REQUIRE_FALSE(zodiac::vfs::detail::remove_tree(top));
const auto gone=zodiac::platform::stat_path(top);
REQUIRE_FALSE(gone);
CHECK(zodiac::platform::error_kind(gone.error())==zodiac::platform::ErrorKind::not_found);
}

TEST_CASE("read_at is safe from several threads on one File")
{
const TempDir temp;
const fs::path path=temp.dir()/"pattern.bin";
constexpr std::size_t size=1<<20;
std::string bytes(size,'\0');
for(std::size_t i=0;i<size;++i)bytes[i]=static_cast<char>((i*7+i/251)&0xFF);
write_disk(path,bytes);
const auto file=File::open(path,FileAccess::read);
REQUIRE(file);
std::atomic<int> failures{0};
std::vector<std::thread> threads;
for(int t=0;t<8;++t){
threads.emplace_back([&,t]{
std::string buffer(4096,'\0');
std::uint64_t state=0x9E3779B97F4A7C15u*static_cast<std::uint64_t>(t+1);
for(int i=0;i<2000;++i){
state^=state<<13;
state^=state>>7;
state^=state<<17;
const std::size_t offset=static_cast<std::size_t>(state%(size-100));
const std::int64_t got=file->read_at(offset,std::as_writable_bytes(std::span(buffer)));
const std::size_t expected=std::min<std::size_t>(buffer.size(),size-offset);
if(got!=static_cast<std::int64_t>(expected)||std::string_view(buffer).substr(0,expected)!=std::string_view(bytes).substr(offset,expected))failures.fetch_add(1);
}
});
}
for(std::thread& thread:threads)thread.join();
CHECK(failures.load()==0);
// At and past the end: 0, never an error.
std::byte one[1];
CHECK(file->read_at(size,one)==0);
CHECK(file->read_at(size+12345,one)==0);
}

TEST_CASE("user_data_folder falls back when the variable is unset or relative")
{
const TempDir temp;
#ifdef _WIN32
const char* name="APPDATA";
#else
const char* name="XDG_DATA_HOME";
#endif
{
const ScopedEnv set(name,temp.dir());
CHECK(zodiac::platform::user_data_folder()==temp.dir().lexically_normal());
}
#ifdef _WIN32
// The roaming application data folder, from the shell, without the variable: the folder the system's own %APPDATA% names.
std::wstring system_value;
if(const wchar_t* value=_wgetenv(L"APPDATA"))system_value=value;
for(const std::optional<fs::path>& value:{std::optional<fs::path>(),std::optional<fs::path>(fs::path(L"relative\\folder"))}){
const ScopedEnv unset(name,value);
const fs::path folder=zodiac::platform::user_data_folder();
REQUIRE_FALSE(folder.empty());
CHECK(folder.is_absolute());
std::error_code ec;
CHECK(fs::is_directory(folder,ec));
if(!system_value.empty()&&fs::path(system_value).is_absolute())CHECK(fs::equivalent(folder,fs::path(system_value),ec));
}
#else
const ScopedEnv home("HOME",temp.dir());
for(const std::optional<fs::path>& value:{std::optional<fs::path>(),std::optional<fs::path>(fs::path("relative/folder"))}){
const ScopedEnv unset(name,value);
CHECK(zodiac::platform::user_data_folder()==(temp.dir()/".local"/"share").lexically_normal());
}
{
const ScopedEnv unset(name,std::nullopt);
const ScopedEnv no_home("HOME",std::nullopt);
CHECK(zodiac::platform::user_data_folder().empty());
}
{
// A relative $HOME would put data:/ below the working folder: refused like a relative $XDG_DATA_HOME.
const ScopedEnv unset(name,std::nullopt);
const ScopedEnv relative_home("HOME",fs::path("relative/home"));
CHECK(zodiac::platform::user_data_folder().empty());
}
#endif
}
