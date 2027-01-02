// Tests the watchdog of zodiac run (core/loop/watchdog.hpp). Most tests drive its clock: pass(ms) in a script moves it as work of that length would,
// and the watchdog looks at the script at each moment at which its thread would, so nothing depends on how fast the machine is. The interrupts
// that follow from a look are real. The tests at the end run the real thread through a ScriptRuntime; they expect no more of the time than
// that it passes.
#include "script_fixture.hpp"
#include <core/diagnostics.hpp>
#include <core/loop/scheduler.hpp>
#include <core/loop/watchdog.hpp>
#include <core/project_file.hpp>
#include <core/script_runtime.hpp>
#include <core/types/script_calls.hpp>
#include <platform/clock.hpp>
#ifndef _WIN32
#include <platform/signals_held.hpp>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

namespace {
namespace fs=std::filesystem;
using zodiac::loop::MainEnd;
using Lines=std::vector<std::string>;

// Keeps the lines, and calls on_line behind each.
class TellingSink final:public zodiac::DiagnosticSink{
public:
TellingSink(Lines& lines,std::function<void()>& on_line):lines_(lines),on_line_(on_line){}
void write(zodiac_log_level level,std::string_view line) noexcept override
{
CHECK(level==ZODIAC_LOG_WARNING);
lines_.emplace_back(line);
if(on_line_)on_line_();
}
private:
Lines& lines_;
std::function<void()>& on_line_;
};

std::string warning(int line,int limit_ms=250)
{
return "test:"+std::to_string(line)+": warning: the script ran for more than "+std::to_string(limit_ms)+" ms without wait()";
}
// The line number a warning names, 0 for anything else.
int line_of(const std::string& text)
{
int line=0;
const std::string_view rest=std::string_view(text).substr(std::min<std::size_t>(text.size(),5));
for(const char c:rest){
if(c<'0'||c>'9')break;
line=line*10+(c-'0');
}
return text==warning(line)?line:0;
}

// A script engine with the loop's functions and a watchdog of 250 ms, on one clock that moves only when a script calls pass(ms), or when
// the loop sleeps. The watchdog looks at each moment it asked for on the way. freeze(ms) moves the clock without a look until it is over, as
// when a debugger holds the process; pass_unseen(ms) passes and takes every interrupt back before the script sees it, as asInterruptScripts says
// may happen; stop() is a stop from outside; collect() a full garbage collection; run_apart(f) runs f on a context of its own; note(text) adds text to
// noted; told() says how many lines there are.
struct WatchFixture final:zodiac::loop::LoopHost{
zodiac_test::ScriptFixture script;
Lines lines;
std::function<void()> on_line;
std::string noted;
zodiac::Diagnostics diagnostics;
zodiac::loop::Scheduler scheduler;
zodiac::loop::Watchdog watchdog;
std::int64_t clock_us=1000000;
std::int64_t next_look_us=0;
int looks=0;
int passes=0;
WatchFixture():scheduler(script.engine,diagnostics,*this),watchdog(scheduler,diagnostics,250)
{
diagnostics.add_sink(std::make_unique<TellingSink>(lines,on_line));
zodiac::loop::register_loop(script.engine,scheduler);
asIScriptEngine* const engine=script.engine;
REQUIRE(engine->RegisterGlobalFunction("void pass(int ms)",asMETHOD(WatchFixture,pass),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(engine->RegisterGlobalFunction("void freeze(int ms)",asMETHOD(WatchFixture,freeze),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(engine->RegisterGlobalFunction("void pass_unseen(int ms)",asMETHOD(WatchFixture,pass_unseen),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(engine->RegisterGlobalFunction("void stop()",asMETHOD(WatchFixture,stop),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(engine->RegisterGlobalFunction("void collect()",asMETHOD(WatchFixture,collect),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(engine->RegisterGlobalFunction("void run_apart(coroutine_function@ function)",asFUNCTION(run_apart),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void note(const string&in text)",asMETHOD(WatchFixture,note),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(engine->RegisterGlobalFunction("int told()",asMETHOD(WatchFixture,told),asCALL_THISCALL_ASGLOBAL,this)>=0);
next_look_us=watchdog.look(clock_us);
}
~WatchFixture() override
{
scheduler.release();
script.engine->DiscardModule("test");
script.engine->GarbageCollect(asGC_FULL_CYCLE);
asInterruptScripts(nullptr);
}
void move_to(std::int64_t end_us)
{
while(next_look_us<=end_us){
clock_us=next_look_us;
++looks;
next_look_us=std::max(watchdog.look(clock_us),clock_us+1);
}
clock_us=end_us;
}
// A script that waits for something the watchdog should have done ends with a failure.
void pass(int ms)
{
move_to(clock_us+std::int64_t{ms}*1000);
if(++passes<100000)return;
CHECK_MESSAGE(false,"the script went on for too long");
asAbortScripts();
}
void freeze(int ms)
{
clock_us+=std::int64_t{ms}*1000;
next_look_us=watchdog.look(clock_us);
}
static void lose_request(){asInterruptScripts(nullptr);}
void pass_unseen(int ms)
{
pass(ms);
lose_request();
}
// Calls ask, and passes a second.
std::function<void()> ask;
void ask_and_pass()
{
ask();
pass(1000);
}
void stop(){scheduler.request_stop();}
void collect(){script.engine->GarbageCollect(asGC_FULL_CYCLE);}
void note(const zodiac::String& text){noted.append(text.bytes()).push_back(' ');}
int told() const{return static_cast<int>(lines.size());}
static void run_apart(asIScriptFunction* function)
{
asIScriptEngine* const engine=function->GetEngine();
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(function)>=0);
context->Execute();
engine->ReturnContext(context);
function->Release();
}
// The loop's host.
std::int64_t now_us() noexcept override{return clock_us;}
void begin_turn(std::int64_t) noexcept override{}
void end_turn(bool) noexcept override{}
void sleep_until(std::int64_t deadline_us) noexcept override{move_to(std::max(clock_us,deadline_us));}
void wake() noexcept override{}

asIScriptFunction* build(const std::string& source,const char* entry="main")
{
asIScriptModule* const module=script.engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test",source.c_str(),source.size())>=0);
const int built=module->Build();
INFO(script.messages);
REQUIRE(built>=0);
asIScriptFunction* const function=module->GetFunctionByName(entry);
REQUIRE(function!=nullptr);
return function;
}
MainEnd run(const std::string& source){return scheduler.run_main(build(source));}
int returned() const{return static_cast<int>(scheduler.main_context()->GetReturnDWord());}
};
}

TEST_CASE("watchdog: a loop that works for 300 ms and then waits is reported once with its file and line, however many turns repeat it")
{
WatchFixture game;
CHECK(game.run("void main()\n{\nfor(int turn=0;turn<50;++turn){\nfor(int i=0;i<30;++i)\npass(10);\nwait(5);\n}\n}\n")==MainEnd::finished);
REQUIRE(game.lines.size()==1);
const int line=line_of(game.lines[0]);
CHECK(line>=4);
CHECK(line<=5);
}

TEST_CASE("watchdog: the text names the file, the line and the limit")
{
WatchFixture game;
CHECK(game.run("void main()\n{\nwhile(told()==0)pass(10);\n}\n")==MainEnd::finished);
CHECK(game.lines==Lines{"test:3: warning: the script ran for more than 250 ms without wait()"});
}

TEST_CASE("watchdog: a loop is reported between its limit and three quarters more, and never before")
{
// The stretch begins at another moment between two looks each time.
for(int offset=0;offset<32;++offset){
CAPTURE(offset);
WatchFixture game;
game.pass(offset);
const std::int64_t begun_us=game.clock_us;
CHECK(game.run("void main()\n{\nwhile(told()==0)pass(1);\n}\n")==MainEnd::finished);
CHECK(game.lines==Lines{warning(3)});
CHECK(game.clock_us-begun_us>=250000);
// Half the limit of tracing, and a look before and behind it.
CHECK(game.clock_us-begun_us<=250000+125000+2*31250);
}
}

TEST_CASE("watchdog: whichever line of a slow loop or of its functions it meets, the loop is one place")
{
// The turns begin at other moments, so the looks fall on other lines each time. The functions stand before the loop.
WatchFixture game;
CHECK(game.run("void third(){\npass(7);\n}\nvoid first(){\npass(6);\nthird();\n}\nvoid second(int n){\nif(n>0)second(n-1);\npass(3);\n}\n"
"void main()\n{\nfor(int turn=0;turn<300;++turn){\nfor(int i=0;i<8;++i){\npass(5);\nfirst();\npass(4);\nsecond(3);\nthird();\n}\npass(turn%31);\nwait(5+turn%7);\n}\n}\n")==MainEnd::finished);
REQUIRE(game.lines.size()==1);
const int line=line_of(game.lines[0]);
CHECK(line>=15);
CHECK(line<=21);
}

TEST_CASE("watchdog: different slow places are reported each, also when the same wait() comes before them")
{
WatchFixture game;
CHECK(game.run("void load(){\nfor(int i=0;i<40;++i)\npass(10);\n}\nvoid think(){\nfor(int i=0;i<40;++i)\npass(9);\n}\n"
"void main()\n{\nfor(int i=0;i<30;++i)\npass(10);\nfor(int turn=0;turn<60;++turn){\nwait(5);\nif(turn%3==1)load();\nif(turn%3==2)think();\n}\n}\n")==MainEnd::finished);
REQUIRE(game.lines.size()==3);
CHECK(line_of(game.lines[0])>=11);
CHECK(line_of(game.lines[0])<=12);
CHECK(line_of(game.lines[1])>=2);
CHECK(line_of(game.lines[1])<=3);
CHECK(line_of(game.lines[2])>=6);
CHECK(line_of(game.lines[2])<=7);
}

TEST_CASE("watchdog: one slow function is one place, whoever calls it")
{
WatchFixture game;
CHECK(game.run("void load(){\nfor(int i=0;i<40;++i)\npass(10);\n}\nvoid other(){\nload();\n}\n"
"void main()\n{\nload();\nwait(5);\nload();\nwait(5);\nother();\nwait(5);\ncoroutine c(load);\nwait(5);\nwait(5);\n}\n")==MainEnd::finished);
REQUIRE(game.lines.size()==1);
CHECK(line_of(game.lines[0])>=2);
CHECK(line_of(game.lines[0])<=3);
}

TEST_CASE("watchdog: what lies around a reported place, or within one, is the same place")
{
// First one call of the function is slow by itself, then the loop around that call is, over more of its lines.
WatchFixture game;
CHECK(game.run("void work(int ms){\nfor(int i=0;i<ms/10;++i)\npass(10);\n}\n"
"void main()\n{\nfor(int turn=0;turn<20;++turn){\nfor(int i=0;i<8;++i){\nwork(turn>0?70:i==0?400:0);\nif(turn>0)pass(20);\n}\nwait(5);\n}\n}\n")==MainEnd::finished);
CHECK(game.lines.size()==1);
// The other way round: the loop first, then one of its calls alone.
WatchFixture other;
CHECK(other.run("void work(int ms){\nfor(int i=0;i<ms/10;++i)\npass(10);\n}\n"
"void main()\n{\nfor(int turn=0;turn<20;++turn){\nfor(int i=0;i<8;++i){\nwork(turn==0?40:i==0?400:0);\nif(turn==0)pass(50);\n}\nwait(5);\n}\n}\n")==MainEnd::finished);
REQUIRE(other.lines.size()==1);
CHECK(line_of(other.lines[0])>=7);
// Also when the script is not at a known line yet, or any more, as it is traced.
for(int begun=0;begun<32;++begun){
CAPTURE(begun);
WatchFixture around;
around.pass(begun);
CHECK(around.run("void work(int n){\nfor(int i=0;i<n;++i)\npass(5);\n}\nvoid main()\n{\nfor(int turn=0;turn<20;++turn){\nfor(int i=0;i<8;++i){\nwork(turn>0?1:i==0?80:0);\nif(turn>0)pass(40);\n}\nwait(5);\n}\n}\n")==MainEnd::finished);
CHECK(around.lines==Lines{warning(2)});
WatchFixture within;
within.pass(begun);
CHECK(within.run("void work(int n){\nfor(int i=0;i<n;++i)\npass(5);\n}\nvoid main()\n{\nfor(int turn=0;turn<2;++turn){\nif(turn==1){\npass(300);\nnote(\"on\");\n}\nfor(int i=0;i<(turn==0?14:1);++i){\nwork(turn==0?1:20);\nif(turn==0)pass(25);\n}\nwait(5);\n}\n}\n")==MainEnd::finished);
CHECK(within.lines==Lines{warning(12)});
}
}

TEST_CASE("watchdog: a known place grows by the lines that are seen of it later")
{
// Each turn overlaps the one before it, and the last one does not overlap the first. Without a loop the line is the one it is at.
WatchFixture game;
CHECK(game.run("void job(int turn){\nif(turn==0)pass(150);\nif(turn<=1)pass(150);\nif(turn>=1)pass(150);\nif(turn>=2)pass(150);\nturn=0;\n}\n"
"void main()\n{\nfor(int turn=0;turn<10;++turn){\njob(turn);\nwait(5);\n}\n}\n")==MainEnd::finished);
REQUIRE(game.lines.size()==1);
CHECK(line_of(game.lines[0])>=3);
CHECK(line_of(game.lines[0])<=4);
}

TEST_CASE("watchdog: work that several functions called from one line share is named by that line")
{
// Also when they run on contexts of their own, or are called back by native code.
for(const char* body:{"first();second();","run_apart(first);run_apart(second);","{one a;}{two b;}","a.sort(less);a.sort(more);"}){
CAPTURE(body);
WatchFixture game;
CHECK(game.run(std::string("void first(){pass(9);}\nvoid second(){pass(9);}\nclass one{~one(){pass(9);}}\nclass two{~two(){pass(9);}}\n"
"bool less(const int&in x,const int&in y){pass(9);return x<y;}\nbool more(const int&in x,const int&in y){pass(9);return x>y;}\nvoid main(){array<int> a={3,1,2};\nwhile(told()==0){")+body+"}\n}\n")==MainEnd::finished);
CHECK(game.lines==Lines{warning(8)});
}
}

namespace {
int interrupts_left=0;
}
TEST_CASE("watchdog: between two checks, and behind the last, a script is left alone")
{
// Somebody else's interrupt is still there after many looks, so none of them asked for one. The script has run for the first number of
// milliseconds then, and goes on for a second.
WatchFixture game;
std::function<void()> ask=[]{asInterruptScripts([](asIScriptContext*){asInterruptScripts(nullptr);++interrupts_left;});};
REQUIRE(game.script.engine->RegisterGlobalFunction("void ask_and_pass()",asMETHOD(WatchFixture,ask_and_pass),asCALL_THISCALL_ASGLOBAL,&game)>=0);
game.ask=ask;
for(int turn=0;turn<2;++turn)for(const int ms:{1190,3600,5200,8500,251000}){
CAPTURE(ms);
// The second turn comes to known places.
interrupts_left=0;
CHECK(game.run("void slow(){\nfor(int i=0;i<"+std::to_string(ms/(ms>10000?100:10))+";++i)\npass("+(ms>10000?"100":"10")+");\nask_and_pass();\n}\nvoid main(){\nslow();\nwait(5);\nslow();\n}\n")==MainEnd::finished);
CHECK(interrupts_left==2);
}
}

TEST_CASE("watchdog: scripts that wait in time are not reported, however long a turn or the game takes")
{
WatchFixture game;
CHECK(game.run("void job(){for(int i=0;i<20;++i){pass(100);wait(1);}}\nvoid lazy(){for(int i=0;i<20;++i){pass(100);yield();}}\n"
"void main()\n{\nfor(int i=0;i<4;++i){coroutine(job);coroutine(lazy);}\nfor(int i=0;i<100;++i){\npass(200);\nif(i%3==0)yield();\nelse wait(i);\n}\n}\n")==MainEnd::finished);
CHECK(game.looks>500);
CHECK(game.lines.empty());
}

TEST_CASE("watchdog: a coroutine is reported as main is, and each has a time of its own")
{
WatchFixture game;
CHECK(game.run("void quick(){\nwhile(true){\npass(200);\nwait(1);\n}\n}\nvoid slow(){\nwait(20);\nwhile(told()==0)\npass(5);\n}\n"
"void main()\n{\ncoroutine(quick);\ncoroutine c(slow);\nwhile(c.running){\npass(200);\nwait(1);\n}\n}\n")==MainEnd::finished);
REQUIRE(game.lines.size()==1);
CHECK(line_of(game.lines[0])>=9);
CHECK(line_of(game.lines[0])<=10);
}

TEST_CASE("watchdog: a loop that never ends is reported while it runs, and three times at all, each with its longer time")
{
WatchFixture game;
std::vector<std::int64_t> told_ms;
game.on_line=[&]{told_ms.push_back((game.clock_us-1000000)/1000);};
// 900 seconds.
CHECK(game.run("void main()\n{\nfor(int i=0;;++i){\npass(10);\nif(i==90000)exit(3);\n}\n}\n")==MainEnd::exited);
CHECK(game.scheduler.exit_code()==3);
CHECK(game.lines==Lines{warning(3),warning(3,2500),warning(3,25000)});
REQUIRE(told_ms.size()==3);
CHECK(told_ms[0]>=250);
CHECK(told_ms[0]<=450);
CHECK(told_ms[1]>=2500);
CHECK(told_ms[1]<=3600);
CHECK(told_ms[2]>=25000);
CHECK(told_ms[2]<=30100);
}

namespace {
// Runs a script that never ends until it has given count lines, or has run for seconds.
Lines first_lines(const std::string& source,std::size_t count,int seconds=60,int begun_ms=0)
{
WatchFixture game;
game.pass(begun_ms);
game.on_line=[&]{if(game.lines.size()==count)game.scheduler.request_stop();};
std::function<void()> passed=[&]{if(game.clock_us>1000000+seconds*std::int64_t{1000000})game.scheduler.request_stop();};
REQUIRE(game.script.engine->RegisterGlobalFunction("void check_time()",asMETHOD(std::function<void()>,operator()),asCALL_THISCALL_ASGLOBAL,&passed)>=0);
CHECK(game.run(source)==MainEnd::stopped);
return game.lines;
}
}

TEST_CASE("watchdog: a loop that never ends is reported behind something slow in the same stretch")
{
CHECK(first_lines("void load(){\nfor(int i=0;i<45;++i)\npass(10);\n}\nvoid main()\n{\nload();\nint frame=0;\nwhile(true){\n++frame;\npass(1);\n}\n}\n",3)==Lines{warning(2),warning(9,500),warning(9,2500)});
}

TEST_CASE("watchdog: a loop that never ends is reported behind a line that was slow before")
{
CHECK(first_lines("bool hang=false;\nvoid work(){\nfor(int i=0;i<150;++i)\npass(1);\n}\nvoid find_path(){\nwhile(hang)\npass(1);\n}\nvoid sounds(){\nwork();\n}\nvoid enemies(){\nwork();\nfind_path();\n}\n"
"void update(){\nsounds();\nenemies();\n}\nvoid main()\n{\nfor(int turn=0;;++turn){\nhang=turn==20;\nupdate();\nwait(5);\n}\n}\n",3)==Lines{warning(3),warning(7,500),warning(7,2500)});
}

TEST_CASE("watchdog: a loop that never ends is reported around a function that was slow before")
{
CHECK(first_lines("void load(){\nfor(int i=0;i<40;++i)\npass(10);\n}\nvoid main()\n{\nload();\nwait(5);\nwhile(true){\nload();\n}\n}\n",3)==Lines{warning(2),warning(9,2500),warning(9,25000)});
}

TEST_CASE("watchdog: the loop without wait is named, not one within it that ends by itself, wherever the looks fall")
{
for(int begun=0;begun<32;++begun){
CAPTURE(begun);
CHECK(first_lines("int64 sum=0;\nvoid update(){\nfor(int i=0;i<7;++i){\nsum+=i;\npass(1);\n}\n}\nvoid main()\n{\nint frame=0;\nwhile(true){\n++frame;\nupdate();\n}\n}\n",2,60,begun)==Lines{warning(11),warning(11,2500)});
}
}

TEST_CASE("watchdog: a loop is named by its first line, whatever its kind and what is within it")
{
struct Case{
const char* body;
int line;
};
// The first line of the body is 3.
const Case cases[]={
{"while(true)pass(1);",3},
{"while(true)\n{\npass(1);\n}",3},
{"for(;;)\npass(1);",3},
{"int n=0;\nfor(int i=0;i>=0;++i){\n++n;\npass(1);\n--i;\n}",4},
{"int n=0;\ndo{\npass(1);\n++n;\n}while(n>0);",5},
{"array<int> a={1,2,3};\nforeach(int one:a){\na.insert_last(one);\npass(2);\n}",4},
// Loops one behind the other, and one in the other.
{"while(true){\nfor(int i=0;i<3;++i)\npass(1);\nfor(int i=0;i<3;++i)\npass(1);\n}",3},
{"int n=0;\nwhile(true){\nif(n%2==0){\n++n;\npass(3);\ncontinue;\n}\nwhile(n%2==1){\n++n;\npass(3);\n}\n}",4},
{"for(int i=0;i<2;++i)\nfor(int j=0;j<3;++j)\npass(1);\nwhile(true)\nfor(int i=0;i<4;++i)\npass(2);",6},
// Functions that call one another, on contexts of their own and from native code.
{"while(true){\nouter();\n}",3},
{"while(true){\nrun_apart(outer);\n}",3},
{"while(true){\nslow s;\n}",3},
{"array<int> a={5,2,4,1,3};\nwhile(true){\na.sort(less);\n}",4},
{"while(true){\ntry{\nthrow(\"x\");\n}catch{\npass(1);\n}\n}",3},
// A loop at the very beginning of a function goes back to where the function is entered.
{"do{\n++rounds;\npass(1);\n}while(rounds>0);",4},
{"do{\ninner();\n++rounds;\n}while(rounds>0);",4},
{"do\npass(1);\nwhile(rounds==0);",4},
{"while(true){\nbeginning();\n}",3},
{"array<int> a={5,2,4,1,3};\nwhile(true){\na.sort(less_beginning);\n}",4},
};
for(const Case& one:cases){
CAPTURE(one.body);
const Lines lines=first_lines(std::string("void main()\n{\n")+one.body+"\n}\nclass slow{~slow(){inner();}}\nbool less(const int&in a,const int&in b){for(int i=0;i<3;++i)pass(1);return a<b;}\nvoid inner(){for(int i=0;i<4;++i)pass(1);}\nvoid outer(){inner();run_apart(inner);inner();}\n"
"int rounds=0;\nvoid beginning(){do{++rounds;pass(1);}while(rounds%3!=0);}\nbool less_beginning(const int&in a,const int&in b){do{++rounds;pass(1);}while(rounds%3!=0);return a<b;}\n",2);
CHECK(lines.size()==2);
for(const std::string& line:lines)CHECK((line==warning(one.line)||line==warning(one.line,500)||line==warning(one.line,2500)));
}
}

TEST_CASE("watchdog: a loop is named by its first line however many statements its body has")
{
// The loop is in line 11, or in line 12 where its first statement is that of its body.
struct Case{
const char* begin;
const char* end;
int line;
};
const Case cases[]={
{"while(true){\n++n;","}",11},
{"for(;;){\n++n;","}",11},
{"for(int i=0;i>=0;++i){\n++n;--i;","}",11},
{"do{\n++n;","}while(n>0);",12},
{"while(true){\n++n;\npass(1);\nif(n%3!=0)continue;","}",11},
{"for(int i=0;i>=0;++i){\n++n;--i;\npass(1);\nif(n%3!=0)continue;","}",11},
};
for(const Case& one:cases){
for(const int statements:{100,300,1000,5000}){
for(const bool calls:{false,true}){
CAPTURE(one.begin);
CAPTURE(statements);
CAPTURE(calls);
std::string source="void small(){\nfor(int i=0;i<3;++i)\n++calls;\n}\nint calls=0;\nvoid main()\n{\nint n=0;\nint m=0;\nfor(int i=0;i<3;++i)pass(1);\n"+std::string(one.begin)+"\n";
for(int i=0;i<statements;++i){
source+=i%2==0?"if(m>"+std::to_string(i)+")m=n;\n":"m=n+"+std::to_string(i)+";\n";
if(calls&&i%50==0)source+="small();\nfor(int k=0;k<2;++k)\n++m;\n";
}
source+="pass(20);\n"+std::string(one.end)+"\n}\n";
CHECK(first_lines(source,2)==Lines{warning(one.line),warning(one.line,2500)});
}
}
}
}

TEST_CASE("watchdog: a loop is named however deep the functions are that it calls, and however deep it is itself")
{
for(const int depth:{10,60,61,62,63,64,65,66,100,1000}){
CAPTURE(depth);
CHECK(first_lines("void deeper(int n){\nif(n>0)\ndeeper(n-1);\nelse pass(1);\n}\nvoid main()\n{\nwhile(true){\ndeeper("+std::to_string(depth)+");\n}\n}\n",2)==Lines{warning(8),warning(8,2500)});
// It begins while the script is traced from further out. Going 1000 deep takes more statements than the loop has in that time.
if(depth<1000)CHECK(first_lines("void deeper(int n){\nif(n>0)\ndeeper(n-1);\nelse{\nwhile(true)\nsmall();\n}\n}\nvoid main()\n{\npass(290);\ndeeper("+std::to_string(depth)+");\n}\nvoid small()\n{\npass(1);\n}\n",2)==Lines{warning(5),warning(5,2500)});
}
}

TEST_CASE("watchdog: a loop is named that begins while the script is traced, or whose round takes most of that time")
{
// The first statement that is traced does not come again, so only what is jumped back to shows the loop. Its function has more loops than are
// remembered, before it, in it, or both.
std::string many;
for(int i=0;i<20;++i)many+="for(int i=0;i<3;++i)++m;\n";
for(const bool before:{false,true}){
for(const char* body:{"++m;\n","for(int i=0;i<3;++i)for(int j=0;j<3;++j)++m;\n",many.c_str(),"++m;\nif(m%3!=0)continue;\n"}){
CAPTURE(before);
CAPTURE(body);
const std::string source=std::string("void main()\n{\nint m=0;\npass(290);++m;\n")+(before?many:"")+"while(true){\npass(1);\n"+body+"}\n}\n";
const int line=before?25:5;
CHECK(first_lines(source,2)==Lines{warning(line),warning(line,2500)});
}
}
// A round of 100 ms, and tracing from about 290 to 406: the first statement that is traced comes again at 390, the head of the loop at 315 and
// 415. What is jumped back to between is not its loop.
CHECK(first_lines("void main()\n{\nint m=0;\npass(15);\nwhile(true){\nfor(int i=0;i<3;++i)\n++m;\npass(25);\npass(25);\npass(25);\npass(25);\nfor(int i=0;i<3;++i)\n++m;\n}\n}\n",1)==Lines{warning(5)});
// The loop turns out to be longer than it looked, long after it was found.
CHECK(first_lines("void main()\n{\nint m=0;\npass(290);\n--m;\nwhile(true){\npass(1);\nif(++m<100)continue;\n++m;\n}\n}\n",1)==Lines{warning(6)});
CHECK(first_lines("void main()\n{\nint m=0;\npass(290);\n--m;\nwhile(true){\nfor(int i=0;i<(m<0?90:2);++i)\npass(1);\nm=1;\n}\n}\n",1)==Lines{warning(6)});
// The loop within the round, which goes round once in it, comes again before the round's own head does.
const Lines lines=first_lines("void main()\n{\nint m=0;\npass(290);\n++m;\nwhile(true){\nfor(int i=0;i<1;++i)\n++m;\npass(50);\npass(50);\n}\n}\n",1);
REQUIRE(lines.size()==1);
CHECK(line_of(lines[0])>0);
CHECK(line_of(lines[0])!=7);
}

TEST_CASE("watchdog: a loop is not mixed up with one before it in the same function")
{
WatchFixture game;
CHECK(game.run("void main()\n{\npass(290);\nfor(int i=0;i<3;++i)\npass(5);\npass(1);\nfor(int i=0;i<80;++i)\npass(1);\nwait(5);\n}\n")==MainEnd::finished);
CHECK(game.lines==Lines{warning(7)});
}

namespace {
// A program with one loop that never ends, and the line that is to be named. Every draw is of the generator itself, whose numbers are the same
// everywhere.
struct Endless{
std::string source;
int line;
bool slow_before;
};
class EndlessMaker{
public:
explicit EndlessMaker(std::uint32_t seed):random_(seed){}
Endless make(int most_statements)
{
const bool slow_before=below(2)==0;
add("int n=0;");
add("int m=0;");
add("string s;");
add("int calls=0;");
add("bool less(const int&in a,const int&in b){");
add("++calls;");
add("return a<b;");
add("}");
add("void small(int rounds){");
add("for(int i=0;i<rounds;++i)");
add("++calls;");
add("}");
add("void deeper(int depth){");
add("if(depth>0)");
add("deeper(depth-1);");
add("else ++calls;");
add("}");
add("void load(int ms){");
add("for(int i=0;i<ms;++i)");
add("pass(1);");
add("}");
add("void endless(int unused){");
statements(below(20),0);
if(slow_before){
if(below(2)==0){
add("for(int turn=0;turn<3;++turn){");
add("load("+std::to_string(below(600))+");");
add("wait(5);");
add("}");
}else add("load("+std::to_string(below(600))+");");
}
int line=line_;
const std::uint32_t kind=below(6);
if(kind==0)add("while(true){");
else if(kind==1)add("for(;;){");
else if(kind==2)add("for(int64 i=0;i>=0;++i){");
else if(kind==3){
// Its first statement is that of its body.
add("do{");
++line;
}else if(kind==4){
add("array<int> all={1,2};");
++line;
add("foreach(int one:all){");
}else{
add("bool on=true;");
++line;
add("while(on)");
add("{");
}
add("++n;");
if(kind==4)add("all.insert_last(n);");
const int body=below(3)==0?below(most_statements):below(120);
// The time of a round is at one place, or at two. A long one takes longer, so that the test does not.
add("pass("+std::to_string(below(4)+1+body/100)+");");
if(below(3)==0)add("if(n%"+std::to_string(below(5)+2)+"!=0)continue;");
statements(body/2,0);
if(below(2)==0)add("pass(1);");
if(below(4)==0)add("if(n%"+std::to_string(below(5)+2)+"==0)continue;");
statements(body-body/2,0);
add(kind==3?"}while(n>0);":"}");
add("}");
add("void dive(int depth){");
add("if(depth>0)");
add("dive(depth-1);");
add("else endless(0);");
add("}");
add("void main()");
add("{");
add(below(3)==0?"dive("+std::to_string(below(200))+");":"endless(0);");
add("}");
return{source_,line,slow_before};
}
private:
int below(std::uint32_t end){return static_cast<int>(random_()%end);}
void add(const std::string& text)
{
source_+=text+"\n";
++line_;
}
void statements(int count,int inside)
{
for(int i=0;i<count;++i){
const std::string number=std::to_string(below(1000));
const std::uint32_t kind=below(40);
const std::string counter="i"+std::to_string(++counters_);
if(kind<12)add("n+="+number+"%7+1;");
else if(kind<20)add("if(m>"+number+")m=0;");
else if(kind<26)add("m+="+number+";");
else if(kind<28)add("s=\"a\"+m;");
else if(kind==28){
add("switch(m%3){");
add("case 0:++m;break;");
add("case 1:m+=2;break;");
add("default:--m;");
add("}");
}else if(kind==29)add("small("+std::to_string(below(6))+");");
else if(kind==30&&inside==0)add("deeper("+std::to_string(below(100))+");");
else if(kind==31&&inside==0)add("{array<int> a={5,2,4,1,3};a.sort(less);}");
else if(kind==32&&inside<2){
add("for(int "+counter+"=0;"+counter+"<"+std::to_string(below(4))+";++"+counter+"){");
statements(below(4),inside+1);
add("}");
}else if(kind==33&&inside<2){
add("int "+counter+"="+std::to_string(below(4))+";");
add("while("+counter+"-->0){");
statements(below(4),inside+1);
if(below(2)==0)add("if(m%2==0)continue;");
add("++m;");
add("}");
}else if(kind==34&&inside<2){
add("int "+counter+"=0;");
add("do{");
add("++"+counter+";");
statements(below(3),inside+1);
add("}while("+counter+"<"+std::to_string(below(3)+1)+");");
}else add("++m;");
}
}
std::mt19937 random_;
std::string source_;
int line_=1;
int counters_=0;
};
}

TEST_CASE("watchdog: the loop that never ends is named in programs of random kinds and lengths")
{
for(std::uint32_t seed=0;seed<60;++seed){
CAPTURE(seed);
const Endless program=EndlessMaker(seed).make(2000);
WatchFixture game;
const std::string last=warning(program.line,2500);
game.on_line=[&]{if(game.lines.back().find("than 2500 ms")!=std::string::npos||game.lines.size()>4)game.scheduler.request_stop();};
CHECK(game.run(program.source)==MainEnd::stopped);
REQUIRE(!game.lines.empty());
CHECK(game.lines.back()==last);
if(!program.slow_before)CHECK(game.lines==Lines{warning(program.line),last});
}
}

TEST_CASE("watchdog: a loop whose round takes longer than it is traced is named at the longer time")
{
// The longest time is traced for the longest.
CHECK(first_lines("void part(){\nfor(int i=0;i<10;++i)\npass(75);\n}\nvoid main()\n{\nwhile(true){\npart();\npart();\n}\n}\n",3).back()==warning(7,25000));
CHECK(first_lines("void update(){\nfor(int i=0;i<20;++i)\npass(10);\n}\nvoid main()\n{\nint frame=0;\nwhile(true){\n++frame;\nupdate();\n}\n}\n",3)==Lines{warning(2),warning(8,2500),warning(8,25000)});
// Samples that came back to an earlier line show it at once.
for(int begun=0;begun<160;begun+=5){
CAPTURE(begun);
const Lines lines=first_lines("void part(){\nfor(int i=0;i<8;++i)\npass(10);\n}\nvoid main()\n{\nwhile(true){\npart();\npart();\n}\n}\n",1,60,begun);
REQUIRE(lines.size()==1);
CHECK(line_of(lines[0])>=7);
CHECK(line_of(lines[0])<=8);
}
}

TEST_CASE("watchdog: a loop that waits in each round is not the one that is named, however long its function")
{
// The slow work goes round the end of main's loop, from behind its wait to before it. Many statements stand around it.
for(int filler=0;filler<400;filler+=7){
CAPTURE(filler);
std::string more;
for(int i=0;i<filler;++i)more+="n+="+std::to_string(i)+";";
WatchFixture game;
CHECK(game.run("void main()\n{\nint n=0;\nfor(int turn=0;turn<4;++turn){\n"+more+"\nwait(5);\n"+more+"\nfor(int i=0;i<300;++i)\npass(1);\n}\n}\n")==MainEnd::finished);
CHECK(game.lines==Lines{warning(8)});
}
}

TEST_CASE("watchdog: a small loop that only happens to run while the script is traced is not named")
{
// Between slow work without a loop, and behind the slow one.
WatchFixture game;
CHECK(game.run("void small(){\nfor(int i=0;i<2;++i)\n{}\n}\nvoid load(int n){\n++n;\n++n;\n++n;\n++n;\n++n;\n++n;\nsmall();\n}\nvoid main()\n{\npass(35);load(0);\npass(35);load(1);\npass(35);load(2);\npass(35);load(3);\npass(35);load(4);\npass(35);load(5);\npass(35);load(6);\npass(35);load(7);\npass(35);load(8);\npass(35);load(9);\npass(35);load(10);\npass(35);load(11);\nwait(5);\n}\n")==MainEnd::finished);
REQUIRE(game.lines.size()==1);
CHECK(line_of(game.lines[0])>=16);
WatchFixture other;
CHECK(other.run("void small(){\nfor(int i=0;i<3;++i)\n{}\n}\nvoid main()\n{\nfor(int i=0;i<330;++i)\npass(1);\nsmall();\nfor(int i=0;i<3;++i)\n{}\nwait(5);\n}\n")==MainEnd::finished);
CHECK(other.lines==Lines{warning(7)});
// Two functions, of which the first takes the time, behind something else.
WatchFixture last;
CHECK(last.run("void small(){\nfor(int i=0;i<3;++i)\n{}\n}\nvoid load(){\nfor(int i=0;i<230;++i)\npass(1);\n}\nvoid main()\n{\npass(100);\nload();\nsmall();\nwait(5);\n}\n")==MainEnd::finished);
CHECK(last.lines==Lines{warning(6)});
}

TEST_CASE("watchdog: a loop is found behind one that ends while the script is traced")
{
CHECK(first_lines("void play(){\nwhile(true)\npass(1);\n}\nvoid main()\n{\nfor(int i=0;i<33;++i)\npass(10);\nplay();\n}\n",1)==Lines{warning(2)});
}

TEST_CASE("watchdog: every stretch is checked from the limit on, also behind a much longer one")
{
WatchFixture game;
CHECK(game.run("void think(){\nfor(int i=0;i<40;++i)\npass(10);\n}\nvoid main()\n{\nfor(int i=0;i<200;++i)\npass(10);\nwait(5);\nthink();\nwait(5);\n}\n")==MainEnd::finished);
CHECK(game.lines==Lines{warning(7),warning(2)});
}

TEST_CASE("watchdog: a loop that never ends is reported within a place that was slow for as long before")
{
CHECK(first_lines("bool hang=false;\nvoid search(){\nwhile(hang)\npass(10);\n}\nvoid load(){\nfor(int i=0;i<300;++i){\npass(10);\nif(i==5)search();\n}\n}\nvoid main()\n{\nload();\nwait(5);\nhang=true;\nload();\n}\n",4)==Lines{warning(7),warning(7,2500),warning(3,2500),warning(3,25000)});
}

TEST_CASE("watchdog: a check that is done is not done again when a request for it comes late")
{
// Between a look and the next: no time passes behind the loop.
WatchFixture game;
std::function<void()> ask=[&]{game.scheduler.interrupt_script();};
REQUIRE(game.script.engine->RegisterGlobalFunction("void ask()",asMETHOD(std::function<void()>,operator()),asCALL_THISCALL_ASGLOBAL,&ask)>=0);
CHECK(game.run("void load(){\nwhile(told()<2)\npass(1);\n}\nvoid main()\n{\nload();\nfor(int i=0;i<100;++i)\nask();\n}\n")==MainEnd::finished);
CHECK(game.lines==Lines{warning(2),warning(2,2500)});
}

TEST_CASE("watchdog: something slow in every turn is reported at each length once, not in each turn")
{
WatchFixture game;
CHECK(game.run("void load(){\nfor(int i=0;i<300;++i)\npass(10);\n}\nvoid main()\n{\nfor(int turn=0;turn<50;++turn){\nload();\nwait(5);\n}\n}\n")==MainEnd::finished);
CHECK(game.lines==Lines{warning(2),warning(2,2500)});
// Also when its length changes from turn to turn, and when it is around another.
WatchFixture other;
CHECK(other.run("void load(int n){\nfor(int i=0;i<n;++i)\npass(10);\n}\nvoid main()\n{\nfor(int turn=0;turn<60;++turn){\nfor(int i=0;i<turn%4+1;++i)\nload(turn*37%300);\nwait(5);\n}\n}\n")==MainEnd::finished);
CHECK(other.lines.size()<=6);
}

TEST_CASE("watchdog: what is slow in every turn is traced in the first turn, and later only until it comes back to the known place, or after 100 times the limit")
{
struct Case{
const char* load;
Lines lines;
// How often one() is called in one round of the known loop.
int round;
// And while a check at 100 times the limit traces, when there is one: 20 times the limit.
int last=0;
};
const Case cases[]={
// In a function that the loop calls, for 10 and for 100 times the limit.
{"void parse(){\nfor(int i=0;i<5;++i)\none();\n}\nvoid load(){\nfor(int i=0;i<200;++i)\nparse();\n}\n",{warning(6),warning(6,2500)},5},
{"void parse(){\nfor(int i=0;i<5;++i)\none();\n}\nvoid load(){\nfor(int i=0;i<1300;++i)\nparse();\n}\n",{warning(6),warning(6,2500),warning(6,25000)},5,1000},
// In one that native code calls.
{"bool less(const int&in a,const int&in b){\none();\nreturn a<b;\n}\nvoid load(){\narray<int> a;\nfor(int i=0;i<200;++i)a.insert_last(i*77%200);\na.sort(less);\n}\n",{warning(8),warning(8,2500)},1},
// On a context of its own.
{"void parse(){\nfor(int i=0;i<5;++i)\none();\n}\nvoid load(){\nfor(int i=0;i<200;++i)\nrun_apart(parse);\n}\n",{warning(6),warning(6,2500)},5},
// In the loop itself, also when further calls of the function are around it.
{"void load(){\nfor(int i=0;i<600;++i)\none();\n}\n",{warning(2),warning(2,2500)},0},
{"void walk(int n){\nfor(int i=0;i<3;++i){\nif(n>0)walk(n-1);\nelse one();\n}\n}\nvoid load(){walk(6);}\n",{warning(2),warning(2,2500)},0},
};
for(const Case& each:cases){
CAPTURE(each.load);
WatchFixture game;
int turn=0;
std::array<int,5> traced{};
std::function<void()> next=[&]{++turn;};
std::function<void()> one=[&]{
if(game.watchdog.tracing())++traced[turn];
game.pass(5);
};
asIScriptEngine* const engine=game.script.engine;
REQUIRE(engine->RegisterGlobalFunction("void next()",asMETHOD(std::function<void()>,operator()),asCALL_THISCALL_ASGLOBAL,&next)>=0);
REQUIRE(engine->RegisterGlobalFunction("void one()",asMETHOD(std::function<void()>,operator()),asCALL_THISCALL_ASGLOBAL,&one)>=0);
// Behind the turns comes something new, which is reported as ever.
const std::string source=std::string(each.load)+"void main()\n{\nfor(int i=0;i<4;++i){\nload();\nwait(5);\nnext();\n}\n";
CHECK(game.run(source+"for(int i=0;i<300;++i)\npass(1);\n}\n")==MainEnd::finished);
Lines all=each.lines;
all.push_back(warning(static_cast<int>(std::count(source.begin(),source.end(),'\n'))+1));
CHECK(game.lines==all);
CHECK(traced[0]>=100);
// At 10 times the limit, for a round at most.
for(std::size_t later=1;later<traced.size();++later)CHECK(traced[later]<=2*each.round+each.last);
}
}

TEST_CASE("watchdog: a loop that never ends in what a known place calls is reported as soon as anywhere else, however deep it is")
{
for(int depth=0;depth<70;depth+=depth<56?8:1){
CAPTURE(depth);
Lines lines=first_lines("bool hang=false;\nvoid small(){\npass(1);\n}\nvoid search(int n){\nif(n>0)search(n-1);\nwhile(hang)\nsmall();\n}\nvoid load(){\nfor(int i=0;i<300;++i){\npass(10);\nsearch(40);\n}\n}\n"
"void dive(int n){\nif(n>0)dive(n-1);\nelse load();\n}\nvoid main()\n{\ndive("+std::to_string(depth)+");\nwait(5);\nhang=true;\ndive("+std::to_string(depth)+");\n}\n",4);
// Where the stack is too deep to show the known place, the first line comes, too.
std::erase(lines,warning(7));
REQUIRE(lines.size()>=3);
CHECK(Lines(lines.begin(),lines.begin()+3)==Lines{warning(11),warning(11,2500),warning(7,2500)});
}
// The check in the known place is over when the script comes back to it, but the next one was due meanwhile.
WatchFixture game;
std::function<bool()> watched=[&]{return game.watchdog.tracing();};
REQUIRE(game.script.engine->RegisterGlobalFunction("bool watched()",asMETHOD(std::function<bool()>,operator()),asCALL_THISCALL_ASGLOBAL,&watched)>=0);
game.on_line=[&]{if(game.lines.size()==3)game.scheduler.request_stop();};
CHECK(game.run("bool hang=false;\nbool done=false;\nvoid parse(){\npass(5);\npass(5);\nif(hang&&watched()){\ndone=true;\npass(23000);\n}\n}\nvoid load(){\nfor(int i=0;i<260&&!done;++i)\nparse();\n}\n"
"void main()\n{\nload();\nwait(5);\nhang=true;\nload();\nwhile(true)\npass(1);\n}\n")==MainEnd::stopped);
CHECK(game.lines==Lines{warning(12),warning(12,2500),warning(21,25000)});
}

TEST_CASE("watchdog: a loop that never ends is reported around a place that was slow for 100 times the limit before")
{
// In a function it calls, also when the check comes in what that one calls, and in its own.
CHECK(first_lines("void find(int n){\nfor(int i=0;i<n;++i)\npass(10);\n}\nvoid main()\n{\nfind(3000);\nwait(5);\nwhile(true){\nfind(2);\n}\n}\n",4)==Lines{warning(2),warning(2,2500),warning(2,25000),warning(9,25000)});
CHECK(first_lines("void one(){\npass(5);\npass(5);\n}\nvoid find(int n){\nfor(int i=0;i<n;++i)\none();\n}\nvoid main()\n{\nfind(3000);\nwait(5);\nwhile(true){\nfind(2);\n}\n}\n",4)==Lines{warning(6),warning(6,2500),warning(6,25000),warning(13,25000)});
CHECK(first_lines("void main()\n{\nint n=3000;\nwhile(true){\nfor(int i=0;i<n;++i)\npass(10);\nif(n==3000)wait(5);\nn=2;\n}\n}\n",4)==Lines{warning(5),warning(5,2500),warning(5,25000),warning(4,25000)});
}

TEST_CASE("watchdog: a loop that never ends is reported within a place that was slow for 100 times the limit before")
{
// In its own function, where the loop around it is the known one, and beside a loop of it that was slow.
CHECK(first_lines("bool hang=false;\nvoid main()\n{\nfor(int turn=0;turn<2;++turn){\nfor(int i=0;i<3000;++i){\npass(10);\nwhile(hang)\npass(1);\n}\nwait(5);\nhang=true;\n}\n}\n",4)==Lines{warning(5),warning(5,2500),warning(5,25000),warning(7,25000)});
const Lines lines=first_lines("int slow=0;\nint hang=0;\nvoid work(){\nfor(int i=0;i<2;++i){\npass(1);\nwhile(hang>0){pass(1);check_time();}\n\nfor(int j=0;j<slow;++j)\npass(10);\n}\n}\nvoid main()\n{\nfor(int i=0;i<130;++i)work();\nwait(5);\nfor(int i=0;i<500;++i)work();\nwait(5);\nslow=1500;\nwork();\nwait(5);\nhang=1;\nwork();\n}\n",100,70);
CHECK(std::count(lines.begin(),lines.end(),warning(6,25000))==1);
}

TEST_CASE("watchdog: a known place that was seen as a part of another loop for a short time does not hide that loop when it never ends")
{
// The loop in line 3 is slow by itself, then the one around it for 400 ms, mostly in line 5, then that one never ends.
CHECK(first_lines("void work(int rounds,int n,int rest){\nfor(int r=0;r!=rounds;++r){\nfor(int i=0;i<n;++i)\npass(10);\npass(rest);\n}\n}\nvoid main()\n{\nwork(1,3000,0);\nwait(5);\nwork(100,0,4);\nwait(5);\nwork(-1,0,4);\n}\n",5)==Lines{warning(3),warning(3,2500),warning(3,25000),warning(2,2500),warning(2,25000)});
}

TEST_CASE("watchdog: lines that were seen of a function without a loop do not hide one of its loops when it never ends")
{
// Line 3 is over after 24.8 seconds, so it is the first one that the check at 25 seconds sees. That is the line of the loop, too.
std::string load="bool hang=false;\nvoid load(){\npass(11000);pass(500);pass(13300);while(hang){pass(1);check_time();}\n";
for(int i=0;i<40;++i)load+="pass(500);\n";
const Lines lines=first_lines(load+"}\nvoid main()\n{\nload();\nwait(5);\nhang=true;\nload();\n}\n",100,150);
CHECK(std::count(lines.begin(),lines.end(),warning(5,25000))==1);
CHECK(std::count(lines.begin(),lines.end(),warning(3,25000))==1);
}

TEST_CASE("watchdog: a loop is reported at 100 times the limit although only a line in it was before, when its rounds were too long")
{
const Lines lines=first_lines("void work(int rounds,int n){\nfor(int r=0;r!=rounds;++r){\npass(n);\npass(n);\npass(n);\npass(n);check_time();\n}\n}\nvoid main()\n{\nwork(120,8);\nwait(5);\nwork(2,4000);\nwait(5);\nwork(-1,5);\n}\n",100,75);
REQUIRE(lines.size()>=3);
CHECK(lines[1]==warning(2,2500));
CHECK(lines[2]!=warning(2,25000));
CHECK(lines.back()==warning(2,25000));
}

TEST_CASE("watchdog: a loop with long rounds in what a known place calls is reported at 10 times the limit by a line within it")
{
CHECK(first_lines("bool hang=false;\nvoid search(){\nwhile(hang){\npass(1500);\npass(1500);\n}\n}\nvoid load(){\nfor(int i=0;i<300;++i){\npass(10);\nsearch();\n}\n}\nvoid main()\n{\nload();\nwait(5);\nhang=true;\nload();\n}\n",3)==Lines{warning(9),warning(9,2500),warning(3,2500)});
}

TEST_CASE("watchdog: work without a loop that is slow for 10 times the limit in every turn gives one line for it, not one for each line it is seen at")
{
std::string source="void load(int first){\npass(first);\n";
for(int i=0;i<16;++i)source+="pass(250);\n";
WatchFixture game;
CHECK(game.run(source+"}\nvoid main()\n{\nfor(int turn=0;turn<20;++turn){\nload(1000-turn*50);\nwait(5);\n}\n}\n")==MainEnd::finished);
CHECK(std::count_if(game.lines.begin(),game.lines.end(),[](const std::string& line){return line.find("than 2500 ms")!=std::string::npos;})==1);
}

TEST_CASE("watchdog: work that is slow for 100 times the limit in every turn gives no line twice, and none that is only a sample")
{
// The known loop is in line 5. In the later turns a round of it takes longer than is traced, so the tracing sees only what it calls: a loop,
// which gets its lines once, or no loop and another line in each turn.
struct Case{
const char* part;
std::size_t most;
};
for(const Case& one:{Case{"for(int i=0;i<n;++i)pass(10);",5},Case{"pass(n);\npass(n);\npass(n);\npass(n);\npass(n);\npass(n);\npass(n);\npass(n);\npass(n);\npass(n);",3}}){
CAPTURE(one.part);
WatchFixture game;
CHECK(game.run("void main()\n{\nload(3000,1,0);\nwait(5);\nfor(int turn=0;turn<12;++turn){\nload(6,550,turn*370);\nwait(5);\n}\n}\nvoid load(int rounds,int n,int first){\npass(first);\nfor(int i=0;i<rounds;++i)\npart(n);\n}\nvoid part(int n){\n"+std::string(one.part)+"\n}\n")==MainEnd::finished);
const Lines& lines=game.lines;
CHECK(std::count_if(lines.begin(),lines.end(),[](const std::string& line){return line.find("than 25000 ms")!=std::string::npos;})<=(one.most==5?2:1));
Lines sorted=lines;
std::sort(sorted.begin(),sorted.end());
CHECK(std::adjacent_find(sorted.begin(),sorted.end())==sorted.end());
}
}

TEST_CASE("watchdog: a loop in a function that is called again and again is named, though each call is short")
{
std::string source="void part(){\nfor(int i=0;i<3;++i)\npass(3);\n}\nvoid main()\n{\n";
for(int i=0;i<40;++i)source+="part();\n";
WatchFixture game;
CHECK(game.run(source+"wait(5);\n}\n")==MainEnd::finished);
CHECK(game.lines==Lines{warning(2)});
}

TEST_CASE("watchdog: a sort is named, not the loop in the function it calls")
{
WatchFixture game;
CHECK(game.run("bool less(const int&in a,const int&in b){\nfor(int i=0;i<30;++i)\npass(1);\nreturn a<b;\n}\nvoid main()\n{\narray<int> a={5,2,4,1,3,9,7,8,6};\na.sort(less);\nwait(5);\n}\n")==MainEnd::finished);
CHECK(game.lines==Lines{warning(9)});
// Also when one of the calls takes most of the time that is traced.
WatchFixture other;
CHECK(other.run("int calls=0;\nbool less(const int&in a,const int&in b){\n++calls;\nfor(int i=0;i<(calls==6?200:3);++i)\npass(1);\nreturn a<b;\n}\nvoid main()\n{\npass(290);\narray<int> a={5,2,4,1,3,9,7,8,6};\na.sort(less);\nwait(5);\n}\n")==MainEnd::finished);
CHECK(other.lines==Lines{warning(12)});
}

TEST_CASE("watchdog: of two destructors without a script around them, the later one is named")
{
WatchFixture game;
CHECK(game.run("int gone=0;\nclass first{\n~first(){\npass(240);\n++gone;\n}\n}\nclass second{\n~second(){\npass(5);\npass(5);\npass(100);\n++gone;\n}\n}\nclass holder{\nholder@ self;\nsecond b;\nfirst a;\n}\nint main()\n{\n{holder h;@h.self=h;}\nfor(int i=0;i<3000&&gone<2;++i)wait(20);\nwait(5);\nreturn gone;\n}\n")==MainEnd::finished);
CHECK(game.returned()==2);
REQUIRE(game.lines.size()==1);
CHECK(line_of(game.lines[0])>=9);
CHECK(line_of(game.lines[0])<=13);
}

TEST_CASE("watchdog: without a loop, the place is the nearest function that all the slow work is in")
{
for(const char* work:{"first();second();first();second();first();second();first();second();","run_apart(first);run_apart(second);run_apart(first);run_apart(second);run_apart(first);run_apart(second);run_apart(first);run_apart(second);"}){
WatchFixture game;
CHECK(game.run(std::string("void first(){\npass(35);\npass(35);\n}\nvoid second(){\npass(35);\npass(35);\n}\nvoid load(){\n")+work+"\n}\nvoid main()\n{\nload();\nwait(5);\n}\n")==MainEnd::finished);
CHECK(game.lines==Lines{warning(10)});
}
}

TEST_CASE("watchdog: many destructors that one collection runs are named by their own line")
{
WatchFixture game;
CHECK(game.run("int gone=0;\nclass slow{\nslow@ self;\n~slow(){\npass(5);\n++gone;\n}\n}\nint main()\n{\nfor(int i=0;i<100;++i){slow s;@s.self=s;}\nwait(5);\ncollect();\nfor(int i=0;i<100;++i)wait(5);\nreturn gone;\n}\n")==MainEnd::finished);
CHECK(game.returned()==100);
CHECK(!game.lines.empty());
CHECK(game.lines.size()<=2);
// Without a script around them, in the round between two turns: one object that goes there has them all.
WatchFixture alone;
CHECK(alone.run("int gone=0;\nclass slow{\n~slow(){\n++gone;\npass(5);\n}\n}\nclass holder{\nholder@ self;\narray<slow@> all;\n}\nint main()\n{\n{holder h;@h.self=h;for(int i=0;i<100;++i)h.all.insert_last(slow());}\nfor(int i=0;i<3000&&gone<100;++i)wait(20);\nwait(5);\nreturn gone;\n}\n")==MainEnd::finished);
CHECK(alone.returned()==100);
REQUIRE(alone.lines.size()==1);
CHECK(line_of(alone.lines[0])>=4);
CHECK(line_of(alone.lines[0])<=6);
}

TEST_CASE("watchdog: a stretch that ends while it is traced is reported, and nothing is left for the next")
{
for(int ms=240;ms<420;ms+=3){
CAPTURE(ms);
WatchFixture game;
CHECK(game.run("void main()\n{\nfor(int i=0;i<"+std::to_string(ms)+";++i)\npass(1);\nfor(int i=0;i<30;++i){\nwait(1);\npass(200);\n}\n}\n")==MainEnd::finished);
// A look every 31.25 ms, the first one at any moment in the stretch.
if(ms>250+2*32)CHECK(game.lines==Lines{warning(3)});
else if(ms<=250)CHECK(game.lines.empty());
else CHECK((game.lines.empty()||game.lines==Lines{warning(3)}));
CHECK(!game.watchdog.tracing());
}
}

TEST_CASE("watchdog: a stop at any moment of a check stops the script at that statement, without a line")
{
for(const char* body:{"while(true)step();","while(true)for(int i=0;i<3;++i)step();","array<int> a={3,1,2};while(true)a.sort(function(x,y){step();return x<y;});","while(true){steps s;}","string t=\"a text that is long enough that it is on the heap\";while(true){steps s;string u=t+t;if(u!=t)continue;}","while(true)run_apart(function(){step();});","coroutine(function(){while(true)step();});while(true)wait(1);"}){
CAPTURE(body);
for(int stop_ms=200;stop_ms<420;stop_ms+=5){
CAPTURE(stop_ms);
WatchFixture game;
std::size_t lines_then=0;
std::function<void()> step=[&]{
game.pass(1);
if(game.clock_us<1000000+stop_ms*1000)return;
if(!game.scheduler.stop_requested())lines_then=game.lines.size();
else CHECK_MESSAGE(false,"the script went on behind the stop");
game.scheduler.request_stop();
};
REQUIRE(game.script.engine->RegisterGlobalFunction("void step()",asMETHOD(std::function<void()>,operator()),asCALL_THISCALL_ASGLOBAL,&step)>=0);
CHECK(game.run(std::string("class steps{~steps(){step();}}\nvoid main()\n{\n")+body+"\n}\n")==MainEnd::stopped);
CHECK(game.lines.size()==lines_then);
}
}
}

TEST_CASE("watchdog: whoever reads the warning can stop the loop that never ends")
{
for(const char* body:{"while(true)pass(10);","coroutine_function@ f=function(){pass(10);};while(true)f();","array<int> a={3,1,2};while(true)a.sort(function(x,y){pass(10);return x<y;});","while(true){slow s;}","while(true)run_apart(function(){pass(10);});"}){
CAPTURE(body);
WatchFixture game;
game.on_line=[&]{game.scheduler.request_stop();};
CHECK(game.run(std::string("class slow{~slow(){pass(10);}}\nvoid main(){\n")+body+"\nnote(\"never\");}\n")==MainEnd::stopped);
CHECK(game.lines.size()==1);
CHECK(game.noted.empty());
}
}

TEST_CASE("watchdog: a slow sort finishes with the right order and no exception while it is interrupted, and its line is named")
{
WatchFixture game;
CHECK(game.run("int calls=0;\nbool less(const int&in a,const int&in b){\n++calls;\npass(1);\nreturn a<b;\n}\n"
"int main()\n{\nfor(int round=0;round<5;++round){\narray<int> a;\nfor(int i=0;i<500;++i)a.insert_last((i*7919)%500);\n"
"try{a.sort(less);}catch{return 1;}\nfor(int i=0;i<500;++i)if(a[i]!=i)return 2;\nwait(5);\n}\nreturn calls>2500?0:3;\n}\n")==MainEnd::finished);
CHECK(game.returned()==0);
// Each sort takes more than ten times the limit.
CHECK(game.lines==Lines{warning(12),warning(12,2500)});
}

TEST_CASE("watchdog: a slow destructor is named wherever it runs, and comes to its end")
{
constexpr const char* classes="int gone=0;\nclass slow{\nslow@ self;\n~slow(){\nfor(int i=0;i<40;++i)\npass(10);\n++gone;\n}\n}\nvoid job(){\nslow s;\nwait(1000000);\n}\nvoid crash(){\nslow s;\nthrow(\"crash\");\n}\n";
struct Case{
const char* what;
const char* body;
};
const Case cases[]={
{"behind a function","{slow s;}"},
{"in a full collection","{slow s;@s.self=s;}collect();"},
{"in the collection between two turns","{slow s;@s.self=s;}for(int i=0;i<1000&&gone==0;++i)wait(20);"},
{"in the clean-up of a cancelled coroutine","coroutine c(job);wait(1);c.cancel();"},
{"in the clean-up of one that crashed","coroutine c(crash);wait(1);"},
{"on the way to a catch block","try{crash();}catch{}"},
};
for(const Case& one:cases){
CAPTURE(one.what);
WatchFixture game;
CHECK(game.run(std::string(classes)+"int main()\n{\n"+one.body+"\nwait(5);\nreturn gone;\n}\n")==MainEnd::finished);
CHECK(game.returned()==1);
REQUIRE(game.lines.size()==1);
CHECK(line_of(game.lines[0])>=5);
CHECK(line_of(game.lines[0])<=7);
}
}

TEST_CASE("watchdog: what cannot wait and holds up no game is not reported: initializers, the end of the game and on_exit")
{
WatchFixture game;
const std::string source="int work(){\nfor(int i=0;i<40;++i)\npass(10);\nreturn 1;\n}\nint g_first=work();\nclass slow{~slow(){work();}}\nslow g_last;\n"
"void job(){slow s;wait(1000000);}\nvoid main()\n{\nslow@ mine=slow();\ncoroutine(job);\nwait(5);\n@g_keep=mine;\n}\nslow@ g_keep;\nvoid on_exit(){work();note(\"saved\");}\n";
CHECK(game.run(source)==MainEnd::finished);
game.scheduler.main_context()->Unprepare();
game.scheduler.run_on_exit(game.script.engine->GetModule("test")->GetFunctionByName("on_exit"));
CHECK(game.noted=="saved ");
CHECK(game.lines.empty());
}

TEST_CASE("watchdog: behind a native function that takes long, the line is the one the script goes on at")
{
WatchFixture game;
CHECK(game.run("void main()\n{\npass(5);\npass(400);\nnote(\"on\");\nwait(5);\n}\n")==MainEnd::finished);
CHECK(game.lines==Lines{warning(5)});
CHECK(game.noted=="on ");
// Also when it goes on with nothing but a wait.
WatchFixture last;
CHECK(last.run("void main()\n{\npass(400);\nwait(5);\n}\n")==MainEnd::finished);
CHECK(last.lines==Lines{warning(4)});
}

TEST_CASE("watchdog: a request nobody has seen does not blame the next script")
{
// The first coroutine ends, or waits, in the statement during which the time runs out.
for(const char* slow:{"void slow(){pass(400);}","void slow(){for(int i=0;i<3;++i)late(400);}","void slow(){try{late(400);throw(\"x\");}catch{}}"}){
CAPTURE(slow);
WatchFixture game;
REQUIRE(game.run(std::string("void late(int ms){pass(ms);}\nvoid quick(){\nfor(int i=0;i<50;++i){\nnote(\"q\");\nwait(1);\n}\n}\n")+slow+"\n"
"void main()\n{\ncoroutine a(slow);\ncoroutine b(quick);\nwhile(a.running||b.running)\nwait(5);\n}\n")==MainEnd::finished);
for(const std::string& line:game.lines){
CAPTURE(line);
CHECK((line==warning(1)||line==warning(8)||line==warning(1,500)||line==warning(8,500)||line==warning(1,1000)||line==warning(8,1000)));
}
}
}

TEST_CASE("watchdog: a request that comes with the end of a turn does not blame the next script")
{
// The time runs out in the very statement that waits, so the next statement is the other coroutine's.
for(const int ms:{300,450,1100}){
CAPTURE(ms);
WatchFixture game;
std::function<int()> late=[&]{game.pass(ms);return 1;};
REQUIRE(game.script.engine->RegisterGlobalFunction("int late()",asMETHOD(std::function<int()>,operator()),asCALL_THISCALL_ASGLOBAL,&late)>=0);
CHECK(game.run("void slow(){\nfor(int i=0;i<5;++i)wait(late());\n}\nvoid quick(){\nfor(int i=0;i<20;++i){\nnote(\"q\");\nwait(1);\n}\n}\nvoid main()\n{\ncoroutine b(quick);\ncoroutine a(slow);\nwhile(a.running||b.running)\nwait(5);\n}\n")==MainEnd::finished);
CHECK(game.lines.empty());
}
}

TEST_CASE("watchdog: time in which the whole process stood still is not the script's")
{
WatchFixture game;
CHECK(game.run("void main()\n{\nfor(int i=0;i<20;++i){\npass(50);\nfreeze(3600000);\npass(50);\nwait(5);\n}\n}\n")==MainEnd::finished);
CHECK(game.lines.empty());
// But a loop that goes on behind it is found.
CHECK(game.run("void main()\n{\nfreeze(3600000);\nwhile(told()==0)pass(10);\n}\n")==MainEnd::finished);
CHECK(game.lines==Lines{warning(4)});
}

TEST_CASE("watchdog: a request that gets lost is made again")
{
WatchFixture game;
int passed=0;
game.on_line=[&]{passed=static_cast<int>((game.clock_us-1000000)/1000);};
CHECK(game.run("void main()\n{\nfor(int i=0;i<60;++i)\npass_unseen(10);\nfor(int i=0;i<40;++i)\npass(10);\n}\n")==MainEnd::finished);
CHECK(game.lines.size()==1);
CHECK(passed>=600);
CHECK(passed<=700);
}

TEST_CASE("watchdog: a stop and the watchdog's request meet in every order, and the game stops at that statement")
{
// Within one native call each, so both are there when the script comes to its next statement. The stop comes first: no warning any more.
struct Case{
const char* name;
std::function<void(WatchFixture&)> both;
};
const Case cases[]={
// Long enough for the watchdog to decide at the next statement.
{"stop first",[](WatchFixture& game){game.stop();game.pass(450);}},
{"watchdog first",[](WatchFixture& game){game.pass(450);game.stop();}},
{"stop, whose own request is lost",[](WatchFixture& game){game.stop();WatchFixture::lose_request();game.pass(450);}},
{"stop, whose own request is lost, early in the stretch",[](WatchFixture& game){game.stop();WatchFixture::lose_request();game.pass(40);}},
};
for(const Case& one:cases)for(const char* body:{"both();note(\"never\");","array<int> a={2,1};a.sort(function(x,y){both();note(\"never\");return x<y;});","{waits s;}","run_apart(function(){both();note(\"never\");});","while(true)both();"}){
CAPTURE(one.name);
CAPTURE(body);
WatchFixture game;
std::function<void()> both=[&]{one.both(game);};
REQUIRE(game.script.engine->RegisterGlobalFunction("void both()",asMETHOD(std::function<void()>,operator()),asCALL_THISCALL_ASGLOBAL,&both)>=0);
CHECK(game.run(std::string("class waits{~waits(){both();note(\"never\");}}\nvoid other(){while(true){wait(1);note(\"never\");}}\n"
"void main()\n{\ncoroutine(other);\n")+body+"\nnote(\"never\");wait(5);note(\"never\");\n}\n")==MainEnd::stopped);
CHECK(game.lines.empty());
CHECK(game.noted.empty());
}
}

TEST_CASE("watchdog: a stop in the middle of the warning is not lost")
{
WatchFixture game;
game.on_line=[&]{game.scheduler.request_stop();};
CHECK(game.run("void main()\n{\nwhile(told()==0)pass(10);\nnote(\"never\");\n}\n")==MainEnd::stopped);
CHECK(game.noted.empty());
}

TEST_CASE("watchdog: exit() keeps its code and its place while a request waits, and the next run is watched as the first")
{
WatchFixture game;
for(const char* body:{"pass(400);exit(7);","array<int> a={2,1};a.sort(function(x,y){pass(400);exit(7);return x<y;});","{leaves s;}","coroutine(function(){pass(400);exit(7);});while(true)wait(1);"}){
CAPTURE(body);
game.lines.clear();
CHECK(game.run(std::string("class leaves{~leaves(){pass(400);exit(7);}}\nclass last{~last(){for(int i=0;i<40;++i)pass(10);note(\"gone\");}}\nvoid main()\n{\nlast l;\n")+body+"\nnote(\"never\");\n}\n")==MainEnd::exited);
CHECK(game.scheduler.exit_code()==7);
game.scheduler.reset();
CHECK(game.noted=="gone ");
game.noted.clear();
CHECK(game.lines.size()<=1);
}
// The end of a game within a slow stretch leaves nothing for the next.
CHECK(game.run("void main()\n{\npass(400);}\n")==MainEnd::finished);
game.lines.clear();
CHECK(game.run("int main()\n{\nfor(int i=0;i<20;++i){\npass(200);\nwait(1);\n}\nreturn 6;\n}\n")==MainEnd::finished);
CHECK(game.returned()==6);
CHECK(game.lines.empty());
}

TEST_CASE("watchdog: a crash behind an interrupt is reported and caught as ever")
{
WatchFixture game;
std::string crash;
game.scheduler.set_exception_report([&](asIScriptContext& context){crash=std::string(context.GetExceptionString())+" "+std::to_string(context.GetExceptionLineNumber());});
CHECK(game.run("void fails(){\nwhile(told()==0)pass(10);\nthrow(\"broken\");\n}\nvoid main()\n{\ntry{fails();}\ncatch{note(\"caught\");}\nfails();\n}\n")==MainEnd::exception);
CHECK(game.noted=="caught ");
CHECK(crash=="broken 3");
CHECK(game.lines==Lines{warning(2)});
}

TEST_CASE("watchdog: a function that calls itself very deep is one place, too")
{
WatchFixture game;
CHECK(game.run("void deeper(int n){\nif(n>0)deeper(n-1);\npass(1);\n}\nvoid main()\n{\nfor(int turn=0;turn<20;++turn){\ndeeper(1000);\nwait(5);\n}\n}\n")==MainEnd::finished);
REQUIRE(game.lines.size()==1);
CHECK(line_of(game.lines[0])>=2);
CHECK(line_of(game.lines[0])<=3);
}

TEST_CASE("watchdog: the smallest and the largest limit")
{
WatchFixture game;
{
zodiac::loop::Watchdog strict(game.scheduler,game.diagnostics,1);
std::int64_t now_us=5000000;
std::function<void()> look=[&]{now_us=strict.look(now_us);};
REQUIRE(game.script.engine->RegisterGlobalFunction("void look()",asMETHOD(std::function<void()>,operator()),asCALL_THISCALL_ASGLOBAL,&look)>=0);
CHECK(game.run("void main()\n{\nfor(int i=0;i<10;++i)look();\n}\n")==MainEnd::finished);
// A look comes once a millisecond at most, so twice the limit is over when it can be told.
CHECK(game.lines==Lines{warning(3,2)});
}
game.lines.clear();
zodiac::loop::Watchdog patient(game.scheduler,game.diagnostics,std::numeric_limits<int>::max());
std::int64_t now_us=5000000;
const std::int64_t next_us=patient.look(now_us);
// Often enough to end soon, and to repeat a stop soon.
CHECK(next_us-now_us==100000);
CHECK(game.run("void main()\n{\nfor(int i=0;i<100;++i)pass(1000);\n}\n")==MainEnd::finished);
CHECK(game.lines.empty());
}

namespace {
// Runs script, and the files beside it, as a project of its own through a ScriptRuntime with the real thread and the real clock. The script
// gets told(), the number of lines reported so far. With stop_at, it is stopped once there are so many lines.
struct Played{
int build=-1;
int run=-1;
bool stopped=false;
Lines lines;
};
Played play(std::string_view script,int limit_ms,int times=1,std::size_t stop_at=0,std::string_view other={})
{
const fs::path folder=zodiac_test::unique_temp_folder();
fs::create_directories(folder/"parts");
for(const auto& [name,text]:{std::pair{folder/"main.zs",script},std::pair{folder/"parts"/"other.zs",other}}){
std::ofstream out(name,std::ios::binary);
out<<text;
REQUIRE(out.good());
}
Played played;
{
zodiac::Project project;
project.root=folder;
project.main_script=folder/"main.zs";
project.name="watchdog_test";
zodiac::ScriptRuntime* running=nullptr;
std::function<void()> on_line=[&]{if(running&&played.lines.size()==stop_at)running->loop().request_stop();};
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<TellingSink>(played.lines,on_line));
zodiac::ScriptRuntime runtime(diagnostics,{});
running=&runtime;
std::function<int()> told=[&]{return static_cast<int>(played.lines.size());};
REQUIRE(runtime.host().engine()->RegisterGlobalFunction("int told()",asMETHOD(std::function<int()>,operator()),asCALL_THISCALL_ASGLOBAL,&told)>=0);
runtime.set_watchdog(limit_ms);
for(int i=0;i<times;++i){
played.build=runtime.build(project);
if(played.build==0)played.run=runtime.run();
played.stopped=runtime.stopped();
}
}
std::error_code error;
fs::remove_all(folder,error);
return played;
}
}

namespace {
// Whether text is the warning at place with a limit of 20 ms. On a busy machine it can be that of a later check.
bool warns_at(const std::string& text,const std::string& place)
{
for(const int times:{1,2,4,10,20,40,100,200,400,1000})if(text==place+": warning: the script ran for more than "+std::to_string(20*times)+" ms without wait()")return true;
return false;
}
}

TEST_CASE("watchdog thread: a loop that never ends is reported while it runs")
{
const Played played=play("void main()\n{\nwhile(true){}\n}\n",20,1,1);
CHECK(played.stopped);
REQUIRE(played.lines.size()==1);
CHECK(warns_at(played.lines[0],"main.zs:3"));
}

TEST_CASE("watchdog thread: the loop without wait is named, not one within it that ends by itself")
{
for(int turn=0;turn<5;++turn){
const Played played=play("int64 sum=0;\nvoid update()\n{\nfor(int i=0;i<200;++i)\n{\nsum+=i;\n}\n}\nvoid main()\n{\nint frame=0;\nwhile(true)\n{\n++frame;\nupdate();\n}\n}\n",20,1,2);
CHECK(played.stopped);
REQUIRE(played.lines.size()==2);
// The first one is traced for 10 ms only, in which a busy machine may not let the script run at all.
CHECK(warns_at(played.lines[1],"main.zs:12"));
}
}

TEST_CASE("watchdog thread: a place in an included file is named by that file")
{
const Played played=play("#include \"parts/other.zs\"\nvoid main()\n{\nendless();\n}\n",20,1,1,"\nvoid endless()\n{\nwhile(true){}\n}\n");
CHECK(played.stopped);
REQUIRE(played.lines.size()==1);
CHECK(warns_at(played.lines[0],"parts/other.zs:4"));
}

TEST_CASE("watchdog thread: a script goes on behind its warning and comes to its end")
{
const Played played=play("int main()\n{\nwhile(told()==0){}\nfor(int i=0;i<1000;++i){}\nreturn 4;\n}\n",20);
CHECK(played.run==4);
// The first loop ends with its warning. On a busy machine the second one can get one of its own.
REQUIRE(!played.lines.empty());
CHECK(warns_at(played.lines[0],"main.zs:3"));
}

TEST_CASE("watchdog thread: 0 turns it off, and so does nobody asking for it")
{
const Played played=play("void main()\n{\nconst int64 start=ticks();\nwhile(ticks()-start<400){}\n}\n",0);
CHECK(played.run==0);
CHECK(played.lines.empty());
}

TEST_CASE("watchdog thread: every run begins anew")
{
const Played played=play("void main()\n{\nconst int before=told();\nconst int64 start=ticks();\nwhile(told()==before&&ticks()-start<20000){}\n}\n",20,3);
CHECK(played.run==0);
REQUIRE(played.lines.size()==3);
for(const std::string& line:played.lines)CHECK(warns_at(line,"main.zs:5"));
}

TEST_CASE("watchdog thread: games that end at any moment of a look end as ever")
{
// Without a wait, in one, by exit() and by a crash that is caught; and as the first look comes.
for(const char* body:{"return 5;","wait(1);return 5;","exit(5);return 1;","for(int i=0;i<20000;++i){}return 5;","array<int> a;for(int i=0;i<3000;++i)a.insert_last(-i);a.sort(function(x,y){return x<y;});return a[0]==-2999?5:1;"}){
CAPTURE(body);
const Played played=play(std::string("int main()\n{\n")+body+"\n}\n",1,100);
CHECK(played.run==5);
}
}

TEST_CASE("watchdog thread: the end of a game does not wait for the next look")
{
// The looks are 100 ms apart. Here the first one ends the script, so the thread has looked once when the game ends and goes to sleep until
// 100 ms after that look. When it is gone before 100 ms have passed since it was made, it has been woken: no machine is too busy for that to be
// true. The other way round it is, as a busy machine can hold up a game whose thread was woken. So 100 games must be woken, and more than are
// late, however many that takes; where more than half of the threads sleep on, the woken ones never get ahead.
constexpr std::int64_t between_looks_us=100000;
int woken=0;
int late=0;
while((woken<100||woken<=late)&&late<300){
WatchFixture game;
zodiac::loop::Watchdog watchdog(game.scheduler,game.diagnostics,60000);
std::optional<zodiac::loop::WatchdogThread> thread;
std::int64_t made_us=0;
// Nothing but a look ends the script, as the stop's own request is lost.
std::function<void()> start=[&]{
game.stop();
WatchFixture::lose_request();
made_us=zodiac::platform::monotonic_us();
thread.emplace(watchdog,game.diagnostics);
};
REQUIRE(game.script.engine->RegisterGlobalFunction("void start()",asMETHOD(std::function<void()>,operator()),asCALL_THISCALL_ASGLOBAL,&start)>=0);
REQUIRE(game.run("void main()\n{\nstart();\nwhile(true){}\n}\n")==MainEnd::stopped);
thread.reset();
++(zodiac::platform::monotonic_us()-made_us<between_looks_us?woken:late);
}
MESSAGE(woken<<" threads were woken, "<<late<<" games ended late");
CHECK(woken>late);
}

TEST_CASE("watchdog thread: a stop from a third thread ends any loop while the watchdog asks all the time")
{
// The stop is asked for once only, so nothing but the watchdog repeats it when it misses the script.
for(int turn=0;turn<40;++turn){
CAPTURE(turn);
WatchFixture game;
zodiac::loop::Watchdog watchdog(game.scheduler,game.diagnostics,1);
zodiac::loop::WatchdogThread thread(watchdog,game.diagnostics);
std::atomic<bool> started{false};
std::function<void()> start=[&]{started=true;};
REQUIRE(game.script.engine->RegisterGlobalFunction("void start()",asMETHOD(std::function<void()>,operator()),asCALL_THISCALL_ASGLOBAL,&start)>=0);
asIScriptFunction* const main=game.build("bool less(const int&in a,const int&in b){return a<b;}\nclass quick{int n=0;~quick(){++n;}}\nvoid main()\n{\nstart();\narray<int> a={5,3,1,4};\nwhile(true){quick q;a.sort(less);}\n}\n");
std::thread stopper([&]{
while(!started)std::this_thread::yield();
std::this_thread::sleep_for(std::chrono::microseconds(500+turn*100));
game.scheduler.request_stop();
});
CHECK(game.scheduler.run_main(main)==MainEnd::stopped);
stopper.join();
}
}

#ifdef __GLIBC__
TEST_CASE("watchdog thread: when the system gives no thread, a line says so and the game runs without one")
{
// A stack larger than all the memory there can be.
pthread_attr_t before;
pthread_attr_t huge;
REQUIRE(::pthread_getattr_default_np(&before)==0);
REQUIRE(::pthread_getattr_default_np(&huge)==0);
REQUIRE(::pthread_attr_setstacksize(&huge,std::size_t{1}<<50)==0);
REQUIRE(::pthread_setattr_default_np(&huge)==0);
const Played played=play("int main()\n{\nconst int64 start=ticks();\nwhile(ticks()-start<100){}\nreturn 4;\n}\n",20);
CHECK(::pthread_setattr_default_np(&before)==0);
::pthread_attr_destroy(&huge);
::pthread_attr_destroy(&before);
CHECK(played.run==4);
REQUIRE(played.lines.size()==1);
CHECK(played.lines[0].starts_with("warning: the watchdog cannot start: "));
CHECK(played.lines[0].size()>std::string_view("warning: the watchdog cannot start: ").size());
}
#endif

#ifndef _WIN32
namespace {
std::atomic<int> pipes_broken{0};
}
TEST_CASE("BrokenPipeHeld: a write to a pipe nobody reads fails without a signal, and nothing else changes")
{
struct sigaction ours{};
struct sigaction before{};
ours.sa_handler=[](int){++pipes_broken;};
REQUIRE(::sigaction(SIGPIPE,&ours,&before)==0);
int ends[2];
REQUIRE(::pipe(ends)==0);
::close(ends[0]);
sigset_t pipe_only;
sigset_t mask;
::sigemptyset(&pipe_only);
::sigaddset(&pipe_only,SIGPIPE);
{
const zodiac::platform::BrokenPipeHeld held;
CHECK(::write(ends[1],"x",1)==-1);
CHECK(::write(ends[1],"x",1)==-1);
}
CHECK(pipes_broken==0);
REQUIRE(::pthread_sigmask(SIG_BLOCK,nullptr,&mask)==0);
CHECK(::sigismember(&mask,SIGPIPE)==0);
// The next write is the game's.
CHECK(::write(ends[1],"x",1)==-1);
CHECK(pipes_broken==1);
// One that waited before is left.
REQUIRE(::pthread_sigmask(SIG_BLOCK,&pipe_only,nullptr)==0);
::raise(SIGPIPE);
{
const zodiac::platform::BrokenPipeHeld held;
CHECK(::write(ends[1],"x",1)==-1);
}
CHECK(pipes_broken==1);
REQUIRE(::pthread_sigmask(SIG_SETMASK,&mask,nullptr)==0);
CHECK(pipes_broken==2);
::close(ends[1]);
::sigaction(SIGPIPE,&before,nullptr);
}

namespace {
std::atomic<int> signals_taken{0};
}
TEST_CASE("watchdog thread: it takes no signal that somebody sends the process")
{
struct sigaction ours{};
struct sigaction before{};
ours.sa_handler=[](int){++signals_taken;};
REQUIRE(::sigaction(SIGUSR1,&ours,&before)==0);
sigset_t only;
sigset_t mask;
::sigemptyset(&only);
::sigaddset(&only,SIGUSR1);
{
WatchFixture game;
zodiac::loop::WatchdogThread thread(game.watchdog,game.diagnostics);
// The mask of this thread is as before, once the other one runs.
REQUIRE(::pthread_sigmask(SIG_BLOCK,&only,&mask)==0);
CHECK(::sigismember(&mask,SIGTERM)==0);
REQUIRE(::kill(::getpid(),SIGUSR1)==0);
std::this_thread::sleep_for(std::chrono::milliseconds(200));
CHECK(signals_taken==0);
REQUIRE(::pthread_sigmask(SIG_SETMASK,&mask,nullptr)==0);
CHECK(signals_taken==1);
}
::sigaction(SIGUSR1,&before,nullptr);
}
#endif
