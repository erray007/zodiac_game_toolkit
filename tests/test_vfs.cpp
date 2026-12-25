// The virtual file system: path rules (Review Focus 2), case-insensitive folders (Review Focus 1), the mount table under concurrent
// lookups, host paths and the start-up mounts. Every test mounts temporary folders explicitly; nothing outside them is written.
#include "scoped_env.hpp"
#include <core/path_utf8.hpp>
#include <core/project_file.hpp>
#include <core/text.hpp>
#include <core/vfs/folder_source.hpp>
#include <core/vfs/path.hpp>
#include <core/vfs/startup.hpp>
#include <core/vfs/vfs.hpp>
#include <doctest/doctest.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace {
namespace fs=std::filesystem;
using zodiac::path_from_utf8;
using zodiac::vfs::EntryKind;
using zodiac::vfs::FileError;
using zodiac::vfs::FolderSource;
using zodiac::vfs::ListKind;
using zodiac::vfs::Vfs;
using zodiac::vfs::WriteMode;
using zodiac_test::ScopedEnv;
// A fresh folder with a non-ASCII name under the system temp folder, removed on destruction.
class TempDir{
public:
TempDir()
{
static std::atomic<unsigned> counter{0};
dir_=fs::temp_directory_path()/path_from_utf8("zodiac vfs \xC5\x9F "+std::to_string(counter.fetch_add(1))+"_"+std::to_string(reinterpret_cast<std::uintptr_t>(this)));
fs::create_directories(dir_);
}
~TempDir()
{
std::error_code ec;
fs::remove_all(dir_,ec);
}
TempDir(const TempDir&)=delete;
TempDir& operator=(const TempDir&)=delete;
const fs::path& dir() const{return dir_;}
fs::path at(std::string_view relative) const{return dir_/path_from_utf8(relative);}
void write(std::string_view relative,std::string_view text) const
{
const fs::path target=at(relative);
fs::create_directories(target.parent_path());
std::ofstream out(target,std::ios::binary);
out.write(text.data(),static_cast<std::streamsize>(text.size()));
}
private:
fs::path dir_;
};
std::string generic_utf8(const fs::path& path)
{
const std::u8string text=path.generic_u8string();
return std::string(reinterpret_cast<const char*>(text.data()),text.size());
}
std::string read_disk(const fs::path& path)
{
std::ifstream in(path,std::ios::binary);
return std::string(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
}
// The whole file through the Vfs, or nullopt with the failure's code in error.
std::optional<std::string> read_vfs(Vfs& vfs,std::string_view path,FileError* error=nullptr)
{
auto reader=vfs.open_read(path);
if(!reader){
if(error)*error=reader.error().code;
return std::nullopt;
}
std::string text(static_cast<std::size_t>((*reader)->size()),'\0');
const std::int64_t got=(*reader)->read_at(0,std::as_writable_bytes(std::span(text)));
if(got<0)return std::nullopt;
text.resize(static_cast<std::size_t>(got));
return text;
}
bool write_vfs(Vfs& vfs,std::string_view path,std::string_view text)
{
auto target=vfs.open_write(path,WriteMode::truncate);
if(!target)return false;
return (*target)->write_at(0,std::as_bytes(std::span(text)))&&(*target)->commit().has_value();
}
std::string parse_error(std::string_view path,bool host_paths=false)
{
const auto parsed=zodiac::vfs::parse_path(path,host_paths);
REQUIRE_FALSE(parsed.has_value());
return parsed.error();
}
// Collects the Vfs's log lines.
struct LogLines{
std::vector<std::string> lines;
void attach(Vfs& vfs){vfs.set_log([this](zodiac_log_level,std::string_view line){lines.emplace_back(line);});}
};
#ifdef _WIN32
constexpr const char* data_variable="APPDATA";
#else
constexpr const char* data_variable="XDG_DATA_HOME";
#endif
// Whether short_name (an 8.3 name of a file just made) exists, so the 8.3 checks can run. A volume that makes no 8.3 names skips
// them, except where ZODIAC_REQUIRE_8DOT3 is set (CI's Windows job turns 8.3 names on for its volume and sets it): a skip there
// fails, so the checks can never pass by not running.
bool has_short_names(const fs::path& short_name,std::string_view checks)
{
std::error_code ec;
if(fs::exists(short_name,ec)){
std::printf("8.3 %.*s checks ran\n",static_cast<int>(checks.size()),checks.data());
return true;
}
#ifdef _WIN32
if(std::getenv("ZODIAC_REQUIRE_8DOT3"))FAIL("the volume makes no 8.3 names, but ZODIAC_REQUIRE_8DOT3 asks for the 8.3 checks: "<<std::string(checks));
#endif
MESSAGE("the volume makes no 8.3 names; the 8.3 "<<std::string(checks)<<" checks were skipped");
return false;
}
}

TEST_CASE("parse_path normalizes separators, dots and mounts")
{
using zodiac::vfs::parse_path;
const auto dots=parse_path("a/./b/../c.txt",false);
REQUIRE(dots);
CHECK(dots->mount=="");
CHECK(dots->relative=="a/c.txt");
CHECK_FALSE(dots->folder);
const auto rooted=parse_path("/sounds/a.ogg",false);
REQUIRE(rooted);
CHECK(rooted->mount=="");
CHECK(rooted->relative=="sounds/a.ogg");
const auto data=parse_path("data:/saves/s1.txt",false);
REQUIRE(data);
CHECK(data->mount=="data:");
CHECK(data->relative=="saves/s1.txt");
const auto doubled=parse_path("a//b",false);
REQUIRE(doubled);
CHECK(doubled->relative=="a/b");
// Review Focus 2: BGT-style backslashes.
const auto backslash=parse_path("sounds\\shot.ogg",false);
REQUIRE(backslash);
CHECK(backslash->relative=="sounds/shot.ogg");
for(const auto& [text,mount,relative]:{std::tuple{"","",""},std::tuple{"/","",""},std::tuple{"data:/","data:",""},std::tuple{"sounds/","","sounds"},std::tuple{"a/b/..","","a"},std::tuple{"data:","data:",""}}){
CAPTURE(text);
const auto folder=parse_path(text,false);
REQUIRE(folder);
CHECK(folder->folder);
CHECK(folder->mount==mount);
CHECK(folder->relative==relative);
}
}

TEST_CASE("parse_path refuses leaving a mount")
{
CHECK(parse_error("../x")=="\"../x\" leaves its mount");
CHECK(parse_error("data:/../x")=="\"data:/../x\" leaves its mount");
CHECK(parse_error("a/../../x")=="\"a/../../x\" leaves its mount");
}

TEST_CASE("host paths are refused unless enabled")
{
for(const std::string path:{"C:/x","c:\\x","//srv/x","\\\\srv\\x","host:/etc/x","HOST:/etc/x"}){
CAPTURE(path);
CHECK(parse_error(path)=="\""+path+"\" is a host path; set [files] host_paths = true to use it");
}
const TempDir temp;
const std::string generic=generic_utf8(temp.dir());
const auto host=zodiac::vfs::parse_path("host:"+generic+"/x.txt",true);
REQUIRE(host);
CHECK(host->mount=="host:");
CHECK(host->host==(temp.dir()/"x.txt").lexically_normal());
CHECK_FALSE(host->folder);
CHECK(parse_error("host:"+generic+"/con.txt",true)=="\"host:"+generic+"/con.txt\" is not a valid file name");
}

TEST_CASE("device names and bad characters are not valid file names on every platform")
{
// Review Focus 2.
// ("a:b" would be a drive-relative host path; a colon later in a name is a bad character.)
for(const std::string name:{"con","aux.txt","COM1.log","nul","lpt9","CONIN$","conout$.txt","CLOCK$","COM\xC2\xB9.txt","lpt\xC2\xB3","a.","a ","a|b","prn","Nul.tar.gz","com0","con .txt","a<b","a>b","ab:c","a\"b","a?b","a*b","a\x01" "b","a\x7F" "b"}){
CAPTURE(name);
CHECK(parse_error(name)=="\""+zodiac::one_line(name)+"\" is not a valid file name");
CHECK(parse_error("sounds/"+name+"/x.ogg")=="\"sounds/"+zodiac::one_line(name)+"/x.ogg\" is not a valid file name");
}
for(const std::string name:{"console.txt","com10.txt","lpt","COM\xC2\xB4.txt","contoso","nul_","a.b","..a",".hidden","con-x","\xC4\xB1\xC5\x9F\xC4\xB1k.ogg"}){
CAPTURE(name);
CHECK(zodiac::vfs::parse_path(name,false).has_value());
CHECK(zodiac::vfs::valid_name(name));
}
}

TEST_CASE("fold_name is Unicode simple uppercase per code point")
{
using zodiac::vfs::fold_name;
CHECK(fold_name("sounds/Shot.ogg")=="SOUNDS/SHOT.OGG");
// Review Focus 1: dotless i and plain i both fold to I; dotted capital I stays itself.
CHECK(fold_name("\xC4\xB1\xC5\x9F\xC4\xB1k")=="I\xC5\x9EIK");
CHECK(fold_name("i\xC5\x9Fik")=="I\xC5\x9EIK");
CHECK(fold_name("\xC4\xB0\xC5\x9E\xC4\xB0K")=="\xC4\xB0\xC5\x9E\xC4\xB0K");
CHECK(fold_name("stra\xC3\x9F" "e")=="STRA\xC3\x9F" "E");
// Bytes that are not UTF-8 are kept; nothing is normalized.
CHECK(fold_name("a\xFF" "b\xC3")=="A\xFF" "B\xC3");
CHECK(fold_name("s\xCC\xA7")=="S\xCC\xA7");
}

TEST_CASE("folder lookups are case-insensitive with a dev mode warning")
{
const TempDir temp;
temp.write("sounds/shot.ogg","bang");
for(const bool dev:{true,false}){
CAPTURE(dev);
Vfs vfs;
LogLines log;
log.attach(vfs);
vfs.set_dev_mode(dev);
REQUIRE(vfs.mount_folder("/",temp.dir(),true));
for(int i=0;i<3;++i){
CHECK(read_vfs(vfs,"Sounds/Shot.ogg")==std::optional<std::string>("bang"));
const auto info=vfs.stat("SOUNDS/SHOT.OGG");
REQUIRE(info);
CHECK(info->kind==EntryKind::file);
CHECK(info->size==4);
// stat names the entry as asked, on every platform.
CHECK(info->name=="SHOT.OGG");
}
// Review Focus 2: a backslash path opens the same file, and the right spelling never warns.
CHECK(read_vfs(vfs,"sounds\\shot.ogg")==std::optional<std::string>("bang"));
if(dev){
CHECK(log.lines==std::vector<std::string>{
"warning: \"Sounds/Shot.ogg\" was found as \"sounds/shot.ogg\"; use the real name, other systems may not find it",
"warning: \"SOUNDS/SHOT.OGG\" was found as \"sounds/shot.ogg\"; use the real name, other systems may not find it"});
}
else CHECK(log.lines.empty());
}
}

TEST_CASE("two names that differ only in case are ambiguous")
{
const TempDir temp;
temp.write("a.txt","lower");
temp.write("A.txt","upper");
// A file system that ignores case (Windows, macOS) holds only one of them; the rule is checked where both can exist.
if(read_disk(temp.at("a.txt"))!="lower"||read_disk(temp.at("A.txt"))!="upper"){
MESSAGE("the temporary folder ignores case; skipped");
return;
}
Vfs vfs;
REQUIRE(vfs.mount_folder("/",temp.dir(),true));
const auto opened=vfs.open_read("A.TXT");
REQUIRE_FALSE(opened);
CHECK(opened.error().code==FileError::ambiguous);
CHECK(opened.error().message=="\"A.TXT\" matches both \"A.txt\" and \"a.txt\"; rename one of them");
CHECK(read_failure_text("A.TXT",opened.error())==opened.error().message);
CHECK(read_vfs(vfs,"a.txt")==std::optional<std::string>("lower"));
CHECK(read_vfs(vfs,"A.txt")==std::optional<std::string>("upper"));
const auto stat=vfs.stat("dir/../A.tXt");
REQUIRE_FALSE(stat);
CHECK(stat.error().message=="\"dir/../A.tXt\" matches both \"A.txt\" and \"a.txt\"; rename one of them");
}

TEST_CASE("a file made by another process is found through the modification time")
{
const TempDir temp;
temp.write("folder/first.txt","1");
// An old folder time: the cache scanned now is not racy, so only the time change can make it look again.
const fs::path folder=temp.at("folder");
fs::last_write_time(folder,fs::last_write_time(folder)-std::chrono::hours(1));
Vfs vfs;
REQUIRE(vfs.mount_folder("/",temp.dir(),true));
CHECK(read_vfs(vfs,"FOLDER/FIRST.TXT")==std::optional<std::string>("1"));
FileError error{};
CHECK_FALSE(read_vfs(vfs,"folder/other.txt",&error));
CHECK(error==FileError::not_found);
// Written behind the Vfs's back, as another process would.
temp.write("folder/Other.TXT","2");
CHECK(read_vfs(vfs,"folder/other.txt")==std::optional<std::string>("2"));
CHECK(read_vfs(vfs,"Folder/OTHER.txt")==std::optional<std::string>("2"));
}

TEST_CASE("Turkish letters fold like NTFS and NFD names stay apart")
{
// Review Focus 1: identical on Windows and Linux.
const TempDir temp;
temp.write("I\xC5\x9EIK.ogg","light");
temp.write("s\xCC\xA7" "ehir.txt","nfd");
Vfs vfs;
REQUIRE(vfs.mount_folder("/",temp.dir(),true));
CHECK(read_vfs(vfs,"\xC4\xB1\xC5\x9F\xC4\xB1k.ogg")==std::optional<std::string>("light"));
CHECK(read_vfs(vfs,"i\xC5\x9Fik.ogg")==std::optional<std::string>("light"));
FileError error{};
CHECK_FALSE(read_vfs(vfs,"\xC4\xB0\xC5\x9E\xC4\xB0K.ogg",&error));
CHECK(error==FileError::not_found);
CHECK(read_vfs(vfs,"s\xCC\xA7" "ehir.txt")==std::optional<std::string>("nfd"));
error={};
CHECK_FALSE(read_vfs(vfs,"\xC5\x9F" "ehir.txt",&error));
CHECK(error==FileError::not_found);
}

TEST_CASE("writes reuse a name of another case and invalidate the cache")
{
const TempDir temp;
temp.write("saves/save.txt","old");
Vfs vfs;
REQUIRE(vfs.mount_folder("/",temp.dir(),true));
const auto before=vfs.list("saves",ListKind::files);
REQUIRE(before);
CHECK(*before==std::vector<std::string>{"save.txt"});
REQUIRE(write_vfs(vfs,"SAVES/SAVE.TXT","new"));
CHECK(read_disk(temp.at("saves/save.txt"))=="new");
REQUIRE(write_vfs(vfs,"Saves/Second.txt","2"));
const auto listed=vfs.list("saves/",ListKind::files);
REQUIRE(listed);
CHECK(*listed==std::vector<std::string>{"save.txt","Second.txt"});
REQUIRE(vfs.remove("saves/SECOND.TXT"));
const auto after=vfs.list("saves",ListKind::files);
REQUIRE(after);
CHECK(*after==std::vector<std::string>{"save.txt"});
}

TEST_CASE("folder operations and folder-form paths")
{
const TempDir temp;
temp.write("a.txt","a");
temp.write("B.txt","b");
temp.write("c.log","c");
temp.write("sub/x.txt","x");
Vfs vfs;
REQUIRE(vfs.mount_folder("/",temp.dir(),true));
for(const char* folder:{"","/","sub/","sub/."}){
CAPTURE(folder);
const auto opened=vfs.open_read(folder);
REQUIRE_FALSE(opened);
CHECK(opened.error().code==FileError::is_directory);
CHECK(read_failure_text(folder,opened.error())=="cannot read \""+std::string(folder)+"\": is a directory");
const auto info=vfs.stat(folder);
REQUIRE(info);
CHECK(info->kind==EntryKind::directory);
}
const auto txt=vfs.list("",ListKind::files,"*.TXT");
REQUIRE(txt);
CHECK(*txt==std::vector<std::string>{"a.txt","B.txt"});
const auto dirs=vfs.list("/",ListKind::directories);
REQUIRE(dirs);
CHECK(*dirs==std::vector<std::string>{"sub"});
REQUIRE(vfs.create_directory("deep/er/est",true));
CHECK(fs::is_directory(temp.at("deep/er/est")));
const auto flat=vfs.create_directory("missing/child",false);
REQUIRE_FALSE(flat);
CHECK(flat.error().code==FileError::not_found);
const auto not_empty=vfs.delete_directory("deep",false);
REQUIRE_FALSE(not_empty);
CHECK(not_empty.error().code==FileError::not_empty);
CHECK(read_failure_text("deep",not_empty.error())=="cannot read \"deep\": directory not empty");
const auto on_file=vfs.list("a.txt",ListKind::files);
REQUIRE_FALSE(on_file);
CHECK(on_file.error().code==FileError::not_a_directory);
const auto below_file=vfs.list("a.txt/x",ListKind::files);
REQUIRE_FALSE(below_file);
CHECK(below_file.error().code==FileError::not_a_directory);
const auto nowhere=vfs.list("nowhere",ListKind::files);
REQUIRE_FALSE(nowhere);
CHECK(nowhere.error().code==FileError::not_found);
REQUIRE(vfs.delete_directory("DEEP",true));
CHECK_FALSE(fs::exists(temp.at("deep")));
const auto root=vfs.delete_directory("/",true);
REQUIRE_FALSE(root);
CHECK(root.error().code==FileError::access_denied);
const auto missing=vfs.open_read("nothing.txt");
REQUIRE_FALSE(missing);
CHECK(read_failure_text("nothing.txt",missing.error())=="cannot read \"nothing.txt\": file not found");
const auto bad=vfs.open_read("con");
REQUIRE_FALSE(bad);
CHECK(bad.error().code==FileError::bad_path);
CHECK(read_failure_text("con",bad.error())=="\"con\" is not a valid file name");
}

TEST_CASE("a read-only mount refuses writes with the pack text")
{
const TempDir temp;
temp.write("defaults.txt","d");
Vfs vfs;
REQUIRE(vfs.mount_folder("/",temp.dir(),false));
CHECK(read_vfs(vfs,"defaults.txt")==std::optional<std::string>("d"));
const auto written=vfs.open_write("defaults.txt",WriteMode::truncate);
REQUIRE_FALSE(written);
CHECK(written.error().code==FileError::read_only_pack);
CHECK(written.error().message=="\"defaults.txt\" is in a read-only pack; save files in data:/ instead");
CHECK(read_disk(temp.at("defaults.txt"))=="d");
}

TEST_CASE("newer mounts are asked first and mount points read as folders")
{
const TempDir base;
const TempDir extra;
base.write("shared.txt","base");
base.write("only_base.txt","b");
extra.write("shared.txt","extra");
Vfs vfs;
int owner=0;
REQUIRE(vfs.mount_folder("/",base.dir(),true));
REQUIRE(vfs.mount("/",std::make_shared<FolderSource>(extra.dir(),false),true,&owner));
CHECK_FALSE(vfs.mount("/",std::make_shared<FolderSource>(extra.dir(),false),true,&owner));
CHECK(read_vfs(vfs,"shared.txt")==std::optional<std::string>("extra"));
CHECK(read_vfs(vfs,"only_base.txt")==std::optional<std::string>("b"));
REQUIRE(vfs.mount("mods/Extra",std::make_shared<FolderSource>(extra.dir(),false),false,&owner));
CHECK(read_vfs(vfs,"MODS/extra/shared.txt")==std::optional<std::string>("extra"));
const auto mods=vfs.stat("mods");
REQUIRE(mods);
CHECK(mods->kind==EntryKind::directory);
const auto dirs=vfs.list("",ListKind::directories);
REQUIRE(dirs);
CHECK(*dirs==std::vector<std::string>{"mods"});
const auto inner=vfs.list("mods",ListKind::directories);
REQUIRE(inner);
CHECK(*inner==std::vector<std::string>{"Extra"});
const auto files=vfs.list("",ListKind::files);
REQUIRE(files);
CHECK(*files==std::vector<std::string>{"only_base.txt","shared.txt"});
CHECK(vfs.unmount(&owner)==2);
CHECK(read_vfs(vfs,"shared.txt")==std::optional<std::string>("base"));
CHECK_FALSE(vfs.stat("mods"));
CHECK_FALSE(vfs.mount("../x",std::make_shared<FolderSource>(extra.dir(),false),true,&owner));
CHECK_FALSE(vfs.mount("C:/x",std::make_shared<FolderSource>(extra.dir(),false),true,&owner));
}

TEST_CASE("host paths read and write through the host source")
{
const TempDir temp;
Vfs vfs;
const std::string generic=generic_utf8(temp.dir());
const std::string host="host:"+generic+"/x.txt";
const auto refused=vfs.open_write(host,WriteMode::truncate);
REQUIRE_FALSE(refused);
CHECK(refused.error().code==FileError::bad_path);
CHECK(refused.error().message=="\""+host+"\" is a host path; set [files] host_paths = true to use it");
vfs.set_host_paths(true);
REQUIRE(write_vfs(vfs,host,"host"));
CHECK(read_disk(temp.at("x.txt"))=="host");
CHECK(read_vfs(vfs,host)==std::optional<std::string>("host"));
#ifdef _WIN32
// A drive path as BGT scripts write it.
CHECK(read_vfs(vfs,generic+"/x.txt")==std::optional<std::string>("host"));
std::string backslashed=generic+"\\x.txt";
for(char& c:backslashed)if(c=='/')c='\\';
CHECK(read_vfs(vfs,backslashed)==std::optional<std::string>("host"));
#endif
const auto listed=vfs.list("host:"+generic,ListKind::files);
REQUIRE(listed);
CHECK(*listed==std::vector<std::string>{"x.txt"});
REQUIRE(vfs.remove(host));
CHECK_FALSE(fs::exists(temp.at("x.txt")));
}

TEST_CASE("concurrent lookups while a second folder is mounted and unmounted")
{
const TempDir base;
const TempDir extra;
base.write("stable.txt","stable");
extra.write("other.txt","other");
Vfs vfs;
REQUIRE(vfs.mount_folder("/",base.dir(),true));
std::atomic<int> failures{0};
std::vector<std::thread> threads;
for(int t=0;t<8;++t){
threads.emplace_back([&vfs,&failures,t]{
for(int i=0;i<10000;++i){
// Every other lookup spells the name in another case, so the case caches are read concurrently too.
const char* name=(i+t)%2?"STABLE.txt":"stable.txt";
const auto info=vfs.stat(name);
if(!info||info->kind!=EntryKind::file||info->size!=6)failures.fetch_add(1);
if(read_vfs(vfs,name)!=std::optional<std::string>("stable"))failures.fetch_add(1);
}
});
}
int owner=0;
for(int i=0;i<1000;++i){
if(!vfs.mount("/",std::make_shared<FolderSource>(extra.dir(),false),true,&owner))failures.fetch_add(1);
if(vfs.unmount(&owner)!=1)failures.fetch_add(1);
}
for(std::thread& thread:threads)thread.join();
CHECK(failures.load()==0);
}

TEST_CASE("mount_project maps data:/ to the per-user data folder and creates it on the first write")
{
const TempDir temp;
const fs::path user_data=temp.at("user data");
const ScopedEnv env(data_variable,user_data);
fs::create_directories(temp.at("project"));
zodiac::Project project;
project.root=temp.at("project");
project.name="vfs game \xC5\x9F";
Vfs vfs;
LogLines log;
log.attach(vfs);
zodiac::vfs::mount_project(vfs,project,true);
// [files] host_paths is on by default.
CHECK(vfs.host_paths());
CHECK(vfs.dev_mode());
const fs::path game_data=user_data/path_from_utf8(project.name);
// Nothing is made at start-up; data:/ reads as an empty folder until then.
CHECK_FALSE(fs::exists(user_data));
const auto empty=vfs.list("data:/",ListKind::files);
REQUIRE(empty);
CHECK(empty->empty());
const auto info=vfs.stat("data:/");
REQUIRE(info);
CHECK(info->kind==EntryKind::directory);
REQUIRE(write_vfs(vfs,"data:/x","saved"));
CHECK(read_disk(game_data/"x")=="saved");
CHECK(read_vfs(vfs,"DATA:/X")==std::optional<std::string>("saved"));
REQUIRE(vfs.create_directory("data:/saves/slot1",true));
CHECK(fs::is_directory(game_data/"saves"/"slot1"));
REQUIRE(write_vfs(vfs,"/root.txt","r"));
CHECK(read_disk(project.root/"root.txt")=="r");
CHECK(log.lines==std::vector<std::string>{"warning: \"DATA:/X\" was found as \"data:/x\"; use the real name, other systems may not find it"});
project.files.host_paths=false;
Vfs host_vfs;
zodiac::vfs::mount_project(host_vfs,project,false);
CHECK_FALSE(host_vfs.host_paths());
CHECK_FALSE(host_vfs.dev_mode());
}

TEST_CASE("data:/ is not mounted for a game name that cannot be a folder name")
{
const TempDir temp;
const ScopedEnv env(data_variable,temp.at("user data"));
Vfs vfs;
LogLines log;
log.attach(vfs);
zodiac::vfs::mount_game_folders(vfs,temp.dir(),"a/b",{},false,false);
CHECK(log.lines==std::vector<std::string>{"warning: data:/ is not available: the game name \"a/b\" cannot be used as a folder name"});
const auto written=vfs.open_write("data:/x",WriteMode::truncate);
REQUIRE_FALSE(written);
CHECK(written.error().code==FileError::not_found);
}

TEST_CASE("the first \"a\" open of a file only an older mount has appends at the real end of its new copy")
{
const TempDir temp;
temp.write("old/log.txt","A");
fs::create_directories(temp.at("new"));
Vfs vfs;
REQUIRE(vfs.mount_folder("/",temp.at("old"),false));
REQUIRE(vfs.mount_folder("/",temp.at("new"),true));
const std::string_view b="B";
const std::string_view c="C";
// The copy starts with the older file's bytes.
auto first=vfs.open_write("log.txt",WriteMode::append);
REQUIRE(first);
CHECK((*first)->size()==1);
// Another writer appends to the new copy meanwhile.
{
auto other=vfs.open_write("log.txt",WriteMode::append);
REQUIRE(other);
REQUIRE((*other)->append(std::as_bytes(std::span(b))));
REQUIRE((*other)->commit());
}
// This writer's append lands after it, not over it.
const auto end=(*first)->append(std::as_bytes(std::span(c)));
REQUIRE(end);
CHECK(*end==3);
REQUIRE((*first)->commit());
first->reset();
CHECK(read_disk(temp.at("new/log.txt"))=="ABC");
CHECK(read_disk(temp.at("old/log.txt"))=="A");
}

TEST_CASE("[game] data_folder is data:/'s folder, made with the folders above it by the first write")
{
const TempDir temp;
const ScopedEnv env(data_variable,temp.at("user data"));
zodiac::Project project;
project.root=temp.at("game");
fs::create_directories(project.root);
project.name="Space Rescue";
project.data_folder="Erray Games/Space Rescue";
Vfs vfs;
zodiac::vfs::mount_project(vfs,project,false);
REQUIRE(write_vfs(vfs,"data:/save.txt","s"));
CHECK(read_disk(temp.at("user data/Erray Games/Space Rescue/save.txt"))=="s");
// The game name names nothing then: no folder of it is made.
CHECK_FALSE(fs::exists(temp.at("user data/Space Rescue")));
// A data folder that cannot be one (a payload made by hand) is refused at the mount as the game name is.
Vfs refused;
LogLines log;
log.attach(refused);
zodiac::vfs::mount_game_folders(refused,temp.dir(),"game","../escape",false,false);
CHECK(log.lines==std::vector<std::string>{"warning: data:/ is not available: the data folder \"../escape\" cannot be used as a folder path"});
CHECK_FALSE(refused.open_write("data:/x",WriteMode::truncate));
}

TEST_CASE("the release pack check warns once per path in dev mode")
{
const TempDir temp;
Vfs vfs;
LogLines log;
log.attach(vfs);
REQUIRE(vfs.mount_folder("/",temp.dir(),true));
vfs.set_release_pack_check([](std::string_view relative){return relative.starts_with("data/");});
REQUIRE(vfs.create_directory("data",false));
REQUIRE(write_vfs(vfs,"data/a.txt","1"));
vfs.set_dev_mode(true);
REQUIRE(write_vfs(vfs,"data/a.txt","1"));
REQUIRE(write_vfs(vfs,"data/a.txt","2"));
REQUIRE(write_vfs(vfs,"other.txt","3"));
CHECK(log.lines==std::vector<std::string>{"warning: \"data/a.txt\" is written in a folder here, but the release puts it in a read-only pack, where writing fails; save files in data:/ instead"});
}

TEST_CASE("ill-formed UTF-8 is not a valid file name and never throws")
{
for(const std::string name:{"save\xFF.txt","a\xC3","\xED\xA0\x80.txt","\xC0\xAF","x\xF4\x90\x80\x80","\x80"}){
CAPTURE(zodiac::one_line(name));
CHECK_FALSE(zodiac::vfs::valid_name(name));
CHECK(parse_error(name)=="\""+zodiac::one_line(name)+"\" is not a valid file name");
}
const TempDir temp;
Vfs vfs;
REQUIRE(vfs.mount_folder("/",temp.dir(),true));
vfs.set_host_paths(true);
const std::string generic=generic_utf8(temp.dir());
for(const std::string& path:{std::string("save\xFF.txt"),std::string("dir/\xC3/x"),"host:"+generic+"/save\xFF.txt",generic+"/\xFF"}){
CAPTURE(zodiac::one_line(path));
const auto stat=vfs.stat(path);
REQUIRE_FALSE(stat);
CHECK(stat.error().code==FileError::bad_path);
CHECK(stat.error().message=="\""+zodiac::one_line(path)+"\" is not a valid file name");
CHECK_FALSE(vfs.open_read(path));
CHECK_FALSE(vfs.open_write(path,WriteMode::truncate));
CHECK_FALSE(vfs.list(path,ListKind::files));
CHECK_FALSE(vfs.create_directory(path,true));
CHECK_FALSE(vfs.remove(path));
}
CHECK(fs::is_empty(temp.dir()));
}

TEST_CASE("host paths into the Win32 device namespaces are refused")
{
for(const std::string path:{"//./C:/x","//?/C:/x","\\\\.\\PhysicalDrive0","\\\\?\\C:\\x","host://./pipe/x","host:\\\\?\\C:\\x","//.","\\\\?"}){
CAPTURE(path);
CHECK(parse_error(path)=="\""+path+"\" is a host path; set [files] host_paths = true to use it");
CHECK(parse_error(path,true)=="\""+path+"\" is not a valid file name");
}
// A server name that only starts with a dot is an ordinary share.
CHECK(zodiac::vfs::parse_path("//.server/share/x",true).has_value());
}

TEST_CASE("creating many files in a folder does not rescan it once per file")
{
const TempDir temp;
fs::create_directories(temp.at("many"));
// An old folder time, so the scan below is not racy and only a real change of the folder could call for another.
fs::last_write_time(temp.at("many"),fs::last_write_time(temp.at("many"))-std::chrono::hours(1));
const auto source=std::make_shared<FolderSource>(temp.dir(),false);
Vfs vfs;
REQUIRE(vfs.mount("/",source,true,nullptr));
const auto empty=vfs.list("many",ListKind::files);
REQUIRE(empty);
CHECK(empty->empty());
const std::uint64_t before=source->scans();
constexpr int count=300;
for(int i=0;i<count;++i)REQUIRE(write_vfs(vfs,"many/file"+std::to_string(i)+".txt","x"));
// Each create misses the exact name, so it walks the cache: without in-place updates that would be one scan per file. Every
// write leaves the folder racy, which allows one rescan per racy window at most.
CHECK(source->scans()-before<=3);
const auto listed=vfs.list("many",ListKind::files);
REQUIRE(listed);
CHECK(listed->size()==static_cast<std::size_t>(count));
CHECK(listed->front()=="file0.txt");
for(int i=0;i<count;i+=2)REQUIRE(vfs.remove("MANY/FILE"+std::to_string(i)+".TXT"));
REQUIRE(vfs.create_directory("many/sub",false));
const auto after=vfs.list("many",ListKind::files);
REQUIRE(after);
CHECK(after->size()==static_cast<std::size_t>(count/2));
const auto dirs=vfs.list("many",ListKind::directories);
REQUIRE(dirs);
CHECK(*dirs==std::vector<std::string>{"sub"});
CHECK(source->scans()-before<=6);
}

TEST_CASE("write_file, copy, write_from and a rename between sources keep the folder's cached names")
{
const TempDir temp;
fs::create_directories(temp.at("game/saves"));
fs::create_directories(temp.at("data"));
temp.write("game/saves/Old.txt","old");
// Old folder times, so the scans below are not racy and only a real change of a folder could call for another.
for(const char* folder:{"game/saves","data"})fs::last_write_time(temp.at(folder),fs::last_write_time(temp.at(folder))-std::chrono::hours(1));
const auto game=std::make_shared<FolderSource>(temp.at("game"),false);
const auto data=std::make_shared<FolderSource>(temp.at("data"),false,true);
Vfs vfs;
REQUIRE(vfs.mount("/",game,true,nullptr));
REQUIRE(vfs.mount("data:/",data,true,nullptr));
// Other-case lookups walk the cache, so each folder is scanned once here.
REQUIRE(read_vfs(vfs,"SAVES/OLD.TXT"));
CHECK_FALSE(vfs.stat("data:/MISSING.TXT"));
const std::uint64_t game_before=game->scans();
const std::uint64_t data_before=data->scans();
constexpr int count=100;
const std::string bytes="save";
for(int i=0;i<count;++i){
const std::string name="saves/Slot"+std::to_string(i)+".txt";
REQUIRE(vfs.write_file(name,std::as_bytes(std::span(bytes))));
// Found again by another spelling, which walks the cached names.
REQUIRE(read_vfs(vfs,"SAVES/SLOT"+std::to_string(i)+".TXT")==std::optional<std::string>("save"));
}
// Replacing a file by another spelling keeps its stored name.
REQUIRE(vfs.write_file("SAVES/old.TXT",std::as_bytes(std::span(bytes))));
REQUIRE(vfs.copy("saves/Slot0.txt","saves/Copy.txt"));
REQUIRE(read_vfs(vfs,"saves/copy.TXT")==std::optional<std::string>("save"));
{
const auto reader=vfs.open_read("saves/Slot2.txt");
REQUIRE(reader);
REQUIRE(vfs.write_from("saves/From.txt",**reader));
}
REQUIRE(read_vfs(vfs,"SAVES/FROM.TXT")==std::optional<std::string>("save"));
// Two sources: the system renames, the from side's name goes and the to side's comes.
REQUIRE(vfs.move("saves/Slot1.txt","data:/Moved.txt"));
CHECK_FALSE(vfs.stat("SAVES/SLOT1.TXT"));
REQUIRE(read_vfs(vfs,"data:/MOVED.TXT")==std::optional<std::string>("save"));
// Every write leaves its folder racy, which allows one rescan per racy window at most.
CHECK(game->scans()-game_before<=3);
CHECK(data->scans()-data_before<=3);
const auto listed=vfs.list("saves",ListKind::files);
REQUIRE(listed);
CHECK(listed->size()==static_cast<std::size_t>(count+2));
CHECK(std::ranges::count(*listed,std::string("Old.txt"))==1);
CHECK(std::ranges::count(*listed,std::string("Copy.txt"))==1);
CHECK(std::ranges::count(*listed,std::string("From.txt"))==1);
CHECK(std::ranges::count(*listed,std::string("Slot1.txt"))==0);
const auto moved=vfs.list("data:/",ListKind::files);
REQUIRE(moved);
CHECK(*moved==std::vector<std::string>{"Moved.txt"});
CHECK(fs::exists(temp.at("game/saves/Old.txt")));
}

#ifndef _WIN32
TEST_CASE("a FIFO is no file: stat and open_read say not_found, writes are refused")
{
const TempDir temp;
REQUIRE(::mkfifo(temp.at("pipe").c_str(),0600)==0);
Vfs vfs;
REQUIRE(vfs.mount_folder("/",temp.dir(),true));
for(const char* path:{"pipe","PIPE"}){
CAPTURE(path);
const auto info=vfs.stat(path);
REQUIRE_FALSE(info);
CHECK(info.error().code==FileError::not_found);
FileError error{};
CHECK_FALSE(read_vfs(vfs,path,&error));
CHECK(error==FileError::not_found);
}
// Writing by its own name never opens it (another spelling is a new file, since a listing leaves the FIFO out).
const auto writer=vfs.open_write("pipe",WriteMode::truncate);
REQUIRE_FALSE(writer);
CHECK(writer.error().code==FileError::access_denied);
}
#endif

TEST_CASE("a folder time in the future does not keep the cache racy")
{
const TempDir temp;
temp.write("future/a.txt","a");
fs::last_write_time(temp.at("future"),fs::file_time_type::clock::now()+std::chrono::hours(1));
const auto source=std::make_shared<FolderSource>(temp.dir(),false);
Vfs vfs;
REQUIRE(vfs.mount("/",source,true,nullptr));
REQUIRE(vfs.list("future",ListKind::files));
// The root's own scan, which the misses below walk through, happens first.
CHECK_FALSE(vfs.stat("future/missing.txt"));
const std::uint64_t before=source->scans();
for(int i=0;i<5;++i)CHECK_FALSE(vfs.stat("future/missing.txt"));
CHECK(read_vfs(vfs,"FUTURE/A.TXT")==std::optional<std::string>("a"));
CHECK(source->scans()==before);
}

TEST_CASE("8.3 short names are not found, as on Linux")
{
const TempDir temp;
temp.write("longfilename.ogg","long");
temp.write("a~b.txt","tilde");
Vfs vfs;
REQUIRE(vfs.mount_folder("/",temp.dir(),true));
CHECK(read_vfs(vfs,"longfilename.ogg")==std::optional<std::string>("long"));
// A real name with a tilde is found through the cache, in any case.
CHECK(read_vfs(vfs,"a~b.txt")==std::optional<std::string>("tilde"));
CHECK(read_vfs(vfs,"A~B.TXT")==std::optional<std::string>("tilde"));
if(!has_short_names(temp.at("LONGFI~1.OGG"),"read"))return;
for(const char* path:{"LONGFI~1.OGG","longfi~1.ogg"}){
CAPTURE(path);
FileError error{};
CHECK_FALSE(read_vfs(vfs,path,&error));
CHECK(error==FileError::not_found);
CHECK_FALSE(vfs.stat(path));
}
}

TEST_CASE("plain folders before a non-ASCII or tilde segment may be spelled in another case")
{
const TempDir temp;
temp.write("Sesler/a\xC4\x9F" "a\xC3\xA7.ogg","tree");
temp.write("Sesler/Alt/longfilename.ogg","long");
Vfs vfs;
REQUIRE(vfs.mount_folder("/",temp.dir(),true));
for(const char* path:{"Sesler/a\xC4\x9F" "a\xC3\xA7.ogg","sesler/a\xC4\x9F" "a\xC3\xA7.ogg","SESLER/A\xC4\x9E" "A\xC3\x87.OGG"}){
CAPTURE(zodiac::one_line(path));
CHECK(read_vfs(vfs,path)==std::optional<std::string>("tree"));
const auto info=vfs.stat(path);
REQUIRE(info);
CHECK(info->size==4);
}
CHECK(read_vfs(vfs,"SESLER/alt/LongFileName.OGG")==std::optional<std::string>("long"));
FileError error{};
CHECK_FALSE(read_vfs(vfs,"nope/a\xC4\x9F" "a\xC3\xA7.ogg",&error));
CHECK(error==FileError::not_found);
// A file where the plain folder should be.
temp.write("plain.txt","p");
CHECK_FALSE(vfs.stat("PLAIN.TXT/a\xC4\x9F.ogg"));
if(has_short_names(temp.at("Sesler/Alt/LONGFI~1.OGG"),"plain folder")){
for(const char* path:{"Sesler/Alt/LONGFI~1.OGG","sesler/ALT/longfi~1.ogg"}){
CAPTURE(path);
error={};
CHECK_FALSE(read_vfs(vfs,path,&error));
CHECK(error==FileError::not_found);
}
}
// Writes take the same route: a new non-ASCII name below an other-case plain folder lands in the real folder.
REQUIRE(write_vfs(vfs,"SESLER/yeni\xC5\x9F.ogg","new"));
CHECK(read_disk(temp.at("Sesler/yeni\xC5\x9F.ogg"))=="new");
}

// The other way a new name can be taken for another file, a letter NTFS's upcase table folds equal to another that Unicode's simple
// upper case keeps apart, has no case to test: every pair of the BMP that NTFS folds equal (searched by making "x"+c and finding
// it as "x"+RtlUpcaseUnicodeChar(c), Windows 11 24H2, NTFS) folds equal under fold_name too. Both go through platform::stored_name
// and the same branch of FolderSource::resolve, which the 8.3 name reaches here.
TEST_CASE("a new name the file system takes for another file (an 8.3 name) is ambiguous, and that file is left alone")
{
const TempDir temp;
temp.write("longfilename.ogg","long");
temp.write("A\xC4\x9F" "a\xC3\xA7/longfilename.ogg","inner");
if(!has_short_names(temp.at("LONGFI~1.OGG"),"create"))return;
Vfs vfs;
REQUIRE(vfs.mount_folder("/",temp.dir(),true));
for(const WriteMode mode:{WriteMode::truncate,WriteMode::append}){
const auto opened=vfs.open_write("LONGFI~1.OGG",mode);
REQUIRE_FALSE(opened);
CHECK(opened.error().code==FileError::ambiguous);
CHECK(opened.error().message=="\"LONGFI~1.OGG\" matches the existing \"longfilename.ogg\" on this file system; use another name or rename that one");
}
// The same below a non-ASCII folder, by another route that creates (write_file), and for a folder.
const std::string bytes="over";
const auto written=vfs.write_file("A\xC4\x9E" "A\xC3\x87/longfi~1.ogg",std::as_bytes(std::span(bytes)));
REQUIRE_FALSE(written);
CHECK(written.error().code==FileError::ambiguous);
CHECK(written.error().message=="\"A\xC4\x9E" "A\xC3\x87/longfi~1.ogg\" matches the existing \"A\xC4\x9F" "a\xC3\xA7/longfilename.ogg\" on this file system; use another name or rename that one");
const auto folder=vfs.create_directory("LONGFI~1.OGG",false);
REQUIRE_FALSE(folder);
CHECK(folder.error().code==FileError::ambiguous);
CHECK(read_disk(temp.at("longfilename.ogg"))=="long");
CHECK(read_disk(temp.at("A\xC4\x9F" "a\xC3\xA7/longfilename.ogg"))=="inner");
CHECK(fs::is_regular_file(temp.at("longfilename.ogg")));
}

TEST_CASE("a create finds a file made behind the cache's back and opens it, never claiming it as its own")
{
const TempDir temp;
fs::create_directories(temp.at("saves"));
const auto old_time=fs::last_write_time(temp.at("saves"))-std::chrono::hours(1);
fs::last_write_time(temp.at("saves"),old_time);
const auto source=std::make_shared<FolderSource>(temp.dir(),false);
Vfs vfs;
REQUIRE(vfs.mount("/",source,true,nullptr));
REQUIRE(vfs.list("saves",ListKind::files));
// Another program makes the file, and the folder's time is set back, so the cached names (not racy) still lack it.
const std::string name="saves/g\xC3\xBC" "nl\xC3\xBC" "k.txt";
temp.write(name,"old");
fs::last_write_time(temp.at("saves"),old_time);
auto writer=source->open_write(name,WriteMode::append);
REQUIRE(writer);
const std::string more="+new";
REQUIRE((*writer)->append(std::as_bytes(std::span(more))));
REQUIRE((*writer)->commit());
// Found, not made: discarding the writer leaves the other program's file.
CHECK_FALSE((*writer)->discard());
writer->reset();
CHECK(read_disk(temp.at(name))=="old+new");
}

TEST_CASE("discard removes only a file its own open made, and only while the name still leads to it")
{
const TempDir temp;
const auto source=std::make_shared<FolderSource>(temp.dir(),false);
// Made by this open: removed.
{
auto made=source->open_write("made.txt",WriteMode::truncate);
REQUIRE(made);
REQUIRE((*made)->write_at(0,std::as_bytes(std::span("part",4))));
CHECK((*made)->discard());
CHECK_FALSE((*made)->discard());
}
CHECK_FALSE(fs::exists(temp.at("made.txt")));
// Found by this open: kept, whatever the mode.
temp.write("there.txt","kept");
for(const WriteMode mode:{WriteMode::append,WriteMode::update}){
auto found=source->open_write("there.txt",mode);
REQUIRE(found);
CHECK_FALSE((*found)->discard());
}
CHECK(read_disk(temp.at("there.txt"))=="kept");
// Made by this open, then replaced under its name by another writer: the other writer's file stays.
{
auto made=source->open_write("swapped.txt",WriteMode::append);
REQUIRE(made);
temp.write("other.tmp","the other writer's");
std::error_code error;
REQUIRE(zodiac::platform::replace_file(temp.at("other.tmp"),temp.at("swapped.txt"),error));
CHECK_FALSE((*made)->discard());
}
CHECK(read_disk(temp.at("swapped.txt"))=="the other writer's");
}

TEST_CASE("opens racing to make one new name: exactly one makes it, the others open that file, and every line is kept")
{
const TempDir temp;
const auto source=std::make_shared<FolderSource>(temp.dir(),false);
constexpr int writers=8;
for(int round=0;round<20;++round){
const std::string name=(round%2?"race ":"yar\xC4\xB1\xC5\x9F ")+std::to_string(round)+".log";
std::vector<std::unique_ptr<zodiac::vfs::WriteTarget>> targets(writers);
std::atomic<int> ready{0};
std::atomic<int> failed{0};
std::vector<std::thread> threads;
for(int i=0;i<writers;++i){
threads.emplace_back([&,i]{
ready.fetch_add(1);
while(ready.load()<writers)std::this_thread::yield();
auto opened=source->open_write(name,WriteMode::append);
if(!opened){
failed.fetch_add(1);
return;
}
const std::string line="writer "+std::to_string(i)+"\n";
if(!(*opened)->append(std::as_bytes(std::span(line)))||!(*opened)->commit())failed.fetch_add(1);
targets[static_cast<std::size_t>(i)]=std::move(*opened);
});
}
for(std::thread& thread:threads)thread.join();
REQUIRE(failed.load()==0);
const std::string text=read_disk(temp.at(name));
CHECK(std::ranges::count(text,'\n')==writers);
// Only the open that made the file can discard it.
int discarded=0;
for(auto& target:targets)discarded+=target->discard()?1:0;
CHECK(discarded==1);
CHECK_FALSE(fs::exists(temp.at(name)));
}
}

// A name a create finds taken although no scan can show it (a link that leads nowhere, which listings leave out; on Windows also a
// name being deleted) is opened plainly at once, without scanning its folder round after round for an entry that never comes.
TEST_CASE("a create at a name no scan can show opens it at once")
{
const TempDir temp;
fs::create_directories(temp.at("saves"));
std::error_code ec;
fs::create_symlink("nowhere.txt",temp.at("saves/dangling.txt"),ec);
if(ec){
const bool on_ci=std::getenv("CI")!=nullptr||std::getenv("GITHUB_ACTIONS")!=nullptr;
REQUIRE_MESSAGE(!on_ci,"the CI runner could not make a symbolic link");
MESSAGE("this system cannot make a symbolic link; the check was skipped");
return;
}
const auto source=std::make_shared<FolderSource>(temp.dir(),false);
Vfs vfs;
REQUIRE(vfs.mount("/",source,true,nullptr));
REQUIRE(vfs.list("saves",ListKind::files));
const std::uint64_t before=source->scans();
REQUIRE(write_vfs(vfs,"saves/dangling.txt","through"));
// One scan again after the taken create at most, never one per round.
CHECK(source->scans()-before<=1);
CHECK(read_disk(temp.at("saves/nowhere.txt"))=="through");
// A seed open there makes the empty file it opens through the link, so it is seeded (made), though never claimed for discard.
fs::create_symlink("also nowhere.txt",temp.at("saves/dangling seed.txt"),ec);
REQUIRE_FALSE(ec);
auto seeded=source->open_write("saves/dangling seed.txt",WriteMode::seed);
REQUIRE(seeded);
CHECK((*seeded)->made());
CHECK_FALSE((*seeded)->discard());
}

// The same through the Vfs: an "r+" open of a name the written mount holds only as a link that leads nowhere continues the older
// mount's file, whose bytes start the file the open makes through the link.
TEST_CASE("an \"r+\" open through a link that leads nowhere starts from the older mount's bytes")
{
const TempDir temp;
temp.write("old/saves/game.txt","older bytes");
fs::create_directories(temp.at("new/saves"));
std::error_code ec;
fs::create_symlink("nowhere.txt",temp.at("new/saves/game.txt"),ec);
if(ec){
const bool on_ci=std::getenv("CI")!=nullptr||std::getenv("GITHUB_ACTIONS")!=nullptr;
REQUIRE_MESSAGE(!on_ci,"the CI runner could not make a symbolic link");
MESSAGE("this system cannot make a symbolic link; the check was skipped");
return;
}
Vfs vfs;
REQUIRE(vfs.mount_folder("/",temp.at("old"),false));
REQUIRE(vfs.mount_folder("/",temp.at("new"),true));
auto opened=vfs.open_write("saves/game.txt",WriteMode::seed);
REQUIRE(opened);
CHECK((*opened)->size()==11);
REQUIRE((*opened)->commit());
opened->reset();
CHECK(read_disk(temp.at("new/saves/nowhere.txt"))=="older bytes");
CHECK(read_disk(temp.at("old/saves/game.txt"))=="older bytes");
}

TEST_CASE("a seed open makes a new file, and opens one that is there as it is, never emptied")
{
const TempDir temp;
const auto source=std::make_shared<FolderSource>(temp.dir(),false);
{
auto made=source->open_write("seeded.txt",WriteMode::seed);
REQUIRE(made);
CHECK((*made)->made());
REQUIRE((*made)->write_at(0,std::as_bytes(std::span("seed",4))));
}
// Another writer's file found at the name: kept as it is, and not taken for this open's.
auto again=source->open_write("seeded.txt",WriteMode::seed);
REQUIRE(again);
CHECK_FALSE((*again)->made());
CHECK((*again)->size()==4);
CHECK_FALSE((*again)->discard());
again->reset();
CHECK(read_disk(temp.at("seeded.txt"))=="seed");
}

#if defined(ZODIAC_TEST_HOOKS)
// The folder cache's stamp rule (folder_source.hpp): a scan stores its names only when no change and no drop of its folder came
// after it began. Through the scan hook, the folder gains a file between the scan and its store, the change is made known as this
// source's own writes make it known (forget drops the folder), and the folder's time is set back as if unchanged: the scan's names
// must not be stored, so the next lookup scans again and finds the file. Once for a folder with no entry, once for a cached one.
TEST_CASE("a scan that a change or a drop of its folder came after stores nothing")
{
const TempDir temp;
fs::create_directories(temp.at("d"));
const auto old_time=fs::last_write_time(temp.at("d"))-std::chrono::hours(1);
fs::last_write_time(temp.at("d"),old_time);
const auto source=std::make_shared<FolderSource>(temp.dir(),false);
Vfs vfs;
REQUIRE(vfs.mount("/",source,true,nullptr));
struct Change{
const TempDir* temp;
FolderSource* source;
std::string name;
fs::file_time_type time;
};
const auto change=[](void* context){
const Change& state=*static_cast<const Change*>(context);
state.temp->write("d/"+state.name,"x");
state.source->forget("d/"+state.name);
fs::last_write_time(state.temp->at("d"),state.time);
};
for(const bool cached:{false,true}){
CAPTURE(cached);
Change state{&temp,source.get(),cached?"second.txt":"first.txt",cached?old_time-std::chrono::minutes(1):old_time};
// A cached folder is scanned again when its time changes.
if(cached)fs::last_write_time(temp.at("d"),state.time);
zodiac::vfs::testing::set_scan_hook(change,&state);
REQUIRE(vfs.list("d",ListKind::files));
const std::uint64_t before=source->scans();
const auto listed=vfs.list("d",ListKind::files);
REQUIRE(listed);
CHECK(source->scans()==before+1);
CHECK(std::ranges::count(*listed,state.name)==1);
}
zodiac::vfs::testing::set_scan_hook(nullptr,nullptr);
std::printf("folder cache stamp rule checked\n");
}
#endif

TEST_CASE("the folder cache keeps at most max_cached_folders folders, the least recently looked up going first")
{
const TempDir temp;
constexpr std::size_t count=FolderSource::max_cached_folders+FolderSource::max_cached_folders/8;
for(std::size_t i=0;i<count;++i)fs::create_directory(temp.at("d"+std::to_string(i)));
const auto source=std::make_shared<FolderSource>(temp.dir(),false);
Vfs vfs;
REQUIRE(vfs.mount("/",source,true,nullptr));
std::size_t most=0;
for(std::size_t i=0;i<count;++i){
REQUIRE(vfs.list("d"+std::to_string(i),ListKind::files));
most=std::max(most,source->cached_folders());
}
CHECK(most==FolderSource::max_cached_folders);
CHECK(source->cached_folders()<=FolderSource::max_cached_folders);
CHECK(source->cached_folders()>=FolderSource::max_cached_folders*3/4);
// The newest folder is still cached; the oldest went, and is scanned again.
const std::uint64_t before=source->scans();
REQUIRE(vfs.list("d"+std::to_string(count-1),ListKind::files));
CHECK(source->scans()==before);
REQUIRE(vfs.list("d0",ListKind::files));
CHECK(source->scans()==before+1);
}

namespace {
// Throws std::logic_error from every lookup, as a broken source would.
class ThrowingSource final:public zodiac::vfs::Source{
public:
std::expected<zodiac::vfs::EntryInfo,FileError> stat(std::string_view) override{throw std::logic_error("source broke");}
std::expected<std::shared_ptr<zodiac::vfs::Reader>,FileError> open_read(std::string_view) override{throw 42;}
std::expected<std::unique_ptr<zodiac::vfs::WriteTarget>,FileError> open_write(std::string_view,WriteMode) override{throw std::logic_error("source broke");}
std::expected<void,FileError> list(std::string_view,std::vector<zodiac::vfs::EntryInfo>&) override{throw std::logic_error("source broke");}
std::expected<void,FileError> remove(std::string_view,bool) override{throw std::logic_error("source broke");}
std::expected<void,FileError> make_directory(std::string_view) override{throw std::logic_error("source broke");}
std::expected<void,FileError> remove_directory(std::string_view,bool) override{throw std::logic_error("source broke");}
bool read_only() const noexcept override{return false;}
};
}

TEST_CASE("an exception inside a file operation becomes io and is logged in dev mode")
{
Vfs vfs;
LogLines log;
log.attach(vfs);
REQUIRE(vfs.mount("/",std::make_shared<ThrowingSource>(),true,nullptr));
const auto quiet=vfs.stat("x.txt");
REQUIRE_FALSE(quiet);
CHECK(quiet.error().code==FileError::io);
CHECK(log.lines.empty());
vfs.set_dev_mode(true);
const auto stat=vfs.stat("x.txt");
REQUIRE_FALSE(stat);
CHECK(stat.error().code==FileError::io);
CHECK_FALSE(vfs.open_read("y.txt"));
CHECK_FALSE(vfs.list("",ListKind::files));
CHECK(log.lines==std::vector<std::string>{
"error: internal error in stat of \"x.txt\": source broke",
"error: internal error in open_read of \"y.txt\": unknown exception",
"error: internal error in list of \"\": source broke"});
// A log handler that throws as well: still nothing escapes.
vfs.set_log([](zodiac_log_level,std::string_view){throw std::runtime_error("log broke");});
const auto again=vfs.open_write("z.txt",WriteMode::truncate);
REQUIRE_FALSE(again);
CHECK(again.error().code==FileError::io);
CHECK_FALSE(vfs.remove("z.txt"));
CHECK_FALSE(vfs.create_directory("d",true));
CHECK_FALSE(vfs.delete_directory("d",true));
}

TEST_CASE("a throwing callback after a successful write keeps the write")
{
const TempDir temp;
Vfs vfs;
LogLines log;
log.attach(vfs);
vfs.set_dev_mode(true);
REQUIRE(vfs.mount_folder("/",temp.dir(),true));
vfs.set_release_pack_check([](std::string_view)->bool{throw std::logic_error("check broke");});
REQUIRE(write_vfs(vfs,"saved.txt","kept"));
CHECK(read_disk(temp.at("saved.txt"))=="kept");
CHECK(log.lines==std::vector<std::string>{"error: internal error in the release pack check of \"saved.txt\": check broke"});
// The warning's own log handler throwing: the write still stands and nothing escapes.
vfs.set_release_pack_check([](std::string_view){return true;});
vfs.set_log([](zodiac_log_level,std::string_view){throw std::runtime_error("log broke");});
REQUIRE(write_vfs(vfs,"again.txt","also kept"));
CHECK(read_disk(temp.at("again.txt"))=="also kept");
const auto parsed=vfs.parse("fine/name.txt");
REQUIRE(parsed);
CHECK(parsed->relative=="fine/name.txt");
CHECK(vfs.unmount(&temp)==0);
}

namespace {
// A source that reports every lookup as ambiguous without naming the matches.
class AmbiguousSource final:public zodiac::vfs::Source{
public:
std::expected<zodiac::vfs::EntryInfo,FileError> stat(std::string_view) override{return std::unexpected(FileError::ambiguous);}
std::expected<std::shared_ptr<zodiac::vfs::Reader>,FileError> open_read(std::string_view) override{return std::unexpected(FileError::ambiguous);}
std::expected<std::unique_ptr<zodiac::vfs::WriteTarget>,FileError> open_write(std::string_view,WriteMode) override{return std::unexpected(FileError::ambiguous);}
std::expected<void,FileError> list(std::string_view,std::vector<zodiac::vfs::EntryInfo>&) override{return std::unexpected(FileError::ambiguous);}
std::expected<void,FileError> remove(std::string_view,bool) override{return std::unexpected(FileError::ambiguous);}
std::expected<void,FileError> make_directory(std::string_view) override{return std::unexpected(FileError::ambiguous);}
std::expected<void,FileError> remove_directory(std::string_view,bool) override{return std::unexpected(FileError::ambiguous);}
bool read_only() const noexcept override{return false;}
};
}

TEST_CASE("an ambiguity is never worded as a read failure")
{
Vfs vfs;
REQUIRE(vfs.mount("/",std::make_shared<AmbiguousSource>(),true,nullptr));
const auto opened=vfs.open_read("Thing.txt");
REQUIRE_FALSE(opened);
CHECK(opened.error().code==FileError::ambiguous);
CHECK(read_failure_text("Thing.txt",opened.error())=="\"Thing.txt\" matches more than one name; rename one of them");
const auto listed=vfs.list("x",ListKind::files);
REQUIRE_FALSE(listed);
CHECK(listed.error().message=="\"x\" matches more than one name; rename one of them");
}

TEST_CASE("dev mode warns once per misspelled path and checks a right spelling once")
{
const TempDir temp;
temp.write("sounds/shot.ogg","bang");
const auto source=std::make_shared<FolderSource>(temp.dir(),false);
Vfs vfs;
LogLines log;
log.attach(vfs);
vfs.set_dev_mode(true);
REQUIRE(vfs.mount("/",source,true,nullptr));
for(int i=0;i<100;++i){
REQUIRE(vfs.stat("sounds/shot.ogg"));
REQUIRE(vfs.stat("Sounds/shot.ogg"));
}
CHECK(log.lines==std::vector<std::string>{"warning: \"Sounds/shot.ogg\" was found as \"sounds/shot.ogg\"; use the real name, other systems may not find it"});
// More distinct paths than the checked table holds: lookups stay correct and each misspelling still warns once.
for(int i=0;i<5000;++i)temp.write("many/f"+std::to_string(i),"");
log.lines.clear();
for(int round=0;round<2;++round)for(int i=0;i<5000;++i)REQUIRE(vfs.stat("many/f"+std::to_string(i)));
CHECK(log.lines.empty());
REQUIRE(vfs.stat("MANY/f1"));
REQUIRE(vfs.stat("MANY/f1"));
CHECK(log.lines.size()==1);
}
