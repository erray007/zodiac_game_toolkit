// Test fixture for test_pack's two-process create race (pack_storage.hpp, Opening; fix-wave-3's R1): one program creating a pack
// while another creates the same pack.
//   pack_create_probe <pack> <ready file> <go file> <checked file> <other's checked file> <done file> <release file>
// It makes <ready file> and waits until <go file> exists. It then looks whether a pack is at <pack>, makes <checked file>, and waits
// until <other's checked file> exists too: both probes have looked before either opens, so when no pack was there at the round's
// start, neither finds one, and both opens begin as creates. Both then run PackStorage::open(<pack>, a fixed raw key, create) with
// the lock taken at the open, released from their last wait within microseconds of each other (the waits spin, yielding). It
// writes the outcome to stdout and to <done file> (made under a temporary name and renamed, so a reader never sees half of it):
// "created", "in_use", or "other: <text>", then a second line, "none" when no pack was at <pack> as it looked, else "existing".
// A probe that created the pack keeps it open, and so locked, until <release file> exists, then closes it. Exit code 0 for created
// and in_use, 1 for anything else, 2 for bad arguments, 3 when a file of its own cannot be written or a wait times out (60 s).
#include <core/pack/crypto.hpp>
#include <core/pack/pack_storage.hpp>
#include <core/vfs/vfs.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace {
namespace fs=std::filesystem;
namespace pack=zodiac::pack;
using Clock=std::chrono::steady_clock;
constexpr auto kTimeout=std::chrono::seconds(60);
bool is_there(const fs::path& path)
{
std::error_code error;
return fs::exists(path,error);
}
bool put(const fs::path& path,const std::string& text)
{
fs::path temp=path;
temp+=".tmp";
{
std::ofstream out(temp,std::ios::binary|std::ios::trunc);
out.write(text.data(),static_cast<std::streamsize>(text.size()));
if(!out.good())return false;
}
std::error_code error;
fs::rename(temp,path,error);
return !error;
}
// Waits until path exists. A spinning wait yields between looks (std::this_thread::yield: SwitchToThread, sched_yield), so the
// two probes leave it as close together as the system allows without taking a core from the other's start-up; a plain one sleeps.
bool wait_for(const fs::path& path,bool spin)
{
const Clock::time_point end=Clock::now()+kTimeout;
while(!is_there(path)){
if(Clock::now()>end)return false;
if(spin)std::this_thread::yield();
else std::this_thread::sleep_for(std::chrono::milliseconds(1));
}
return true;
}
int run(const std::vector<fs::path>& args)
{
const fs::path& pack_path=args[0];
if(!put(args[1],"ready")||!wait_for(args[2],true))return 3;
zodiac::crypto::Key key;
for(std::size_t i=0;i<key.size();++i)key[i]=static_cast<std::uint8_t>(0x3C^(i*11));
const bool existed=is_there(pack_path);
if(!put(args[3],"checked")||!wait_for(args[4],true))return 3;
auto storage=pack::PackStorage::open(pack_path,pack::KeySource(key),true);
std::string outcome;
if(storage)outcome="created";
else if(storage.error().in_use)outcome="in_use";
else{
const zodiac::vfs::Failure& failure=storage.error().failure;
outcome="other: "+(failure.message.empty()?std::string(zodiac::vfs::reason_text(failure.code)):failure.message);
}
std::printf("%s\n",outcome.c_str());
std::fflush(stdout);
if(!put(args[5],outcome+(existed?"\nexisting":"\nnone")))return 3;
if(!storage)return outcome=="in_use"?0:1;
if(!wait_for(args[6],false))return 3;
if(!(*storage)->close())return 1;
return 0;
}
}

#ifdef _WIN32
int wmain(int argc,wchar_t** argv)
#else
int main(int argc,char** argv)
#endif
{
if(argc!=8)return 2;
std::vector<fs::path> args;
for(int i=1;i<argc;++i)args.emplace_back(argv[i]);
return run(args);
}
