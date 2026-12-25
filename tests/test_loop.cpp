// Tests the game loop (core/loop/scheduler.hpp and platform/sleeper.hpp): wait and yield on a fake LoopHost, whose clock moves only
// when the loop sleeps, so every deadline is exact and nothing takes real time; the same functions through a ScriptRuntime on the
// real clock; and the real sleeper, whose median is printed (the machine may be shared, so only a gross error fails).
#include "script_fixture.hpp"
#include <core/diagnostics.hpp>
#include <core/loop/scheduler.hpp>
#include <core/project_file.hpp>
#include <core/script_runtime.hpp>
#include <platform/clock.hpp>
#include <platform/sleeper.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

namespace {
namespace fs=std::filesystem;
using zodiac::loop::MainEnd;
constexpr std::int64_t start_us=1000000;

class MemorySink final:public zodiac::DiagnosticSink{
public:
explicit MemorySink(std::vector<std::string>& lines):lines_(lines){}
void write(zodiac_log_level,std::string_view line) noexcept override{lines_.emplace_back(line);}
private:
std::vector<std::string>& lines_;
};

// A clock that stands still but for sleep_until, which moves it to the deadline and records it. early_us makes the next sleeps end
// that long before their deadline once each, as an event would.
class FakeHost final:public zodiac::loop::LoopHost{
public:
std::int64_t clock_us=start_us;
std::vector<std::int64_t> sleeps;
std::vector<bool> turns;
std::vector<std::int64_t> turn_starts;
std::vector<std::int64_t> early_us;
std::int64_t now_us() noexcept override{return clock_us;}
void begin_turn(std::int64_t now_us) noexcept override
{
CHECK(turns.size()==turn_starts.size());
turn_starts.push_back(now_us);
}
void end_turn(bool ran) noexcept override{turns.push_back(ran);}
void sleep_until(std::int64_t deadline_us) noexcept override
{
sleeps.push_back(deadline_us);
std::int64_t early=0;
if(!early_us.empty()){
early=early_us.back();
early_us.pop_back();
}
clock_us=std::max(clock_us,deadline_us-early);
}
void wake() noexcept override{}
};

// A script engine with the loop's functions on a fake host. advance(ms) in a script moves the fake clock, as work would.
struct LoopFixture{
zodiac_test::ScriptFixture script;
std::vector<std::string> lines;
zodiac::Diagnostics diagnostics;
FakeHost host;
zodiac::loop::Scheduler scheduler;
LoopFixture():scheduler(script.engine,diagnostics,host)
{
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
zodiac::loop::register_loop(script.engine,scheduler);
REQUIRE(script.engine->RegisterGlobalFunction("void advance(int ms)",asMETHOD(LoopFixture,advance_clock),asCALL_THISCALL_ASGLOBAL,this)>=0);
}
~LoopFixture()
{
// The script's globals go while the scheduler their destructors may call is alive.
scheduler.release();
script.engine->DiscardModule("test");
script.engine->GarbageCollect(asGC_FULL_CYCLE);
}
void advance_clock(int ms){host.clock_us+=std::int64_t{ms}*1000;}
MainEnd run(const char* source)
{
asIScriptModule* module=script.engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module!=nullptr);
REQUIRE(module->AddScriptSection("test",source)>=0);
const int built=module->Build();
INFO(script.messages);
REQUIRE(built>=0);
asIScriptFunction* function=module->GetFunctionByName("main");
REQUIRE(function!=nullptr);
return scheduler.run_main(function);
}
int returned() const{return static_cast<int>(scheduler.main_context()->GetReturnDWord());}
// The value of the script's global string variable.
std::string text(const char* name)
{
asIScriptModule* module=script.engine->GetModule("test");
const int index=module->GetGlobalVarIndexByName(name);
REQUIRE(index>=0);
return std::string(static_cast<const zodiac::String*>(module->GetAddressOfGlobalVar(static_cast<asUINT>(index)))->bytes());
}
};

// Builds and runs script as a project of its own through a ScriptRuntime, on the real clock.
struct Ran{
int build=-1;
int run=-1;
std::vector<std::string> lines;
};
Ran run_project(std::string_view script,int times=1)
{
const fs::path folder=zodiac_test::unique_temp_folder();
fs::create_directories(folder);
{
std::ofstream out(folder/"main.zs",std::ios::binary);
out<<script;
REQUIRE(out.good());
}
Ran ran;
{
zodiac::Project project;
project.root=folder;
project.main_script=folder/"main.zs";
project.name="loop_test";
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(ran.lines));
zodiac::ScriptRuntime runtime(diagnostics,{});
for(int i=0;i<times;++i){
ran.build=runtime.build(project);
if(ran.build==0)ran.run=runtime.run();
}
}
std::error_code error;
fs::remove_all(folder,error);
return ran;
}
std::string joined(const std::vector<std::string>& lines)
{
std::string text;
for(const std::string& line:lines)text.append(line).push_back('\n');
return text;
}
}

TEST_CASE("wait suspends main until its deadline")
{
LoopFixture loop;
CHECK(loop.run("int main(){wait(5);wait(5);return 7;}")==MainEnd::finished);
CHECK(loop.returned()==7);
CHECK(loop.host.sleeps==std::vector<std::int64_t>{start_us+5000,start_us+10000});
CHECK(loop.host.turn_starts==std::vector<std::int64_t>{start_us,start_us+5000,start_us+10000});
CHECK(loop.host.turns==std::vector<bool>{true,true,true});
}

TEST_CASE("a wait counts from its call, not from the start of the turn")
{
LoopFixture loop;
CHECK(loop.run("void main(){advance(3);wait(5);}")==MainEnd::finished);
CHECK(loop.host.sleeps==std::vector<std::int64_t>{start_us+8000});
}

TEST_CASE("a sleep that ends early runs a turn without main, and main keeps its deadline")
{
LoopFixture loop;
loop.host.early_us={4000};
CHECK(loop.run("void main(){wait(5);}")==MainEnd::finished);
CHECK(loop.host.sleeps==std::vector<std::int64_t>{start_us+5000,start_us+5000});
CHECK(loop.host.turn_starts==std::vector<std::int64_t>{start_us,start_us+1000,start_us+5000});
CHECK(loop.host.turns==std::vector<bool>{true,false,true});
}

TEST_CASE("wait(0), a negative wait and yield run again on the next turn without a sleep")
{
for(const char* source:{"void main(){wait(0);wait(0);}","void main(){wait(-5);wait(-2147483647-1);}","void main(){yield();yield();}"}){
CAPTURE(source);
LoopFixture loop;
CHECK(loop.run(source)==MainEnd::finished);
CHECK(loop.host.turns==std::vector<bool>{true,true,true});
CHECK(loop.host.sleeps.empty());
}
}

TEST_CASE("the longest wait has a deadline in the future")
{
LoopFixture loop;
CHECK(loop.run("void main(){wait(2147483647);}")==MainEnd::finished);
CHECK(loop.host.sleeps==std::vector<std::int64_t>{start_us+std::int64_t{2147483647}*1000});
}

TEST_CASE("wait inside a sort comparator raises the callback text")
{
LoopFixture loop;
CHECK(loop.run(
"string g_text;\n"
"bool by_value(const int &in a,const int &in b){wait(5);return a<b;}\n"
"int main(){\n"
"array<int> v={3,1,2};\n"
"try{v.sort(by_value);}catch{g_text=exception_info();}\n"
"int sum=0;for(uint i=0;i<v.length();i++)sum+=v[i];\n"
"wait(1);\n"
"return v.length()==3&&sum==6?1:0;}")==MainEnd::finished);
CHECK(loop.text("g_text")=="wait() cannot be used inside a callback called by native code");
CHECK(loop.returned()==1);
// Only main's own wait slept.
CHECK(loop.host.sleeps==std::vector<std::int64_t>{start_us+1000});
}

TEST_CASE("yield in a comparator names yield")
{
LoopFixture loop;
CHECK(loop.run(
"string g_text;\n"
"bool by_value(const int &in a,const int &in b){yield();return a<b;}\n"
"void main(){array<int> v={3,1,2};try{v.sort(by_value);}catch{g_text=exception_info();}}")==MainEnd::finished);
CHECK(loop.text("g_text")=="yield() cannot be used inside a callback called by native code");
CHECK(loop.host.turns.size()==1);
}

TEST_CASE("wait in a method an array calls fails, with the nested text where the engine creates or copies the object")
{
const std::string callback="wait() cannot be used inside a callback called by native code";
const std::string nested="An exception occurred in a nested call";
const std::vector<std::pair<const char*,std::string>> cases{
{"array<finder> a(2);finder f;a.find(f);",callback},
{"array<sorted> a(2);a.sort();",callback},
{"array<maker> a(2);",nested},
{"array<maker> a;a.resize(2);",nested},
{"array<copied> a;copied one;a.insert_last(one);",nested},
{"array<assigned> a(2);array<assigned> b;b=a;",nested},
// An object the script creates itself is no callback: its constructor waits.
{"maker one;",""}};
for(const auto& [body,text]:cases){
CAPTURE(body);
LoopFixture loop;
CHECK(loop.run((std::string(
"string g_text;\n"
"class finder{bool opEquals(const finder&in o)const{wait(1);return true;}}\n"
"class sorted{int opCmp(const sorted&in o)const{wait(1);return 0;}}\n"
"class maker{maker(){wait(1);}}\n"
"class copied{copied(){} copied(const copied&in o){wait(1);}}\n"
"class assigned{assigned(){} assigned&opAssign(const assigned&in o){wait(1);return this;}}\n"
"void main(){try{")+body+"}catch{g_text=exception_info();}}").c_str())==MainEnd::finished);
CHECK(loop.text("g_text")==text);
CHECK(loop.host.sleeps.size()==(text.empty()?1:0));
}
}

TEST_CASE("wait in a destructor raises the callback text, while main runs, as its stack is cleaned up and after it has ended")
{
const char* kind="string g_text;\nclass waiter{~waiter(){try{wait(5);}catch{g_text=exception_info();}}}\n";
const std::string callback="wait() cannot be used inside a callback called by native code";
{
LoopFixture loop;
CHECK(loop.run((std::string(kind)+"void main(){{waiter w;}wait(1);}").c_str())==MainEnd::finished);
CHECK(loop.text("g_text")==callback);
CHECK(loop.host.sleeps.size()==1);
}
{
LoopFixture loop;
CHECK(loop.run((std::string(kind)+"void main(){waiter w;throw(\"stop\");}").c_str())==MainEnd::exception);
// The stack of an uncaught exception is there to be reported until the context is given up.
CHECK(std::string(loop.scheduler.main_context()->GetExceptionString())=="stop");
CHECK(loop.text("g_text")=="");
loop.scheduler.release();
CHECK(loop.scheduler.main_context()==nullptr);
CHECK(loop.text("g_text")==callback);
}
{
LoopFixture loop;
CHECK(loop.run((std::string(kind)+"waiter@ g_kept;\nvoid main(){@g_kept=waiter();}\nvoid drop(){@g_kept=null;}").c_str())==MainEnd::finished);
asIScriptContext* context=loop.script.engine->CreateContext();
REQUIRE(context->Prepare(loop.script.engine->GetModule("test")->GetFunctionByName("drop"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
context->Release();
CHECK(loop.text("g_text")==callback);
}
}

TEST_CASE("wait in a global initializer raises the before-main text")
{
for(const std::string name:{"wait","yield"}){
CAPTURE(name);
const std::string call=name=="wait"?"wait(5)":"yield()";
const Ran ran=run_project("int early(){"+call+";return 1;}\nint g_early=early();\nvoid main(){}\n");
INFO(joined(ran.lines));
CHECK(ran.build==1);
CHECK(ran.lines==std::vector<std::string>{"main.zs:2:5: error: Failed to initialize global variable 'g_early'","main.zs:1: runtime error: "+name+"() cannot be used before main() starts"});
}
}

TEST_CASE("a failed global initializer reports its exception's whole text, whatever quotes are in it")
{
const Ran ran=run_project("int early()\n{\nthrow(\"no 'map' in 'levels' here\");\nreturn 1;\n}\nint g_early=early();\nvoid main(){}\n");
CHECK(ran.build==1);
CHECK(ran.lines==std::vector<std::string>{"main.zs:6:5: error: Failed to initialize global variable 'g_early'","main.zs:3: runtime error: no 'map' in 'levels' here"});
}

TEST_CASE("a failed global initializer that throws an empty text reports an unknown exception, as main does")
{
const Ran ran=run_project("int early()\n{\nthrow(\"\");\nreturn 1;\n}\nint g_early=early();\nvoid main(){}\n");
CHECK(ran.build==1);
CHECK(ran.lines==std::vector<std::string>{"main.zs:6:5: error: Failed to initialize global variable 'g_early'","main.zs:3: runtime error: unknown exception"});
}

TEST_CASE("a failed global initializer reports a text of any length whole")
{
// The engine formats "Exception '<text>' in 'int early()'" (some 30 characters around the text) in a buffer of 1024 and then in ever
// larger ones (cmake/patches/angelscript-long-format.patch): every length around the ends of the first three, and well above.
std::vector<std::size_t> lengths{1,4096,100000};
for(const std::size_t size:{std::size_t{1024},std::size_t{2048},std::size_t{4096}})for(std::size_t length=size-40;length<=size+4;++length)lengths.push_back(length);
for(const std::size_t length:lengths){
CAPTURE(length);
const Ran ran=run_project("int early()\n{\nthrow(\"<\"+\"x\".repeat("+std::to_string(length)+")+\">\");\nreturn 1;\n}\nint g_early=early();\nvoid main(){}\n");
CHECK(ran.build==1);
REQUIRE(ran.lines.size()==2);
CHECK((ran.lines[1]=="main.zs:3: runtime error: <"+std::string(length,'x')+">"));
}
}

TEST_CASE("a failed global initializer names its variable whole, whatever its length")
{
// This message ends with the name, so a lost last character shows, which the test above cannot see: it only reads the text
// inside its message. Every message length around the end of the engine's first buffer.
constexpr std::string_view before="Failed to initialize global variable '";
for(std::size_t message=1015;message<=1030;++message){
CAPTURE(message);
const std::string name(message-before.size()-1,'g');
const Ran ran=run_project("int early()\n{\nthrow(\"stop\");\nreturn 1;\n}\nint "+name+"=early();\nvoid main(){}\n");
CHECK(ran.build==1);
REQUIRE(ran.lines.size()==2);
CHECK((ran.lines[0]=="main.zs:6:5: error: "+std::string(before)+name+"'"));
CHECK(ran.lines[1]=="main.zs:3: runtime error: stop");
}
}

TEST_CASE("the before-main text comes back when a runtime builds again after a run")
{
const Ran ran=run_project("int early(){string text;try{wait(5);}catch{text=exception_info();}return text==\"wait() cannot be used before main() starts\"?7:3;}\nint g_early=early();\nint main(){wait(1);return g_early;}\n",2);
INFO(joined(ran.lines));
CHECK(ran.build==0);
CHECK(ran.run==7);
CHECK(ran.lines.empty());
}

TEST_CASE("nested wait loops work")
{
LoopFixture loop;
CHECK(loop.run(
"int menu(){int passes=0;while(true){wait(5);if(++passes==3)return passes;}return 0;}\n"
"int main(){int total=0;int passes=0;while(true){wait(5);total+=menu();if(++passes==2)break;}return total*10+passes;}")==MainEnd::finished);
CHECK(loop.returned()==62);
CHECK(loop.host.sleeps.size()==8);
CHECK(loop.host.clock_us==start_us+8*5000);
}

TEST_CASE("a script that never waits runs in one turn and returns main's value")
{
LoopFixture loop;
CHECK(loop.run("int main(){int sum=0;for(int i=0;i<100;i++)sum+=i;return sum;}")==MainEnd::finished);
CHECK(loop.returned()==4950);
CHECK(loop.host.turns==std::vector<bool>{true});
CHECK(loop.host.sleeps.empty());
CHECK(loop.lines.empty());
}

TEST_CASE("an exception after a wait ends main with its text and line")
{
const Ran ran=run_project("void main()\n{\nwait(1);\narray<int> none;\nnone[3]=1;\n}\n");
INFO(joined(ran.lines));
REQUIRE(ran.build==0);
CHECK(ran.run==1);
CHECK(ran.lines==std::vector<std::string>{"main.zs:5: runtime error: index out of range","  at main (main.zs:5)"});
}

TEST_CASE("wait takes real time in a runtime")
{
const Ran ran=run_project("int main(){int64 begun=ticks_us();wait(5);yield();wait(5);return ticks_us()-begun>=10000?7:3;}\n");
INFO(joined(ran.lines));
REQUIRE(ran.build==0);
CHECK(ran.run==7);
CHECK(ran.lines.empty());
}

TEST_CASE("the real sleeper: 200 waits of 5 ms, and wake() from another thread ends a long sleep")
{
zodiac::platform::Sleeper sleeper;
std::vector<std::int64_t> took;
for(int i=0;i<200;++i){
const std::int64_t begun=zodiac::platform::monotonic_us();
sleeper.sleep_until(begun+5000);
took.push_back(zodiac::platform::monotonic_us()-begun);
}
std::ranges::sort(took);
MESSAGE("sleeper: 200 waits of 5000 us took "<<took.front()<<" us at least, "<<took[100]<<" us in the median, "<<took.back()<<" us at most");
CHECK(took.front()>=5000);
CHECK(took[100]<=25000);
constexpr std::int64_t minute_us=60000000;
{
const std::int64_t begun=zodiac::platform::monotonic_us();
std::thread waker([&]{
std::this_thread::sleep_for(std::chrono::milliseconds(50));
sleeper.wake();
});
sleeper.sleep_until(begun+minute_us);
const std::int64_t slept=zodiac::platform::monotonic_us()-begun;
waker.join();
CHECK(slept>=40000);
CHECK(slept<minute_us/2);
}
// A wake before the sleep ends the next one, and only that one, however many there were.
sleeper.wake();
sleeper.wake();
{
const std::int64_t begun=zodiac::platform::monotonic_us();
sleeper.sleep_until(begun+minute_us);
CHECK(zodiac::platform::monotonic_us()-begun<minute_us/2);
}
{
const std::int64_t begun=zodiac::platform::monotonic_us();
sleeper.sleep_until(begun+20000);
CHECK(zodiac::platform::monotonic_us()-begun>=20000);
}
// A sleep of more than a second is made of several (sleeper.hpp), and only the last one ends it.
{
const std::int64_t begun=zodiac::platform::monotonic_us();
sleeper.sleep_until(begun+1100000);
CHECK(zodiac::platform::monotonic_us()-begun>=1100000);
}
// A deadline that has passed returns at once.
{
const std::int64_t begun=zodiac::platform::monotonic_us();
sleeper.sleep_until(begun-1);
sleeper.sleep_until(INT64_MIN);
CHECK(zodiac::platform::monotonic_us()-begun<1000000);
}
}
