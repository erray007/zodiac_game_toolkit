// Tests the game loop (core/loop/scheduler.hpp, core/loop/coroutine.hpp and platform/sleeper.hpp): wait, yield, exit and coroutine on a fake
// LoopHost, whose clock moves only when the loop sleeps, so every deadline is exact and nothing takes real time; the same functions
// through a ScriptRuntime on the real clock; and the real sleeper, whose median is printed (the machine may be shared, so only a
// gross error fails).
#include "script_fixture.hpp"
#include <core/diagnostics.hpp>
#include <core/loop/scheduler.hpp>
#include <core/project_file.hpp>
#include <core/script_runtime.hpp>
#include <core/types/script_calls.hpp>
#include <platform/clock.hpp>
#include <platform/sleeper.hpp>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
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
// that long before their deadline once each, as an event would. With tick_us, each look at the clock takes that long as well.
class FakeHost final:public zodiac::loop::LoopHost{
public:
std::int64_t clock_us=start_us;
std::int64_t tick_us=0;
int clock_looks=0;
std::vector<std::int64_t> sleeps;
// The sleeps that began when their deadline had come.
int late_sleeps=0;
std::vector<bool> turns;
std::vector<std::int64_t> turn_starts;
std::vector<std::int64_t> early_us;
std::int64_t now_us() noexcept override
{
++clock_looks;
return clock_us+=tick_us;
}
void begin_turn(std::int64_t now_us) noexcept override
{
CHECK(turns.size()==turn_starts.size());
turn_starts.push_back(now_us);
}
void end_turn(bool ran) noexcept override{turns.push_back(ran);}
void sleep_until(std::int64_t deadline_us) noexcept override
{
if(clock_us>=deadline_us)++late_sleeps;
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

void abort_active()
{
asGetActiveContext()->Abort();
}
void suspend_active()
{
asGetActiveContext()->Suspend();
}
// Each also returns a string, which the engine destroys because of the exception.
zodiac::String abort_and_fail()
{
asGetActiveContext()->Abort();
zodiac::raise_script_exception("failed");
return zodiac::String("a text long enough to live on the heap, so that a second release shows");
}
zodiac::String suspend_and_fail()
{
asGetActiveContext()->Suspend();
zodiac::raise_script_exception("failed");
return zodiac::String("a text long enough to live on the heap, so that a second release shows");
}
// Runs function on a context of the engine's pool, as native code of a plugin or of a later type may. An exception that ended it is raised
// again on the caller once the context is returned, which cleans its stack up, or before that, or never.
enum class Pass{after,before,never};
template<Pass pass>
void run_apart(asIScriptFunction* function)
{
asIScriptEngine* const engine=function->GetEngine();
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(function)>=0);
const bool crashed=context->Execute()==asEXECUTION_EXCEPTION;
const std::string text=crashed?context->GetExceptionString():"";
if(crashed&&pass==Pass::before)zodiac::raise_script_exception(text.c_str());
engine->ReturnContext(context);
function->Release();
if(crashed&&pass==Pass::after)zodiac::raise_script_exception(text.c_str());
}
// The same, but it raises an exception of its own when the call did not finish, whatever stopped it.
void run_or_fail(asIScriptFunction* function)
{
asIScriptEngine* const engine=function->GetEngine();
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(function)>=0);
const bool finished=context->Execute()==asEXECUTION_FINISHED;
engine->ReturnContext(context);
function->Release();
if(!finished)zodiac::raise_script_exception("the call failed");
}
// A script engine with the loop's functions on a fake host. advance(ms) in a script moves the fake clock, as work would; note(text)
// adds text to noted, and said(text) does so and returns true; collect() runs a full garbage collection; abort_context() and
// suspend_context() stop the running script as a plugin could, and with _and_fail they raise an exception as well; abort_main() aborts
// main() from anywhere. The uncaught exceptions the scheduler hands over are noted too, as "!<text>! ".
struct LoopFixture{
std::string noted;
zodiac_test::ScriptFixture script;
std::vector<std::string> lines;
zodiac::Diagnostics diagnostics;
FakeHost host;
zodiac::loop::Scheduler scheduler;
LoopFixture():scheduler(script.engine,diagnostics,host)
{
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
zodiac::loop::register_loop(script.engine,scheduler);
scheduler.set_exception_report([this](asIScriptContext& context){noted.append("!").append(context.GetExceptionString()).append("! ");});
REQUIRE(script.engine->RegisterGlobalFunction("void advance(int ms)",asMETHOD(LoopFixture,advance_clock),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(script.engine->RegisterGlobalFunction("void note(const string&in text)",asMETHOD(LoopFixture,note),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(script.engine->RegisterGlobalFunction("void abort_context()",asFUNCTION(abort_active),asCALL_CDECL)>=0);
REQUIRE(script.engine->RegisterGlobalFunction("void suspend_context()",asFUNCTION(suspend_active),asCALL_CDECL)>=0);
REQUIRE(script.engine->RegisterGlobalFunction("bool said(const string&in text)",asMETHOD(LoopFixture,said),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(script.engine->RegisterGlobalFunction("int used(int n)",asMETHOD(LoopFixture,used),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(script.engine->RegisterGlobalFunction("string used_text()",asMETHOD(LoopFixture,used_text),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(script.engine->RegisterObjectMethod("string","string used_method() const",asMETHOD(LoopFixture,used_method),asCALL_THISCALL_OBJFIRST,this)>=0);
REQUIRE(script.engine->RegisterGlobalFunction("void abort_main()",asMETHOD(LoopFixture,abort_main),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(script.engine->RegisterGlobalFunction("void call_and_destroy(coroutine_function@ function)",asMETHOD(LoopFixture,call_and_destroy),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(script.engine->RegisterGlobalFunction("string abort_and_fail()",asFUNCTION(abort_and_fail),asCALL_CDECL)>=0);
REQUIRE(script.engine->RegisterGlobalFunction("string suspend_and_fail()",asFUNCTION(suspend_and_fail),asCALL_CDECL)>=0);
REQUIRE(script.engine->RegisterGlobalFunction("void collect()",asMETHOD(LoopFixture,collected_objects),asCALL_THISCALL_ASGLOBAL,this)>=0);
}
~LoopFixture()
{
// The script's globals go while the scheduler their destructors may call is alive.
scheduler.release();
script.engine->DiscardModule("test");
script.engine->GarbageCollect(asGC_FULL_CYCLE);
}
void advance_clock(int ms){host.clock_us+=std::int64_t{ms}*1000;}
void note(const zodiac::String& text){noted.append(text.bytes()).push_back(' ');}
bool said(const zodiac::String& text)
{
note(text);
return true;
}
// Counts the calls of used() while *stopped is true, and gives back its argument.
const bool* stopped=nullptr;
int used_late=0;
int used(int n)
{
if(stopped&&*stopped)++used_late;
return n;
}
zodiac::String used_text()
{
used(0);
return zodiac::String("used");
}
// A native method of string that is not its destructor.
zodiac::String used_method(const zodiac::String* text)
{
used(0);
return *text;
}
void abort_main()
{
if(scheduler.main_context())scheduler.main_context()->Abort();
}
// Calls function, which fails, on the active context. When that call is over it destroys an object of the script's class bystander, whose
// destructor is one more call on that context, and only then raises the exception again. Without a function, it raises one of its own.
void call_and_destroy(asIScriptFunction* function)
{
auto* const object=static_cast<asIScriptObject*>(script.engine->CreateScriptObject(script.engine->GetModule("test")->GetTypeInfoByName("bystander")));
REQUIRE(object!=nullptr);
std::string text="failed";
if(function){
asIScriptContext* const context=asGetActiveContext();
REQUIRE(context->PushState()>=0);
REQUIRE(context->Prepare(function)>=0);
CHECK(context->Execute()==asEXECUTION_EXCEPTION);
text=context->GetExceptionString();
CHECK(context->PopState()>=0);
function->Release();
}
object->Release();
zodiac::raise_script_exception(text.c_str());
}
// The objects the garbage collector knows, after a full collection.
asUINT collected_objects()
{
script.engine->GarbageCollect(asGC_FULL_CYCLE);
asUINT count=0;
script.engine->GetGCStatistics(&count);
return count;
}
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
// The script's global variable.
const void* variable(const char* name)
{
asIScriptModule* module=script.engine->GetModule("test");
const int index=module->GetGlobalVarIndexByName(name);
REQUIRE(index>=0);
return module->GetAddressOfGlobalVar(static_cast<asUINT>(index));
}
std::string text(const char* name){return std::string(static_cast<const zodiac::String*>(variable(name))->bytes());}
int number(const char* name){return *static_cast<const int*>(variable(name));}
void set_number(const char* name,int value){*static_cast<int*>(const_cast<void*>(variable(name)))=value;}
};

// Builds and runs script as a project of its own through a ScriptRuntime, on the real clock. From bytecode, it is built first and then
// loaded and run by another runtime, as zodiac build and a release do.
struct Ran{
int build=-1;
int run=-1;
std::vector<std::string> lines;
};
enum class From{source,bytecode,stripped};
// set_up gets each runtime before the script is built or loaded.
Ran run_project(std::string_view script,int times=1,From from=From::source,const std::function<void(zodiac::ScriptRuntime&)>& set_up={})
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
std::string bytecode;
if(from!=From::source){
zodiac::ScriptRuntime builder(diagnostics,{});
if(set_up)set_up(builder);
REQUIRE(builder.build(project)==0);
auto saved=builder.save_bytecode(from==From::stripped);
REQUIRE(saved.has_value());
bytecode=std::move(*saved);
}
zodiac::ScriptRuntime runtime(diagnostics,{});
if(set_up)set_up(runtime);
for(int i=0;i<times;++i){
ran.build=from==From::source?runtime.build(project):runtime.load_bytecode(project,bytecode,{});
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

TEST_CASE("a coroutine first runs on the next turn, then interleaves with main")
{
LoopFixture loop;
CHECK(loop.run(
"void job(){note(\"c1\");wait(5);note(\"c2\");}\n"
"void main(){coroutine c(job);note(c.running?\"m1\":\"dead\");wait(5);note(\"m2\");wait(5);note(c.running?\"alive\":\"m3\");}")==MainEnd::finished);
CHECK(loop.noted=="m1 c1 m2 c2 m3 ");
// The new coroutine's first turn comes at once, without a sleep.
CHECK(loop.host.turn_starts==std::vector<std::int64_t>{start_us,start_us,start_us+5000,start_us+10000});
CHECK(loop.host.sleeps==std::vector<std::int64_t>{start_us+5000,start_us+10000});
}

TEST_CASE("coroutines run in the order they were started, main first")
{
LoopFixture loop;
CHECK(loop.run(
"void a(){note(\"a\");yield();note(\"a\");}\n"
"void late(){note(\"late\");yield();note(\"late\");}\n"
"void b(){note(\"b\");coroutine(late);yield();note(\"b\");}\n"
"void c(){note(\"c\");yield();note(\"c\");}\n"
"void main(){coroutine(a);coroutine(b);coroutine(c);for(int i=0;i<4;i++){note(\"main\");yield();}}")==MainEnd::finished);
CHECK(loop.noted=="main main a b c main a b c late main late ");
}

TEST_CASE("an object that a waiting function was given lives when another coroutine drops it")
{
// The function went on with an object that was destroyed. "gone" comes from the destructor of that object.
const std::string head=
"final class enemy{string name=\"a goblin with a long name\";int hp=10;~enemy(){if(hp>0)note(\"gone\"+hp);}\n"
"enemy& opAssign(const enemy&in o){wait(20);note(o.name);hp=-o.hp;return this;}}\n"
"final class chest{string name=\"a chest with a long name\";int hp=10;chest(){}chest(const chest&in o){wait(20);note(o.name);hp=-o.hp;}~chest(){if(hp>0)note(\"gone\"+hp);}}\n"
"array<enemy@> enemies;enemy@ boss;array<enemy> crowd;array<chest> chests;array<array<string>@> lists;dictionary@ table;\n"
"void drop(){wait(5);note(\"drop\");enemies.resize(0);@boss=null;crowd.resize(0);chests.resize(0);lists.resize(0);@table=null;collect();}\n"
"void burn(enemy&inout e){wait(20);e.hp-=1;note(e.name);}\n"
"void add(array<string>&inout list){wait(20);list.insert_last(\"b\");note(\"\"+list.length());}\n"
"void set(dictionary&inout values){wait(20);values[\"b\"]=2;note(\"\"+values.length());}\n"
"void main(){coroutine(drop);";
struct Case{std::string code,noted;};
for(const Case& item:{
Case{"enemies.insert_last(enemy());burn(enemies[0]);","drop a goblin with a long name gone9 "},
Case{"@boss=enemy();burn(boss);","drop a goblin with a long name gone9 "},
Case{"lists.insert_last(array<string>={\"a\"});add(lists[0]);","drop 2 "},
Case{"@table=dictionary();table[\"a\"]=1;set(table);","drop 2 "},
Case{"crowd.resize(1);enemy v;v=crowd[0];","drop a goblin with a long name gone10 "},
Case{"crowd.resize(1);@boss=enemy();enemy@ b=boss;b=crowd[0];","drop a goblin with a long name gone10 "},
Case{"chests.resize(1);chest v=chests[0];","drop a chest with a long name gone10 "},
Case{"chests.resize(1);chest@ v=chest(chests[0]);","drop a chest with a long name gone10 "},
}){
CAPTURE(item.code);
LoopFixture loop;
CHECK(loop.run((head+item.code+"}").c_str())==MainEnd::finished);
CHECK(loop.noted==item.noted);
}
// The coroutine that waits in the function is cancelled, and the object goes with it.
LoopFixture loop;
CHECK(loop.run((head.substr(0,head.rfind("void main"))+"void job(){@boss=enemy();burn(boss);}\nvoid main(){coroutine j(job);wait(5);@boss=null;note(\"cancel\");j.cancel();note(\"end\");}").c_str())==MainEnd::finished);
CHECK(loop.noted=="cancel gone10 end ");
}

TEST_CASE("each coroutine keeps its own deadline, also when a sleep ends early")
{
LoopFixture loop;
loop.host.early_us={2000};
CHECK(loop.run(
"void quick(){wait(3);note(\"quick\");}\n"
"void slow(){wait(7);note(\"slow\");}\n"
"void main(){coroutine(slow);coroutine(quick);wait(10);}")==MainEnd::finished);
CHECK(loop.noted=="quick slow ");
CHECK(loop.host.sleeps==std::vector<std::int64_t>{start_us+3000,start_us+3000,start_us+7000,start_us+10000});
// The first turn runs main, the second both others, the third (after the short sleep) nobody.
CHECK(loop.host.turns==std::vector<bool>{true,true,false,true,true,true});
}

TEST_CASE("the dictionary reaches the function, and a method works through a delegate")
{
LoopFixture loop;
CHECK(loop.run(
"class door{\n"
"string name;\n"
"door(const string&in n){name=n;}\n"
"void open(){wait(1);note(name);}\n"
"void open_for(dictionary@ args){wait(1);note(name+\"-\"+string(args[\"who\"]));args.set(\"done\",true);}\n"
"}\n"
"interface opener{void open();}\n"
"class gate:opener{void open(){note(\"gate\");}}\n"
"void greet(dictionary@ args){note(string(args[\"who\"]));args.set(\"done\",true);}\n"
"void nothing(dictionary@ args){note(args is null?\"null\":\"some\");}\n"
"int main(){\n"
"dictionary greeting={{\"who\",\"ada\"}};\n"
"coroutine(greet,greeting);\n"
// The delegates and their objects live only in the coroutines; the last dictionary too.
"coroutine(coroutine_function(door(\"oak\").open));\n"
"dictionary visit={{\"who\",\"bob\"}};\n"
"coroutine(coroutine_args_function(door(\"elm\").open_for),visit);\n"
"opener@ way=gate();\n"
"coroutine(coroutine_function(way.open));\n"
"@way=null;\n"
"coroutine(greet,dictionary={{\"who\",\"eve\"}});\n"
"coroutine(nothing,null);\n"
"wait(5);\n"
"return greeting.exists(\"done\")&&visit.exists(\"done\")?1:0;}")==MainEnd::finished);
CHECK(loop.noted=="ada gate eve null oak elm-bob ");
CHECK(loop.returned()==1);
}

TEST_CASE("an uncaught exception ends only its coroutine")
{
constexpr std::string_view script=
"void deeper()\n{\nwait(1);\narray<int> none;\nnone[3]=1;\n}\n"
"void job()\n{\ndeeper();\n}\n"
"int main()\n{\ncoroutine c(job);\nif(c.error!=\"\")return 1;\nwait(20);\nif(c.running)return 2;\nif(c.error!=\"index out of range\")return 3;\nreturn 7;\n}\n";
struct Case{
From from;
std::vector<std::string> expected;
};
for(const Case& one:{
Case{From::source,{"main.zs:5: runtime error: index out of range","  at deeper (main.zs:5)","  at job (main.zs:9)"}},
Case{From::bytecode,{"main.zs:5: runtime error: index out of range","  at deeper (main.zs:5)","  at job (main.zs:9)"}},
Case{From::stripped,{"main.zs: runtime error: index out of range (line unknown)","  at deeper","  at job"}}}){
CAPTURE(static_cast<int>(one.from));
const Ran ran=run_project(script,1,one.from);
INFO(joined(ran.lines));
CHECK(ran.run==7);
CHECK(ran.lines==one.expected);
}
}

TEST_CASE("an exception nobody reads is still reported, at once")
{
LoopFixture loop;
CHECK(loop.run("void job(){note(\"job\");throw(\"lost\");}\nvoid next(){note(\"next\");}\nvoid main(){coroutine(job);coroutine(next);wait(5);note(\"end\");}")==MainEnd::finished);
CHECK(loop.noted=="job !lost! next end ");
}

TEST_CASE("an exception without a text still leaves an error")
{
LoopFixture loop;
CHECK(loop.run("string g_error;\nvoid job(){throw(\"\");}\nvoid main(){coroutine c(job);wait(5);g_error=c.error;}")==MainEnd::finished);
CHECK(loop.text("g_error")=="unknown exception");
}

TEST_CASE("an exception out of a native function's callback ends the coroutine with its text")
{
LoopFixture loop;
CHECK(loop.run(
"class thing{~thing(){note(\"gone\");}}\n"
"bool bad(const int&in a,const int&in b){thing t;throw(\"in less\");return a<b;}\n"
"void job(){thing t;array<int> v={3,1,2};v.sort(bad);note(\"not here\");}\n"
"void main(){coroutine c(job);wait(5);note(c.error);}")==MainEnd::finished);
CHECK(loop.noted=="gone !in less! gone in less ");
}

TEST_CASE("a native function can be a coroutine, and its exception names the main script and no line")
{
LoopFixture loop;
CHECK(loop.run("int main(){coroutine c(yield);array<int> v={3,1,2};coroutine d(coroutine_function(v.sort));wait(5);return !c.running&&c.error==\"\"&&!d.running&&v[0]==1?1:0;}")==MainEnd::finished);
CHECK(loop.returned()==1);
// The engine would file such an exception under the first script it ever met, and has none at all from stripped bytecode.
constexpr std::string_view script="int main()\n{\narray<int> none;\ncoroutine c(coroutine_function(none.remove_last));\nwait(5);\nreturn c.error==\"index out of range\"?7:3;\n}\n";
for(const From from:{From::source,From::bytecode,From::stripped}){
CAPTURE(static_cast<int>(from));
const Ran ran=run_project(script,1,from);
INFO(joined(ran.lines));
CHECK(ran.run==7);
CHECK(ran.lines==std::vector<std::string>{from==From::stripped?"main.zs: runtime error: index out of range (line unknown)":"main.zs: runtime error: index out of range","  at array::remove_last"});
}
}

TEST_CASE("cancel destroys the local objects and never resumes")
{
LoopFixture loop;
CHECK(loop.run(
"class thing{string name;thing(const string&in n){name=n;}~thing(){note(\"~\"+name);}}\n"
"void inner(dictionary@ args){thing two(\"two\");wait(5);note(\"never\");}\n"
"void job(dictionary@ args){thing one(\"one\");inner(args);note(\"never\");}\n"
// A dictionary goes when the garbage collector has seen that nobody holds it any more, so collect() stands behind the cancel.
"void main(){dictionary@ args={{\"x\",thing(\"three\")}};coroutine c(job,args);@args=null;wait(1);collect();note(\"cancel\");c.cancel();note(c.running?\"alive\":\"dead\");note(c.error==\"\"?\"clean\":\"error\");collect();wait(20);note(\"end\");}")==MainEnd::finished);
CHECK(loop.noted=="cancel ~two ~one dead clean ~three end ");
CHECK(loop.lines.empty());
// Nothing was left to wait for but main.
CHECK(loop.host.sleeps==std::vector<std::int64_t>{start_us+1000,start_us+21000});
}

TEST_CASE("a coroutine cancelled before its first turn never runs, and gives up its function and arguments")
{
LoopFixture loop;
const asUINT before=loop.collected_objects();
CHECK(loop.run(
"class thing{~thing(){note(\"gone\");}void job(){note(\"never\");}}\n"
"void job(dictionary@ args){note(\"never\");}\n"
"void main(){\n"
"coroutine c(job,dictionary={{\"x\",thing()}});collect();note(\"cancel\");c.cancel();note(c.running?\"alive\":\"dead\");collect();\n"
"coroutine d(coroutine_function(thing().job));collect();note(\"again\");d.cancel();collect();wait(5);note(\"end\");}")==MainEnd::finished);
// Each thing goes while its coroutine's handle is still there.
CHECK(loop.noted=="cancel dead gone again gone end ");
loop.scheduler.release();
CHECK(loop.collected_objects()==before);
}

TEST_CASE("cancel twice, on an ended one, on itself, and on one due later in the same turn")
{
LoopFixture loop;
CHECK(loop.run(
"class thing{string name;thing(const string&in n){name=n;}~thing(){note(\"~\"+name);}}\n"
"coroutine@ g_self;coroutine@ g_first;coroutine@ g_later;\n"
"void self(){thing t(\"self\");note(\"self\");try{g_self.cancel();note(\"never\");}catch{note(\"never\");}note(\"never\");}\n"
"void first(){while(true){note(\"first\");wait(1);}}\n"
"void killer(){wait(1);note(\"kill\");g_first.cancel();g_later.cancel();}\n"
"void later(){thing t(\"later\");while(true){note(\"later\");wait(1);}}\n"
"void last(){while(true){note(\"last\");wait(1);}}\n"
"void brief(){}\n"
"void main(){\n"
"@g_self=coroutine(self);coroutine ended(brief);wait(1);\n"
"note(g_self.running||ended.running?\"alive\":\"dead\");g_self.cancel();ended.cancel();ended.cancel();\n"
"note(\"/\");@g_first=coroutine(first);coroutine(killer);@g_later=coroutine(later);coroutine(last);\n"
"wait(1);wait(1);note(\"end\");}")==MainEnd::finished);
CHECK(loop.noted=="self ~self dead / first later last first kill ~later last end ");
CHECK(loop.lines.empty());
}

TEST_CASE("a coroutine that cancels the other jobs one by one skips and resumes none")
{
LoopFixture loop;
CHECK(loop.run(
"array<coroutine@> g_jobs;int g_ran=0;\n"
"void job(){while(true){g_ran++;yield();}}\n"
"void main(){\n"
"for(int i=0;i<10;i++)g_jobs.insert_last(coroutine(job));\n"
"yield();g_ran=0;\n"
// Each turn one job goes, from the middle, the front and the back in turn; every other one runs exactly once.
"for(int left=10;left>0;left--){g_ran=0;int at=left%3==0?0:left%3==1?left-1:left/2;yield();if(g_ran!=left)note(\"wrong\");g_jobs[at].cancel();g_jobs.remove_at(at);}\n"
"g_ran=0;yield();yield();if(g_ran!=0)note(\"wrong\");}")==MainEnd::finished);
CHECK(loop.noted=="");
}

TEST_CASE("a coroutine that cancels itself inside a callback, a destructor or a constructor ends as a whole")
{
struct Case{
std::string body;
std::string expected;
};
for(const Case& one:{
Case{"array<int> v={3,1,2};try{v.sort(killing);}catch{note(\"caught\");}","in "},
Case{"{killer k;}","in "},
Case{"try{array<maker> v(2);}catch{note(\"caught\");}","in "},
Case{"maker m;","in "},
// The array goes on destroying: later calls of destructors on the same context do not make it forget the abort.
Case{"{array<killer> v(3);}","in in in "},
Case{"{array<once> v(3);}","in more more "},
Case{"{array<array<once>> v(2);v[0].resize(2);v[1].resize(2);}","in more more more "},
// The abort comes as the nested function ends, with nothing left in it that would stop.
Case{"array<int> v={3,1,2};v.sort(less);","less in "},
Case{"{outer o;}","in "},
Case{"array<inner> v(3);","make in "},
Case{"array<same> v(3);v.find(same());","same in "},
Case{"array<same> v(3);array<same> w(3);w=v;","assign in "},
// The destructor of the base class still runs, but the stack of the derived one's is cleaned up before it.
Case{"{derived d;}","in still base "},
// Native calls later in the same statement or in the condition of the loop.
Case{"while(said(\"round\")){killer k;}","round in "},
// The last destructor of an early return, a break and a continue: what they destroyed before it does not go again.
Case{"early();","round in "},
Case{"while(true){killer k;string s=text();if(said(\"round\"))break;}","round in "},
Case{"while(true){killer k;string s=text();if(said(\"round\"))continue;}","round in "},
Case{"if(last()&&said(\"late\"))note(\"late\");","in "},
Case{"killer@ k=killer();if((@k=null)is null&&said(\"late\"))note(\"late\");","in "},
Case{"coroutine_function@ f=coroutine_function(g_self.cancel);f();note(\"late\");",""},
// The stack is being cleaned up for the catch block: that goes on to its end, and the catch block does not begin.
Case{"try{killer k;throw(\"x\");}catch{g_caught=true;note(\"caught\");}","in still "},
Case{"try{killer k;throw(\"x\");}catch{note(\"caught\");}","in still "},
Case{"try{killer k;array<int> none;none[1]=1;}catch{note(\"caught\");}","in still "}}){
CAPTURE(one.body);
LoopFixture loop;
CHECK(loop.run((std::string(
"coroutine@ g_self;\n"
"class thing{~thing(){note(\"gone\");}}\n"
"bool killing(const int&in a,const int&in b){note(\"in\");g_self.cancel();note(\"still\");return a<b;}\n"
"class killer{~killer(){note(\"in\");g_self.cancel();note(\"still\");}}\n"
"bool g_done=false;\n"
"class once{~once(){if(g_done){note(\"more\");return;}g_done=true;note(\"in\");g_self.cancel();note(\"still\");}}\n"
"class maker{maker(){note(\"in\");g_self.cancel();note(\"still\");}}\n"
"bool g_caught=false;\n"
"bool less(const int&in a,const int&in b){note(\"less\");killer k;return a<b;}\n"
"class outer{~outer(){killer k;}}\n"
"class inner{inner(){note(\"make\");killer k;}}\n"
"class same{bool opEquals(const same&in o)const{note(\"same\");killer k;return false;}same& opAssign(const same&in o){note(\"assign\");killer k;return this;}}\n"
"class base{~base(){note(\"base\");}}\n"
"class derived:base{~derived(){killer k;throw(\"ignored\");}}\n"
"bool last(){killer k;return true;}\n"
"string text(){return \"a text that is long enough that it is on the heap \"+g_self.running;}\n"
"void early(){killer k;string s=text();if(said(\"round\"))return;note(\"late\");}\n"
"void job(){thing t;")+one.body+"note(\"after\");}\n"
"void main(){@g_self=coroutine(job);wait(5);if(g_caught)note(\"caught\");note(g_self.running?\"alive\":\"dead\");note(g_self.error);}").c_str())==MainEnd::finished);
CHECK(loop.noted==one.expected+"gone dead  ");
CHECK(loop.lines.empty());
}
}

TEST_CASE("something else's request to stop reaches the script from a destructor on a context of its own")
{
// While a stack is unwound to a catch block, destructors run on another context, and the request is made there.
LoopFixture loop;
CHECK(loop.run(
"class thing{~thing(){note(\"gone\");}}\n"
"class aborter{~aborter(){note(\"in\");abort_context();note(\"still\");}}\n"
"void job(){thing t;try{aborter a;throw(\"x\");}catch{note(\"caught\");}note(\"after\");}\n"
"void main(){coroutine c(job);wait(5);note(c.running?\"alive\":\"dead\");note(c.error);}")==MainEnd::finished);
CHECK(loop.noted=="in gone dead the coroutine did not finish (execution state 2) ");
CHECK(loop.lines.size()==1);
}

TEST_CASE("a crash is never lost to a request to stop that comes behind it")
{
// The engine collects garbage right after an execution ended: a destructor it runs there cancels the crashed coroutine, or aborts
// main() whose exception is not reported yet.
LoopFixture loop;
CHECK(loop.run(
"coroutine@ g_job;int g_thrown=0;int g_late=0;int g_kept=0;\n"
"class watch{watch@ me;watch(){@me=this;}~watch(){g_job.cancel();if(g_job.running)g_late++;}}\n"
"void job(){watch();g_thrown++;throw(\"crash\");}\n"
"void main(){for(int i=0;i<200;i++){@g_job=coroutine(job);int before=g_thrown;yield();yield();if(g_thrown==before+1&&g_job.error==\"crash\")g_kept++;}}")==MainEnd::finished);
std::size_t reported=0;
for(std::size_t at=loop.noted.find("!crash! ");at!=std::string::npos;at=loop.noted.find("!crash! ",at+1))++reported;
// The rest were cancelled before their throw, by the collection of a call in the coroutine.
CHECK(loop.number("g_kept")==static_cast<int>(reported));
CHECK(loop.number("g_thrown")==static_cast<int>(reported));
CHECK(reported>100);
// Some destructors did run between the crash and its report.
CHECK(loop.number("g_late")>0);
for(const char* request:{"abort_main();","abort_context();","exit(0);"}){
CAPTURE(request);
LoopFixture ending;
const std::string source=std::string("bool g_ending=false;int g_late=0;\nclass watch{watch@ me;watch(){@me=this;}~watch(){if(g_ending){g_late++;")+request+"}}}\n"
"void main(){g_ending=false;for(int i=0;i<30;i++)watch();g_ending=true;throw(\"crash\");}";
CHECK(ending.run(source.c_str())==MainEnd::exception);
for(int i=0;i<50;++i)CHECK(ending.scheduler.run_main(ending.script.engine->GetModule("test")->GetFunctionByName("main"))==MainEnd::exception);
CHECK(ending.noted.length()==51*std::string_view("!crash! ").length());
CHECK(ending.number("g_late")>0);
}
}

TEST_CASE("a crash and a request to stop meet in every order, at every depth")
{
// The crash and the request happen in thrower(), which the body reaches directly or through callbacks of native code. In front of a
// crash, the request decides; behind it, the crash is reported unless a try around it would have caught it.
struct Path{
const char* body;
// The exception's text at the coroutine's own depth.
const char* text;
// Whether a try inside one of the callbacks catches.
bool inner;
};
constexpr const char* nested="An exception occurred in a nested call";
const Path paths[]={
{"thrower();","crash",false},
{"array<int> v={3,1,2};v.sort(less);","crash",false},
{"array<int> v={3,1,2};v.sort(less_deep);","crash",false},
{"array<int> v={3,1,2};v.sort(less_guarded);","crash",true},
{"dictionary d={{\"a\",1},{\"b\",2}};d.sort(pair_less);","crash",false},
{"array<same> v(3);v.find(same());","crash",false},
{"array<made> v(3);",nested,false},
{"array<same> v(3);array<same> w(3);w=v;",nested,false},
{"array<deep> v(3);",nested,false}};
struct Order{
const char* thrower;
bool request;
bool crash_first;
};
const Order orders[]={
{"throw(\"crash\");",false,true},
// A local variable, a parameter, and an object in a call that the crash cuts short.
{"owner k;throw(\"crash\");",true,true},
{"take(owner());",true,true},
{"owner k;nothing(owner(),crash());",true,true},
// More than one request.
{"array<owner> v(3);throw(\"crash\");",true,true},
// The clean-up fails too.
{"careless k;throw(\"crash\");",true,true},
// The clean-up of an object calls back, stops and is stopped itself.
{"sorter k;throw(\"crash\");",true,true},
// The request comes first, from a destructor that ends before the crash, or together with it.
{"array<owner_and_crash> v(1);v.resize(0);throw(\"crash\");",true,false},
{"{owner k;}throw(\"crash\");",true,false}};
for(const bool in_main:{false,true}){
for(const char* request:{"g_self.cancel();","abort_context();","exit(4);"}){
const bool cancels=std::string_view(request).starts_with("g_self");
const bool exits=std::string_view(request).starts_with("exit");
// main() has no handle to cancel.
if(in_main&&cancels)continue;
for(const Path& path:paths){
for(const Order& order:orders){
for(const bool guarded:{false,true}){
CAPTURE(in_main);
CAPTURE(request);
CAPTURE(guarded);
INFO(std::string(path.body)<<" with "<<std::string(order.thrower));
LoopFixture loop;
const std::string body=guarded?std::string("try{")+path.body+"note(\"behind\");}catch{note(\"caught\");}":std::string(path.body);
const MainEnd end=loop.run((std::string(
"coroutine@ g_self;\n"
"const string long_text=\"a text long enough to live on the heap, so that a leak or a second release shows\";\n"
"class owner{string s=long_text;~owner(){string t=s+\"1\";request();}}\n"
"class careless{~careless(){owner k;throw(\"ignored\");}}\n"
"class owner_and_crash{~owner_and_crash(){request();throw(\"ignored\");}}\n"
"class sorter{~sorter(){array<int> v={3,1,2};v.sort(function(a,b){owner k;throw(\"ignored\");return a<b;});}}\n"
"int crash(){throw(\"crash\");return 1;}\n"
"void nothing(owner@ k,int n){}void take(owner k){throw(\"crash\");}\n"
"bool less(const int&in a,const int&in b){string s=long_text+\"2\";thrower();return a<b;}\n"
"bool less_deep(const int&in a,const int&in b){array<int> v={2,1};v.sort(less);return a<b;}\n"
"bool less_guarded(const int&in a,const int&in b){try{array<int> v={2,1};v.sort(less);}catch{note(\"inner\");}return a<b;}\n"
"bool pair_less(const string&in a,const dictionary_value&in x,const string&in b,const dictionary_value&in y){thrower();return a<b;}\n"
"class same{bool opEquals(const same&in o)const{thrower();return false;}same& opAssign(const same&in o){thrower();return this;}}\n"
"class made{made(){thrower();}}\n"
"class deep{deep(){array<made> v(2);}}\n"
"void request(){")+request+"}\n"
"void thrower(){"+order.thrower+"}\n"
"void job(){string kept=long_text+\"3\";"+body+"note(\"after\");}\n"
"void main(){"+(in_main?"job();":"@g_self=coroutine(job);wait(5);note(g_self.running?\"alive\":\"dead\");note(g_self.error);")+"}").c_str());
const bool caught=guarded||path.inner;
std::string expected;
if(order.request&&exits){
// Behind an uncaught crash the crash is told all the same; main()'s decides the end, a coroutine's does not.
const bool crashed=order.crash_first&&!caught;
CHECK(end==(crashed&&in_main?MainEnd::exception:MainEnd::exited));
if(end==MainEnd::exited)CHECK(loop.scheduler.exit_code()==4);
if(crashed)expected=std::string("!")+path.text+"! ";
}else if(order.request&&(!order.crash_first||caught)){
CHECK(end==(in_main?MainEnd::aborted:MainEnd::finished));
if(!in_main)expected=cancels?"dead  ":"dead the coroutine did not finish (execution state 2) ";
}else if(!caught){
CHECK(end==(in_main?MainEnd::exception:MainEnd::finished));
expected=std::string("!")+path.text+"! ";
if(!in_main)expected.append("dead ").append(path.text).append(" ");
}else{
CHECK(end==MainEnd::finished);
}
if(order.request||!caught)CHECK(loop.noted==expected);
else CHECK(loop.noted.ends_with(in_main?"after ":"after dead  "));
}
}
}
}
}
}

TEST_CASE("a crash in a callback is kept when the garbage collection behind it asks to stop")
{
// The collection at the end of the callback, and the one at the end of the coroutine or of main().
constexpr std::string_view prelude=
"class watch{watch@ me;watch(){@me=this;}~watch(){if(g_crashed){g_late++;request();}}}\n"
"coroutine@ g_job;int g_thrown=0;int g_late=0;bool g_crashed=false;\n"
"bool less(const int&in a,const int&in b){for(int i=0;i<3;i++)watch();g_crashed=true;g_thrown++;throw(\"crash\");return a<b;}\n"
"void job(){array<int> v={3,1,2};v.sort(less);}\n";
for(const char* request:{"g_job.cancel();","abort_context();"}){
CAPTURE(request);
LoopFixture loop;
CHECK(loop.run((std::string(prelude)+"int g_kept=0;void request(){"+request+"}\n"
"void main(){for(int i=0;i<200;i++){g_crashed=false;@g_job=coroutine(job);yield();yield();g_crashed=false;if(g_job.error==\"crash\")g_kept++;}}").c_str())==MainEnd::finished);
CHECK(loop.number("g_thrown")==200);
CHECK(loop.number("g_kept")==200);
CHECK(loop.noted.length()==200*std::string_view("!crash! ").length());
CHECK(loop.number("g_late")>0);
}
for(const char* request:{"abort_main();","abort_context();","exit(0);"}){
CAPTURE(request);
LoopFixture loop;
CHECK(loop.run((std::string(prelude)+"void request(){"+request+"}void main(){g_crashed=false;job();}").c_str())==MainEnd::exception);
for(int i=0;i<100;++i)CHECK(loop.scheduler.run_main(loop.script.engine->GetModule("test")->GetFunctionByName("main"))==MainEnd::exception);
CHECK(loop.noted.length()==101*std::string_view("!crash! ").length());
CHECK(loop.number("g_late")>0);
}
}

TEST_CASE("a crash is kept when the native function around it destroys an object before it passes the exception on")
{
// The destructor is a call of its own on the context that holds the request to stop, and must not make it look older than the crash. One
// that asks to stop itself comes behind the crash as well.
constexpr std::string_view prelude=
"coroutine@ g_self;\n"
"class owner{~owner(){note(\"owner\");request();}}\n"
"void crash(){owner k;throw(\"crash\");}\n";
for(const std::string request:{"g_self.cancel();","abort_context();","exit(0);"}){
for(const std::string bystander:{"class bystander{~bystander(){note(\"bystander\");}}\n","class bystander{~bystander(){owner k;}}\n","class base{~base(){owner k;}}class bystander:base{~bystander(){owner k;throw(\"ignored\");}}\n"}){
CAPTURE(request);
CAPTURE(bystander);
const std::string source=std::string(prelude)+bystander+"void request(){"+request+"}\n";
LoopFixture loop;
CHECK(loop.run((source+"void job(){call_and_destroy(crash);note(\"never\");}\n"
"void main(){@g_self=coroutine(job);wait(5);note(g_self.running?\"alive\":g_self.error);}").c_str())==(request.starts_with("exit")?MainEnd::exited:MainEnd::finished));
CHECK(loop.noted.starts_with("owner "));
// After an exit main() has no more turn to read the error in.
CHECK(loop.noted.ends_with(request.starts_with("exit")?" !crash! ":" !crash! crash "));
if(request.starts_with("g_self"))continue;
LoopFixture ending;
CHECK(ending.run((source+"void main(){call_and_destroy(crash);note(\"never\");}").c_str())==MainEnd::exception);
CHECK(ending.noted.ends_with(" !crash! "));
}
}
// The other way round: the request comes out of the destructor, and the exception only then.
LoopFixture loop;
CHECK(loop.run("class bystander{~bystander(){abort_context();}}\nvoid main(){call_and_destroy(null);note(\"never\");}")==MainEnd::aborted);
CHECK(loop.noted=="");
}

TEST_CASE("a request to stop reaches the script from any number of contexts below it")
{
// Destructors run on contexts of their own while the stack below them is cleaned up. The request is made at the end of one, by the
// clean-up behind an exception in it, or two and three contexts deep.
for(const bool exits:{false,true}){
CAPTURE(exits);
const std::string classes=std::string(
"class thing{~thing(){note(\"gone\");}}\n"
"class k{~k(){note(\"in\");")+(exits?"exit(4);":"abort_context();")+"note(\"still\");}}\n"
"class one{~one(){k x;throw(\"ignored\");}}\n"
"class two{~two(){one x;throw(\"ignored\");}}\n"
"class derived:one{~derived(){throw(\"ignored\");}}\n"
"class sorting{~sorting(){array<int> v={3,1,2};v.sort(function(a,b){k x;throw(\"ignored\");return a<b;});}}\n";
for(const char* type:{"k","one","two","derived","sorting"}){
for(const char* body:{"try{TYPE a;throw(\"x\");}catch{note(\"caught\");}","try{array<TYPE> a(1);throw(\"x\");}catch{note(\"caught\");}",
"array<int> v={3,1,2};try{v.sort(function(a,b){TYPE x;throw(\"x\");return a<b;});}catch{note(\"caught\");}","{TYPE a;}"}){
std::string source(body);
source.replace(source.find("TYPE"),4,type);
INFO(source);
{
LoopFixture loop;
CHECK(loop.run((classes+"void job(){thing t;"+source+"note(\"after\");}\n"
"void main(){coroutine c(job);wait(5);note(c.running?\"alive\":\"dead\");note(c.error);}").c_str())==(exits?MainEnd::exited:MainEnd::finished));
CHECK(loop.noted==(exits?"in gone ":"in gone dead the coroutine did not finish (execution state 2) "));
CHECK(loop.lines.size()==(exits?0:1));
}
{
LoopFixture loop;
CHECK(loop.run((classes+"void main(){"+source+"note(\"after\");}").c_str())==(exits?MainEnd::exited:MainEnd::aborted));
CHECK(loop.noted=="in ");
}
}
// A coroutine that is cancelled cleans up on its own context: its objects can stop the one that cancels it.
INFO(std::string(type));
LoopFixture loop;
CHECK(loop.run((classes+"void job(){"+type+" a;wait(100);}\n"
"void main(){coroutine c(job);wait(5);c.cancel();note(\"after\");}").c_str())==(exits?MainEnd::exited:MainEnd::aborted));
CHECK(loop.noted=="in ");
}
}
// The collection at the end of a destructor's own context.
LoopFixture loop;
CHECK(loop.run(
"int g_hits=0;int g_wrong=0;bool g_armed=false;bool g_hit=false;coroutine@ g_job;\n"
"class watch{watch@ me;watch(){@me=this;}~watch(){if(g_armed){g_armed=false;g_hit=true;g_hits++;abort_context();}}}\n"
"class maker{~maker(){for(int i=0;i<5;i++)watch();g_armed=true;}}\n"
"void job(){try{maker a;throw(\"x\");}catch{if(g_hit)g_wrong++;}g_armed=false;}\n"
"void main(){for(int i=0;i<200;i++){g_hit=g_armed=false;coroutine c(job);yield();yield();g_armed=false;if(g_hit==(c.error==\"\"))g_wrong++;}}")==MainEnd::finished);
CHECK(loop.number("g_hits")>0);
CHECK(loop.number("g_wrong")==0);
}

TEST_CASE("a request to stop out of the garbage collection at a yield stops the script there")
{
constexpr std::string_view source=
"bool g_hit=false;int g_hits=0;int g_late=0;\n"
"class watch{watch@ me;watch(){@me=this;}~watch(){if(!g_hit){g_hit=true;g_hits++;abort_context();}}}\n"
"void job(){for(int i=0;i<30;i++){watch();yield();if(g_hit)g_late++;}}\n";
// Which call the engine's own collection ends in depends on how much garbage there is: at main()'s yield for some of these.
bool main_stopped=false;
for(int garbage=0;garbage<30&&!main_stopped;++garbage){
CAPTURE(garbage);
LoopFixture loop;
const MainEnd end=loop.run((std::string(source)+"void main(){for(int i=0;i<"+std::to_string(garbage)+";i++)watch();coroutine c(job);while(c.running){yield();if(g_hit&&c.error==\"\")g_late++;}note(c.error);}").c_str());
CHECK(loop.number("g_hits")==1);
CHECK(loop.number("g_late")==0);
main_stopped=end==MainEnd::aborted;
}
CHECK(main_stopped);
// The collection of a coroutine that starts late runs at its own yield more often than not.
bool stopped=false;
for(int garbage=1;garbage<30&&!stopped;++garbage){
CAPTURE(garbage);
LoopFixture other;
const MainEnd end=other.run((std::string(source)+"void busy(){for(int i=0;i<"+std::to_string(garbage)+";i++)watch();while(true){yield();if(g_hit)g_late++;}}\n"
"void main(){coroutine c(busy);wait(5);g_hit=true;note(c.error);}").c_str());
CHECK(other.number("g_late")==0);
if(end!=MainEnd::finished||other.number("g_hits")==0)continue;
CHECK(other.noted=="the coroutine did not finish (execution state 2) ");
stopped=true;
}
CHECK(stopped);
}

TEST_CASE("a cancel out of a garbage collection behind a callback stops the coroutine, and the callback is not called again")
{
LoopFixture loop;
CHECK(loop.run(
"coroutine@ g_self;bool g_cancelled=false;int g_late=0;int g_stopped=0;\n"
"class watch{watch@ me;watch(){@me=this;}~watch(){g_cancelled=true;g_self.cancel();}}\n"
"bool less(const int&in a,const int&in b){if(g_cancelled)g_late++;watch();return a<b;}\n"
"void job(){array<int> v(64);for(int i=0;i<64;i++)v[i]=(i*37)%64;for(int i=0;i<20;i++)v.sort(less);}\n"
"void main(){for(int i=0;i<50;i++){g_cancelled=false;@g_self=coroutine(job);yield();yield();if(!g_cancelled)continue;if(g_self.running)g_late++;else g_stopped++;}}")==MainEnd::finished);
// The first jobs end before there is garbage to collect.
CHECK(loop.number("g_stopped")>40);
CHECK(loop.number("g_late")==0);
}

TEST_CASE("a request to stop that comes after main ended does not reach its next run")
{
for(const char* body:{"coroutine(job);yield();yield();","for(int i=0;i<30;i++)watch();"}){
INFO(std::string(body));
LoopFixture loop;
const std::string source=std::string("int g_late=0;\nclass late{~late(){g_late++;abort_main();}}\nclass watch{watch@ me;watch(){@me=this;}~watch(){if(g_ended){g_late++;abort_main();}}}\n"
"bool g_ended=false;\nvoid job(){late l;wait(100);}\nvoid main(){g_ended=false;")+body+"g_ended=true;}";
CHECK(loop.run(source.c_str())==MainEnd::finished);
const std::size_t turns=loop.host.turns.size();
for(std::size_t run=2;run<100;++run){
CAPTURE(run);
CHECK(loop.scheduler.run_main(loop.script.engine->GetModule("test")->GetFunctionByName("main"))==MainEnd::finished);
CHECK(loop.host.turns.size()==run*turns);
}
CHECK(loop.number("g_late")>0);
}
}

TEST_CASE("a main that something else stopped is reported with the state its execution ended with")
{
const auto set_up=[](zodiac::ScriptRuntime& runtime){
asIScriptEngine* const engine=runtime.host().engine();
REQUIRE(engine->RegisterGlobalFunction("void abort_context()",asFUNCTION(abort_active),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void abort_main()",asFUNCTION(+[](asIScriptGeneric* generic){
static_cast<zodiac::loop::Scheduler*>(generic->GetAuxiliary())->main_context()->Abort();
}),asCALL_GENERIC,&runtime.loop())>=0);
};
const Ran running=run_project("void main(){abort_context();}\n",1,From::source,set_up);
CHECK(running.run==1);
CHECK(running.lines==std::vector<std::string>{"main.zs: runtime error: main() did not finish (execution state 2)"});
// While main() waits: its context refuses to go on, and the engine says so as well.
const Ran waiting=run_project("void job(){abort_main();}\nvoid main(){coroutine(job);wait(1);}\n",1,From::source,set_up);
INFO(joined(waiting.lines));
CHECK(waiting.run==1);
REQUIRE_FALSE(waiting.lines.empty());
CHECK(waiting.lines.back()=="main.zs: runtime error: main() did not finish (execution state "+std::to_string(asCONTEXT_NOT_PREPARED)+")");
}

TEST_CASE("a native function that aborts as it is a coroutine's own function, and a callback that suspends")
{
LoopFixture loop;
CHECK(loop.run(
"void job(){array<int> v={2,1};try{v.sort(function(a,b){suspend_context();return a<b;});}catch{note(exception_info());}note(\"on\");}\n"
"void main(){coroutine c(abort_context);coroutine(job);wait(5);note(c.error);}")==MainEnd::finished);
CHECK(loop.noted=="the script function did not finish on the coroutine did not finish (execution state 2) ");
}

TEST_CASE("an exception a native function raises wins over its request to suspend, and an abort over both")
{
LoopFixture loop;
CHECK(loop.run(
"void first(){suspend_and_fail();note(\"never\");}\n"
"void second(){try{string s=suspend_and_fail();note(\"never\");}catch{note(exception_info());}note(\"on\");}\n"
"void third(){try{string s=abort_and_fail()+\"x\";note(\"never\");}catch{note(\"never\");}note(\"never\");}\n"
"void fourth(){string s=abort_and_fail();note(\"never\");}\n"
"funcdef string maker();\n"
"void fifth(){maker@ f=abort_and_fail;try{string s=f()+\"x\";note(\"never\");}catch{note(\"never\");}note(\"never\");}\n"
"void main(){coroutine a(first);coroutine b(second);coroutine c(third);coroutine d(fourth);coroutine e(fifth);wait(5);\n"
"note(a.error);note(b.error);note(c.error);note(d.error);note(e.error);}")==MainEnd::finished);
const std::string stopped="the coroutine did not finish (execution state 2) ";
CHECK(loop.noted=="!failed! failed on failed  "+stopped+stopped+stopped);
}

TEST_CASE("wherever a script stops, nothing it had left to run runs, nothing leaks and no crash is lost")
{
// Each body runs again and again: the first time it stops at the first call of point(), then at the second, until it comes through.
// point() is called by constructors, copies, destructors, operators and callbacks, so the stop comes in the middle of whatever the
// engine or a native function is doing there. used() is everything that must not happen any more once the script was stopped; it is a
// native function, as a script function would stop as it begins.
constexpr std::string_view prelude=
"coroutine@ g_self;int g_target=0;int g_points=0;int g_how=0;bool g_hit=false;int g_objects=0;\n"
"const string long_text=\"a text long enough to live on the heap, so that a leak or a second release shows\";\n"
"bool g_behind=false;\n"
"void stop(){g_hit=true;if(g_how==0)g_self.cancel();else if(g_how==1)abort_context();else if(g_how==5)exit(7);else throw(\"boom\");}\n"
"void point(){if(++g_points==g_target)stop();}\n"
// AngelScript ignores an exception in a destructor. The first destructor behind an exception makes the request where g_how asks for it.
"void point_in_destructor(){if(++g_points==g_target&&(g_how<2||g_how==5))stop();\n"
"if(g_hit&&g_how>2&&g_how!=5&&!g_behind){g_behind=true;if(g_how==3)g_self.cancel();else if(g_how==4)abort_context();else exit(7);}}\n"
"class thing{string name;int n=0;thing(){g_objects++;name=long_text;point();}thing(int i){g_objects++;n=i;name=long_text;point();}\n"
"thing(const thing&in o){g_objects++;name=o.name;n=o.n;point();}~thing(){g_objects--;point_in_destructor();}\n"
"thing& opAssign(const thing&in o){string s=o.name+\"\";point();name=s;n=o.n;return this;}\n"
"bool opEquals(const thing&in o)const{end e;return n==o.n;}int opCmp(const thing&in o)const{end e;return n-o.n;}\n"
"thing@ self(){end e;return this;}string text(){end e;return name;}int number(){end e;return n;}void number_as_job(){end e;}\n"
"thing opAdd(const thing&in o)const{end e;return thing(n+o.n);}}\n"
"class end{~end(){point_in_destructor();}}\n"
"class nested{~nested(){end e;string s=long_text+\"x\";}}\n"
// The engine also runs the destructor of a base class whose constructor was never reached, so this one has nothing to look at.
"class base{base(int i){end e;point();}~base(){end e;}}\n"
"class derived:base{end member;thing other;derived(){super(3);end e;}~derived(){end e;}}\n"
"thing@ handle(){end e;return thing(1);}\n"
"thing@ handle_of(string s,thing@ t){string kept=s+s;end e;return t;}\n"
"string text(){string a=long_text+\"1\";end e;string b=long_text+\"2\";return a+b;}\n"
"string text_of(string s,int n){end e;if(n==1){string t=s+\"3\";return t;}for(int i=0;i<2;i++){end f;if(i==1)return s+i;}return s;}\n"
"string direct(){end e;return text();}\n"
"array<int> numbers(){end e;array<int> v={1,2};return v;}\n"
"dictionary pairs(){end e;dictionary d={{\"a\",thing(1)},{\"b\",long_text}};return d;}\n"
"int number(){end e;return 1;}bool yes(){end e;return true;}\n"
"bool by_value(string a,thing b,int n){end e;return a!=\"\"&&b.n>=0;}\n"
"bool by_reference(const string&in a,const thing&in b,thing@ c){end e;return true;}\n"
"void give(string&out a,int&out b){end e;a=long_text;b=1;}\n"
// The parameter, or the caller's temporary object, is destroyed while the returned handle is on its way to a variable.
"thing@ exchange(thing@ a){end e;return thing(9);}\n"
"thing@ replace(const thing&in a){end e;return thing(9);}\n"
"string busy(){if(yes()&&used(1)==1)used(1);int i=0;while(used(1)==1){end e;if(++i>1)break;}return long_text+\"4\";}\n"
"string marked(){return text()+used_text();}\n"
// A native call right before the return that looks like the destructors there: no arguments, on a value of the function's own.
"string last(){return text().used_method();}\n"
"thing@ g_kept;funcdef void sizer(int);\n"
"bool less(const int&in a,const int&in b){end e;return a<b;}\n"
"bool pair_less(const string&in a,const dictionary_value&in x,const string&in b,const dictionary_value&in y){end e;string s=a+b;return a<b;}\n"
"funcdef string maker();funcdef bool nothing(int);\n"
"class counter{int opIndex(int i){end e;return i;}int get_p()property{end e;return 1;}void set_p(int v)property{end e;}}\n";
int stops=0;
for(const char* const body:{
"thing a;used(1);thing b(a);used(1);a=b;used(1);",
"{nested n;}used(1);derived d;used(1);",
"derived@ d=derived();@d=null;used(1);",
"thing@ a=handle();@a=handle();used(1);handle();used(1);handle().self().number();used(1);",
"if(yes()&&used(1)==1)used(1);bool b=used(1)==1&&yes()&&used(1)==1;",
"int n=number()+used(1)+number()*used(1);n+=used(1);",
"string s=text();used(1);s=text_of(s,1)+text_of(text(),2);used(1);s+=direct();used(1);text();used(1);",
"string s=text()+(used(1)==1?text():direct())+used(1);",
"used(handle_of(text(),handle()).number());used(handle_of(long_text,null)is null?1:0);",
"by_value(text(),thing(2),used(1));used(1);by_value(handle().text(),handle().self(),used(number()));",
"by_reference(text(),handle().self(),handle());used(1);by_reference(text()+text(),thing(1)+thing(2),null);used(1);",
"string s;int n;give(s,n);used(n);",
"int i=0;while(used(1)==1){end e;if(++i>2)break;}used(1);",
"for(int i=0;i<2&&used(1)==1;i+=used(1)){end e;thing t(i);if(i==1)continue;}used(1);",
"int i=0;do{end e;string s=text();}while(used(1)==1&&++i<2);",
"switch(number()+used(1)){case 2:{end e;}used(1);break;default:used(1);}",
"int n=yes()?used(number()):used(2);thing@ t=yes()?handle():null;used(1);",
"array<thing> v(3);used(1);v.resize(5);used(1);v.resize(1);used(1);v.clear();used(1);",
"array<thing> v={thing(3),thing(1),thing(2)};used(1);v.sort();used(1);used(v.find(thing(2)));used(v.contains(v[0])?1:0);",
"array<thing> v(2);array<thing> w=v;used(1);v.insert_last(thing(4));used(1);w=v;used(1);v[0]=w[1];used(1);v.insert_at(0,w[0]);used(1);bool b=v==w;used(1);",
"array<thing@> v={thing(1),handle(),null};used(1);@v[0]=null;used(1);v.remove_at(1);used(1);v.resize(0);used(1);",
"array<array<thing>> v(2);v[0].resize(2);used(1);v[1]=v[0];used(1);",
"array<int> v={number(),used(1),number()};v.sort(less);used(1);v=numbers();used(1);used(numbers()[1]);",
"dictionary d=pairs();used(1);d.set(\"c\",thing(5));used(1);d[\"d\"]=thing(6);used(1);dictionary@ e=d.clone();used(1);d.sort(pair_less);used(1);",
"dictionary d={{\"a\",handle()},{text(),used(1)}};d.remove(\"a\");used(1);d.clear();used(1);",
"dictionary d;d.set(\"t\",thing(1));thing t;d.get(\"t\",t);used(1);d=pairs();used(1);thing@ h=cast<thing>(d[\"a\"]);used(1);",
"maker@ m=text;string s=m();used(1);@m=maker(handle().text);used(1);s=m()+used(1);@m=null;used(1);",
"nothing@ f=function(n){end e;return n==1;};used(f(1)&&used(1)==1?1:0);",
"coroutine_function@ f=coroutine_function(thing(1).number_as_job);f();used(1);",
"counter c;c.p=c[1]+used(1);used(c.p);c.p+=used(1);",
"if(exchange(handle())!is null&&used(1)==1)used(1);if(replace(thing(1))!is null&&used(1)==1)used(1);exchange(thing(1)).number();used(1);",
"string s=busy()+marked();used(1);",
"string s=last();used(1);",
"array<thing> v;sizer@ f=sizer(v.resize);int i=0;while(used(1)==1&&i<3){i++;f(i);}used(1);",
"used(exchange(handle()).n);thing@ t=handle();thing@ u=handle();used((@t=u).n);@g_kept=handle();used((@g_kept=u).n);",
"@g_kept=handle();used(1);bool b=(@g_kept=null)is null&&used(1)==1;thing@ t=handle();b=(@t=null)is null&&used(1)==1;used(1);",
"thing a=thing(1)+thing(2)+thing(3);used(1);string s=(thing(1)+thing(2)).text();used(1);",
"try{end e;thing t;string s=text();used(1);throw(\"inner\");}catch{used(1);thing t;string s=text();}used(1);",
"try{try{end e;throw(text());}catch{end e;used(1);throw(\"again\");}}catch{used(1);}used(1);",
"for(int i=0;i<2;i++){try{end e;array<int> none;none[number()]=1;}catch{end e;continue;}used(1);}used(1);",
"try{array<int> v={2,1,3};v.sort(function(a,b){end e;thing t;throw(\"inner\");return a<b;});}catch{used(1);}used(1);",
"yield();{nested n;}yield();thing t;yield();used(1);",
"coroutine c(function(){end e;used(1);yield();used(1);});yield();c.cancel();used(1);",
}){
INFO(std::string(body));
// One engine for all of them, so a request that outlived its context would show in the next run.
LoopFixture loop;
std::string source(prelude);
source.append("void job(){string first=long_text+\"0\";thing one;").append(body).append("used(1);}\n"
"void main(){g_points=0;g_hit=g_behind=false;@g_self=coroutine(job);for(int i=0;i<8;i++)yield();@g_kept=null;collect();note(g_self.running?\"alive\":g_self.error);}\n"
"void forget(){@g_kept=null;collect();}\n");
MainEnd end=loop.run(source.c_str());
REQUIRE(end==MainEnd::finished);
asIScriptFunction* const forget=loop.script.engine->GetModule("test")->GetFunctionByName("forget");
asIScriptFunction* const main_function=loop.script.engine->GetModule("test")->GetFunctionByName("main");
const bool* const hit=static_cast<const bool*>(loop.variable("g_hit"));
const bool* const behind=static_cast<const bool*>(loop.variable("g_behind"));
// Whether nothing in the body catches the exception or takes it to a second coroutine.
const bool uncaught=!std::string_view(body).contains("try")&&!std::string_view(body).contains("coroutine c(");
// 0 and 1: cancel and abort; 2: an exception; 3 and 4: an exception, and the first destructor behind it cancels or aborts; 5 and 6: as
// 1 and 4 with exit().
for(int how=0;how<7;++how){
// A script may go on after an exception, in a catch block, but not after a request to stop.
loop.stopped=how<2||how==5?hit:how==2?nullptr:behind;
for(int target=1;;++target){
CAPTURE(how);
CAPTURE(target);
loop.set_number("g_how",how);
loop.set_number("g_target",target);
loop.noted.clear();
loop.lines.clear();
end=loop.scheduler.run_main(main_function);
++stops;
if(how>=5){
// Nothing of main() runs after an exit(), so it has noted nothing, and what the script still holds goes here.
const bool exited=how==5?*hit:*behind;
CHECK(end==(exited?MainEnd::exited:MainEnd::finished));
if(exited){
CHECK(loop.scheduler.exit_code()==7);
CHECK(loop.used_late==0);
CHECK(loop.lines.empty());
if(how==5)CHECK(loop.noted=="");
else if(uncaught)CHECK((loop.noted=="!boom! "||loop.noted=="!An exception occurred in a nested call! "));
loop.stopped=nullptr;
REQUIRE(loop.scheduler.run_main(forget)==MainEnd::finished);
loop.stopped=how==5?hit:behind;
CHECK(loop.number("g_objects")==0);
continue;
}
}
if((how>1&&how!=5)&&uncaught&&*hit)CHECK((loop.noted.starts_with("!boom! ")||loop.noted.starts_with("!An exception occurred in a nested call! ")));
// A destructor main()'s own garbage collection runs aborts main().
if((how==1||how==4)&&end==MainEnd::aborted)continue;
REQUIRE(end==MainEnd::finished);
CHECK(loop.used_late==0);
CHECK(loop.number("g_objects")==0);
CHECK(loop.noted!="alive ");
if(how==0){
CHECK(loop.noted==" ");
CHECK(loop.lines.empty());
}
if(how==1||how==4)CHECK(loop.lines.size()<=1);
if(how>1&&how!=5&&uncaught){
const bool named=loop.noted=="!boom! boom "||loop.noted=="!An exception occurred in a nested call! An exception occurred in a nested call ";
CHECK((*hit?named:loop.noted==" "));
}
if(!*hit&&loop.number("g_points")<target)break;
}
}
}
CHECK(stops>1000);
}

TEST_CASE("a coroutine is cancelled from a callback of another one")
{
LoopFixture loop;
CHECK(loop.run(
"coroutine@ g_other;\n"
"class thing{~thing(){note(\"gone\");}}\n"
"bool less(const int&in a,const int&in b){g_other.cancel();return a<b;}\n"
"void job(){thing t;wait(100);note(\"never\");}\n"
"int main(){@g_other=coroutine(job);wait(1);array<int> v={3,1,2};v.sort(less);return v[0]*100+v[1]*10+v[2];}")==MainEnd::finished);
CHECK(loop.returned()==123);
CHECK(loop.noted=="gone ");
}

TEST_CASE("a destructor that waits raises the callback text and the cleanup finishes")
{
const std::string callback="wait() cannot be used inside a callback called by native code";
for(const char* end:{"wait(100);","return;","throw(\"stop\");","g_self.cancel();"}){
CAPTURE(end);
LoopFixture loop;
CHECK(loop.run((std::string(
"string g_text;coroutine@ g_self;\n"
"class thing{~thing(){note(\"gone\");}}\n"
"class waiter{thing inside;~waiter(){try{wait(5);}catch{g_text=exception_info();}wait(5);note(\"never\");}}\n"
"void job(){thing one;waiter w;thing two;")+end+"}\n"
"void main(){@g_self=coroutine(job);wait(1);g_self.cancel();wait(1);}").c_str())==MainEnd::finished);
CHECK(loop.text("g_text")==callback);
std::string gone=loop.noted;
if(gone.starts_with("!stop! "))gone.erase(0,7);
CHECK(gone=="gone gone gone ");
CHECK(loop.host.sleeps.size()==2);
}
}

TEST_CASE("destructors run by a cleanup may cancel, start and throw")
{
LoopFixture loop;
CHECK(loop.run(
"coroutine@ g_a;coroutine@ g_b;coroutine@ g_c;\n"
// Each one's cleanup cancels the next one, itself and the one whose cleanup is going on.
"class chain{coroutine@ next;string name;chain(const string&in n,coroutine@ c){name=n;@next=c;}\n"
"~chain(){note(\"~\"+name);if(next !is null)next.cancel();g_a.cancel();g_b.cancel();note(name);coroutine(born);throw(\"ignored\");}}\n"
"void born(){note(\"born\");}\n"
"void a(){chain x(\"a\",g_b);wait(100);note(\"never\");}\n"
"void b(){chain x(\"b\",g_c);wait(100);note(\"never\");}\n"
"void c(){chain x(\"c\",null);wait(100);note(\"never\");}\n"
"void main(){@g_a=coroutine(a);@g_b=coroutine(b);@g_c=coroutine(c);wait(1);g_a.cancel();note(\"/\");wait(200);\n"
"note(g_a.running||g_b.running||g_c.running?\"alive\":\"dead\");}")==MainEnd::finished);
// One cleanup after the other, all before the first cancel returns.
CHECK(loop.noted=="~a a ~b b ~c c / born born born dead ");
CHECK(loop.lines.empty());
}

TEST_CASE("a chain of 1000 coroutines, each cancelled by a destructor of the one before, is cleaned up whole")
{
// Cleaned up inside each other, they would stop at the engine's limit of nested calls, and it would leave out destructors.
LoopFixture loop;
CHECK(loop.run(
"array<coroutine@> g_jobs;int g_gone=0;\n"
"class link{int next;link(int n){next=n;}~link(){g_gone++;if(next<int(g_jobs.length()))g_jobs[next].cancel();}}\n"
"void job(dictionary@ args){link l(int(args[\"next\"]));wait(1000);note(\"never\");}\n"
"int main(){for(int i=0;i<1000;i++)g_jobs.insert_last(coroutine(job,dictionary={{\"next\",i+1}}));wait(1);g_jobs[0].cancel();\n"
"int ended=0;for(int i=0;i<1000;i++)if(!g_jobs[i].running)ended++;return ended==g_gone?ended:-1;}")==MainEnd::finished);
CHECK(loop.returned()==1000);
CHECK(loop.noted=="");
}

TEST_CASE("running is already false and the error set while an ended coroutine is cleaned up")
{
LoopFixture loop;
CHECK(loop.run(
"coroutine@ g_job;\n"
"class seer{~seer(){note(g_job.running?\"alive\":\"dead\");note(g_job.error);}}\n"
"void job(){seer s;throw(\"why\");}\n"
"void main(){@g_job=coroutine(job);wait(1);}")==MainEnd::finished);
CHECK(loop.noted=="!why! dead why ");
}

TEST_CASE("a coroutine's last handle may go inside its own cancel")
{
LoopFixture loop;
CHECK(loop.run(
"coroutine@ g_job;\n"
"class dropper{~dropper(){@g_job=null;note(\"dropped\");}}\n"
"void job(){dropper d;wait(100);}\n"
"void main(){@g_job=coroutine(job);wait(1);g_job.cancel();note(g_job is null?\"null\":\"kept\");wait(1);}")==MainEnd::finished);
CHECK(loop.noted=="dropped null ");
}

TEST_CASE("ended and waiting coroutines are told apart at the last moment of the clock")
{
LoopFixture loop;
loop.host.clock_us=std::numeric_limits<std::int64_t>::max()-2000;
CHECK(loop.run("void brief(){}\nvoid job(){wait(5);note(\"job\");}\nvoid main(){coroutine(brief);coroutine(job);coroutine(job);wait(5);note(\"main\");yield();}")==MainEnd::finished);
CHECK(loop.noted=="main job job ");
}

TEST_CASE("dropping the last handle does not stop the job")
{
LoopFixture loop;
CHECK(loop.run("void job(){wait(1);note(\"one\");wait(1);note(\"two\");}\nvoid main(){{coroutine c(job);}coroutine(job);wait(5);}")==MainEnd::finished);
CHECK(loop.noted=="one one two two ");
}

TEST_CASE("an ended coroutine gives up its stack and function, whatever cycle runs through them")
{
LoopFixture loop;
const asUINT before=loop.collected_objects();
CHECK(loop.run(
"int g_alive=0;\n"
// The object holds its coroutine, whose function and stack hold the object; the dictionary holds its own coroutine.
"class door{coroutine@ job;coroutine@ other;string end;door(const string&in e){g_alive++;end=e;@job=coroutine(coroutine_function(open));}~door(){g_alive--;}\n"
"void open(){door@ me=this;dictionary args;@args[\"me\"]=me;@other=coroutine(coroutine_args_function(walk),args);@args[\"job\"]=other;wait(2);if(end==\"throw\")throw(end);if(end==\"wait\")wait(1000);}\n"
"void walk(dictionary@ args){door@ me=this;wait(1);}}\n"
"int main(){for(int i=0;i<10;i++){door(\"return\");door(\"throw\");door(\"wait\");}wait(10);collect();return g_alive;}")==MainEnd::finished);
// The ten that still wait are alive, and cancelled at the end.
CHECK(loop.returned()==10);
loop.scheduler.release();
CHECK(loop.collected_objects()==before);
CHECK(loop.number("g_alive")==0);
}

TEST_CASE("starting a coroutine in a global initializer raises the before-main text")
{
for(const std::string start:{"coroutine(job)","coroutine(job_with,dictionary())"}){
CAPTURE(start);
const Ran ran=run_project("void job(){}void job_with(dictionary@ args){}\ncoroutine@ g_job="+start+";\nvoid main(){}\n");
INFO(joined(ran.lines));
CHECK(ran.build==1);
REQUIRE(ran.lines.size()==2);
CHECK(ran.lines[0]=="main.zs:2:12: error: Failed to initialize global variable 'g_job'");
CHECK(ran.lines[1]=="main.zs:2: runtime error: coroutine() cannot be used before main() starts");
}
// Again when the runtime builds a second time, after a run.
const Ran ran=run_project("string g_text=early();\nstring early(){try{coroutine(job);}catch{return exception_info();}return \"started\";}\nvoid job(){}\nint main(){coroutine(job);wait(1);return g_text==\"coroutine() cannot be used before main() starts\"?7:3;}\n",2);
INFO(joined(ran.lines));
CHECK(ran.run==7);
CHECK(ran.lines.empty());
}

TEST_CASE("starting a coroutine once main has ended raises an exception, and nothing runs")
{
LoopFixture loop;
CHECK(loop.run(
"class starter{~starter(){try{coroutine(job);note(\"never\");}catch{note(exception_info());}}}\n"
"starter@ g_kept=starter();\n"
"void job(){note(\"never\");}\n"
"void waiting(){starter s;wait(100);}\n"
"void main(){coroutine(waiting);wait(1);note(\"end\");}")==MainEnd::finished);
CHECK(loop.noted=="end coroutine() cannot be used after main() has ended ");
loop.scheduler.release();
loop.script.engine->DiscardModule("test");
CHECK(loop.noted=="end coroutine() cannot be used after main() has ended coroutine() cannot be used after main() has ended ");
}

TEST_CASE("when main ends or exits, the other coroutines are cancelled in the order they were started")
{
for(const std::string end:{"return;","throw(\"stop\");","abort_context();","exit(3);"}){
CAPTURE(end);
LoopFixture loop;
const MainEnd ended=loop.run((
"class thing{string name;thing(const string&in n){name=n;}~thing(){note(\"~\"+name);}}\n"
"void job(dictionary@ args){thing t(string(args[\"name\"]));wait(5);note(\"never\");}\n"
"void unstarted(){note(\"never\");}\n"
// Both jobs are due in the turn main ends in.
"void main(){coroutine(job,dictionary={{\"name\",\"a\"}});coroutine(job,dictionary={{\"name\",\"b\"}});wait(5);coroutine(unstarted);note(\"end\");"+end+"}").c_str());
CHECK(ended==(end=="return;"?MainEnd::finished:end=="abort_context();"?MainEnd::aborted:end=="exit(3);"?MainEnd::exited:MainEnd::exception));
// An exception of main's is reported before anything is cleaned up.
CHECK(loop.noted==(end=="throw(\"stop\");"?"end !stop! ~a ~b ":"end ~a ~b "));
}
}

TEST_CASE("exit ends the game from main, from a nested function and from a coroutine")
{
for(const std::string script:{
"int main(){exit(3);return 4;}",
"void deeper(int n){if(n==0)exit(3);deeper(n-1);}int main(){deeper(20);return 4;}",
"void job(){wait(1);exit(3);}int main(){coroutine(job);while(true)wait(1);return 4;}",
// After a wait of main()'s that is still going on, and before main() has waited at all.
"void job(){exit(3);}int main(){coroutine(job);wait(100000);return 4;}",
"funcdef void ender(int);int main(){ender@ f=exit;f(3);return 4;}"}){
for(const From from:{From::source,From::bytecode,From::stripped}){
CAPTURE(script);
const Ran ran=run_project(script,1,from);
INFO(joined(ran.lines));
CHECK(ran.build==0);
CHECK(ran.run==3);
CHECK(ran.lines.empty());
}
}
// The code is handed on as it is: exit_code_of checks it, as it does main()'s value.
const std::pair<const char*,int> codes[]={{"exit();",0},{"exit(0);",0},{"exit(255);",255},{"exit(300);",300},{"exit(-1);",-1}};
for(const auto& [call,code]:codes){
const std::string script=std::string("int main(){")+call+"return 4;}";
CAPTURE(script);
const Ran ran=run_project(script);
CHECK(ran.run==code);
CHECK(ran.lines.empty());
}
}

TEST_CASE("exit stops the game at the call wherever it is made, and only destructors run after it")
{
struct Case{
std::string body;
std::string expected;
};
const std::string once="in ";
for(const Case& one:{
Case{"end();",once},
Case{"deeper(50);",once},
Case{"ender_function@ f=exit;note(\"in\");g_in=true;f(3);",once},
Case{"note(said(\"round\")&&gives()==1?\"late\":\"late\");","round in "},
Case{"while(said(\"round\")){ender e;}","round in "},
// No try catches it, around the call or deeper, and none begins its catch block.
Case{"try{deeper(3);}catch{note(\"caught\");}",once},
Case{"try{throw(\"x\");}catch{deeper(1);}",once},
Case{"try{try{end();}catch{note(\"caught\");}}catch{note(\"caught\");}",once},
// Functions native code calls, one inside the other, and what they leave to be destroyed.
Case{"array<int> v={3,1,2};v.sort(less);",once},
Case{"array<int> v={3,1,2};try{v.sort(less);}catch{note(\"caught\");}",once},
Case{"array<int> v={3,1,2};v.sort(less_deep);",once},
Case{"array<int> v={3,1,2};v.sort(less_late);",once},
Case{"dictionary d={{\"a\",1},{\"b\",2}};d.sort(pair_less);",once},
Case{"maker m;",once},
Case{"array<maker> v(3);",once},
Case{"array<same> v(3);v.find(same());",once},
Case{"array<same> v(3);array<same> w(3);w=v;",once},
Case{"array<deep> v(3);",once},
// Destructors: at the end of a scope, of a function, of a handle, of an array, of a base class, and out of the garbage collection.
Case{"{ender e;}",once},
Case{"{nested n;}",once},
Case{"scope();",once},
Case{"ender@ e=ender();@e=null;",once},
Case{"{array<ender> v(3);}","in in in "},
Case{"{derived d;}","in base "},
Case{"knot();collect();",once},
// The last destructor of an early return, a break and a continue: what they destroyed before it does not go again.
Case{"early();","round more in "},
Case{"while(true){ender e;thing b(\"more\");string s=b.s+b.s;if(said(\"round\"))break;note(\"late\");}","round more in "},
Case{"while(true){ender e;thing b(\"more\");string s=b.s+b.s;if(said(\"round\"))continue;note(\"late\");}","round more in "},
Case{"@g_waiting=coroutine(waiting);wait(1);while(true){canceller c;thing b(\"more\");if(said(\"round\"))break;}","round more in kept "},
// While the stack is unwound to a catch block: on a context of its own, also two and three deep and inside a callback.
Case{"try{ender e;throw(\"x\");}catch{note(\"caught\");}",once},
Case{"try{nested n;throw(\"x\");}catch{note(\"caught\");}",once},
Case{"try{crashing c;throw(\"x\");}catch{note(\"caught\");}",once},
Case{"try{array<ender> v(2);throw(\"x\");}catch{note(\"caught\");}","in in "},
Case{"array<int> v={3,1,2};try{v.sort(function(a,b){nested n;throw(\"x\");return a<b;});}catch{note(\"caught\");}",once},
// While another coroutine is cancelled, by this one or by a destructor of a third, which finishes first: the one it cancels is cleaned
// up behind it. The other objects of the cancelled one still go.
Case{"coroutine c(waiting);wait(1);c.cancel();","in kept "},
Case{"@g_waiting=coroutine(waiting);wait(1);{canceller c;}","in kept "},
Case{"@g_waiting=coroutine(waiting);coroutine c(cancelling);wait(1);c.cancel();","still in kept "},
// On a context native code made for itself, whose end it does not look at.
Case{"run_alone(end);",once}}){
for(const bool in_main:{false,true}){
CAPTURE(one.body);
CAPTURE(in_main);
LoopFixture loop;
REQUIRE(loop.script.engine->RegisterGlobalFunction("void run_alone(coroutine_function@ function)",asFUNCTION(+[](asIScriptFunction* function){
asIScriptContext* const context=function->GetEngine()->CreateContext();
CHECK(context->Prepare(function)>=0);
CHECK(context->Execute()==asEXECUTION_ABORTED);
context->Release();
function->Release();
}),asCALL_CDECL)>=0);
CHECK(loop.run((std::string(
"bool g_in=false;coroutine@ g_waiting;funcdef void ender_function(int);\n"
"void end(){note(\"in\");g_in=true;exit(3);note(\"still\");}\n"
"int gives(){end();return 1;}\n"
"void deeper(int n){if(n==0)end();deeper(n-1);note(\"still\");}\n"
"class thing{string s;thing(const string&in n){s=n;}~thing(){note(s);}}\n"
"class ender{~ender(){end();note(\"still\");}}\n"
"class nested{~nested(){ender e;}}\n"
"class crashing{~crashing(){nested n;throw(\"ignored\");}}\n"
"class base{~base(){note(\"base\");}}class derived:base{~derived(){end();}}\n"
"class knot{knot@ me;knot(){@me=this;}~knot(){end();}}\n"
"class canceller{~canceller(){g_waiting.cancel();note(\"still\");}}\n"
"class maker{maker(){end();}}class deep{deep(){array<maker> v(2);note(\"still\");}}\n"
"class same{bool opEquals(const same&in o)const{end();return false;}same& opAssign(const same&in o){end();return this;}}\n"
"bool less(const int&in a,const int&in b){end();return a<b;}\n"
"bool less_deep(const int&in a,const int&in b){array<int> v={2,1};try{v.sort(less);}catch{note(\"caught\");}note(\"still\");return a<b;}\n"
"bool less_late(const int&in a,const int&in b){ender e;return a<b;}\n"
"bool pair_less(const string&in a,const dictionary_value&in x,const string&in b,const dictionary_value&in y){end();return a<b;}\n"
"void scope(){ender e;}\n"
"void early(){ender e;thing b(\"more\");string s=b.s+b.s;if(said(\"round\"))return;note(\"late\");}\n"
"void waiting(){ender e;thing t(\"kept\");wait(100);note(\"late\");}\n"
"void cancelling(){canceller c;wait(100);note(\"late\");}\n"
"void job(){thing t(\"gone\");")+one.body+"note(\"after\");}\n"
// Its turn comes right after the job's.
"void other(){while(true){if(g_in)note(\"turn\");wait(1);}}\n"
+(in_main?"void main(){coroutine(other);yield();job();note(\"after\");}":"void main(){coroutine(job);coroutine(other);while(true){wait(1);if(g_in)note(\"turn\");}}")).c_str())==MainEnd::exited);
CHECK(loop.scheduler.exit_code()==3);
loop.scheduler.release();
CHECK(loop.noted==one.expected+"gone ");
CHECK(loop.lines.empty());
CHECK(loop.host.turns.size()==loop.host.turn_starts.size());
}
}
}

TEST_CASE("exit ends the game when nothing runs below it: while an ended coroutine is cleaned up")
{
// Its objects go when it is no longer executing, so there is nothing left the call could stop but its own destructor.
for(const std::string body:{"ender e;throw(\"x\");","array<ender> v(1);array<int> none;none[1]=1;"}){
CAPTURE(body);
LoopFixture loop;
CHECK(loop.run((
"class ender{~ender(){note(\"in\");exit(4);note(\"still\");}}\n"
"class thing{~thing(){note(\"gone\");}}\n"
"void job(){thing t;"+body+"}void other(){note(\"turn\");}\n"
"void main(){thing t;coroutine(job);coroutine(other);wait(100);note(\"late\");}").c_str())==MainEnd::exited);
CHECK(loop.scheduler.exit_code()==4);
CHECK(loop.host.sleeps.empty());
loop.scheduler.release();
// The crash is told all the same.
CHECK(loop.noted==(body.starts_with("ender")?std::string("!x! "):std::string("!index out of range! "))+"gone in gone ");
}
}

TEST_CASE("exit out of the garbage collection ends the game, but not one whose main has returned or crashed")
{
// The engine collects garbage right after an execution stopped, at the end of a coroutine, a callback or main() and at every wait.
constexpr std::string_view prelude=
"bool g_armed=false;bool g_hit=false;int g_late=0;int g_hits=0;\n"
"class watch{watch@ me;watch(){@me=this;}~watch(){if(g_armed&&!g_hit){g_hit=true;g_hits++;exit(9);g_late++;}}}\n"
"bool less(const int&in a,const int&in b){if(g_hit)g_late++;watch();return a<b;}\n"
"void job(){for(int i=0;i<4;i++)watch();}\n"
"void other(){while(true){if(g_hit)g_late++;yield();}}\n";
for(const std::string body:{"while(true){watch();yield();if(g_hit)g_late++;}","while(true){coroutine(job);yield();if(g_hit)g_late++;}",
"array<int> v={3,1,2};while(true){v.sort(less);if(g_hit)g_late++;}"}){
CAPTURE(body);
LoopFixture loop;
CHECK(loop.run((std::string(prelude)+"void main(){coroutine(other);yield();g_armed=true;"+body+"}").c_str())==MainEnd::exited);
CHECK(loop.scheduler.exit_code()==9);
CHECK(loop.number("g_hits")==1);
CHECK(loop.number("g_late")==0);
}
// main() ended first: its value and its crash stand.
for(const bool crash:{false,true}){
CAPTURE(crash);
LoopFixture loop;
MainEnd end=loop.run((std::string(prelude)+"int main(){g_armed=g_hit=false;for(int i=0;i<30;i++)watch();g_armed=true;"+(crash?"throw(\"crash\");":"")+"return 5;}").c_str());
for(int i=0;i<100;++i){
CHECK(end==(crash?MainEnd::exception:MainEnd::finished));
if(!crash)CHECK(loop.returned()==5);
end=loop.scheduler.run_main(loop.script.engine->GetModule("test")->GetFunctionByName("main"));
}
CHECK(loop.number("g_hits")>0);
CHECK(loop.number("g_late")==0);
}
}

TEST_CASE("the first exit decides the code, and a later one only stops the destructor that calls it")
{
LoopFixture loop;
CHECK(loop.run(
"class later{int code;later(int c){code=c;}~later(){note(\"in\");exit(code);note(\"still\");}}\n"
"class thing{~thing(){note(\"gone\");}}\n"
"later@ g_kept=later(8);\n"
// In the coroutine that exits, in another one, in main() and in a global variable.
"void job(){thing t;later l(5);exit(3);}\n"
"void other(){thing t;later l(6);wait(100);}\n"
"void main(){thing t;later l(7);coroutine(other);coroutine(job);wait(100);note(\"late\");}")==MainEnd::exited);
CHECK(loop.scheduler.exit_code()==3);
CHECK(loop.noted=="gone in gone in ");
loop.scheduler.release();
loop.script.engine->DiscardModule("test");
CHECK(loop.noted=="gone in gone in gone in in ");
CHECK(loop.scheduler.exit_code()==3);
// Two objects of one function, as it returns.
LoopFixture twice;
CHECK(twice.run("class later{int code;later(int c){code=c;}~later(){note(\"\"+code);exit(code);}}\nvoid main(){later a(5);later b(6);}")==MainEnd::exited);
CHECK(twice.scheduler.exit_code()==6);
twice.scheduler.release();
CHECK(twice.noted=="6 5 ");
CHECK(twice.scheduler.exit_code()==6);
}

TEST_CASE("exit in a destructor at the end of a game changes nothing")
{
// main() returned: its value is the code, however its clean-up ends.
const std::string classes="class ender{~ender(){exit(9);example++;}}int example=0;ender@ g_kept=ender();\nvoid waiting(){ender e;wait(100);}\n";
const Ran returned=run_project(classes+"int main(){coroutine(waiting);wait(1);return 5;}\n");
CHECK(returned.run==5);
CHECK(returned.lines.empty());
// An object of main()'s own goes before main() has returned.
const Ran local=run_project(classes+"int main(){ender e;return 5;}\n");
CHECK(local.run==9);
CHECK(local.lines.empty());
// Until then a coroutine can be started too, but it never gets a turn.
LoopFixture loop;
CHECK(loop.run("void job(){note(\"turn\");}\nclass starter{~starter(){coroutine c(job);note(c.running?\"started\":\"refused\");}}\nint main(){starter s;return 5;}")==MainEnd::finished);
CHECK(loop.returned()==5);
CHECK(loop.noted=="started ");
}

TEST_CASE("an exit in the clean-up behind a crash never hides the crash")
{
const std::string classes=
"class ender{~ender(){exit(0);}}\n"
"bool less(const int&in a,const int&in b){ender e;throw(\"crash\");return a<b;}\n"
"void sorting(){array<int> v={2,1};v.sort(less);}\nvoid plain(){ender e;throw(\"crash\");}\nvoid waiting(){ender e;wait(100);}\n";
// main()'s crash ends the game with 1, whether the exit comes while main() still runs, as its stack goes or as a coroutine goes.
for(const std::string body:{"sorting();","plain();","coroutine(waiting);wait(1);throw(\"crash\");"}){
CAPTURE(body);
const Ran ran=run_project(classes+"void main(){"+body+"}\n");
INFO(joined(ran.lines));
CHECK(ran.run==1);
REQUIRE_FALSE(ran.lines.empty());
CHECK(ran.lines[0].ends_with(": runtime error: crash"));
CHECK(std::ranges::count_if(ran.lines,[](const std::string& line){return line.contains("runtime error");})==1);
}
// A coroutine's crash does not end the game, so the exit behind it does, with its own code.
for(const std::string job:{"sorting","plain"}){
CAPTURE(job);
const Ran ran=run_project(classes+"int main(){coroutine("+job+");wait(100000);return 5;}\n");
INFO(joined(ran.lines));
CHECK(ran.run==0);
REQUIRE_FALSE(ran.lines.empty());
CHECK(ran.lines[0].ends_with(": runtime error: crash"));
}
}

TEST_CASE("a crash on a context native code made for itself is kept when it is passed on, whatever its clean-up asks for")
{
for(const std::string request:{"exit(0);","g_self.cancel();","abort_context();"}){
// The destructor behind the crash makes the request itself, or in a call on a context of its own again.
for(const std::string ender:{"class ender{~ender(){note(\"in\");request();}}\n","class inner{~inner(){note(\"in\");request();}}class ender{~ender(){run_drop(late);}}\nvoid late(){inner i;}\n"}){
struct Case{
std::string body;
bool crashes;
};
for(const Case& one:{
Case{"run_pass(crash);",true},
Case{"run_early(crash);",true},
Case{"run_pass(function(){run_pass(crash);note(\"after\");});",true},
Case{"run_pass(function(){array<int> v={2,1};v.sort(function(a,b){run_pass(crash);return a<b;});note(\"after\");});",true},
Case{"array<int> v={2,1};v.sort(function(a,b){run_pass(crash);return a<b;});",true},
// Nobody passes the crash on, or it is caught on the way: then only the request is left.
Case{"run_drop(crash);",false},
Case{"try{run_pass(crash);}catch{note(\"after\");}",false}}){
for(const bool in_main:{true,false}){
if(in_main&&request.starts_with("g_self"))continue;
// It stops only the context it is called on, and run_drop tells nobody.
if(request.starts_with("abort")&&ender.contains("run_drop"))continue;
CAPTURE(request);
CAPTURE(ender);
CAPTURE(one.body);
CAPTURE(in_main);
LoopFixture loop;
REQUIRE(loop.script.engine->RegisterGlobalFunction("void run_pass(coroutine_function@ function)",asFUNCTION(run_apart<Pass::after>),asCALL_CDECL)>=0);
REQUIRE(loop.script.engine->RegisterGlobalFunction("void run_early(coroutine_function@ function)",asFUNCTION(run_apart<Pass::before>),asCALL_CDECL)>=0);
REQUIRE(loop.script.engine->RegisterGlobalFunction("void run_drop(coroutine_function@ function)",asFUNCTION(run_apart<Pass::never>),asCALL_CDECL)>=0);
const bool exits=request.starts_with("exit");
const MainEnd end=loop.run(("coroutine@ g_self;\n"+ender+"void request(){"+request+"}\nvoid crash(){ender e;throw(\"crash\");}\n"
"void job(){"+one.body+"note(\"after\");}\n"+(in_main?"void main(){job();note(\"after\");}":"void main(){@g_self=coroutine(job);wait(5);}")).c_str());
CHECK(loop.noted==(one.crashes?"in !crash! ":"in "));
if(in_main)CHECK(end==(one.crashes?MainEnd::exception:exits?MainEnd::exited:MainEnd::aborted));
else CHECK(end==(exits?MainEnd::exited:MainEnd::finished));
}
}
}
}
}

TEST_CASE("an exception native code raises because an exit stopped its call does not come before that exit")
{
for(const std::string body:{
// The crash the exit comes behind would have been caught.
"try{crash();}catch{note(\"after\");}",
// That crash ended on a context further up and reached nobody; the one below was going to be caught.
"try{outer();}catch{note(\"after\");}",
// No crash at all: the call is aborted, and the exit comes as the engine unwinds the function around the one that was stopped.
"stopped();"}){
for(const bool in_main:{true,false}){
CAPTURE(body);
CAPTURE(in_main);
LoopFixture loop;
REQUIRE(loop.script.engine->RegisterGlobalFunction("void run_or_fail(coroutine_function@ function)",asFUNCTION(run_or_fail),asCALL_CDECL)>=0);
REQUIRE(loop.script.engine->RegisterGlobalFunction("void run_drop(coroutine_function@ function)",asFUNCTION(run_apart<Pass::never>),asCALL_CDECL)>=0);
const MainEnd end=loop.run(("class ender{~ender(){note(\"in\");exit(0);}}\nvoid crash(){ender e;throw(\"crash\");}\n"
"class dropper{~dropper(){run_drop(crash);}}\nvoid outer(){dropper d;throw(\"outer\");}\n"
"void stop(){abort_context();}\nvoid stopped(){ender e;stop();}\n"
"void job(){run_or_fail(function(){"+body+"});note(\"after\");}\n"+(in_main?"void main(){job();note(\"after\");}":"void main(){coroutine(job);wait(5);note(\"after\");}")).c_str());
CHECK(end==MainEnd::exited);
CHECK(loop.noted=="in ");
}
}
}

TEST_CASE("exit in a global initializer raises the before-main text")
{
const Ran ran=run_project("int early(){exit(3);return 1;}\nint g_code=early();\nvoid main(){}\n");
INFO(joined(ran.lines));
CHECK(ran.build==1);
REQUIRE(ran.lines.size()==2);
CHECK(ran.lines[0]=="main.zs:2:5: error: Failed to initialize global variable 'g_code'");
CHECK(ran.lines[1]=="main.zs:1: runtime error: exit() cannot be used before main() starts");
// It can be caught there, and again when the runtime builds after a game that exited.
const Ran twice=run_project("string g_text=early();\nstring early(){try{exit(3);}catch{return exception_info();}return \"exited\";}\nint main(){exit(g_text==\"exit() cannot be used before main() starts\"?7:3);return 1;}\n",2);
INFO(joined(twice.lines));
CHECK(twice.run==7);
CHECK(twice.lines.empty());
}

TEST_CASE("after an exit no coroutine can be started and nothing can wait")
{
LoopFixture loop;
CHECK(loop.run(
"class starter{~starter(){try{coroutine(job);note(\"never\");}catch{note(exception_info());}try{wait(5);note(\"never\");}catch{note(exception_info());}}}\n"
"void job(){note(\"never\");}\n"
// In the stack of the coroutine that exits, and of one that goes later.
"void ending(){starter s;exit(3);}void waiting(){starter s;wait(100);}\n"
"void main(){coroutine(waiting);coroutine(ending);wait(100);}")==MainEnd::exited);
const std::string texts="coroutine() cannot be used after main() has ended wait() cannot be used inside a callback called by native code ";
CHECK(loop.noted==texts+texts);
CHECK(loop.host.sleeps.empty());
}

TEST_CASE("a script runs again after an exit, whatever main was doing")
{
LoopFixture loop;
const std::string source=
"int g_run=0;int g_alive=0;class thing{thing(){g_alive++;}~thing(){g_alive--;}}\n"
"void ending(){thing t;yield();exit(g_run);}\n"
"int main(){thing t;g_run++;if(g_run==4)return 40;coroutine(ending);if(g_run==2)wait(100);while(true)yield();return 1;}";
CHECK(loop.run(source.c_str())==MainEnd::exited);
asIScriptFunction* const main_function=loop.script.engine->GetModule("test")->GetFunctionByName("main");
for(int run=1;run<4;++run){
CHECK(loop.scheduler.exit_code()==run);
// Only main()'s own object is left, and its context can be given up.
CHECK(loop.number("g_alive")==1);
CHECK(loop.scheduler.main_context()->Unprepare()>=0);
CHECK(loop.number("g_alive")==0);
CHECK(loop.scheduler.run_main(main_function)==(run==3?MainEnd::finished:MainEnd::exited));
}
CHECK(loop.returned()==40);
}

TEST_CASE("a script runs again after its coroutines were cancelled at the end")
{
LoopFixture loop;
const char* source="void job(){while(true){note(\"job\");wait(2);}}\nvoid main(){coroutine(job);wait(3);note(\"end\");}";
CHECK(loop.run(source)==MainEnd::finished);
CHECK(loop.run(source)==MainEnd::finished);
CHECK(loop.noted=="job job end job job end ");
}

TEST_CASE("a null function raises an exception")
{
LoopFixture loop;
CHECK(loop.run(
"class thing{~thing(){note(\"gone\");}}\n"
"void main(){\n"
"coroutine_function@ none;try{coroutine c(none);note(\"never\");}catch{note(exception_info());}\n"
"coroutine_args_function@ neither;try{coroutine c(neither,dictionary={{\"x\",thing()}});note(\"never\");}catch{note(exception_info());}\n"
"collect();yield();note(\"end\");}")==MainEnd::finished);
CHECK(loop.noted=="the function of the coroutine is null the function of the coroutine is null gone end ");
}

TEST_CASE("a coroutine something else stops is reported with an error, and one something else suspends goes on")
{
LoopFixture loop;
CHECK(loop.run(
"class thing{~thing(){note(\"gone\");}}\n"
"void deeper(){abort_context();note(\"never\");}\n"
"void job(){thing t;deeper();note(\"never\");}\n"
"class door{void open(){thing t;deeper();}}\n"
"void paused(){suspend_context();note(\"on\");}\n"
"void main(){coroutine c(job);coroutine(coroutine_function(door().open));coroutine(paused);wait(5);note(c.running?\"alive\":c.error);}")==MainEnd::finished);
CHECK(loop.noted=="gone gone on the coroutine did not finish (execution state 2) ");
CHECK(loop.lines==std::vector<std::string>{"runtime error: the coroutine job() did not finish (execution state 2)","runtime error: the coroutine open() did not finish (execution state 2)"});
}

TEST_CASE("a coroutine the engine has no context for is reported with an error")
{
LoopFixture loop;
asIScriptEngine* const engine=loop.script.engine;
// From the first turn on, no context can be had.
REQUIRE(engine->RegisterGlobalFunction("void no_contexts()",asFUNCTION(+[](){
asGetActiveContext()->GetEngine()->SetContextCallbacks([](asIScriptEngine*,void*)->asIScriptContext*{return nullptr;},[](asIScriptEngine*,asIScriptContext*,void*){},nullptr);
}),asCALL_CDECL)>=0);
CHECK(loop.run("string g_error;\nvoid job(){note(\"never\");}\nvoid main(){coroutine c(job);no_contexts();wait(5);g_error=c.running?\"alive\":c.error;}")==MainEnd::finished);
CHECK(loop.text("g_error")=="the coroutine cannot be prepared for execution");
CHECK(loop.lines==std::vector<std::string>{"runtime error: the coroutine job() cannot be prepared for execution"});
CHECK(loop.noted=="");
}

TEST_CASE("jobs, callbacks and destructors that start, cancel, wait and throw at random leave nothing behind")
{
// Under AddressSanitizer this looks for a context, function, delegate or dictionary released twice or used after its release. Half of
// the things are garbage only a collection can find, so their destructors also run in the engine's own collections, at the end of any
// turn and while other objects are created. From the ninth seed on, the game exits at some moment, wherever it is.
for(int seed=1;seed<=68;++seed){
CAPTURE(seed);
const int exit_at=seed<=8?0:(seed-8)*(seed-8)*3;
LoopFixture loop;
const asUINT before=loop.collected_objects();
CHECK(loop.run((std::string(
"int g_exit_at=")+std::to_string(exit_at)+";bool g_exited=false;int g_late=0;\n"
"int g_alive=0;int g_turns=0;int g_started=0;int g_stopped=0;array<coroutine@> g_jobs(20);random_generator g_random("+std::to_string(seed)+");\n"
"int dice(int sides){return g_random.random(1,sides);}\n"
// A constructor that is to run when its coroutine has just been cancelled does not get to its body, but the destructor runs.
"class thing{thing@ self;coroutine@ job;bool made=false;thing(){made=true;g_alive++;if(dice(2)==1)@self=this;}\n"
"~thing(){if(made)g_alive--;if(dice(3)==1)act(1);}\n"
"void run(){work(null);}void run_with(dictionary@ args){work(args);}}\n"
"bool less(const int&in a,const int&in b){if(dice(8)==1)act(1);return a<b;}\n"
"void plain(){work(null);}void with(dictionary@ args){work(args);}\n"
"void start(){g_started++;coroutine@ job;thing t;dictionary args;@args[\"t\"]=thing();\n"
"switch(dice(4)){case 1:@job=coroutine(plain);break;case 2:@job=coroutine(with,args);break;\n"
"case 3:@job=coroutine(coroutine_function(t.run));break;default:@job=coroutine(coroutine_args_function(t.run_with),args);}\n"
"@args[\"job\"]=job;@t.job=job;if(dice(4)!=1)@g_jobs[dice(20)-1]=job;}\n"
"void act(int depth){\n"
"if(g_exit_at>0&&--g_exit_at==0){g_exited=true;exit(7);g_late++;}\n"
"switch(dice(9)){\n"
"case 1:case 2:{coroutine@ job=g_jobs[dice(20)-1];if(job !is null){job.cancel();g_stopped++;}break;}\n"
"case 3:@g_jobs[dice(20)-1]=null;break;\n"
"case 4:if(g_started<4000)start();break;\n"
"case 5:throw(\"dice\");break;\n"
"case 6:wait(dice(3)-1);break;\n"
"case 7:{array<int> v={3,1,2};v.sort(less);break;}\n"
"case 8:{array<thing> many(2);break;}\n"
"default:if(depth<4){thing t;act(depth+1);}}}\n"
"void work(dictionary@ args){thing t;for(int i=dice(20);i>0;i--){if(g_exited)g_late++;if(dice(6)==1){try{act(1);}catch{thing u;act(1);}}else act(1);if(dice(2)==1)wait(dice(4)-1);}}\n"
"void main(){while(g_turns<2000){g_turns++;if(g_exited)g_late++;for(int i=0;i<2;i++)start();try{act(1);}catch{}wait(dice(3)-1);}}").c_str())==(exit_at?MainEnd::exited:MainEnd::finished));
loop.scheduler.release();
// The destructors a collection runs make new garbage, on average less than they were. What twenty collections in a row leave as it is
// has leaked.
asUINT after=loop.collected_objects();
for(int same=0;after!=before&&same<20;){
const asUINT next=loop.collected_objects();
same=next==after?same+1:0;
after=next;
}
// The handles in g_jobs are still there, but nothing hangs on them any more.
CHECK(after==before);
CHECK(loop.number("g_alive")==0);
CHECK(loop.number("g_late")==0);
if(!exit_at){
CHECK(loop.number("g_started")>4000);
CHECK(loop.number("g_stopped")>1000);
}
// Every line is one the scheduler wrote about an ended job; a job stopped by anything but an exception or cancel would write one.
CHECK(loop.lines.empty());
}
}

TEST_CASE("1000 coroutines with different waits run in deadline order across turns")
{
LoopFixture loop;
CHECK(loop.run(
"array<int> g_order;\n"
"void job(dictionary@ args){int ms=int(args[\"ms\"]);wait(ms);g_order.insert_last(ms);}\n"
// 1 to 1000, each once, in a shuffled order (7 and 1000 have no common divisor).
"int main(){for(int i=0;i<1000;i++)coroutine(job,dictionary={{\"ms\",(i*7)%1000+1}});wait(2000);\n"
"if(g_order.length()!=1000)return 1;for(int i=0;i<1000;i++)if(g_order[i]!=i+1)return 2;return 0;}")==MainEnd::finished);
CHECK(loop.returned()==0);
CHECK(loop.host.sleeps.size()==1001);
CHECK(std::ranges::is_sorted(loop.host.sleeps));
}

TEST_CASE("100000 short coroutines leave no contexts and no script objects behind")
{
LoopFixture loop;
const asUINT before=loop.collected_objects();
asIScriptEngine* const engine=loop.script.engine;
const std::uint64_t contexts=zodiac::context_pool_created(engine);
CHECK(loop.run(
"int g_alive=0;int g_ran=0;\n"
"class thing{thing@ self;thing(){g_alive++;@self=this;}~thing(){g_alive--;}void job(){thing local;g_ran++;}}\n"
"void job(){thing local;g_ran++;}\n"
"void job_with(dictionary@ args){thing local;yield();g_ran++;}\n"
"int main(){\n"
"for(int i=0;i<50000;i++)coroutine(job);yield();yield();\n"
"for(int i=0;i<4900;i++){for(int j=0;j<10;j++)coroutine(job);yield();}\n"
"for(int i=0;i<100;i++){for(int j=0;j<5;j++){coroutine(job_with,dictionary={{\"x\",thing()}});coroutine(coroutine_function(thing().job));}yield();}\n"
"yield();yield();return g_ran;}")==MainEnd::finished);
CHECK(loop.returned()==100000);
// Started all at once, they still ran one after the other on the same few contexts.
CHECK(zodiac::context_pool_created(engine)-contexts<=zodiac::context_pool_limit);
loop.scheduler.release();
CHECK(loop.collected_objects()==before);
CHECK(loop.number("g_alive")==0);
}

TEST_CASE("the context and the place of a coroutine that was cancelled, crashed or returned are used again")
{
LoopFixture loop;
asIScriptEngine* const engine=loop.script.engine;
const std::uint64_t contexts=zodiac::context_pool_created(engine);
REQUIRE(engine->RegisterGlobalFunction("uint entries()",asFUNCTION(+[](asIScriptGeneric* generic){
generic->SetReturnDWord(static_cast<asUINT>(static_cast<zodiac::loop::Scheduler*>(generic->GetAuxiliary())->entry_count()));
}),asCALL_GENERIC,&loop.scheduler)>=0);
CHECK(loop.run(
"void cancelled(){wait(100);}\nvoid crashed(){throw(\"x\");}\nvoid itself(){g_self.cancel();}\nvoid returned(){}\ncoroutine@ g_self;\n"
"int main(){uint most=0;for(int i=0;i<100;i++){\n"
"coroutine c(cancelled);wait(1);c.cancel();coroutine(crashed);wait(1);@g_self=coroutine(itself);wait(1);coroutine(returned);wait(1);\n"
"if(entries()>most)most=entries();}return most;}")==MainEnd::finished);
CHECK(zodiac::context_pool_created(engine)-contexts==1);
// main()'s, a new one, and as many ended ones at most.
CHECK(loop.returned()<=4);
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

TEST_CASE("what a sleep is told to watch ends it too")
{
zodiac::platform::Sleeper sleeper;
constexpr std::int64_t minute_us=60000000;
#ifdef _WIN32
const zodiac::platform::SleepEvents events{true};
const DWORD thread=GetCurrentThreadId();
MSG message;
// Gives this thread its message queue.
PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE);
const auto send=[&]{REQUIRE(PostThreadMessageW(thread,WM_APP,0,0));};
// Looking at a message does not take it, so it still ends a sleep.
const auto look=[&]{REQUIRE(PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE));};
const auto take=[&]{REQUIRE(PeekMessageW(&message,nullptr,0,0,PM_REMOVE));};
#else
int ends[2];
REQUIRE(::pipe(ends)==0);
const zodiac::platform::SleepEvents events{ends[0]};
char byte=0;
const auto send=[&]{REQUIRE(::write(ends[1],"x",1)==1);};
const auto look=[]{};
const auto take=[&]{REQUIRE(::read(ends[0],&byte,1)==1);};
#endif
// From another thread, during the sleep.
{
const std::int64_t begun=zodiac::platform::monotonic_us();
std::thread other([&]{
std::this_thread::sleep_for(std::chrono::milliseconds(50));
send();
});
sleeper.sleep_until(begun+minute_us,events);
const std::int64_t slept=zodiac::platform::monotonic_us()-begun;
other.join();
CHECK(slept>=40000);
CHECK(slept<minute_us/2);
}
// Still there, and seen.
{
look();
const std::int64_t begun=zodiac::platform::monotonic_us();
sleeper.sleep_until(begun+minute_us,events);
CHECK(zodiac::platform::monotonic_us()-begun<minute_us/2);
}
// A sleep that watches nothing goes on, and so does one behind the event once it is taken.
{
const std::int64_t begun=zodiac::platform::monotonic_us();
sleeper.sleep_until(begun+20000);
CHECK(zodiac::platform::monotonic_us()-begun>=20000);
}
take();
{
const std::int64_t begun=zodiac::platform::monotonic_us();
sleeper.sleep_until(begun+20000,events);
CHECK(zodiac::platform::monotonic_us()-begun>=20000);
}
#ifndef _WIN32
// The other end is gone, as when the display's connection is lost: the sleep lasts, without turning into a busy loop, and wake() works.
::close(ends[1]);
{
const auto busy_us=[]{
timespec time{};
::clock_gettime(CLOCK_THREAD_CPUTIME_ID,&time);
return static_cast<std::int64_t>(time.tv_sec)*1000000+time.tv_nsec/1000;
};
const std::int64_t busy_before_us=busy_us();
const std::int64_t begun=zodiac::platform::monotonic_us();
sleeper.sleep_until(begun+300000,events);
CHECK(zodiac::platform::monotonic_us()-begun>=300000);
CHECK(busy_us()-busy_before_us<100000);
}
{
const std::int64_t begun=zodiac::platform::monotonic_us();
std::thread other([&]{
std::this_thread::sleep_for(std::chrono::milliseconds(50));
sleeper.wake();
});
sleeper.sleep_until(begun+minute_us,events);
CHECK(zodiac::platform::monotonic_us()-begun<minute_us/2);
other.join();
}
::close(ends[0]);
#endif
}

namespace {
// Garbage: objects that hold each other, which only a search finds. A script calls measure() to note how many objects the engine's garbage
// collection knows, and the bytes they hold; most and most_bytes are the largest numbers.
struct GarbageFixture:LoopFixture{
asUINT most=0;
std::int64_t most_bytes=0;
GarbageFixture()
{
REQUIRE(script.engine->RegisterGlobalFunction("void measure()",asMETHOD(GarbageFixture,measure),asCALL_THISCALL_ASGLOBAL,this)>=0);
}
asUINT known() const
{
asUINT count=0;
script.engine->GetGCStatistics(&count);
return count;
}
void measure()
{
most=std::max(most,known());
most_bytes=std::max<std::int64_t>(most_bytes,asAddHeldMemory(0));
}
};
constexpr const char* garbage_classes=
"class player{player@ enemy;}\n"
"class node{node@ next;node(node@ after){@next=after;}}\n"
"class shelf{dictionary books;}\n"
"void pairs(int count){for(int i=0;i<count;++i){player a;player b;@a.enemy=b;@b.enemy=a;}}\n"
"void selves(int count){for(int i=0;i<count;++i){dictionary d;d.set(\"me\",@d);}}\n"
"void newest_first(int count){node@ head;for(int i=0;i<count;++i)@head=node(head);}\n"
"void oldest_first(int count){node@ head=node(null);node@ last=head;for(int i=1;i<count;++i){@last.next=node(null);@last=last.next;}}\n"
"void mixed_up(int count){array<node@> all;for(int i=0;i<count;++i)all.insert_last(node(null));for(int i=0;i+1<count;++i)@all[i*7%count].next=all[(i+1)*7%count];}\n"
"void shelves(int count){for(int i=0;i<count;++i){shelf s;s.books.set(\"shelf\",@s);}}\n"
"void job(){player a;player b;@a.enemy=b;@b.enemy=a;wait(2);}\n";
}

TEST_CASE("garbage that holds itself does not pile up, whatever the loop looks like")
{
struct Case{
std::string what;
std::string main;
};
// Each makes 30000 objects or more. The clock stands still while scripts work, so the loops that never sleep never have time either.
const Case cases[]={
{"pairs","for(int i=0;i<300;++i){pairs(50);measure();wait(1);}"},
{"dictionaries that hold themselves","for(int i=0;i<300;++i){selves(100);measure();wait(1);}"},
{"a dictionary as a member","for(int i=0;i<300;++i){shelves(50);measure();wait(1);}"},
{"in coroutines","for(int i=0;i<600;++i){for(int k=0;k<25;++k)coroutine(job);measure();wait(1);}"},
{"a loop that never sleeps","for(int i=0;i<300;++i){pairs(50);measure();yield();}"},
{"a loop that never sleeps and takes its time","for(int i=0;i<300;++i){pairs(50);advance(1);measure();wait(0);}"},
{"turns longer than their wait","for(int i=0;i<300;++i){pairs(50);wait(1);advance(3);measure();}"},
{"no wait at all","for(int i=0;i<300;++i){pairs(50);measure();}"},
{"a chain, the newest first","for(int i=0;i<60;++i){newest_first(500);measure();wait(1);}"},
{"a chain, the oldest first","for(int i=0;i<60;++i){oldest_first(500);measure();wait(1);}"},
{"a chain in no order","for(int i=0;i<60;++i){mixed_up(500);measure();wait(1);}"},
{"chains and no wait at all","for(int i=0;i<60;++i){newest_first(500);oldest_first(500);mixed_up(500);measure();}"}};
for(const Case& one:cases){
CAPTURE(one.what);
GarbageFixture loop;
CHECK(loop.run((std::string(garbage_classes)+"void main(){"+one.main+"}").c_str())==MainEnd::finished);
CHECK(loop.most>0);
CHECK(loop.most<6000);
}
}

TEST_CASE("a queue does not grow, whatever the search has got to when its first object goes")
{
// New jobs join at the end and old ones leave at the front, so every job that has left is held by the one before it, which is garbage as
// well: chains that reach into what is alive. In the second the jobs know both neighbours; in the third any place of an array may hold the
// last one, and the script never touches the front itself.
struct Queue{
std::string what;
std::string classes;
std::string step;
};
const Queue queues[]={
{"one way","class job{job@ next;}\njob@ g_first=job();job@ g_last=g_first;\nvoid add(){@g_last.next=job();@g_last=g_last.next;}\n","@g_first=g_first.next;"},
{"both ways","class job{job@ before;job@ next;}\njob@ g_first=job();job@ g_last=g_first;\nvoid add(){job j;@j.before=g_last;@g_last.next=j;@g_last=j;}\n","@g_first=g_first.next;@g_first.before=null;"},
{"the last ones in an array","class job{job@ next;}\narray<job@> g_window(ALIVE);job@ g_last;int g_at=0;\nvoid add(){job j;if(g_last !is null)@g_last.next=j;@g_last=j;@g_window[g_at]=j;g_at=(g_at+1)%ALIVE;}\n",""}};
for(const Queue& queue:queues){
for(const int alive:{500,2000,5000}){
for(const std::string turn:{"wait(1);","yield();",""}){
for(const int moved:{7,alive/10}){
CAPTURE(queue.what);
CAPTURE(alive);
CAPTURE(turn);
CAPTURE(moved);
std::string classes=queue.classes;
for(std::size_t at;(at=classes.find("ALIVE"))!=std::string::npos;)classes.replace(at,5,std::to_string(alive));
// Many times as many leave as are alive.
const int made=10*alive+20000;
GarbageFixture loop;
CHECK(loop.run((classes+"void main(){for(int i=1;i<"+std::to_string(alive)+";++i)add();for(int made=0;made<"+std::to_string(made)+";made+="+std::to_string(moved)+
"){for(int i=0;i<"+std::to_string(moved)+";++i){add();"+queue.step+"}measure();"+turn+"}}\n").c_str())==MainEnd::finished);
// The engine itself takes part once this many have been added to those that are alive, and is through before there are twice as many.
const int added=2*std::max(1024,alive/2);
CHECK(loop.most>=static_cast<asUINT>(alive));
CHECK(loop.most<static_cast<asUINT>(2*(alive+added)));
}
}
}
}
}

TEST_CASE("a few objects that hold much and themselves do not pile up either")
{
struct Case{
std::string what;
std::string holds;
std::string fill;
};
// Each holds a quarter of a megabyte or more, so 100 of them are nothing by their number. A search has 3000 others to look at as well.
const Case cases[]={
{"an array","array<uint8> data;","data.resize(262144);"},
{"a string","string data;","data=g_text+\"a\";"},
{"a dictionary","dictionary data;","for(int i=0;i<2100;++i)data.set(\"\"+i,i);"}};
for(const Case& one:cases){
for(const char* turn:{"wait(1);","yield();",""}){
CAPTURE(one.what);
CAPTURE(turn);
const std::int64_t before=asAddHeldMemory(0);
GarbageFixture loop;
CHECK(loop.run(("string g_text;\nclass small{small@ other;}\narray<small@> g_alive;\nclass big{big@ me;"+one.holds+"big(){@me=this;"+one.fill+"}}\n"
"void main(){for(int i=0;i<3000;++i)g_alive.insert_last(small());g_text=\"a\";while(g_text.length()<262144)g_text+=g_text;for(int i=0;i<600;++i){{big b;}measure();"+turn+"}}\n").c_str())==MainEnd::finished);
// At 32 megabytes the engine itself takes part, and is through before there are twice as many. The rings come to 150 or more.
CHECK(loop.most_bytes-before>=16*1048576);
CHECK(loop.most_bytes-before<2*32*1048576);
}
}
}

TEST_CASE("objects with hundreds of handles do not pile up, alone or beside many that live")
{
struct Case{
int handles;
int alive;
int made;
};
// A search looks at every handle, so there is more to do for each new object the more handles it has.
for(const Case one:{Case{300,5000,25000},Case{700,1000,16000},Case{2000,500,9000}}){
for(const char* turn:{"","yield();","wait(1);"}){
CAPTURE(one.handles);
CAPTURE(turn);
GarbageFixture loop;
CHECK(loop.run(("class tile{tile@ next;}\narray<tile@> g_alive;array<tile@> g_pattern;\nclass level{level@ me;array<tile@> tiles;level(){@me=this;tiles=g_pattern;}}\n"
"void main(){for(int i=0;i<"+std::to_string(one.alive)+";++i)g_alive.insert_last(tile());for(int i=0;i<"+std::to_string(one.handles)+";++i)g_pattern.insert_last(g_alive[i%g_alive.length()]);\n"
"for(int i=0;i<"+std::to_string(one.made)+";i+=5){for(int k=0;k<5;++k){level l;}measure();"+turn+"}}\n").c_str())==MainEnd::finished);
// The objects pay for the search once two times this many have been added, and it ends before there is a third. Some are new meanwhile.
const int added=std::max(1024,one.alive/2);
CHECK(loop.most<static_cast<asUINT>(one.alive+3*added+1000));
}
}
}

TEST_CASE("garbage that holds many small blocks does not pile up either")
{
for(const char* turn:{"","yield();"}){
CAPTURE(turn);
GarbageFixture loop;
// Each shelf holds a tenth of a megabyte, in strings of 200 bytes. By their number they are nothing beside those that are alive.
CHECK(loop.run((std::string("class small{small@ other;}\narray<small@> g_alive;\nclass shelf{shelf@ me;array<string> books;shelf(){@me=this;string text=\"0123456789\";for(int i=0;i<4;++i)text+=text;text+=\"end\";for(int i=0;i<500;++i)books.insert_last(text+i);}}\n"
"void main(){for(int i=0;i<20000;++i)g_alive.insert_last(small());for(int i=0;i<3000;++i){{shelf s;}measure();")+turn+"}}\n").c_str())==MainEnd::finished);
CHECK(loop.most>20000);
CHECK(loop.most<20000+1000);
}
}

TEST_CASE("room that native code makes in an array counts as held")
{
zodiac_test::ScriptFixture fixture;
asITypeInfo* const type=fixture.engine->GetTypeInfoByDecl("array<int>");
REQUIRE(type!=nullptr);
zodiac::ScriptArray* const array=zodiac::ScriptArray::create(type);
REQUIRE(array!=nullptr);
const std::int64_t before=asAddHeldMemory(0);
REQUIRE(array->try_reserve(100000));
CHECK(asAddHeldMemory(0)-before==400000);
array->release();
CHECK(asAddHeldMemory(0)<=before);
}

TEST_CASE("what the arrays, strings and dictionaries say they hold comes to nothing when they are gone")
{
std::int64_t before=0;
// The types keep some blocks for the next ones, which count as held, so the second time tells.
for(int time=0;time<2;++time){
before=asAddHeldMemory(0);
{
LoopFixture loop;
CHECK(loop.run("string g_held;\n"
"void main(){\n"
"array<int> a;for(int i=0;i<5000;++i)a.insert_last(i);array<int> b=a;b.reserve(20000);b.resize(3);a.sort();a.reverse();b=a;a.remove_range(0,4999);b=a;a.clear();\n"
"array<string> many(3000,\"text\");array<string> copied=many;many.remove_range(10,2000);many.resize(9000);many.clear();\n"
"string s=\"x\";while(s.length()<100000)s+=s;string t=s;t+=\"end\";t=t.replace(\"xx\",\"yyy\");s=t.left(5000);t=\"\";g_held=s+s;\n"
"dictionary d;for(int i=0;i<3000;++i)d.set(\"\"+i,i);dictionary e=d;d.clear();for(int i=0;i<2000;++i)e.remove(\"\"+i);e.set(\"text\",g_held);d=e;\n"
"}\n")==MainEnd::finished);
CHECK(asAddHeldMemory(0)-before>=10000);
CHECK(loop.lines.empty());
}
}
CHECK(asAddHeldMemory(0)==before);
}

TEST_CASE("empty arrays, empty dictionaries and script objects count as held themselves")
{
struct Case{
const char* type;
std::int64_t least;
};
for(const Case one:{Case{"array<int>",static_cast<std::int64_t>(sizeof(zodiac::ScriptArray))},Case{"dictionary",32},Case{"thing",64}}){
CAPTURE(one.type);
LoopFixture loop;
const std::int64_t before=asAddHeldMemory(0);
CHECK(loop.run(("class thing{double a,b,c,d,e,f,g,h;}\narray<"+std::string(one.type)+"@> g_all;\n"
"void main(){g_all.reserve(20000);for(int i=0;i<20000;++i){"+one.type+" made;g_all.insert_last(made);}}\n").c_str())==MainEnd::finished);
// Besides the 8 bytes for each handle. Some blocks come from the types' caches.
CHECK(asAddHeldMemory(0)-before>=20000*8+19000*one.least);
}
}

TEST_CASE("garbage does not pile up when every sleep ends early")
{
GarbageFixture loop;
loop.host.early_us.assign(3000,900);
CHECK(loop.run((std::string(garbage_classes)+"void main(){for(int i=0;i<300;++i){pairs(50);measure();wait(1);}}").c_str())==MainEnd::finished);
CHECK(loop.most<6000);
}

TEST_CASE("garbage does not pile up in a game on the real clock, from source and as a release")
{
for(const From from:{From::source,From::stripped}){
for(const char* wait:{"wait(1)","yield()"}){
CAPTURE(wait);
const Ran ran=run_project(std::string(garbage_classes)+"int main(){int most=0;for(int i=0;i<200;++i){pairs(50);selves(50);if(known_objects()>most)most=known_objects();"+wait+";}return most<8000?7:3;}\n",1,from,
[](zodiac::ScriptRuntime& runtime){
REQUIRE(runtime.host().engine()->RegisterGlobalFunction("int known_objects()",asFUNCTION(+[]{
asUINT count=0;
asGetActiveContext()->GetEngine()->GetGCStatistics(&count);
return static_cast<int>(count);
}),asCALL_CDECL)>=0);
});
INFO(joined(ran.lines));
CHECK(ran.run==7);
}
}
}

TEST_CASE("garbage that holds itself goes within about a second while the game makes turns, with or without an idle moment")
{
for(const char* turn:{"wait(5)","advance(5);wait(0)","wait(1);advance(5)"}){
CAPTURE(turn);
GarbageFixture loop;
CHECK(loop.run((std::string("bool g_gone=false;\n"
"class ring{ring@ self;ring(){@self=this;}~ring(){g_gone=true;}}\n"
"void make(){ring r;}\n"
"int g_turns=0;\n"
"void main(){make();while(!g_gone&&g_turns<1000){++g_turns;")+turn+";}}\n").c_str())==MainEnd::finished);
CHECK(loop.number("g_turns")<350);
}
}

TEST_CASE("the collection keeps to the idle time: no wait ends late, the window is asked every 2 milliseconds, and there is an end to it")
{
GarbageFixture loop;
// Each piece of work is followed by a look at the clock, so 20000 objects take several waits of 5 milliseconds.
loop.host.tick_us=20;
CHECK(loop.run((std::string(garbage_classes)+
"array<player@> g_all;\n"
"void main(){for(int i=0;i<10000;++i){player a;player b;@a.enemy=b;@b.enemy=a;g_all.insert_last(a);}\n"
"for(int i=0;i<10;++i)wait(5);g_all.clear();for(int i=0;i<5000;++i)wait(5);}\n").c_str())==MainEnd::finished);
CHECK(loop.known()<100);
int between=0;
for(std::size_t turn=1;turn<loop.host.turns.size();++turn){
const std::int64_t began=loop.host.turn_starts[turn];
if(loop.host.turns[turn]){
// main() goes on at its deadline, to which the clock was moved by a sleep.
CHECK(std::ranges::find(loop.host.sleeps,began-loop.host.tick_us)!=loop.host.sleeps.end());
}else{
++between;
CHECK(began-loop.host.turn_starts[turn-1]<=2000+4*loop.host.tick_us);
}
}
CHECK(between>10);
// The work ended before the deadline each time, not at it.
CHECK(loop.host.late_sleeps==0);
// In the end nothing is left to do, and each wait is one sleep again.
CHECK(std::ranges::count(std::vector<bool>(loop.host.turns.end()-100,loop.host.turns.end()),false)==0);
}

TEST_CASE("a loop that never sleeps gives the collection a small part of its time")
{
GarbageFixture loop;
loop.host.tick_us=20;
CHECK(loop.run((std::string(garbage_classes)+
"array<player@> g_all;\n"
"void main(){for(int i=0;i<2000;++i){player a;player b;@a.enemy=b;@b.enemy=a;g_all.insert_last(a);}\n"
"for(int i=0;i<100;++i){advance(1);yield();}g_all.clear();for(int i=0;i<8000;++i){advance(1);yield();}}\n").c_str())==MainEnd::finished);
CHECK(loop.known()<100);
// 1 millisecond is the script's, and a quarter of what has passed since the last work comes on top: a fifth of all. The looks at the clock
// around the work take their time as well here.
const std::int64_t looks_us=4*loop.host.tick_us;
std::int64_t longest_us=0;
for(std::size_t turn=2;turn<loop.host.turns.size();++turn)longest_us=std::max(longest_us,loop.host.turn_starts[turn]-loop.host.turn_starts[turn-1]);
CHECK(longest_us>1000+looks_us);
CHECK(longest_us<=1000+(1000+looks_us)/4+looks_us);
CHECK(loop.host.sleeps.empty());
}

TEST_CASE("a game without such objects looks at the clock once a turn, and an idle one sleeps to its deadline at once")
{
GarbageFixture loop;
CHECK(loop.run("class plain{string name=\"a\";array<int> data(10);}\nvoid main(){for(int i=0;i<50;++i){plain p;wait(5);}for(int i=0;i<50;++i)yield();}")==MainEnd::finished);
CHECK(loop.host.turns.size()==101);
// A wait looks at it as well.
CHECK(loop.host.clock_looks==101+50);
CHECK(loop.host.sleeps.size()==50);
}

namespace {
// A native object of the engine's garbage collection that counts how often it is looked at. It holds nothing, but tells of as many references as
// a test wants, to something the collection does not know, and of as many bytes. counted is how often the collection asked who holds one.
struct Watched{
int references=1;
bool flag=false;
static inline int looks=0;
static inline int told=0;
static inline int counted=0;
static inline std::int64_t holds=0;
const std::int64_t bytes=holds;
Watched(){asAddHeldMemory(bytes);}
~Watched(){asAddHeldMemory(-bytes);}
Watched(const Watched&)=delete;
Watched& operator=(const Watched&)=delete;
void add_ref()
{
++references;
flag=false;
}
void release()
{
flag=false;
if(--references==0)delete this;
}
int count() const
{
++counted;
return references;
}
void set_flag(){flag=true;}
bool get_flag() const{return flag;}
void enumerate(asIScriptEngine* engine)
{
++looks;
for(int i=0;i<told;++i)engine->GCEnumCallback(&told);
}
void let_go(asIScriptEngine*){}
static Watched* make()
{
auto* const made=new Watched;
asIScriptEngine* const engine=asGetActiveContext()->GetEngine();
engine->NotifyGarbageCollectorOfNewObject(made,engine->GetTypeInfoByName("watched"));
return made;
}
static void add_to(asIScriptEngine* engine)
{
looks=0;
told=0;
holds=0;
REQUIRE(engine->RegisterGlobalFunction("void forget_looks()",asFUNCTION(+[]{looks=0;}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterObjectType("watched",0,asOBJ_REF|asOBJ_GC)>=0);
REQUIRE(engine->RegisterObjectBehaviour("watched",asBEHAVE_FACTORY,"watched@ f()",asFUNCTION(make),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterObjectBehaviour("watched",asBEHAVE_ADDREF,"void f()",asMETHOD(Watched,add_ref),asCALL_THISCALL)>=0);
REQUIRE(engine->RegisterObjectBehaviour("watched",asBEHAVE_RELEASE,"void f()",asMETHOD(Watched,release),asCALL_THISCALL)>=0);
REQUIRE(engine->RegisterObjectBehaviour("watched",asBEHAVE_GETREFCOUNT,"int f()",asMETHOD(Watched,count),asCALL_THISCALL)>=0);
REQUIRE(engine->RegisterObjectBehaviour("watched",asBEHAVE_SETGCFLAG,"void f()",asMETHOD(Watched,set_flag),asCALL_THISCALL)>=0);
REQUIRE(engine->RegisterObjectBehaviour("watched",asBEHAVE_GETGCFLAG,"bool f()",asMETHOD(Watched,get_flag),asCALL_THISCALL)>=0);
REQUIRE(engine->RegisterObjectBehaviour("watched",asBEHAVE_ENUMREFS,"void f(int&in)",asMETHOD(Watched,enumerate),asCALL_THISCALL)>=0);
REQUIRE(engine->RegisterObjectBehaviour("watched",asBEHAVE_RELEASEREFS,"void f(int&in)",asMETHOD(Watched,let_go),asCALL_THISCALL)>=0);
}
};
}

TEST_CASE("objects that live long are not looked at in every turn")
{
GarbageFixture loop;
Watched::add_to(loop.script.engine);
CHECK(loop.run((std::string(garbage_classes)+
"array<watched@> g_map;\n"
// Nor does a large array that stays begin one search after the other.
"array<uint8> g_picture(40000000);\n"
"void main(){for(int i=0;i<20000;++i)g_map.insert_last(watched());for(int i=0;i<300;++i)wait(5);forget_looks();\n"
// 10 seconds, in which a few objects come and go.
"for(int i=0;i<2000;++i){pairs(1);measure();wait(5);}}\n").c_str())==MainEnd::finished);
// A search looks at each of them twice. There is one in a second, not one in each of the 2000 turns.
CHECK(Watched::looks>0);
CHECK(Watched::looks<=12*2*20000);
CHECK(loop.most<20000+6000);
}

TEST_CASE("the longer a search takes, the longer the collection rests before the next one")
{
GarbageFixture loop;
Watched::add_to(loop.script.engine);
// Each piece of work takes a tenth of a millisecond, so a search among these takes much longer than the two hundredth part of a second.
loop.host.tick_us=100;
const int objects=20000;
CHECK(loop.run((std::string(garbage_classes)+
"array<watched@> g_map;int64 g_began=0;\n"
"void main(){for(int i=0;i<"+std::to_string(objects)+";++i)g_map.insert_last(watched());for(int i=0;i<4000;++i)wait(5);forget_looks();\n"
"for(int i=0;i<12000;++i){pairs(1);wait(5);}}\n").c_str())==MainEnd::finished);
// A piece is 64 steps, and a search takes one step at least for each of its two looks at an object; 200 times as long passes before the next.
const std::int64_t search_us=std::int64_t{2}*objects/64*loop.host.tick_us;
REQUIRE(search_us*200>2*1000000);
const std::int64_t passed_us=std::int64_t{12000}*5000;
const std::int64_t searches=1+passed_us/(search_us*200);
CHECK(Watched::looks>0);
CHECK(Watched::looks<=searches*2*objects);
}

TEST_CASE("a search somebody asks for finds what was dropped before, whatever the engine's own steps have got to")
{
zodiac_test::ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
Watched::add_to(engine);
asIScriptModule* const module=engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test",
"array<watched@> g_all;ring@ g_ring;int g_gone=0;\n"
"class ring{ring@ self;ring(){@self=this;}~ring(){++g_gone;}}\n"
"void fill(){for(int i=0;i<500;++i)g_all.insert_last(watched());}\n"
"void make(){@g_ring=ring();}\n"
"void drop(){@g_ring=null;}\n")>=0);
REQUIRE(module->Build()>=0);
const int* const gone=static_cast<const int*>(module->GetAddressOfGlobalVar(module->GetGlobalVarIndexByName("g_gone")));
const auto call=[&](const char* declaration){
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl(declaration))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
engine->ReturnContext(context);
};
const auto search=[&]{
while(engine->GarbageCollect(asGC_OLD_OBJECTS|asGC_START_SEARCH,64)==1){}
};
call("void fill()");
// A search takes about ten steps for each object, so these numbers of steps end anywhere in it.
int late=0;
for(int steps=0;steps<8000;steps+=50){
call("void make()");
// Looked at a few times, the ring counts as one of the old objects.
for(int look=0;look<8;++look)while(engine->GarbageCollect(asGC_NEW_OBJECTS,64)==1){}
search();
engine->GarbageCollect(asGC_ONE_STEP,static_cast<asUINT>(steps+1));
const int before=*gone;
call("void drop()");
search();
if(*gone!=before+1)++late;
search();
}
CHECK(late==0);
CHECK(*gone==160);
}

TEST_CASE("the end of a call does only so much for the collection, however many objects the call made")
{
zodiac_test::ScriptFixture fixture;
Watched::add_to(fixture.engine);
static int noted=0;
REQUIRE(fixture.engine->RegisterGlobalFunction("void note_looks()",asFUNCTION(+[]{noted=Watched::looks;}),asCALL_CDECL)>=0);
asIScriptModule* const module=fixture.engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test",
"array<watched@> g_all;\n"
"void fill(){for(int i=0;i<20000;++i)g_all.insert_last(watched());}\n"
"void make(){array<watched@> made;for(int i=0;i<3000;++i)made.insert_last(watched());note_looks();}\n")>=0);
REQUIRE(module->Build()>=0);
const auto call=[&](const char* declaration){
asIScriptContext* const context=fixture.engine->RequestContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl(declaration))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
const int looks=Watched::looks;
fixture.engine->ReturnContext(context);
return looks;
};
call("void fill()");
// Somewhere in these calls a search gets to the looks at the objects, one for each step.
int most=0;
for(int i=0;i<60;++i){
const int looks=call("void make()");
most=std::max(most,looks-noted);
}
CHECK(most>0);
CHECK(most<=256);
// 1000 references each: 32 for each step on average, and those of the last one looked at.
Watched::told=1000;
most=0;
for(int i=0;i<60;++i){
const int looks=call("void make()");
most=std::max(most,looks-noted);
}
CHECK(most>0);
CHECK(most<=256*32/1000+2);
Watched::told=0;
}

TEST_CASE("a queue does not grow in calls that end, each with a part of the collection")
{
// Nothing but the engine's own steps, for each new object and at the end of each call. They belong to the one search there is.
zodiac_test::ScriptFixture fixture;
asIScriptModule* const module=fixture.engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test",
"class job{job@ next;}\njob@ g_first=job();job@ g_last=g_first;\n"
"void begin(){for(int i=1;i<2000;++i)add();}\n"
"void add(){@g_last.next=job();@g_last=g_last.next;}\n"
"void turn(){for(int i=0;i<20;++i){add();@g_first=g_first.next;}}\n")>=0);
REQUIRE(module->Build()>=0);
const auto call=[&](const char* declaration){
asIScriptContext* const context=fixture.engine->RequestContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl(declaration))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
fixture.engine->ReturnContext(context);
asUINT count=0;
fixture.engine->GetGCStatistics(&count);
return count;
};
call("void begin()");
asUINT most=0;
for(int i=0;i<4000;++i)most=std::max(most,call("void turn()"));
CHECK(most>=2000);
CHECK(most<2*(2000+2*1024));
}

TEST_CASE("the step at the end of a call destroys nothing while the search still looks")
{
zodiac_test::ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
Watched::add_to(engine);
asIScriptModule* const module=engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test","array<watched@> g_all;\nvoid fill(){for(int i=0;i<2000;++i)g_all.insert_last(watched());}\n"
"void drop(){for(int i=0;i<2000;i+=2)@g_all[i]=null;}\nvoid nothing(){}\n")>=0);
REQUIRE(module->Build()>=0);
const auto call=[&](const char* declaration){
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl(declaration))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
engine->ReturnContext(context);
asUINT destroyed=0;
engine->GetGCStatistics(nullptr,&destroyed);
return destroyed;
};
call("void fill()");
for(int look=0;look<8;++look)while(engine->GarbageCollect(asGC_NEW_OBJECTS,64)==1){}
while(engine->GarbageCollect(asGC_OLD_OBJECTS|asGC_START_SEARCH,64)==1){}
while(engine->GarbageCollect(asGC_OLD_OBJECTS|asGC_START_SEARCH,64)==1){}
const asUINT before=call("void drop()");
// One step each, and the search needs more than one for each of the 2000 before it knows what is garbage.
asUINT during=before;
for(int i=0;i<2000;++i)during=call("void nothing()");
CHECK(during==before);
asUINT after=during;
for(int i=0;i<30000;++i)after=call("void nothing()");
CHECK(after==before+1000);
}

TEST_CASE("a piece of the search ends behind the references of one object")
{
zodiac_test::ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
Watched::add_to(engine);
asIScriptModule* const module=engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test","array<watched@> g_all;\nvoid fill(){for(int i=0;i<500;++i)g_all.insert_last(watched());}\n")>=0);
REQUIRE(module->Build()>=0);
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("void fill()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
engine->ReturnContext(context);
for(int look=0;look<8;++look)while(engine->GarbageCollect(asGC_NEW_OBJECTS,64)==1){}
while(engine->GarbageCollect(asGC_OLD_OBJECTS|asGC_START_SEARCH,64)==1){}
// The scheduler looks at the clock behind each piece, so what counts is all the work there is, not the number of steps.
Watched::told=100;
Watched::looks=0;
int most=0;
int before=0;
bool more=true;
bool start=true;
while(more){
more=engine->GarbageCollect(start?asGC_OLD_OBJECTS|asGC_START_SEARCH:asGC_OLD_OBJECTS,64)==1;
start=false;
most=std::max(most,Watched::looks-std::exchange(before,Watched::looks));
}
CHECK(Watched::looks==1000);
CHECK(most==1);
Watched::told=0;
}

TEST_CASE("no single object pays for a whole search")
{
GarbageFixture loop;
Watched::add_to(loop.script.engine);
static int most=0;
most=0;
REQUIRE(loop.script.engine->RegisterGlobalFunction("void note_looks()",asFUNCTION(+[]{most=std::max(most,Watched::looks);}),asCALL_CDECL)>=0);
CHECK(loop.run("class pair{pair@ other;}\narray<watched@> g_map;array<array<uint8>@> g_pictures;\n"
"void main(){for(int i=0;i<100000;++i)g_map.insert_last(watched());for(int i=0;i<3000;++i)wait(5);\n"
// 20 megabytes each, so the search has begun with the second, and the next ones have to push it on.
"for(int i=0;i<4;++i){array<uint8> picture(20000000);g_pictures.insert_last(picture);forget_looks();pair p;note_looks();}}\n")==MainEnd::finished);
CHECK(most<=8192);
}

TEST_CASE("a long wait that events interrupt begins no search, since no script has run")
{
GarbageFixture loop;
Watched::add_to(loop.script.engine);
// 300 whole sleeps, then one of 2 minutes that ends every second.
for(int second=1;second<120;++second)loop.host.early_us.push_back(std::int64_t{second}*1000000);
loop.host.early_us.insert(loop.host.early_us.end(),300,0);
CHECK(loop.run("watched@ g_one;\nvoid main(){@g_one=watched();for(int i=0;i<300;++i)wait(5);forget_looks();wait(120000);}")==MainEnd::finished);
CHECK(loop.host.turns.size()==301+120);
CHECK(Watched::looks<=4);
}

TEST_CASE("an object goes before those only it holds, however long the chain, and a ring before what hangs on it")
{
const std::string classes=
"array<int> g_order;\n"
"class part{part@ next;int number;part(int n){number=n;}~part(){g_order.insert_last(number+(next is null?1000:0));}}\n"
// The parts are made in an order that is not theirs in the chain.
"void make(int count,int first){array<part@> all(count);for(int i=0;i<count;++i)@all[i*7%count]=part(i*7%count);\n"
"for(int i=0;i+1<count;++i)@all[i].next=all[i+1];if(first>=0)@all[first].next=all[0];if(first>=0&&first+1<count)@all[0].next=all[1];}\n";
GarbageFixture loop;
CHECK(loop.run((classes+"int g_wrong=0;\nvoid main(){make(400,-1);while(g_order.length()<400)wait(5);\n"
"for(int i=0;i<399;++i)if(g_order[i]!=i)++g_wrong;if(g_order[399]!=1399)++g_wrong;}\n").c_str())==MainEnd::finished);
CHECK(loop.number("g_wrong")==0);
}

namespace {
// Items know their number in every way an object can hold something. whole() looks at all of it; gone() is called by the destructor.
constexpr const char* item_classes=
"array<int> g_gone(4000);int g_wrong=0;\n"
"class item{int number;string name;dictionary facts;array<item@> bag;item@ mate;enemy@ owner;\n"
"item(int n,bool more){number=n;name=\"the item number \"+n;facts.set(\"number\",n);if(more){@mate=item(n+1000,false);bag.insert_last(item(n+2000,false));facts.set(\"further\",@item(n+3000,false));}}\n"
"~item(){++g_gone[number];if(!whole(this,false))++g_wrong;}}\n"
"bool whole(item@ i,bool more){int n=0;if(i.name!=\"the item number \"+i.number||!i.facts.get(\"number\",n)||n!=i.number)return false;if(!more)return true;\n"
"item@ further;return i.mate !is null&&whole(i.mate,false)&&i.mate.number==n+1000&&i.bag.length()==1&&whole(i.bag[0],false)&&i.facts.get(\"further\",@further)&&whole(further,false)&&further.number==n+3000;}\n"
"int gone(int from,int to,int times){int count=0;for(int i=from;i<to;++i)if(g_gone[i]==times)++count;return count;}\n"
"array<item@> g_ground;\n"
"void turns(int count){for(int i=0;i<count;++i)wait(5);}\n";
}

TEST_CASE("what a destructor saves from the garbage stays whole as long as the script holds it, and goes once behind it")
{
struct Case{
std::string what;
std::string enemy;
// How many of the 200 enemies are saved with their items. In such a ring either destructor may be the first, so the item's may have run.
int enemies_kept;
};
const Case cases[]={
{"a thing an enemy carries that holds itself","enemy@ target;enemy(int n){@target=this;@carries=item(n,true);}~enemy(){++g_enemies;g_ground.insert_last(carries);}",0},
{"a thing an enemy carries that nothing holds","enemy(int n){@carries=item(n,true);}~enemy(){++g_enemies;g_ground.insert_last(carries);}",0},
{"a thing in a ring with its enemy","enemy(int n){@carries=item(n,true);@carries.owner=this;}~enemy(){++g_enemies;g_ground.insert_last(carries);}",200},
{"a thing taken out of another object","pocket@ p;enemy(int n){@p=pocket();@p.back=this;@p.thing=item(n,true);}~enemy(){++g_enemies;g_ground.insert_last(p.thing);@p.thing=null;}",0},
{"a thing behind two others","enemy@ target;array<pocket@> pockets;enemy(int n){@target=this;pockets.insert_last(pocket());@pockets[0].thing=item(n,true);}~enemy(){++g_enemies;g_ground.insert_last(pockets[0].thing);}",0},
{"the enemy itself","enemy(int n){@carries=item(n,true);@carries.owner=this;}~enemy(){++g_enemies;g_saved.insert_last(this);g_ground.insert_last(carries);}",200},
{"an enemy that keeps nothing but itself","enemy(int n){@carries=item(n,true);}~enemy(){++g_enemies;g_saved.insert_last(this);}",0}};
for(const Case& one:cases){
for(const bool at_once:{true,false}){
CAPTURE(one.what);
CAPTURE(at_once);
GarbageFixture loop;
CHECK(loop.run((std::string(item_classes)+
"int g_enemies=0;int g_whole=0;int g_early=0;int g_left=0;int g_twice=0;int g_never=0;int g_owners=0;\narray<enemy@> g_alive;array<enemy@> g_saved;\n"
"class pocket{item@ thing;enemy@ back;}\nclass enemy{item@ carries;"+one.enemy+"}\n"
"void look(){g_whole=0;g_owners=0;for(int i=0;i<g_ground.length();++i){if(whole(g_ground[i],true))++g_whole;if(g_ground[i].owner !is null&&g_ground[i].owner.carries is g_ground[i])++g_owners;}}\n"
"void main(){for(int i=0;i<200;++i)g_alive.insert_last(enemy(i));turns(200);\n"
// Searches go on while the ground still holds everything.
+(at_once?"g_alive.clear();":"while(g_alive.length()>0){g_alive.remove_last();wait(5);}")+"turns(1200);int first="+(one.enemies_kept?"1000":"0")+";g_early=4000-first-gone(first,4000,0);\n"
"if(g_ground.length()==0)for(int i=0;i<g_saved.length();++i)g_ground.insert_last(g_saved[i].carries);look();\n"
"g_ground.clear();g_saved.clear();turns(1200);g_left=gone(0,200,0)+gone(1000,1200,0)+gone(2000,2200,0)+gone(3000,3200,0);g_twice=800-g_left-gone(0,4000,1);}\n").c_str())==MainEnd::finished);
CHECK(loop.noted=="");
CHECK(loop.number("g_enemies")==200);
CHECK(loop.number("g_whole")==200);
CHECK(loop.number("g_owners")==one.enemies_kept);
CHECK(loop.number("g_early")==0);
CHECK(loop.number("g_left")==0);
CHECK(loop.number("g_twice")==0);
CHECK(loop.number("g_wrong")==0);
CHECK(loop.known()<100);
}
}
}

TEST_CASE("each of a long line of objects that hold each other can keep what it carries, whose destructor then waits")
{
// Single ones, and rings of two, which are looked at as one.
for(const char* mate:{"","@m=enemy(-1,null);@m.m=this;"}){
CAPTURE(mate);
GarbageFixture loop;
CHECK(loop.run((std::string("array<item@> g_ground;int g_dead=0;int g_early=0;int g_gone=0;int g_wrong=0;\n"
"class item{item@ me;string name=\"an item\";bool kept=false;~item(){++g_gone;if(name!=\"an item\")++g_wrong;if(kept)++g_early;}}\n"
"class enemy{int number;enemy@ behind;enemy@ m;item@ carries;enemy(int n,enemy@ b){number=n;@behind=b;if(n>=0){@carries=item();")+mate+"}}\n"
"~enemy(){if(carries is null)return;++g_dead;carries.kept=true;g_ground.insert_last(carries);}}\n"
"void line(){enemy@ last=enemy(0,null);for(int i=1;i<50;++i)@last=enemy(i,last);}\n"
"void turns(int count){for(int i=0;i<count;++i)wait(5);}\n"
"void main(){for(int i=0;i<20;++i)line();turns(2000);for(int i=0;i<g_ground.length();++i){if(g_ground[i].name!=\"an item\")++g_wrong;g_ground[i].kept=false;}\n"
"if(g_gone!=0)++g_wrong;g_ground.clear();turns(1000);}\n").c_str())==MainEnd::finished);
CHECK(loop.noted=="");
CHECK(loop.number("g_dead")==1000);
CHECK(loop.number("g_early")==0);
CHECK(loop.number("g_wrong")==0);
CHECK(loop.number("g_gone")==1000);
CHECK(loop.known()<100);
}
}

TEST_CASE("in a small ring all destructors run, and what they kept of it stays whole")
{
GarbageFixture loop;
CHECK(loop.run("int g_runs=0;int g_twice=0;int g_whole=0;array<link@> g_kept;\n"
"class link{link@ next;string name;bool gone=false;~link(){++g_runs;if(gone)++g_twice;gone=true;g_kept.insert_last(next);g_kept.insert_last(next.next);}}\n"
"void ring(){link a;link b;link c;@a.next=b;@b.next=c;@c.next=a;a.name=\"one of the ring\";b.name=a.name;c.name=a.name;}\n"
"void main(){for(int i=0;i<200;++i)ring();for(int i=0;i<1000;++i)wait(5);\n"
"for(int i=0;i<g_kept.length();++i)if(g_kept[i].name==\"one of the ring\"&&g_kept[i].next.next.next is g_kept[i])++g_whole;\n"
"g_kept.clear();for(int i=0;i<1000;++i)wait(5);}\n")==MainEnd::finished);
CHECK(loop.noted=="");
CHECK(loop.number("g_runs")==600);
CHECK(loop.number("g_twice")==0);
CHECK(loop.number("g_whole")==1200);
CHECK(loop.known()<100);
}

TEST_CASE("rings whose destructors keep one of them do not pile up")
{
for(const int size:{2,3,16,100}){
for(const char* pause:{"","yield();","wait(1);"}){
for(const char* keep:{"@g_last=next;","g_log.insert_last(next);if(g_log.length()>10)g_log.remove_at(0);","if(g_last is null)@g_last=next;else @g_last=null;"}){
CAPTURE(size);
CAPTURE(pause);
CAPTURE(keep);
GarbageFixture loop;
CHECK(loop.run((std::string("int g_made=0;int g_gone=0;int g_wrong=0;foe@ g_last;array<foe@> g_log;\n"
"class foe{foe@ next;string name=\"a foe\";foe(){++g_made;}~foe(){++g_gone;if(name!=\"a foe\")++g_wrong;")+keep+"}}\n"
"void ring(int size){foe@ first=foe();foe@ last=first;for(int i=1;i<size;++i){@last.next=foe();@last=last.next;}@last.next=first;}\n"
"void main(){for(int i=0;i<"+std::to_string(60000/size)+";++i){ring("+std::to_string(size)+");measure();if(g_last !is null&&g_last.next.name!=\"a foe\")++g_wrong;"+pause+"}\n"
// What the last ones kept goes, too, and what those keep.
"for(int k=0;k<4;++k){@g_last=null;g_log.clear();for(int i=0;i<1000;++i)wait(5);}}\n").c_str())==MainEnd::finished);
CHECK(loop.noted=="");
CHECK(loop.number("g_wrong")==0);
CHECK(loop.number("g_gone")==loop.number("g_made"));
CHECK(loop.most<5000);
}
}
}
}

TEST_CASE("objects that destructors make do not pile up, in rings or not, however many each makes")
{
struct Case{
std::string what;
// The destructor of an enemy, which is in a ring with another one.
std::string destructor;
// The objects that come from one enemy, itself included.
int each;
};
const Case cases[]={
{"5 sparks","for(int i=0;i<5;++i)spark();",6},
{"20 sparks","for(int i=0;i<20;++i)spark();",21},
{"5 sparks in rings","for(int i=0;i<5;++i){spark s;@s.next=s;}",6},
{"20 sparks in rings","for(int i=0;i<20;++i){spark s;@s.next=s;}",21},
{"a line of 5 behind each other","if(depth>0){enemy e(depth-1);@e.target=e;}",6},
{"two each time, four times","if(depth>1)for(int i=0;i<2;++i)enemy(depth-1);",31}};
for(const Case& one:cases){
for(const char* turn:{"","yield();","wait(1);advance(3);"}){
CAPTURE(one.what);
CAPTURE(turn);
GarbageFixture loop;
CHECK(loop.run((std::string("int g_made=0;int g_gone=0;\n"
"class spark{spark@ next;spark(){++g_made;}~spark(){++g_gone;}}\n"
"class enemy{enemy@ target;int depth;enemy(int d){depth=d;++g_made;}~enemy(){++g_gone;")+one.destructor+"}}\n"
"void main(){for(int i=0;i<10000;++i){{enemy a(5);enemy b(5);@a.target=b;@b.target=a;}measure();"+turn+"}\n"
"for(int i=0;i<4000;++i)wait(5);}\n").c_str())==MainEnd::finished);
CHECK(loop.noted=="");
CHECK(loop.number("g_made")==20000*one.each);
CHECK(loop.number("g_gone")==loop.number("g_made"));
// Half as much again as is alive, 1024 at least, is added before a search begins, and as much twice more before it has ended.
CHECK(loop.most<static_cast<asUINT>(3*1024*one.each));
CHECK(loop.known()<100);
}
}
}

TEST_CASE("no single object pays for all that a destructor has made, and the next ones pay the rest")
{
GarbageFixture loop;
Watched::add_to(loop.script.engine);
static int most=0;
static int before=0;
most=0;
REQUIRE(loop.script.engine->RegisterGlobalFunction("void forget_counted()",asFUNCTION(+[]{before=Watched::counted;}),asCALL_CDECL)>=0);
REQUIRE(loop.script.engine->RegisterGlobalFunction("void note_counted()",asFUNCTION(+[]{most=std::max(most,Watched::counted-before);}),asCALL_CDECL)>=0);
CHECK(loop.run("array<watched@> g_all;int g_new=0;class maker{maker@ me;~maker(){for(int i=0;i<50000;++i)g_all.insert_last(watched());}}\n"
"class small{small@ me;}\nvoid make(){maker m;}\n"
"void main(){make();for(int i=0;i<200;++i){forget_counted();small s;note_counted();}}\n")==MainEnd::finished);
CHECK(most>1000);
// As much at the most for the new objects as for the search among the old ones
CHECK(most<=2*8192);
// Each has been looked at four times and is one of the old objects now.
asUINT young=0;
loop.script.engine->GetGCStatistics(nullptr,nullptr,nullptr,&young);
CHECK(young<100);
}

TEST_CASE("lines of objects whose destructors hand on the next one do not pile up")
{
// The next one is held for a moment, so a search that comes then finds the rest of the line alive. If that counted as in use at once, half as
// much could be added before the next search, and half as much again at each link.
for(const int length:{10,25}){
for(const std::string turn:{"wait(1);","yield();advance(1);","wait(1);advance(3);"}){
CAPTURE(length);
CAPTURE(turn);
GarbageFixture loop;
CHECK(loop.run(("void holder(dictionary@ held){enemy@ e;held.get(\"next\",@e);wait(3);}\nclass item{enemy@ owner;}\n"
"class enemy{enemy@ next;item@ carries=item();enemy(enemy@ after){@next=after;@carries.owner=this;}~enemy(){if(next !is null)coroutine(holder,{{\"next\",@next}});}}\n"
"void main(){for(int i=0;i<600;++i){for(int line=0;line<"+std::to_string(50/length)+";++line){enemy@ e;for(int k=0;k<"+std::to_string(length)+";++k)@e=enemy(e);}measure();"+turn+"}\n"
"for(int i=0;i<10000;++i)wait(5);}\n").c_str())==MainEnd::finished);
// Each link needs a search of its own, and these come at the least number of objects, as little is in use.
CHECK(loop.most<static_cast<asUINT>(1024*length));
CHECK(loop.known()<100);
}
}
}

TEST_CASE("objects whose destructors start a coroutine for them do not pile up in ever larger waves")
{
// One search runs the destructors of a whole wave, whose coroutines hold it for some turns, each with its arguments. If the next search took any
// of that for in use, or if others could take the place of a wave that goes, the wave after it could be larger.
struct Case{
int walls;
int each_turn;
int held_turns;
int bytes;
int argument_bytes;
int turns;
int most;
};
const Case cases[]={
{0,1000,1,0,0,300,4000},
{0,1000,3,0,0,300,8000},
{0,20,10,200000,200000,3000,1800},
{0,20,10,0,200000,3000,4500},
{20000,50,2,0,100000,3000,4000},
};
for(const Case& wave:cases){
CAPTURE(wave.walls);
CAPTURE(wave.each_turn);
CAPTURE(wave.held_turns);
CAPTURE(wave.argument_bytes);
std::string hold;
for(int i=0;i<wave.held_turns;++i)hold+="yield();";
GarbageFixture loop;
CHECK(loop.run(("int g_waiting=0;int g_running=0;int g_most=0;class wall{wall@ me;wall(){@me=this;}}\n"
"void holder(dictionary@ held){++g_running;enemy@ e;held.get(\"enemy\",@e);"+hold+"--g_running;}\n"
"class enemy{enemy@ me;array<uint8> data;enemy(){data.resize("+std::to_string(wave.bytes)+");++g_waiting;@me=this;}\n"
"~enemy(){--g_waiting;coroutine(holder,{{\"enemy\",@me},{\"more\",array<uint8>("+std::to_string(wave.argument_bytes)+")}});}}\n"
"void main(){array<wall@> walls;for(int i=0;i<"+std::to_string(wave.walls)+";++i)walls.insert_last(wall());\n"
"for(int i=0;i<"+std::to_string(wave.turns)+";++i){for(int k=0;k<"+std::to_string(wave.each_turn)+";++k)enemy();\n"
// The walls were new objects themselves, which allow more for the first ones
"if(i>"+std::to_string(wave.turns/3)+"&&g_waiting+g_running>g_most)g_most=g_waiting+g_running;yield();}\n"
"walls.resize(0);for(int i=0;i<10000;++i)wait(5);}\n").c_str())==MainEnd::finished);
CHECK(loop.number("g_most")>200);
CHECK(loop.number("g_most")<wave.most);
CHECK(loop.known()<100);
}
}

TEST_CASE("sparks that went with their enemy do not make the searches look at all that is in use more often")
{
// What destructors made does not count as in use at first, but for what is gone already. Or each few enemies would begin a search.
GarbageFixture loop;
Watched::add_to(loop.script.engine);
CHECK(loop.run("class item{watched@ w=watched();}\nclass spark{spark@ next;}\nclass enemy{enemy@ me;enemy(){@me=this;}~enemy(){for(int i=0;i<20;++i)spark();}}\n"
"void main(){array<item@> all;for(int i=0;i<10000;++i)all.insert_last(item());for(int i=0;i<10000;++i)enemy();\n"
"forget_looks();for(int i=0;i<50000;++i)enemy();}\n")==MainEnd::finished);
CHECK(Watched::looks<12*10000);
}

TEST_CASE("objects that take the place of others that went do not make the searches look at all that is in use more often")
{
// Twenty thousand shots are there all the time, in no ring. What went makes room for as many others, which need not hurry a search on.
GarbageFixture loop;
Watched::add_to(loop.script.engine);
CHECK(loop.run("class item{watched@ w=watched();}\nclass shot{shot@ next;}\n"
"void main(){array<item@> all;for(int i=0;i<10000;++i)all.insert_last(item());array<shot@> shots(20000);for(int i=0;i<60000;++i)@shots[i%20000]=shot();\n"
"forget_looks();for(int i=0;i<300000;++i)@shots[i%20000]=shot();}\n")==MainEnd::finished);
CHECK(Watched::looks<20*10000);
}

TEST_CASE("sparks in rings that went do not make the searches look at all that is in use more often either")
{
// The search after the one that ran their enemies' destructors finds them dead. If they counted as kept all the same, more and more of what is
// in use would be left out, until a thousand new objects were enough to look at all of it again.
GarbageFixture loop;
Watched::add_to(loop.script.engine);
CHECK(loop.run("class item{watched@ w=watched();}\nclass spark{spark@ me;spark(){@me=this;}}\nclass enemy{enemy@ me;enemy(){@me=this;}~enemy(){for(int i=0;i<5;++i)spark();}}\n"
"void main(){array<item@> all;for(int i=0;i<20000;++i)all.insert_last(item());for(int i=0;i<20000;++i){enemy();if(i%50==0)wait(5);}\n"
"forget_looks();for(int i=0;i<100000;++i){enemy();if(i%50==0)wait(5);}}\n")==MainEnd::finished);
CHECK(Watched::looks<70*20000);
}

TEST_CASE("lines that were handed on and went do not make the searches look at all that is in use more often either")
{
// Each search finds the rest of the lines alive because a destructor kept it. When all are gone, nothing is left that does not count as in use.
GarbageFixture loop;
Watched::add_to(loop.script.engine);
CHECK(loop.run("class item{watched@ w=watched();}\narray<enemy@> g_held;bool g_over=false;\n"
"class enemy{enemy@ next;enemy@ me;enemy(enemy@ after){@next=after;@me=this;}~enemy(){if(!g_over&&next !is null)g_held.insert_last(next);}}\n"
"void turn(){g_held.clear();wait(5);}\n"
"void main(){array<item@> all;for(int i=0;i<20000;++i)all.insert_last(item());for(int i=0;i<100;++i)wait(5);\n"
"for(int i=0;i<2000;++i){enemy@ e;for(int k=0;k<10;++k)@e=enemy(e);}for(int i=0;i<24;++i){turn();for(int k=0;k<60;++k)wait(100);}\n"
"forget_looks();for(int i=0;i<60000;++i){enemy(null);if(i%50==0)turn();}g_over=true;}\n")==MainEnd::finished);
CHECK(Watched::looks<18*20000);
}

TEST_CASE("lines that held much, were handed on and went do not make the searches look at all that is in use more often either")
{
// The same for the bytes: 20000 items hold 320 MB, and the 5000 enemies held 80. A destructor kept nearly all of them several times.
GarbageFixture loop;
Watched::add_to(loop.script.engine);
Watched::holds=16384;
CHECK(loop.run("class item{watched@ w=watched();}\narray<enemy@> g_held;bool g_over=false;\n"
"class enemy{enemy@ next;enemy@ me;watched@ w=watched();enemy(enemy@ after){@next=after;@me=this;}~enemy(){if(!g_over&&next !is null)g_held.insert_last(next);}}\n"
"void turn(){g_held.clear();wait(5);}\n"
"void main(){array<item@> all;for(int i=0;i<20000;++i)all.insert_last(item());for(int i=0;i<100;++i)wait(5);\n"
"for(int i=0;i<500;++i){enemy@ e;for(int k=0;k<10;++k)@e=enemy(e);}for(int i=0;i<24;++i){turn();for(int k=0;k<60;++k)wait(100);}\n"
"forget_looks();for(int i=0;i<20000;++i){enemy(null);if(i%50==0)turn();}g_over=true;}\n")==MainEnd::finished);
Watched::holds=0;
CHECK(Watched::looks<12*20000);
}

TEST_CASE("sparks that hold much and went do not make the searches look at all that is in use more often")
{
// The same for the bytes: 20000 items hold 320 MB, and the 32 KB of the sparks of each enemy are soon gone.
GarbageFixture loop;
Watched::add_to(loop.script.engine);
Watched::holds=16384;
CHECK(loop.run("class item{watched@ w=watched();}\nclass spark{watched@ w=watched();spark@ me;spark(){@me=this;}}\nclass enemy{enemy@ me;enemy(){@me=this;}~enemy(){for(int i=0;i<2;++i)spark();}}\n"
"void main(){array<item@> all;for(int i=0;i<20000;++i)all.insert_last(item());for(int i=0;i<20000;++i){enemy();if(i%50==0)wait(5);}\n"
"forget_looks();for(int i=0;i<100000;++i){enemy();if(i%50==0)wait(5);}}\n")==MainEnd::finished);
Watched::holds=0;
CHECK(Watched::looks<200*20000);
}

TEST_CASE("destructors that once made much and do not any more do not go on hurrying the searches")
{
// What waits weighs as much as destructors made before, which is less with each search that finds them making nothing.
GarbageFixture loop;
Watched::add_to(loop.script.engine);
CHECK(loop.run("class item{watched@ w=watched();}\nclass spark{array<int> held;spark@ me;spark(int size){held.resize(size);@me=this;}}\n"
"class enemy{enemy@ me;int size;enemy(int s){@me=this;size=s;}~enemy(){if(size>0)spark(size);}}\n"
"void main(){array<item@> all;for(int i=0;i<20000;++i)all.insert_last(item());for(int i=0;i<200;++i){enemy(200000);wait(5);}for(int i=0;i<3000;++i)wait(5);\n"
"forget_looks();for(int i=0;i<20000;++i){enemy(0);if(i%50==0)wait(5);}}\n")==MainEnd::finished);
CHECK(Watched::looks<50*20000);
}

TEST_CASE("lines that are handed on do not pile up in a loop that never waits either, also when their objects have many handles")
{
// Nothing but what the objects pay ends the searches here. What they may take depends on what the last search left, not the one under way.
for(const int handles:{0,64}){
CAPTURE(handles);
GarbageFixture loop;
CHECK(loop.run(("array<enemy@> g_held;bool g_over=false;array<enemy@> g_others("+std::to_string(handles)+");\n"
"class enemy{enemy@ next;enemy@ me;array<enemy@> others=g_others;enemy(enemy@ after){@next=after;@me=this;}~enemy(){if(!g_over&&next !is null)g_held.insert_last(next);}}\n"
"void main(){for(int i=0;i<g_others.length();++i)@g_others[i]=enemy(null);\n"
"for(int i=0;i<3000;++i){enemy@ e;for(int k=0;k<20;++k)@e=enemy(e);if(i%10==0)g_held.clear();measure();}g_over=true;}\n").c_str())==MainEnd::finished);
CHECK(loop.most<25000);
}
}

TEST_CASE("few objects that hold much and are handed on do not pile up either")
{
for(const int bytes:{200000,4000000}){
CAPTURE(bytes);
GarbageFixture loop;
Watched::add_to(loop.script.engine);
Watched::holds=bytes;
const std::int64_t before=asAddHeldMemory(0);
CHECK(loop.run("void holder(dictionary@ held){enemy@ e;held.get(\"next\",@e);wait(3);}\n"
"class enemy{enemy@ next;enemy@ me;watched@ w=watched();enemy(enemy@ after){@next=after;@me=this;}~enemy(){if(next !is null)coroutine(holder,{{\"next\",@next}});}}\n"
"void main(){for(int i=0;i<1500;++i){enemy@ e;for(int k=0;k<20;++k)@e=enemy(e);measure();wait(1);}for(int i=0;i<10000;++i)wait(5);}\n")==MainEnd::finished);
Watched::holds=0;
// What is added between two searches, 32 MB or two turns, once for each link.
CHECK(loop.most_bytes-before<20*std::max<std::int64_t>(32*1048576LL,2*20*bytes));
CHECK(loop.known()<100);
}
}

TEST_CASE("the bytes that destructors kept for good count as in use after some searches as well")
{
GarbageFixture loop;
Watched::add_to(loop.script.engine);
static asUINT looks;
REQUIRE(loop.script.engine->RegisterGlobalFunction("void note_looks()",asFUNCTION(+[]{looks=Watched::looks;}),asCALL_CDECL)>=0);
Watched::holds=100000;
CHECK(loop.run("class item{watched@ w=watched();}\nclass enemy{enemy@ me;item@ carries=item();enemy(){@me=this;}~enemy(){if(!g_over)g_ground.insert_last(carries);}}\n"
"class spark{spark@ me;watched@ w=watched();}\nbool g_over=false;array<item@> g_ground;\n"
"void main(){for(int i=0;i<4000;++i)enemy();while(g_ground.length()<4000){spark s;@s.me=s;}\n"
"forget_looks();for(int i=0;i<40000;++i){spark s;@s.me=s;}note_looks();g_over=true;}\n")==MainEnd::finished);
Watched::holds=0;
// The sparks take about two looks each, and some ten searches look at all the items.
CHECK(looks<2*40000+20*4000);
}

TEST_CASE("what destructors kept for good counts as in use after some searches, so these do not go on looking at it all the time")
{
GarbageFixture loop;
Watched::add_to(loop.script.engine);
static asUINT looks;
REQUIRE(loop.script.engine->RegisterGlobalFunction("void note_looks()",asFUNCTION(+[]{looks=Watched::looks;}),asCALL_CDECL)>=0);
CHECK(loop.run("class item{watched@ w=watched();}\nclass enemy{enemy@ me;item@ carries=item();enemy(){@me=this;}~enemy(){if(!g_over)g_ground.insert_last(carries);}}\n"
"class spark{spark@ me;}\nbool g_over=false;array<item@> g_ground;\n"
"void main(){for(int i=0;i<30000;++i)enemy();while(g_ground.length()<30000){spark s;@s.me=s;}\n"
"forget_looks();for(int i=0;i<300000;++i){spark s;@s.me=s;}note_looks();g_over=true;}\n")==MainEnd::finished);
// About ten searches look at all of it, and each looks twice at the most.
CHECK(looks<20*30000);
}

TEST_CASE("no single object pays for all the destructors that are to run, when these make objects")
{
// Many enemies die at once: not long ago made and in no ring, and old and in rings.
for(const char* before:{"","@e.target=e;"}){
for(const char* rest:{"","for(int i=0;i<2000;++i)wait(5);"}){
CAPTURE(before);
CAPTURE(rest);
GarbageFixture loop;
CHECK(loop.run((std::string("int g_made=0;int g_dead=0;int g_most=0;array<enemy@> g_all;\n"
"class spark{spark@ next;}\nclass enemy{enemy@ target;~enemy(){++g_dead;for(int i=0;i<20;++i){spark();++g_made;}}}\n"
"void main(){for(int i=0;i<4000;++i){enemy e;")+before+"g_all.insert_last(e);}"+rest+"g_all.clear();\n"
"for(int i=0;i<20000;++i){int before=g_made;spark s;@s.next=s;if(g_made-before>g_most)g_most=g_made-before;}}\n").c_str())==MainEnd::finished);
CHECK(loop.number("g_dead")==4000);
CHECK(loop.number("g_most")>500);
// Each object made counts as eight steps of the 8192 that one object pays at the most, for the new objects as for the search among the old
// ones, and the last destructor makes all of its own.
CHECK(loop.number("g_most")<=2*(8192/8+20));
}
}
// Many that one destructor has made, so they are new when they die.
GarbageFixture loop;
CHECK(loop.run("int g_made=0;int g_dead=0;int g_most=0;\n"
"class spark{spark@ next;}\nclass enemy{enemy@ target;~enemy(){++g_dead;for(int i=0;i<20;++i){spark();++g_made;}}}\n"
"class nest{nest@ next;~nest(){for(int i=0;i<4000;++i)enemy();}}\n"
"void main(){{nest n;}for(int i=0;i<20000;++i){int before=g_made;spark s;@s.next=s;if(g_made-before>g_most)g_most=g_made-before;}}\n")==MainEnd::finished);
CHECK(loop.number("g_dead")==4000);
CHECK(loop.number("g_most")>500);
CHECK(loop.number("g_most")<=2*(8192/8+20));
}

TEST_CASE("objects do not pile up behind destructors that each make very many")
{
GarbageFixture loop;
CHECK(loop.run("class spark{spark@ next;}\nclass maker{maker@ next;~maker(){for(int i=0;i<20000;++i)spark();}}\n"
"void main(){for(int i=0;i<60;++i){{maker m;}measure();}}\n")==MainEnd::finished);
CHECK(loop.most>=20000);
CHECK(loop.most<10*20000);
}

TEST_CASE("what destructors make does not pile up either when it is few objects that hold much")
{
struct Case{
std::string what;
std::string classes;
int turns;
int bytes;
std::int64_t limit;
};
const Case cases[]={
// Each enemy brings a hundred megabytes with the last of its sparks, which are gone before the next ones have brought as much again.
{"many from one","class spark{watched@ w=watched();}\nclass enemy{enemy@ me;~enemy(){for(int i=0;i<10000;++i)watched();}}\n",300,10000,600*1048576LL},
// The new one holds the old one, so that what the search leaves is garbage of many bytes.
{"handed on","class enemy{enemy@ me;enemy@ held;int depth=3;watched@ w=watched();~enemy(){if(depth>0){enemy e;e.depth=depth-1;@e.me=e;@e.held=this;}}}\n",1500,500000,400*1048576LL}};
for(const Case& one:cases){
CAPTURE(one.what);
GarbageFixture loop;
Watched::add_to(loop.script.engine);
Watched::holds=one.bytes;
const std::int64_t before=asAddHeldMemory(0);
CHECK(loop.run((one.classes+"void main(){for(int i=0;i<"+std::to_string(one.turns)+";++i){{enemy e;@e.me=e;}measure();yield();}for(int i=0;i<4000;++i)wait(5);}\n").c_str())==MainEnd::finished);
Watched::holds=0;
CHECK(loop.most_bytes-before<one.limit);
CHECK(loop.known()<100);
}
}

TEST_CASE("a class in a ring that only inherits its destructor still has its handles when that runs")
{
GarbageFixture loop;
CHECK(loop.run("int g_runs=0;int g_wrong=0;array<string> g_names;\n"
"class being{being@ friend;string name=\"a being\";dictionary facts;~being(){++g_runs;int n=0;if(friend is null||friend.name!=\"a being\"||!friend.facts.get(\"n\",n)||n!=7)++g_wrong;}}\n"
"class orc:being{int strength=1;}\nclass chief:orc{orc@ servant;}\n"
"void main(){for(int i=0;i<300;++i){orc a;chief b;@a.friend=b;@b.friend=a;@b.servant=a;a.facts.set(\"n\",7);b.facts.set(\"n\",7);}\n"
"for(int i=0;i<1000;++i)wait(5);}\n")==MainEnd::finished);
CHECK(loop.noted=="");
CHECK(loop.number("g_runs")==600);
CHECK(loop.number("g_wrong")==0);
CHECK(loop.known()<100);
}

TEST_CASE("what is held only for a while by one destructor after the other waits for the next round, and stays whole till its own has run")
{
// Each destructor keeps what its object holds until the next of its kind does the same. So the bags are free again only behind the round of
// the enemies, and the boxes behind that of the bags.
GarbageFixture loop;
CHECK(loop.run("bag@ g_bag;box@ g_box;gem@ g_gem;array<enemy@> g_all;int g_enemies=0;int g_bags=0;int g_boxes=0;int g_gems=0;int g_wrong=0;int g_early=0;\n"
"class gem{gem@ me;string name=\"a gem\";gem(){@me=this;}~gem(){++g_gems;if(name!=\"a gem\"||me !is this)++g_wrong;}}\n"
"class box{box@ me;gem@ holds=gem();box(){@me=this;}~box(){++g_boxes;if(g_box is this)++g_early;if(!whole(holds))++g_wrong;@g_gem=holds;}}\n"
"class bag{bag@ me;box@ holds=box();bag(){@me=this;}~bag(){++g_bags;if(g_bag is this)++g_early;if(!whole(holds))++g_wrong;@g_box=holds;}}\n"
"class enemy{enemy@ me;bag@ holds=bag();enemy(){@me=this;}~enemy(){++g_enemies;if(!whole(holds))++g_wrong;@g_bag=holds;}}\n"
"bool whole(gem@ g){return g !is null&&g.me is g&&g.name==\"a gem\";}\nbool whole(box@ b){return b !is null&&b.me is b&&whole(b.holds);}\nbool whole(bag@ b){return b !is null&&b.me is b&&whole(b.holds);}\n"
"void turns(int count){for(int i=0;i<count;++i)wait(5);}\n"
"void main(){for(int i=0;i<200;++i)g_all.insert_last(enemy());turns(400);g_all.clear();turns(1200);\n"
"if(!whole(g_bag)||!whole(g_box)||!whole(g_gem))++g_wrong;@g_bag=null;turns(400);@g_box=null;turns(400);@g_gem=null;turns(400);}\n")==MainEnd::finished);
CHECK(loop.noted=="");
CHECK(loop.number("g_enemies")==200);
CHECK(loop.number("g_bags")==200);
CHECK(loop.number("g_boxes")==200);
CHECK(loop.number("g_gems")==200);
CHECK(loop.number("g_wrong")==0);
CHECK(loop.number("g_early")==0);
CHECK(loop.known()<100);
}

TEST_CASE("one search goes three rounds of destructors, also for what they touched and let go of again")
{
zodiac_test::ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
asIScriptModule* const module=engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test","bag@ g_bag;box@ g_box;int g_enemies=0;int g_bags=0;int g_boxes=0;\n"
"class box{box@ me;box(){@me=this;}~box(){++g_boxes;}}\n"
"class bag{bag@ me;box@ holds=box();bag(){@me=this;}~bag(){++g_bags;@g_box=holds;}}\n"
"class enemy{enemy@ me;bag@ holds=bag();enemy(){@me=this;}~enemy(){++g_enemies;@g_bag=holds;}}\n"
"void make(){for(int i=0;i<200;++i)enemy();}\nvoid end(){@g_bag=null;@g_box=null;}\n")>=0);
REQUIRE(module->Build()>=0);
const auto call=[&](const char* name){
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(module->GetFunctionByName(name))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
engine->ReturnContext(context);
};
const auto number=[&](const char* name){return *static_cast<int*>(module->GetAddressOfGlobalVar(module->GetGlobalVarIndexByName(name)));};
// The engine's own steps would begin the search before all are there.
engine->SetEngineProperty(asEP_AUTO_GARBAGE_COLLECT,0);
call("make");
for(int look=0;look<8;++look)while(engine->GarbageCollect(asGC_NEW_OBJECTS,64)==1){}
while(engine->GarbageCollect(asGC_OLD_OBJECTS|asGC_START_SEARCH,64)==1){}
CHECK(number("g_enemies")==200);
// One bag is still held, and so is the box of the last bag that went.
CHECK(number("g_bags")==199);
CHECK(number("g_boxes")==198);
call("end");
for(int search=0;search<4;++search)while(engine->GarbageCollect(asGC_OLD_OBJECTS|asGC_START_SEARCH,64)==1){}
call("end");
while(engine->GarbageCollect(asGC_OLD_OBJECTS|asGC_START_SEARCH,64)==1){}
CHECK(number("g_bags")==200);
CHECK(number("g_boxes")==200);
asUINT left=0;
engine->GetGCStatistics(&left);
CHECK(left==0);
}

TEST_CASE("garbage that destructors hand on from one new object to the next does not allow more garbage")
{
zodiac_test::ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
asIScriptModule* const module=engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test","int g_gone=0;\n"
"class foe{foe@ next;foe@ me;int depth;foe(int d,foe@ n){depth=d;@next=n;@me=this;}~foe(){++g_gone;if(depth>0){foe f(depth-1,next);}}}\n"
"void make(){for(int i=0;i<2000;++i){foe a(10,null);foe@ last=a;for(int k=0;k<11;++k)@last=foe(0,last);@a.next=last;}}\n")>=0);
REQUIRE(module->Build()>=0);
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("void make()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
engine->ReturnContext(context);
const int* const gone=static_cast<int*>(module->GetAddressOfGlobalVar(module->GetGlobalVarIndexByName("g_gone")));
int before=-1;
int searches=0;
// None of these searches is asked for. If what one leaves counted as in use, the next would wait for half as much again.
while(*gone!=before){
before=*gone;
++searches;
for(int look=0;look<8;++look)while(engine->GarbageCollect(asGC_NEW_OBJECTS,64)==1){}
while(engine->GarbageCollect(asGC_OLD_OBJECTS,64)==1){}
}
// Fewer than 1024 objects begin no search, which may be 85 rings here.
CHECK(*gone>(2000-85)*22);
CHECK(searches<20);
}

TEST_CASE("what a new object of a destructor holds does not look alive for that")
{
// Each destructor makes objects that hold a part of its ring. The next search has to know them, or it takes that part for alive.
GarbageFixture loop;
CHECK(loop.run("int g_alive=0;int g_most=0;\n"
"class foe{foe@ next;foe@ held;int depth;array<uint8> data;foe(int d){depth=d;++g_alive;}~foe(){--g_alive;if(depth>0)for(int i=0;i<3;++i){foe f(depth-1);@f.held=next;}}}\n"
"void main(){for(int i=0;i<150000;++i){{foe a(2);foe b(0);@a.next=b;@b.next=a;}if(g_alive>g_most)g_most=g_alive;}}\n")==MainEnd::finished);
CHECK(loop.number("g_most")>1000);
CHECK(loop.number("g_most")<6000);
}

TEST_CASE("nor do the bytes of garbage that destructors hand on")
{
zodiac_test::ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
Watched::add_to(engine);
asIScriptModule* const module=engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test","class cargo{cargo@ me;watched@ w=watched();cargo(){@me=this;}}\n"
"class foe{cargo@ held;foe@ me;int depth;foe(int d,cargo@ c){depth=d;@held=c;@me=this;}~foe(){if(depth>0){foe f(depth-1,held);}}}\n"
"void make(){for(int i=0;i<40;++i){foe f(10,cargo());}}\n")>=0);
REQUIRE(module->Build()>=0);
const std::int64_t before=asAddHeldMemory(0);
Watched::holds=2*1048576;
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("void make()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
engine->ReturnContext(context);
Watched::holds=0;
CHECK(asAddHeldMemory(0)-before>40*2*1048576LL);
// The objects are too few to begin a search, and nothing is added any more.
for(int search=0;search<20;++search){
for(int look=0;look<8;++look)while(engine->GarbageCollect(asGC_NEW_OBJECTS,64)==1){}
while(engine->GarbageCollect(asGC_OLD_OBJECTS,64)==1){}
}
CHECK(asAddHeldMemory(0)-before<17*1048576LL);
}

TEST_CASE("what the search does for destructors is shared among the new objects")
{
GarbageFixture loop;
Watched::add_to(loop.script.engine);
static int most=0;
most=0;
REQUIRE(loop.script.engine->RegisterGlobalFunction("void note_looks()",asFUNCTION(+[]{most=std::max(most,Watched::looks);}),asCALL_CDECL)>=0);
// Lines of 50 rings of two, of which each keeps the next until another line does the same, so it takes all three rounds.
// An enemy is four objects, each of which pays, so the looks are noted behind each.
CHECK(loop.run("class enemy{enemy@ next;enemy@ m;watched@ w;enemy(int i,enemy@ b){paid();@next=b;@w=watched();paid();if(i>=0){@m=enemy(-1,null);@m.m=this;}}~enemy(){if(!g_over&&next !is null)@g_last=next;}}\n"
"void paid(){if(g_dropped)note_looks();forget_looks();}\nbool g_dropped=false;bool g_over=false;enemy@ g_last;array<enemy@> g_all;\n"
"void main(){for(int i=0;i<1500;++i){enemy@ e;for(int k=0;k<50;++k)@e=enemy(k,e);g_all.insert_last(e);}for(int i=0;i<3000;++i)wait(5);g_all.clear();\n"
"forget_looks();g_dropped=true;for(int i=0;i<300000;++i){enemy e(0,null);}\n"
// A destructor that puts something into a global while the game shuts down leaves it there.
"g_over=true;@g_last=null;}\n")==MainEnd::finished);
// The most one object pays, and the last step.
CHECK(most<8192+64);
}

TEST_CASE("the engine's flags for finding and for destroying alone are both steps of the one search")
{
for(const asDWORD flags:{asGC_ONE_STEP|asGC_DESTROY_GARBAGE,asGC_ONE_STEP|asGC_DETECT_GARBAGE}){
CAPTURE(flags);
zodiac_test::ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
asIScriptModule* const module=engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test","class pair{pair@ other;}\nvoid make(){for(int i=0;i<100;++i){pair a;pair b;@a.other=b;@b.other=a;}}\n")>=0);
REQUIRE(module->Build()>=0);
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("void make()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
engine->ReturnContext(context);
engine->GarbageCollect(flags,20000);
asUINT count=0;
engine->GetGCStatistics(&count);
CHECK(count==0);
}
}

TEST_CASE("levels go although their enemies keep what they carried, and the items know their owner")
{
GarbageFixture loop;
CHECK(loop.run("array<item@> g_ground;level@ g_level;int g_dead=0;\n"
"class item{enemy@ owner;}\n"
"class enemy{level@ home;item@ carries;enemy(level@ l){@home=l;@carries=item();@carries.owner=this;}~enemy(){++g_dead;g_ground.insert_last(carries);}}\n"
"class level{array<enemy@> enemies;array<int> map;level(){map.resize(250000);for(int i=0;i<100;++i)enemies.insert_last(enemy(this));}}\n"
"void main(){for(int turn=0;turn<30;++turn){g_ground.clear();@g_level=level();for(int i=0;i<400;++i){wait(5);measure();}}\n"
"@g_level=null;for(int i=0;i<1200;++i)wait(5);g_ground.clear();for(int i=0;i<1200;++i)wait(5);}\n")==MainEnd::finished);
CHECK(loop.noted=="");
CHECK(loop.number("g_dead")==3000);
CHECK(loop.known()<100);
// A level has a map of a megabyte and about 200 objects.
CHECK(loop.most<1500);
CHECK(loop.most_bytes<8*1024*1024);
}

TEST_CASE("the search sees that the script holds a ring, also when it moves on in it between any two steps")
{
constexpr const char* source=
"array<int> g_gone(10);int g_wrong=0;link@ g_held;\n"
"class link{int number;string name=\"one of the ring\";link@ before;link@ next;link(int n){number=n;}~link(){++g_gone[number];}}\n"
"class keeper{keeper@ me;link@ ring;int start;keeper(){@me=this;}~keeper(){@g_held=ring;for(int i=0;i<start;++i)@g_held=g_held.next;}}\n"
"void make(int start){keeper k;k.start=start;array<link@> all;for(int i=0;i<10;++i)all.insert_last(link(i));\n"
"for(int i=0;i<10;++i){@all[i].next=all[(i+1)%10];@all[(i+1)%10].before=all[i];}@k.ring=all[0];}\n"
"void back(){if(g_held !is null)@g_held=g_held.before;}\n"
"void on(){if(g_held !is null)@g_held=g_held.next;}\n"
"void look(){link@ l=g_held;for(int i=0;i<10;++i){if(l is null||l.name!=\"one of the ring\"||l.next.before !is l||g_gone[l.number]!=0){++g_wrong;return;}@l=l.next;}}\n"
"void drop(){@g_held=null;}\n"
"void done(){for(int i=0;i<10;++i)if(g_gone[i]!=1)++g_wrong;}\n";
for(const char* move:{"back","on"}){
for(int start=0;start<10;++start){
CAPTURE(move);
CAPTURE(start);
zodiac_test::ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
asIScriptModule* const module=engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test",source)>=0);
REQUIRE(module->Build()>=0);
const auto call=[&](const char* name){
asIScriptContext* const context=engine->RequestContext();
asIScriptFunction* const function=module->GetFunctionByName(name);
REQUIRE(context->Prepare(function)>=0);
if(function->GetParamCount()==1)REQUIRE(context->SetArgDWord(0,static_cast<asDWORD>(start))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
engine->ReturnContext(context);
};
const auto search=[&](const char* between){
int more=engine->GarbageCollect(asGC_OLD_OBJECTS|asGC_START_SEARCH,1);
while(more==1){
if(between)call(between);
more=engine->GarbageCollect(asGC_OLD_OBJECTS,1);
}
};
call("make");
for(int look=0;look<8;++look)while(engine->GarbageCollect(asGC_NEW_OBJECTS,64)==1){}
search(move);
search(move);
call("look");
call("drop");
search(nullptr);
search(nullptr);
call("done");
CHECK(*static_cast<int*>(module->GetAddressOfGlobalVar(module->GetGlobalVarIndexByName("g_wrong")))==0);
asUINT count=0;
engine->GetGCStatistics(&count);
CHECK(count==0);
}
}
}

TEST_CASE("every entry of a dictionary is work for the search, also one that refers to nothing")
{
zodiac_test::ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
asIScriptModule* const module=engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test","array<dictionary@> g_all;\nvoid fill(){for(int i=0;i<50;++i){dictionary d;for(int k=0;k<1000;++k)d.set(\"\"+k,k);g_all.insert_last(d);}}\n")>=0);
REQUIRE(module->Build()>=0);
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("void fill()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
engine->ReturnContext(context);
for(int look=0;look<8;++look)while(engine->GarbageCollect(asGC_NEW_OBJECTS,64)==1){}
while(engine->GarbageCollect(asGC_OLD_OBJECTS|asGC_START_SEARCH,64)==1){}
// The scheduler looks at the clock behind each piece. The search goes over each of the 50 dictionaries twice, and a piece is over behind one.
int pieces=1;
while(engine->GarbageCollect(pieces==1?asGC_OLD_OBJECTS|asGC_START_SEARCH:asGC_OLD_OBJECTS,64)==1)++pieces;
CHECK(pieces>=100);
}

TEST_CASE("one search destroys what its garbage has as members, not as handles, too")
{
zodiac_test::ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
asIScriptModule* const module=engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test","int g_gone=0;\n"
"class inner{inner@ me;inner(){@me=this;}~inner(){++g_gone;}}\n"
"class middle{inner a;middle@ me;middle(){@me=this;}~middle(){++g_gone;}}\n"
"class outer{middle b;outer@ me;outer(){@me=this;}~outer(){++g_gone;}}\n"
"void make(){for(int i=0;i<100;++i){outer o;}}\n")>=0);
REQUIRE(module->Build()>=0);
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("void make()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
engine->ReturnContext(context);
for(int look=0;look<8;++look)while(engine->GarbageCollect(asGC_NEW_OBJECTS,64)==1){}
while(engine->GarbageCollect(asGC_OLD_OBJECTS|asGC_START_SEARCH,64)==1){}
// The search the engine had begun on its own is behind us. This one finds what is left, all of it.
while(engine->GarbageCollect(asGC_OLD_OBJECTS|asGC_START_SEARCH,64)==1){}
CHECK(*static_cast<int*>(module->GetAddressOfGlobalVar(module->GetGlobalVarIndexByName("g_gone")))==300);
asUINT count=0;
engine->GetGCStatistics(&count);
CHECK(count==0);
}

TEST_CASE("the search keeps up with references whose memory nobody has told of, and many of what lives cost little")
{
{
// 300 references with each new object, and next to no memory
GarbageFixture loop;
Watched::add_to(loop.script.engine);
Watched::told=300;
CHECK(loop.run("class holder{holder@ me;watched@ held;holder(){@me=this;@held=watched();}}\n"
"void main(){for(int i=0;i<30000;++i){{holder h;}measure();}}\n")==MainEnd::finished);
Watched::told=0;
CHECK(loop.most>2000);
CHECK(loop.most<3*1024+1000);
}
{
// A million references that live, and small garbage beside them, which may grow to a sixteenth of that before the next search has to end
GarbageFixture loop;
Watched::add_to(loop.script.engine);
Watched::told=1000;
CHECK(loop.run("class pair{pair@ other;}\narray<watched@> g_map;\n"
"void main(){for(int i=0;i<1000;++i)g_map.insert_last(watched());for(int i=0;i<3000;++i)wait(5);forget_looks();\n"
"for(int i=0;i<100000;++i){{pair a;pair b;@a.other=b;@b.other=a;}if(i%100==0)measure();}}\n")==MainEnd::finished);
Watched::told=0;
CHECK(Watched::looks<20000);
CHECK(loop.most<1000+62500+5000);
}
}

TEST_CASE("destructors that touch, relink or keep their neighbours in large rings leave nothing behind")
{
struct Case{
std::string what;
std::string destructor;
};
const Case cases[]={
{"touch","next.touch();"},
{"leave the ring","if(next !is null)@next.before=before;if(before !is null)@before.next=next;"},
{"keep the next one","if(number%50==0)g_kept.insert_last(next);"},
{"hand the next one on","if(before !is null)before.more.insert_last(next);"}};
for(const Case& one:cases){
CAPTURE(one.what);
GarbageFixture loop;
CHECK(loop.run((std::string("int g_made=0;int g_gone=0;int g_wrong=0;array<link@> g_kept;\n"
"class link{int number;int looks=0;link@ before;link@ next;array<link@> more;string name;link(int n){number=n;name=\"number \"+n;++g_made;}void touch(){++looks;}~link(){++g_gone;if(name!=\"number \"+number)++g_wrong;")+one.destructor+"}}\n"
"void ring(int size){link@ first=link(0);link@ last=first;for(int i=1;i<size;++i){link@ l=link(i);@l.before=last;@last.next=l;@last=l;}@last.next=first;@first.before=last;}\n"
// What was kept goes on being held for a while, with the whole ring it is in.
"void main(){for(int i=0;i<400;++i){ring(i%4==0?300:3);if(i%20==0)yield();for(int k=0;k<g_kept.length();++k)if(g_kept[k].name!=\"number \"+g_kept[k].number)++g_wrong;if(i%7==0)g_kept.clear();measure();}\n"
"for(int k=0;k<10;++k){g_kept.clear();for(int i=0;i<1000;++i)wait(5);}}\n").c_str())==MainEnd::finished);
CHECK(loop.noted=="");
CHECK(loop.number("g_wrong")==0);
CHECK(loop.number("g_made")==100*300+300*3);
CHECK(loop.number("g_gone")==loop.number("g_made"));
CHECK(loop.known()<100);
CHECK(loop.most<16000);
}
}

namespace {
constexpr const char* ring_class=
"class ring{ring@ self;string name;ring(string n){name=n;@self=this;}~ring(){gone(this);}}\n"
"void make(string name){ring r(name);}\n"
"void turns(int count){for(int i=0;i<count;++i)wait(5);}\n";
}

TEST_CASE("a destructor the collection runs may do what any destructor may")
{
GarbageFixture loop;
CHECK(loop.run((std::string(ring_class)+
"coroutine@ g_job;\n"
"string g_wait,g_fine;\n"
"void job(){note(\"job\");while(true)wait(1000);}\n"
"void started(){note(\"started\");}\n"
"void gone(ring& r){\n"
"note(r.name);\n"
"if(r.name==\"throws\")throw(\"lost\");\n"
"if(r.name==\"waits\"){try{wait(5);}catch{g_wait=exception_info();}}\n"
"if(r.name==\"cancels\")g_job.cancel();\n"
"if(r.name==\"starts\")coroutine(started);\n"
"if(r.name==\"makes\")make(\"made\");\n"
"if(r.name==\"collects\")collect();\n"
"}\n"
"void main(){@g_job=coroutine(job);\n"
"array<string> names={\"throws\",\"waits\",\"cancels\",\"starts\",\"makes\",\"collects\"};\n"
"for(int i=0;i<names.length();++i){make(names[i]);turns(300);}turns(300);g_fine=g_job.running?\"running\":\"ended\";}\n").c_str())==MainEnd::finished);
CHECK(loop.noted=="job throws waits cancels starts started makes made collects ");
CHECK(loop.text("g_wait")=="wait() cannot be used inside a callback called by native code");
CHECK(loop.text("g_fine")=="ended");
CHECK(loop.lines.empty());
}

TEST_CASE("a coroutine a destructor starts in the idle time runs at once, not when the wait is over")
{
GarbageFixture loop;
CHECK(loop.run((std::string(ring_class)+
"int64 g_begun=0;\n"
"void started(){note(\"started\");}\n"
"void gone(ring& r){coroutine(started);}\n"
// The last wait is long; the search of the turn before it runs the destructor.
"void main(){make(\"a\");turns(4);wait(2000);wait(60000);note(\"main\");}\n").c_str())==MainEnd::finished);
CHECK(loop.noted=="started main ");
// Its turn came behind the destructor's without a sleep in between.
REQUIRE(loop.host.turn_starts.size()>=3);
const std::size_t last=loop.host.turn_starts.size()-1;
CHECK(loop.host.turn_starts[last]-loop.host.turn_starts[last-1]==60000000);
CHECK(loop.host.turn_starts[last-1]==loop.host.turn_starts[last-2]);
}

TEST_CASE("exit in a destructor the collection runs ends the game with its code")
{
for(const char* turn:{"wait(5)","advance(5);yield()","make(\"more\")"}){
CAPTURE(turn);
GarbageFixture loop;
CHECK(loop.run((std::string(ring_class)+
"void gone(ring& r){if(r.name==\"exits\"){note(\"exits\");exit(9);note(\"behind\");}}\n"
"void job(){while(true)wait(1000);}\n"
"void main(){coroutine(job);make(\"exits\");for(int i=0;i<100000;++i){"+turn+";}note(\"main\");}\n").c_str())==MainEnd::exited);
CHECK(loop.scheduler.exit_code()==9);
CHECK(loop.noted=="exits ");
}
}

TEST_CASE("an exit in a collected destructor holds up the end of the game by no other destructor")
{
// The rings are old when they are dropped, all at once, so the search between two turns finds them together.
GarbageFixture loop;
CHECK(loop.run("bool g_ended=false;int g_behind=0;array<ring@> g_all;\n"
"class ring{ring@ self;ring(){@self=this;}~ring(){if(g_ended){++g_behind;return;}g_ended=true;exit(9);}}\n"
"void main(){for(int i=0;i<200;++i){ring r;g_all.insert_last(r);}for(int i=0;i<50;++i)wait(5);g_all.clear();for(int i=0;i<1000;++i)wait(5);}\n")==MainEnd::exited);
CHECK(loop.scheduler.exit_code()==9);
CHECK(loop.number("g_behind")==0);
}

TEST_CASE("a destructor that makes the next object of its kind does not keep the game awake")
{
for(const char* made:{"ring r(\"next\")","ring r(\"next\");@r.self=null"}){
CAPTURE(made);
GarbageFixture loop;
CHECK(loop.run((std::string("int g_gone=0;\nclass ring{ring@ self;string name;ring(string n){name=n;@self=this;}~ring(){++g_gone;if(g_gone<1000000)next();}}\n"
"void next(){")+made+";}\n"
"void main(){next();for(int i=0;i<600;++i)wait(5);}\n").c_str())==MainEnd::finished);
CHECK(loop.number("g_gone")>0);
CHECK(loop.number("g_gone")<20000);
CHECK(loop.known()<100);
loop.set_number("g_gone",1000000);
}
}
