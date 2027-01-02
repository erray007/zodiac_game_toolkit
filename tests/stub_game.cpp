// A built game for the end-to-end tests of the systems zodiac build does not support yet: it starts a game's payload through release::start, as
// a release executable does with the one linked into it (tests/e2e/test_stop.py, test_loop_demo.py).
// stub_game make <project folder> <payload file>: builds the project and writes its payload, without debug info. The project's modules are
// in its folder.
// stub_game run <payload file>: runs it, with the payload's folder as the game's. The exit code is start's.
#include <core/diagnostics.hpp>
#include <core/payload.hpp>
#include <core/project_file.hpp>
#include <core/script_runtime.hpp>
#include <release/stub.hpp>
#include <release/window_factory.hpp>
#include <zodiac/plugin.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>

namespace {
namespace fs=std::filesystem;
constexpr int failed=99;

int make(const fs::path& folder,const fs::path& file)
{
const auto project=zodiac::load_project(folder);
if(!project)return failed;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<zodiac::ConsoleSink>());
zodiac::ScriptRuntime runtime(diagnostics,zodiac::ModuleSearchPaths{{folder}});
runtime.set_window_part(zodiac::release::window_factory);
if(runtime.build(*project)!=0)return failed;
auto bytecode=runtime.save_bytecode(true);
if(!bytecode)return failed;
zodiac::GamePayload payload;
payload.game_name=project->name;
payload.host_paths=true;
payload.core_exclude=project->core_exclude;
// No module is linked into stub_game, so those the project lists as static are loaded too.
payload.requested=project->static_modules;
payload.requested.insert(payload.requested.end(),project->dynamic_modules.begin(),project->dynamic_modules.end());
for(const zodiac_module_info* const info:runtime.modules())payload.modules.push_back({info->name,info->version,zodiac::LinkMode::dynamic_link});
payload.scripts.push_back({"main.zs",true,std::move(*bytecode)});
std::ofstream out(file,std::ios::binary);
out<<zodiac::serialize_payload(payload);
out.close();
return out?0:failed;
}

int run(const fs::path& file)
{
std::ifstream in(file,std::ios::binary);
const std::string payload{std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
return zodiac::release::start(payload,file);
}
}

int main(int argc,char** argv)
{
const std::string_view command=argc>1?argv[1]:"";
if(command=="make"&&argc==4)return make(argv[2],argv[3]);
if(command=="run"&&argc==3)return run(argv[2]);
return failed;
}
