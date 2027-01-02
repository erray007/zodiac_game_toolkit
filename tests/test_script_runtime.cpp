#include <core/diagnostics.hpp>
#include <core/module_registry.hpp>
#include <core/path_utf8.hpp>
#include <core/project_file.hpp>
#include <core/script_runtime.hpp>
#include <doctest/doctest.h>
#include <platform/console.hpp>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {
namespace fs=std::filesystem;
// Runs before doctest starts so a failing module load can never raise a Windows modal dialog.
const int g_dialogs_disabled=(zodiac::platform::disable_error_dialogs(),0);
fs::path from_utf8(std::string_view text)
{
return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()),text.size()));
}
fs::path fixture(std::string_view name){return from_utf8(ZODIAC_TEST_SCRIPT_DIR)/from_utf8(name);}
zodiac::ModuleSearchPaths search(){return zodiac::ModuleSearchPaths{{from_utf8(ZODIAC_TEST_MODULE_DIR),from_utf8(ZODIAC_TEST_FIXTURE_DIR)}};}
zodiac::Project project_of(std::string_view name)
{
auto project=zodiac::load_project(fixture(name));
INFO(project.error_or(""));
REQUIRE(project.has_value());
return std::move(*project);
}
// Keeps every line it receives, with its level, in a list the test owns.
struct Line{
zodiac_log_level level;
std::string text;
};
class MemorySink final:public zodiac::DiagnosticSink{
public:
explicit MemorySink(std::vector<Line>& lines):lines_(lines){}
void write(zodiac_log_level level,std::string_view line) noexcept override{lines_.push_back({level,std::string(line)});}
private:
std::vector<Line>& lines_;
};
std::vector<std::string> texts(const std::vector<Line>& lines)
{
std::vector<std::string> out;
for(const Line& line:lines)out.push_back(line.text);
return out;
}
bool has_line(const std::vector<Line>& lines,std::string_view text)
{
return std::ranges::any_of(lines,[&](const Line& line){return line.text==text;});
}
bool has_line_starting(const std::vector<Line>& lines,std::string_view prefix)
{
return std::ranges::any_of(lines,[&](const Line& line){return line.text.starts_with(prefix);});
}
std::string join(const std::vector<Line>& lines)
{
std::string text;
for(const Line& line:lines)text.append(line.text).push_back('\n');
return text;
}
// A fresh directory under the system temp dir, removed on destruction.
class TempDir{
public:
TempDir()
{
static std::atomic<unsigned> counter{0};
dir_=fs::temp_directory_path()/("zodiac_runtime_test_"+std::to_string(counter.fetch_add(1))+"_"+std::to_string(reinterpret_cast<std::uintptr_t>(this)));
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
private:
fs::path dir_;
};
std::string read_file(const fs::path& path)
{
std::ifstream in(path,std::ios::binary);
return std::string(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
}
std::vector<std::string> split_lines(std::string_view text)
{
std::vector<std::string> lines;
while(!text.empty()){
const std::size_t end=text.find('\n');
lines.emplace_back(text.substr(0,end));
if(end==std::string_view::npos)break;
text.remove_prefix(end+1);
}
return lines;
}
bool valid_utf8(std::string_view text)
{
std::size_t i=0;
while(i<text.size()){
const unsigned char lead=static_cast<unsigned char>(text[i]);
std::size_t extra=0;
if(lead<0x80)extra=0;
else if((lead&0xE0)==0xC0&&lead>=0xC2)extra=1;
else if((lead&0xF0)==0xE0)extra=2;
else if((lead&0xF8)==0xF0&&lead<=0xF4)extra=3;
else return false;
if(i+extra>=text.size()&&extra)return false;
for(std::size_t k=1;k<=extra;++k)if((static_cast<unsigned char>(text[i+k])&0xC0)!=0x80)return false;
i+=extra+1;
}
return true;
}
// Points file descriptor 2 at a file for the lifetime of the object, so the real ConsoleSink output can be inspected.
class StderrCapture{
public:
explicit StderrCapture(const fs::path& file):file_(file)
{
std::fflush(stderr);
std::FILE* target=std::fopen(file.string().c_str(),"wb");
REQUIRE(target!=nullptr);
saved_=dup(2);
REQUIRE(saved_>=0);
REQUIRE(dup2(fileno(target),2)>=0);
std::fclose(target);
}
~StderrCapture(){restore();}
StderrCapture(const StderrCapture&)=delete;
StderrCapture& operator=(const StderrCapture&)=delete;
std::string text()
{
restore();
return read_file(file_);
}
private:
void restore()
{
if(saved_<0)return;
std::fflush(stderr);
dup2(saved_,2);
close(saved_);
saved_=-1;
}
fs::path file_;
int saved_=-1;
};
struct Outcome{
std::vector<Line> lines;
int build=-1;
int run=-1;
};
Outcome execute(std::string_view name,bool run=true)
{
Outcome outcome;
const zodiac::Project project=project_of(name);
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(outcome.lines));
zodiac::ScriptRuntime runtime(diagnostics,search());
outcome.build=runtime.build(project);
if(run&&outcome.build==0)outcome.run=runtime.run();
return outcome;
}
// Builds the fixture from source and returns its saved bytecode.
std::string bytecode_of(std::string_view name,bool strip_debug_info=false)
{
std::vector<Line> lines;
const zodiac::Project project=project_of(name);
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
zodiac::ScriptRuntime runtime(diagnostics,search());
INFO(join(lines));
REQUIRE(runtime.build(project)==0);
auto bytecode=runtime.save_bytecode(strip_debug_info);
INFO(bytecode.error_or(""));
REQUIRE(bytecode.has_value());
CHECK_FALSE(bytecode->empty());
CHECK(lines.empty());
return std::move(*bytecode);
}
struct BytecodeOutcome{
std::vector<Line> lines;
int load=-1;
int run=-1;
};
// Loads bytecode into a fresh runtime for the named project (no linked modules) and runs it when the load succeeds.
BytecodeOutcome execute_bytecode(std::string_view name,std::string_view bytecode)
{
BytecodeOutcome outcome;
const zodiac::Project project=project_of(name);
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(outcome.lines));
zodiac::ScriptRuntime runtime(diagnostics,search());
outcome.load=runtime.load_bytecode(project,bytecode,{});
if(outcome.load==0)outcome.run=runtime.run();
return outcome;
}
}

TEST_CASE("compile error format")
{
TempDir temp;
const fs::path captured=temp.dir()/"stderr.txt";
const zodiac::Project project=project_of("compile_error");
std::vector<Line> lines;
int build=-1;
std::string console;
{
StderrCapture capture(captured);
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<zodiac::ConsoleSink>());
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
zodiac::ScriptRuntime runtime(diagnostics,search());
build=runtime.build(project);
console=capture.text();
}
INFO(console);
CHECK(build==1);
CHECK(console.find("main.zs:3:5: error:")!=std::string::npos);
CHECK(has_line_starting(lines,"main.zs:3:5: error: "));
CHECK(split_lines(console)==texts(lines));
CHECK(texts(lines)==std::vector<std::string>{"main.zs:3:5: error: No matching symbol 'zz'"});
CHECK(console=="main.zs:3:5: error: No matching symbol 'zz'\n");
for(const Line& line:lines)CHECK(line.text.find('\n')==std::string::npos);
const auto error=std::ranges::find_if(lines,[](const Line& line){return line.text.starts_with("main.zs:3:5: error: ");});
REQUIRE(error!=lines.end());
CHECK(error->level==ZODIAC_LOG_ERROR);
}

TEST_CASE("error in included file is reported with its own path")
{
const Outcome outcome=execute("include_error");
INFO(join(outcome.lines));
CHECK(outcome.build==1);
CHECK(has_line_starting(outcome.lines,"includes/util.zs:2:"));
}

TEST_CASE("missing included file names the including script")
{
const Outcome outcome=execute("missing_include");
CHECK(outcome.build==1);
REQUIRE(outcome.lines.size()==1);
CHECK(outcome.lines[0].level==ZODIAC_LOG_ERROR);
CHECK(outcome.lines[0].text.starts_with("main.zs: error: cannot read included file \"gone/nope.zs\": "));
}

TEST_CASE("include from a non-ASCII directory")
{
const Outcome outcome=execute("non_ascii_include");
INFO(join(outcome.lines));
CHECK(outcome.build==0);
// harita.zs and yardım.zs start with a UTF-8 BOM, and yardım.zs is included relative to şehir/harita.zs.
CHECK(outcome.run==42);
}

TEST_CASE("uncaught exception reports location and stack")
{
const Outcome outcome=execute("runtime_error");
INFO(join(outcome.lines));
CHECK(outcome.build==0);
CHECK(outcome.run==1);
CHECK(has_line(outcome.lines,"main.zs:8: runtime error: Null pointer access"));
CHECK(has_line(outcome.lines,"  at helper (main.zs:8)"));
CHECK(has_line(outcome.lines,"  at main (main.zs:12)"));
const auto first=std::ranges::find_if(outcome.lines,[](const Line& line){return line.text.find("runtime error")!=std::string::npos;});
REQUIRE(first!=outcome.lines.end());
CHECK(first->level==ZODIAC_LOG_ERROR);
CHECK(std::next(first)->text=="  at helper (main.zs:8)");
}

TEST_CASE("int main return value is the exit code")
{
const Outcome outcome=execute("int_main");
INFO(join(outcome.lines));
CHECK(outcome.build==0);
CHECK(outcome.run==7);
}

TEST_CASE("void main returns 0")
{
const Outcome outcome=execute("void_main");
INFO(join(outcome.lines));
CHECK(outcome.build==0);
CHECK(outcome.run==0);
CHECK(outcome.lines.empty());
}

TEST_CASE("missing main")
{
const Outcome outcome=execute("missing_main");
CHECK(outcome.build==1);
CHECK(texts(outcome.lines)==std::vector<std::string>{"main.zs: error: no main() function"});
}

TEST_CASE("main with an unsupported signature")
{
const Outcome outcome=execute("wrong_main");
CHECK(outcome.build==1);
CHECK(texts(outcome.lines)==std::vector<std::string>{"main.zs:1:1: error: main() must be declared as \"void main()\" or \"int main()\""});
}

TEST_CASE("project modules are loaded and scripts can catch exceptions")
{
const Outcome outcome=execute("uses_module");
INFO(join(outcome.lines));
CHECK(outcome.build==0);
CHECK(outcome.run==7);
}

TEST_CASE("script-held plugin objects are released before the module shuts down")
{
std::vector<Line> lines;
{
const zodiac::Project project=project_of("holds_plugin_object");
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
zodiac::ScriptRuntime runtime(diagnostics,search());
REQUIRE(runtime.build(project)==0);
CHECK(runtime.run()==0);
// The global handle still holds the object, so nothing has been released yet.
CHECK(lines.empty());
}
INFO(join(lines));
CHECK(texts(lines)==std::vector<std::string>{"ref_object release","ref_object shutdown"});
}

TEST_CASE("what a destructor keeps when the garbage collector calls it at the end of a game goes as well")
{
// The collector ran after the global variables had been cleared for the last time. What such a destructor put into one was lost, with a warning.
const std::string head="void w(string s){append_file(\"o.txt\",s+\" \");}\nfinal class t{~t(){w(\"t\");}}\nfinal class o{~o(){w(\"o\");@k=t();}}\nt@ k;\n";
const std::string chain="~c(){w(\"\"+n);if(n>0)@keep=c(n-1);}}\nc@ keep;c one(6);\nvoid main(){}\n";
struct Case{std::string source,said;};
for(const Case& item:{
Case{head+"dictionary d={{\"a\",o()}};\nvoid main(){}\n","o t "},
Case{head+"dictionary d;\nvoid main(){@d[\"a\"]=o();}\n","o t "},
Case{head+"class m{o x;m@ r;m(){@r=this;}}\nm q;\nvoid main(){}\n","o t "},
Case{head+"class m{o x;m@ r;m(){@r=this;}}\nvoid main(){m q;}\n","o t "},
Case{head+"dictionary@ late;\nfinal class p{~p(){w(\"p\");@late=dictionary={{\"b\",o()}};}}\ndictionary d={{\"a\",p()}};\nvoid main(){}\n","p o t "},
// One after the other, each for the collector, in a ring or not.
Case{head+"class c{int n;c@ other;c(int k){n=k;}"+chain,"6 5 4 3 2 1 0 "},
Case{head+"class c{int n;c@ other;c(int k){n=k;@other=this;}"+chain,"6 5 4 3 2 1 0 "},
// A function handle with its object.
Case{head+"funcdef void act();final class c{int n;c(int k){n=k;}void go(){}~c(){w(\"\"+n);if(n>0){c next(n-1);@g=act(next.go);}}}\nact@ g;c one(4);\nvoid main(){}\n","4 3 2 1 0 "},
// The second of a ring is kept by the destructor of the first, which has run its own by then.
Case{head+"class c{int n;c@ other;c(int k){n=k;if(k>0){@other=c(0);@other.other=this;}}~c(){w(\"c\");@keep=other;}}\nc@ keep;c one(1);\nvoid main(){}\n","c c "},
// Twenty others that nothing keeps do not change it.
Case{head+"class s{s@ other;s(){@other=this;}}\nfinal class many{~many(){for(int i=0;i<20;i++)s();@k=t();}}\ndictionary d={{\"a\",many()}};\nvoid main(){}\n","t "},
}){
CAPTURE(item.source);
const TempDir folder;
std::ofstream(folder.dir()/"main.zs",std::ios::binary)<<item.source;
zodiac::Project project;
project.root=folder.dir();
project.main_script=folder.dir()/"main.zs";
project.name="ends";
std::vector<Line> lines;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
std::string bytecode;
for(const int form:{0,1,2}){
CAPTURE(form);
const fs::path said=folder.dir()/"said"/std::to_string(form);
fs::create_directories(said);
{
zodiac::ScriptRuntime runtime(diagnostics,search());
REQUIRE(runtime.vfs().mount_folder("/",said,true));
if(form==0){
REQUIRE(runtime.build(project)==0);
auto saved=runtime.save_bytecode(false);
REQUIRE(saved.has_value());
bytecode=std::move(*saved);
}
else{
if(form==2){
zodiac::ScriptRuntime stripping(diagnostics,search());
REQUIRE(stripping.vfs().mount_folder("/",said,true));
REQUIRE(stripping.build(project)==0);
bytecode=stripping.save_bytecode(true).value();
}
REQUIRE(runtime.load_bytecode(project,bytecode,{})==0);
}
fs::remove(said/"o.txt");
CHECK(runtime.run()==0);
}
CHECK(read_file(said/"o.txt")==item.said);
}
INFO(join(lines));
CHECK(lines.empty());
}
}

TEST_CASE("missing module fails the build with code 2")
{
const Outcome outcome=execute("missing_module");
CHECK(outcome.build==2);
REQUIRE(outcome.lines.size()==1);
CHECK(outcome.lines[0].level==ZODIAC_LOG_ERROR);
CHECK(outcome.lines[0].text.starts_with("module \"nope\" not found in: "));
CHECK(outcome.lines[0].text.ends_with("; "+zodiac::path_to_utf8(project_of("missing_module").root/"plugins")));
}

TEST_CASE("run before a successful build")
{
std::vector<Line> lines;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
zodiac::ScriptRuntime runtime(diagnostics,search());
CHECK(runtime.run()==1);
CHECK(texts(lines)==std::vector<std::string>{"error: no script has been built"});
}

TEST_CASE("file sink receives the same lines as the console")
{
TempDir temp;
const fs::path log=temp.dir()/"logs"/"deep"/"zodiac.log";
const zodiac::Project project=project_of("compile_error");
std::string console;
{
StderrCapture capture(temp.dir()/"stderr.txt");
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<zodiac::ConsoleSink>());
CHECK(diagnostics.add_file_sink(log));
zodiac::ScriptRuntime runtime(diagnostics,search());
CHECK(runtime.build(project)==1);
console=capture.text();
}
const std::string file=read_file(log);
INFO(console);
CHECK_FALSE(file.empty());
CHECK(file==console);
// Exactly one line: the error, with no compiler information line before it.
CHECK(split_lines(file)==std::vector<std::string>{"main.zs:3:5: error: No matching symbol 'zz'"});
CHECK(valid_utf8(file));
CHECK_FALSE(file.starts_with("\xEF\xBB\xBF"));
CHECK(file.ends_with('\n'));
CHECK(file.find('\r')==std::string::npos);
}

TEST_CASE("errors before the script runs reach the file sink")
{
TempDir temp;
const fs::path log=temp.dir()/"zodiac.log";
const zodiac::Project project=project_of("missing_module");
{
zodiac::Diagnostics diagnostics;
CHECK(diagnostics.add_file_sink(log));
zodiac::ScriptRuntime runtime(diagnostics,search());
CHECK(runtime.build(project)==2);
}
const std::vector<std::string> lines=split_lines(read_file(log));
REQUIRE(lines.size()==1);
CHECK(lines[0].starts_with("module \"nope\" not found in: "));
}

TEST_CASE("file sink appends UTF-8 lines to a non-ASCII path")
{
TempDir temp;
const fs::path log=temp.dir()/fs::path(u8"günlük")/fs::path(u8"oyun ş.log");
{
zodiac::Diagnostics diagnostics;
CHECK(diagnostics.add_file_sink(log));
diagnostics.report(ZODIAC_LOG_INFO,"first \xC5\x9F");
}
{
zodiac::Diagnostics diagnostics;
CHECK(diagnostics.add_file_sink(log));
diagnostics.report(ZODIAC_LOG_WARNING,"second");
}
CHECK(read_file(log)=="first \xC5\x9F\nsecond\n");
}

TEST_CASE("unopenable log file is reported to the other sinks")
{
TempDir temp;
const fs::path blocker=temp.dir()/"blocker";
std::ofstream(blocker)<<"not a directory";
const fs::path log=blocker/"zodiac.log";
std::vector<Line> lines;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
CHECK_FALSE(diagnostics.add_file_sink(log));
REQUIRE(lines.size()==1);
CHECK(lines[0].level==ZODIAC_LOG_ERROR);
CHECK(lines[0].text.starts_with("error: cannot open log file \""+zodiac::path_to_utf8(log)+"\": "));
CHECK(lines[0].text.size()>("error: cannot open log file \""+zodiac::path_to_utf8(log)+"\": ").size());
diagnostics.report(ZODIAC_LOG_INFO,"still works");
CHECK(lines.size()==2);
}

TEST_CASE("report writes exactly one escaped line per sink")
{
std::vector<Line> first;
std::vector<Line> second;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(first));
diagnostics.add_sink(std::make_unique<MemorySink>(second));
diagnostics.report(ZODIAC_LOG_WARNING,"line one\nline two\ttab");
REQUIRE(first.size()==1);
REQUIRE(second.size()==1);
CHECK(first[0].text=="line one\\nline two\\ttab");
CHECK(first[0].level==ZODIAC_LOG_WARNING);
CHECK(second[0].text==first[0].text);
}

TEST_CASE("plugin log messages reach the diagnostics")
{
std::vector<Line> lines;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
zodiac::ScriptRuntime runtime(diagnostics,search());
zodiac_host* host=runtime.host().abi();
host->log(host,ZODIAC_LOG_WARNING,"from a plugin");
CHECK(texts(lines)==std::vector<std::string>{"from a plugin"});
CHECK(lines[0].level==ZODIAC_LOG_WARNING);
}

TEST_CASE("bytecode round trip runs the same")
{
const Outcome source=execute("int_main");
const BytecodeOutcome bytecode=execute_bytecode("int_main",bytecode_of("int_main"));
INFO(join(bytecode.lines));
CHECK(bytecode.load==0);
CHECK(bytecode.run==source.run);
CHECK(bytecode.run==7);
CHECK(bytecode.lines.empty());
}

TEST_CASE("bytecode of a script whose funcdefs name themselves or later ones runs the same")
{
// The game compiled and its release did not start: "the game data does not match the modules it was built with".
CHECK(execute("later_funcdefs").run==18);
for(const bool strip:{false,true}){
CAPTURE(strip);
const BytecodeOutcome bytecode=execute_bytecode("later_funcdefs",bytecode_of("later_funcdefs",strip));
INFO(join(bytecode.lines));
CHECK(bytecode.load==0);
CHECK(bytecode.run==18);
}
}

TEST_CASE("bytecode using a module runs the same")
{
const BytecodeOutcome bytecode=execute_bytecode("uses_module",bytecode_of("uses_module"));
INFO(join(bytecode.lines));
CHECK(bytecode.load==0);
CHECK(bytecode.run==7);
}

TEST_CASE("runtime errors keep file and line from bytecode")
{
const Outcome source=execute("runtime_error");
const BytecodeOutcome bytecode=execute_bytecode("runtime_error",bytecode_of("runtime_error"));
INFO(join(bytecode.lines));
CHECK(bytecode.load==0);
CHECK(bytecode.run==source.run);
CHECK(texts(bytecode.lines)==texts(source.lines));
CHECK(has_line(bytecode.lines,"main.zs:8: runtime error: Null pointer access"));
}

TEST_CASE("stripped bytecode reports line unknown")
{
const BytecodeOutcome bytecode=execute_bytecode("runtime_error",bytecode_of("runtime_error",true));
INFO(join(bytecode.lines));
CHECK(bytecode.load==0);
CHECK(bytecode.run==1);
REQUIRE_FALSE(bytecode.lines.empty());
CHECK(bytecode.lines[0].text=="main.zs: runtime error: Null pointer access (line unknown)");
CHECK(bytecode.lines[0].level==ZODIAC_LOG_ERROR);
}

TEST_CASE("a global initializer that fails only as bytecode loads names the script, and its line unless stripped")
{
const TempDir folder;
fs::create_directories(folder.dir()/"flags");
std::ofstream(folder.dir()/"flags"/"fail").put('x');
std::ofstream(folder.dir()/"main.zs",std::ios::binary)<<"int early()\n{\nif(file_exists(\"fail\"))\n{\nthrow(\"stop\");\n}\nreturn 1;\n}\nint g_early=early();\nvoid main(){}\n";
zodiac::Project project;
project.root=folder.dir();
project.main_script=folder.dir()/"main.zs";
project.name="early";
for(const bool strip:{false,true}){
CAPTURE(strip);
std::vector<Line> lines;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
std::string bytecode;
{
// Nothing is mounted here, so the initializer finds no file and succeeds.
zodiac::ScriptRuntime runtime(diagnostics,search());
REQUIRE(runtime.build(project)==0);
auto saved=runtime.save_bytecode(strip);
REQUIRE(saved.has_value());
bytecode=std::move(*saved);
}
CHECK(lines.empty());
zodiac::ScriptRuntime runtime(diagnostics,search());
REQUIRE(runtime.vfs().mount_folder("/",folder.dir()/"flags",false));
CHECK(runtime.load_bytecode(project,bytecode,{})==1);
INFO(join(lines));
REQUIRE(lines.size()==2);
CHECK(lines[0].text.contains("error: Failed to initialize global variable 'g_early'"));
CHECK(lines[1].text==(strip?"main.zs: runtime error: stop (line unknown)":"main.zs:5: runtime error: stop"));
CHECK(lines[1].level==ZODIAC_LOG_ERROR);
}
}

TEST_CASE("a failed global initializer names the file of the line that threw, also when that line is a mixin's in another file")
{
struct Case{
const char* main;
const char* lib;
std::vector<std::string> expected;
};
// The constructor of thing is declared in main.zs and runs the member's code that stands in lib.zs, on a line main.zs does not have:
// its initializer, and in the copy constructor the engine generates, its copy.
const Case cases[]{
{"#include \"lib.zs\"\nclass thing:part{}\nthing g_thing;\nvoid main(){}\n",
"mixin class part\n{\nint first=0;\n\n\n\n\n\nint second=1/(file_exists(\"fail\")?0:1);\n}\n",
{"main.zs:3:7: error: Failed to initialize global variable 'g_thing'","lib.zs:9: runtime error: Divide by zero"}},
{"#include \"lib.zs\"\nclass thing:part{}\nthing g_first;\nthing g_second(g_first);\nvoid main(){}\n",
"class bad\n{\nbad&opAssign(const bad&in o){if(file_exists(\"fail\"))throw(\"stop\");return this;}\n}\nmixin class part\n{\n\narray<bad> b(1);\n}\n",
{"main.zs:4:7: error: Failed to initialize global variable 'g_second'","lib.zs:8: runtime error: An exception occurred in a nested call"}}};
for(const Case& one:cases){
const std::vector<std::string>& expected=one.expected;
CAPTURE(expected[1]);
const TempDir folder;
fs::create_directories(folder.dir()/"flags");
std::ofstream(folder.dir()/"flags"/"fail").put('x');
std::ofstream(folder.dir()/"main.zs",std::ios::binary)<<one.main;
std::ofstream(folder.dir()/"lib.zs",std::ios::binary)<<one.lib;
zodiac::Project project;
project.root=folder.dir();
project.main_script=folder.dir()/"main.zs";
project.name="mixed";
std::vector<Line> lines;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
{
zodiac::ScriptRuntime runtime(diagnostics,search());
REQUIRE(runtime.vfs().mount_folder("/",folder.dir()/"flags",false));
CHECK(runtime.build(project)==1);
CHECK(texts(lines)==expected);
}
for(const bool strip:{false,true}){
CAPTURE(strip);
lines.clear();
std::string bytecode;
{
zodiac::ScriptRuntime runtime(diagnostics,search());
REQUIRE(runtime.build(project)==0);
auto saved=runtime.save_bytecode(strip);
REQUIRE(saved.has_value());
bytecode=std::move(*saved);
}
zodiac::ScriptRuntime runtime(diagnostics,search());
REQUIRE(runtime.vfs().mount_folder("/",folder.dir()/"flags",false));
CHECK(runtime.load_bytecode(project,bytecode,{})==1);
INFO(join(lines));
REQUIRE(lines.size()==2);
if(strip)CHECK(lines[1].text=="main.zs"+expected[1].substr(expected[1].find(": "))+" (line unknown)");
else CHECK(texts(lines)==expected);
}
}
}

TEST_CASE("an exception in main() names file and line together in its first line and call stack, with a mixin from another file")
{
struct Case{
std::string what;
const char* main;
const char* lib;
std::vector<std::string> expected;
};
const std::string nested="An exception occurred in a nested call";
constexpr const char* numbers="\n\n\n\n\n\n\nmixin class part\n{\nint first=5;\nint second;\n}\n";
const Case cases[]{
{"the generated copy constructor copies a mixin's member",
"#include \"lib.zs\"\nclass thing:part{}\nvoid main()\n{\nthing a;\nthing b(a);\n}\n",
"class bad\n{\nbad&opAssign(const bad&in o){throw(\"stop\");return this;}\n}\nmixin class part\n{\n\narray<bad> b(1);\n}\n",
{"lib.zs:8: runtime error: "+nested,"  at thing::thing (lib.zs:8)","  at thing (main.zs)","  at main (main.zs:6)"}},
// The base class's constructor is called from the class itself, whatever members of the mixin come before or after the call.
{"the generated constructor calls the base class's",
"#include \"lib.zs\"\nclass base{base(){throw(\"stop\");}}\nclass thing:base,part{}\nvoid main()\n{\nthing a;\n}\n",numbers,
{"main.zs:2: runtime error: stop","  at base::base (main.zs:2)","  at thing::thing (main.zs:3)","  at thing (main.zs)","  at main (main.zs:6)"}},
{"the generated constructor calls the base class's before its first line",
"#include \"lib.zs\"\nclass base{base(){throw(\"stop\");}}\nclass thing:base,part{}\nvoid main()\n{\nthing a;\n}\n",
"\n\n\n\n\n\n\nmixin class part\n{\nint first=5;\n}\n",
{"main.zs:2: runtime error: stop","  at base::base (main.zs:2)","  at thing::thing (main.zs:3)","  at thing (main.zs)","  at main (main.zs:6)"}},
{"a written constructor calls the base class's before its first line",
"#include \"lib.zs\"\nclass base{base(){throw(\"stop\");}}\nclass thing:base,part\n{\nthing()\n{\n}\n}\nvoid main()\n{\nthing a;\n}\n",
"\n\n\n\n\n\n\nmixin class part\n{\nint first=5;\n}\n",
{"main.zs:2: runtime error: stop","  at base::base (main.zs:2)","  at thing::thing (main.zs:6)","  at thing (main.zs)","  at main (main.zs:11)"}},
{"the generated copy constructor calls the base class's",
"#include \"lib.zs\"\nclass base{base(){}base(const base&in o){throw(\"stop\");}}\nclass thing:base,part{}\nvoid main()\n{\nthing a;\nthing b(a);\n}\n",numbers,
{"main.zs:2: runtime error: stop","  at base::base (main.zs:2)","  at thing::thing (main.zs:3)","  at thing (main.zs)","  at main (main.zs:7)"}},
// Without a member there is no other line in a generated constructor, and in a written one the next line is the body's.
{"the generated constructor of a class without members or a mixin calls the base class's",
"class base{base(){throw(\"stop\");}}\nclass thing:base{}\nvoid main()\n{\nthing a;\n}\n","",
{"main.zs:1: runtime error: stop","  at base::base (main.zs:1)","  at thing::thing (main.zs:2)","  at thing (main.zs)","  at main (main.zs:5)"}},
{"the generated copy constructor of a class without members or a mixin calls the base class's",
"class base{base(){}base(const base&in o){throw(\"stop\");}}\nclass thing:base{}\nvoid main()\n{\nthing a;\nthing b(a);\n}\n","",
{"main.zs:1: runtime error: stop","  at base::base (main.zs:1)","  at thing::thing (main.zs:2)","  at thing (main.zs)","  at main (main.zs:6)"}},
{"a written constructor of a class without members or a mixin calls the base class's",
"class base{base(){throw(\"stop\");}}\nclass thing:base\n{\nthing()\n{\nint first=5;\n}\n}\nvoid main()\n{\nthing a;\n}\n","",
{"main.zs:1: runtime error: stop","  at base::base (main.zs:1)","  at thing::thing (main.zs:5)","  at thing (main.zs)","  at main (main.zs:11)"}}};
for(const Case& one:cases){
CAPTURE(one.what);
const TempDir folder;
std::ofstream(folder.dir()/"main.zs",std::ios::binary)<<one.main;
std::ofstream(folder.dir()/"lib.zs",std::ios::binary)<<one.lib;
zodiac::Project project;
project.root=folder.dir();
project.main_script=folder.dir()/"main.zs";
project.name="mixed";
std::vector<Line> lines;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
zodiac::ScriptRuntime runtime(diagnostics,search());
REQUIRE(runtime.build(project)==0);
CHECK(runtime.run()==1);
INFO(join(lines));
CHECK(texts(lines)==one.expected);
}
}

TEST_CASE("an exception from an array creating a global variable's objects is reported at the variable, in its own file")
{
// The engine's generated array factory has no section and no row, so the reason takes the variable's: directly, and through a function.
for(const std::string declaration:{"array<maker> g_made(2);","int g_made=make();"}){
CAPTURE(declaration);
const TempDir folder;
fs::create_directories(folder.dir()/"flags");
std::ofstream(folder.dir()/"flags"/"fail").put('x');
std::ofstream(folder.dir()/"main.zs",std::ios::binary)<<"#include \"lib.zs\"\nvoid main(){}\n";
std::ofstream(folder.dir()/"lib.zs",std::ios::binary)<<"class maker{maker(){if(file_exists(\"fail\"))throw(\"stop\");}}\nint make()\n{\narray<maker> made(2);\nreturn 1;\n}\n"<<declaration<<'\n';
zodiac::Project project;
project.root=folder.dir();
project.main_script=folder.dir()/"main.zs";
project.name="made";
const auto check=[](const std::vector<Line>& lines,bool strip){
INFO(join(lines));
REQUIRE(lines.size()==2);
CHECK(lines[0].text.starts_with(strip?"error: Failed to initialize global variable 'g_made'":"lib.zs:7:"));
CHECK(lines[1].text==(strip?"main.zs: runtime error: An exception occurred in a nested call (line unknown)":"lib.zs:7: runtime error: An exception occurred in a nested call"));
};
{
std::vector<Line> lines;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
zodiac::ScriptRuntime runtime(diagnostics,search());
REQUIRE(runtime.vfs().mount_folder("/",folder.dir()/"flags",false));
CHECK(runtime.build(project)==1);
check(lines,false);
// The next failure on the same runtime, in another file and line, takes its own variable's place and not the remembered one.
std::ofstream(folder.dir()/"next.zs",std::ios::binary)<<"#include \"other.zs\"\nvoid main(){}\n";
std::ofstream(folder.dir()/"other.zs",std::ios::binary)<<"class maker{maker(){throw(\"stop\");}}\n\narray<maker> g_next(1);\n";
zodiac::Project next=project;
next.main_script=folder.dir()/"next.zs";
lines.clear();
CHECK(runtime.build(next)==1);
CHECK(texts(lines)==std::vector<std::string>{"other.zs:3:14: error: Failed to initialize global variable 'g_next'","other.zs:3: runtime error: An exception occurred in a nested call"});
}
for(const bool strip:{false,true}){
CAPTURE(strip);
std::vector<Line> lines;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
std::string bytecode;
{
zodiac::ScriptRuntime runtime(diagnostics,search());
REQUIRE(runtime.build(project)==0);
auto saved=runtime.save_bytecode(strip);
REQUIRE(saved.has_value());
bytecode=std::move(*saved);
}
zodiac::ScriptRuntime runtime(diagnostics,search());
REQUIRE(runtime.vfs().mount_folder("/",folder.dir()/"flags",false));
CHECK(runtime.load_bytecode(project,bytecode,{})==1);
check(lines,strip);
}
}
}

TEST_CASE("bytecode built against another module set is refused")
{
const BytecodeOutcome bytecode=execute_bytecode("int_main",bytecode_of("uses_module"));
// A module error, not a script error.
CHECK(bytecode.load==2);
CHECK(texts(bytecode.lines)==std::vector<std::string>{"error: the game data does not match the modules it was built with"});
}

TEST_CASE("truncated bytecode is refused without reading past the end")
{
const std::string full=bytecode_of("runtime_error");
for(const std::size_t size:{std::size_t{0},std::size_t{1},full.size()/2,full.size()-1}){
const std::string truncated=full.substr(0,size);
const BytecodeOutcome bytecode=execute_bytecode("runtime_error",truncated);
INFO("size ",size);
CHECK(bytecode.load==2);
CHECK(texts(bytecode.lines)==std::vector<std::string>{"error: the game data does not match the modules it was built with"});
}
}

TEST_CASE("bytecode load reports a missing module with code 2")
{
std::vector<Line> lines;
const zodiac::Project project=project_of("missing_module");
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
zodiac::ScriptRuntime runtime(diagnostics,search());
CHECK(runtime.load_bytecode(project,bytecode_of("int_main"),{})==2);
REQUIRE(lines.size()==1);
CHECK(lines[0].text.starts_with("module \"nope\" not found in: "));
}

TEST_CASE("save_bytecode before a successful build")
{
std::vector<Line> lines;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
const zodiac::ScriptRuntime runtime(diagnostics,search());
const auto bytecode=runtime.save_bytecode(false);
REQUIRE_FALSE(bytecode.has_value());
CHECK(bytecode.error()=="error: no script has been built");
}

TEST_CASE("module order lists the loaded modules in registration order")
{
const zodiac::Project project=project_of("uses_module");
zodiac::Diagnostics diagnostics;
zodiac::ScriptRuntime runtime(diagnostics,search());
CHECK(runtime.module_order().empty());
REQUIRE(runtime.build(project)==0);
const auto order=runtime.module_order();
CHECK(std::vector<std::string>(order.begin(),order.end())==std::vector<std::string>{"example"});
}
