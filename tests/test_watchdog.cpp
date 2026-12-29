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
#ifndef _WIN32
#include <signal.h>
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

TEST_CASE("watchdog: a loop is reported between its limit and a quarter more, and never before")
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
CHECK(game.clock_us-begun_us<=250000+2*31250+1000);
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
}

TEST_CASE("watchdog: a known place grows by the lines that are seen of it later")
{
// Each turn overlaps the one before it, and the last one does not overlap the first.
WatchFixture game;
CHECK(game.run("void work(int ms){\nfor(int i=0;i<ms/10;++i)\npass(10);\n}\nvoid job(int turn){\nif(turn==0)work(150);\nif(turn<=1)work(150);\nif(turn>=1)work(150);\nif(turn>=2)work(150);\n}\n"
"void main()\n{\nfor(int turn=0;turn<10;++turn){\njob(turn);\nwait(5);\n}\n}\n")==MainEnd::finished);
REQUIRE(game.lines.size()==1);
CHECK(line_of(game.lines[0])==7);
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
TEST_CASE("watchdog: a script that has been reported is left alone until it waits")
{
// Somebody else's interrupt is still there after many looks, so none of them asked for one.
WatchFixture game;
std::function<void()> ask=[]{asInterruptScripts([](asIScriptContext*){asInterruptScripts(nullptr);++interrupts_left;});};
REQUIRE(game.script.engine->RegisterGlobalFunction("void ask_and_pass()",asMETHOD(WatchFixture,ask_and_pass),asCALL_THISCALL_ASGLOBAL,&game)>=0);
game.ask=ask;
for(int turn=0;turn<2;++turn){
// The second turn comes to a known place.
interrupts_left=0;
CHECK(game.run("void slow(){\nfor(int i=0;i<40;++i)\npass(10);\nask_and_pass();\n}\nvoid main(){\nslow();\nwait(5);\nslow();\n}\n")==MainEnd::finished);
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

TEST_CASE("watchdog: a loop that never ends is reported while it runs, and only once")
{
WatchFixture game;
int looks_when_told=0;
game.on_line=[&]{looks_when_told=game.looks;};
CHECK(game.run("void main()\n{\nfor(int i=0;;++i){\npass(10);\nif(i==5000)exit(3);\n}\n}\n")==MainEnd::exited);
CHECK(game.scheduler.exit_code()==3);
CHECK(game.lines.size()==1);
CHECK(looks_when_told<20);
CHECK(game.looks>1000);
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

TEST_CASE("watchdog: a slow sort finishes with the right order and no exception while it is interrupted, and the compare function is named")
{
WatchFixture game;
CHECK(game.run("int calls=0;\nbool less(const int&in a,const int&in b){\n++calls;\npass(1);\nreturn a<b;\n}\n"
"int main()\n{\nfor(int round=0;round<5;++round){\narray<int> a;\nfor(int i=0;i<500;++i)a.insert_last((i*7919)%500);\n"
"try{a.sort(less);}catch{return 1;}\nfor(int i=0;i<500;++i)if(a[i]!=i)return 2;\nwait(5);\n}\nreturn calls>2500?0:3;\n}\n")==MainEnd::finished);
CHECK(game.returned()==0);
REQUIRE(game.lines.size()==1);
CHECK(line_of(game.lines[0])>=3);
CHECK(line_of(game.lines[0])<=5);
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
CHECK((line_of(line)==1||line_of(line)==8));
}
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
{"stop first",[](WatchFixture& game){game.stop();game.pass(400);}},
{"watchdog first",[](WatchFixture& game){game.pass(400);game.stop();}},
{"stop, whose own request is lost",[](WatchFixture& game){game.stop();WatchFixture::lose_request();game.pass(400);}},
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
CHECK(game.lines==Lines{warning(3,1)});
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
// gets told(), the number of lines reported so far.
struct Played{
int build=-1;
int run=-1;
bool stopped=false;
Lines lines;
};
Played play(std::string_view script,int limit_ms,int times=1,bool stop_when_told=false,std::string_view other={})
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
std::function<void()> on_line=[&]{if(stop_when_told&&running)running->loop().request_stop();};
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

TEST_CASE("watchdog thread: a loop that never ends is reported while it runs")
{
const Played played=play("void main()\n{\nwhile(true){}\n}\n",20,1,true);
CHECK(played.stopped);
CHECK(played.lines==Lines{"main.zs:3: warning: the script ran for more than 20 ms without wait()"});
}

TEST_CASE("watchdog thread: a place in an included file is named by that file")
{
const Played played=play("#include \"parts/other.zs\"\nvoid main()\n{\nendless();\n}\n",20,1,true,"\nvoid endless()\n{\nwhile(true){}\n}\n");
CHECK(played.stopped);
CHECK(played.lines==Lines{"parts/other.zs:4: warning: the script ran for more than 20 ms without wait()"});
}

TEST_CASE("watchdog thread: a script goes on behind its warning and comes to its end")
{
const Played played=play("int main()\n{\nwhile(told()==0){}\nfor(int i=0;i<1000;++i){}\nreturn 4;\n}\n",20);
CHECK(played.run==4);
CHECK(played.lines.size()==1);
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
const std::string line="main.zs:5: warning: the script ran for more than 20 ms without wait()";
CHECK(played.lines==Lines{line,line,line});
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
// The looks are 100 ms apart, so 100 games would take 10 s. A slow machine has half of that.
const auto start=std::chrono::steady_clock::now();
for(int i=0;i<100;++i){
WatchFixture game;
zodiac::loop::Watchdog watchdog(game.scheduler,game.diagnostics,60000);
zodiac::loop::WatchdogThread thread(watchdog,game.diagnostics);
// Long enough to be asleep.
std::this_thread::sleep_for(std::chrono::milliseconds(2));
}
CHECK(std::chrono::steady_clock::now()-start<std::chrono::seconds(5));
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

#ifndef _WIN32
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
