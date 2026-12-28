// Tests how a game ends: on_exit() (core/script_runtime.hpp) and a stop from outside (Scheduler::request_stop, core/loop/scheduler.hpp), through a
// ScriptRuntime on the real clock. A stop is asked for on the script's own thread within a native call, as a signal handler does it, or on
// another thread, as Windows does. tests/e2e/test_stop.py sends real signals to zodiac run and to a built game.
// Where a stop from another thread is lost, the test does not end.
#include "script_fixture.hpp"
#include <core/diagnostics.hpp>
#include <core/project_file.hpp>
#include <core/script_runtime.hpp>
#include <core/types/script_calls.hpp>
#include <core/types/script_guard.hpp>
#include <platform/stop_requests.hpp>
#ifndef _WIN32
#include <pthread.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <atomic>
#include <chrono>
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

class MemorySink final:public zodiac::DiagnosticSink{
public:
explicit MemorySink(std::string& lines):lines_(lines){}
void write(zodiac_log_level,std::string_view line) noexcept override{lines_.append(line).push_back('\n');}
private:
std::string& lines_;
};

// Another thread that asks loop to stop until it is let go, a little after its start and then again and again, as request_stop wants it.
class Stopper{
public:
explicit Stopper(zodiac::loop::Scheduler& loop):thread_([this,&loop]{
while(!done_){
std::this_thread::sleep_for(std::chrono::milliseconds(5));
loop.request_stop();
}
}){}
~Stopper()
{
done_=true;
thread_.join();
}
private:
std::atomic<bool> done_{false};
std::thread thread_;
};

enum class From{source,bytecode,stripped};
struct Played{
int build=-1;
int run=-1;
bool stopped=false;
// What note() was given, each with a space behind it, and the reported lines.
std::string noted;
std::string lines;
};

// The script gets note(text), stop(), which asks for a stop within the call, stop_soon(), which has another thread do so, abort_context(),
// run_apart(function), which runs function on a context of its own and raises its exception again, and stop_and_run_apart(function).
struct Player{
Played played;
zodiac::ScriptRuntime* runtime=nullptr;
std::unique_ptr<Stopper> stopper;
void note(const zodiac::String& text){played.noted.append(text.bytes()).push_back(' ');}
void stop(){runtime->loop().request_stop();}
void stop_soon(){stopper=std::make_unique<Stopper>(runtime->loop());}
static void abort_context(){asGetActiveContext()->Abort();}
static void run_apart(asIScriptFunction* function)
{
asIScriptEngine* const engine=function->GetEngine();
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(function)>=0);
const std::string text=context->Execute()==asEXECUTION_EXCEPTION?context->GetExceptionString():"";
engine->ReturnContext(context);
function->Release();
if(!text.empty())zodiac::raise_script_exception(text.c_str());
}
void stop_and_run_apart(asIScriptFunction* function)
{
stop();
run_apart(function);
}
void prepare(zodiac::ScriptRuntime& target)
{
runtime=&target;
asIScriptEngine* const engine=target.host().engine();
REQUIRE(engine->RegisterGlobalFunction("void note(const string&in text)",asMETHOD(Player,note),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(engine->RegisterGlobalFunction("void stop()",asMETHOD(Player,stop),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(engine->RegisterGlobalFunction("void stop_soon()",asMETHOD(Player,stop_soon),asCALL_THISCALL_ASGLOBAL,this)>=0);
REQUIRE(engine->RegisterGlobalFunction("void abort_context()",asFUNCTION(abort_context),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void run_apart(coroutine_function@ function)",asFUNCTION(run_apart),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void stop_and_run_apart(coroutine_function@ function)",asMETHOD(Player,stop_and_run_apart),asCALL_THISCALL_ASGLOBAL,this)>=0);
}
};

Played play(std::string_view script,From from=From::source,int times=1)
{
const fs::path folder=zodiac_test::unique_temp_folder();
fs::create_directories(folder);
{
std::ofstream out(folder/"main.zs",std::ios::binary);
out<<script;
REQUIRE(out.good());
}
Player player;
{
zodiac::Project project;
project.root=folder;
project.main_script=folder/"main.zs";
project.name="on_exit_test";
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(player.played.lines));
std::string bytecode;
if(from!=From::source){
zodiac::ScriptRuntime builder(diagnostics,{});
player.prepare(builder);
REQUIRE(builder.build(project)==0);
auto saved=builder.save_bytecode(from==From::stripped);
REQUIRE(saved.has_value());
bytecode=std::move(*saved);
}
// The builder's global objects have gone with it.
player.played.noted.clear();
zodiac::ScriptRuntime runtime(diagnostics,{});
player.prepare(runtime);
for(int i=0;i<times;++i){
player.played.build=from==From::source?runtime.build(project):runtime.load_bytecode(project,bytecode,{});
if(player.played.build==0)player.played.run=runtime.run();
player.stopper.reset();
player.played.stopped=runtime.stopped();
}
}
std::error_code error;
fs::remove_all(folder,error);
return player.played;
}

// A global object, one for main() and one for a coroutine, each of which notes its end.
constexpr const char* things="class thing{string name;thing(const string&in n){name=n;}~thing(){note(\"~\"+name);}}\nthing g_thing(\"global\");\n";
}

TEST_CASE("on_exit runs once main has ended, however it did, between main's objects and the global ones")
{
struct Case{
const char* body;
int run;
bool stopped;
const char* lines;
};
for(const Case& one:{
Case{"return 5;",5,false,""},
Case{"exit(6);return 5;",6,false,""},
Case{"stop();note(\"never\");return 5;",0,true,""},
Case{"coroutine(leaver);wait(100000);return 5;",6,false,""},
Case{"coroutine(waiter);wait(1);stop();return 5;",0,true,""},
Case{"throw(\"broken\");return 5;",1,false,"main.zs:7: runtime error: broken\n  at main (main.zs:7)\n"},
}){
for(const From from:{From::source,From::bytecode,From::stripped}){
const std::string body=one.body;
CAPTURE(body);
CAPTURE(static_cast<int>(from));
const Played played=play(std::string(things)+"void leaver(){exit(6);}\nvoid waiter(){thing t(\"coroutine\");wait(100000);}\nvoid on_exit(){thing t(\"last\");note(\"on_exit\");}\nint main(){thing t(\"main\");\n"+body+"\n}\n",from);
CHECK(played.run==one.run);
CHECK(played.stopped==one.stopped);
const bool with_coroutine=body.contains("waiter");
// exit() out of a coroutine and a crash end the others before main()'s own objects go; a return after them.
CHECK(played.noted==std::string(with_coroutine?"~coroutine ":"")+"~main on_exit ~last ~global ");
if(from!=From::stripped)CHECK(played.lines==one.lines);
else CHECK(played.lines.empty()==std::string_view(one.lines).empty());
}
}
}

TEST_CASE("on_exit is optional, and runs in each run")
{
const Played without=play(std::string(things)+"void main(){thing t(\"main\");stop();note(\"never\");}\n");
CHECK(without.stopped);
CHECK(without.noted=="~main ~global ");
CHECK(without.lines.empty());
const Played twice=play("void on_exit(){note(\"on_exit\");}\nvoid main(){note(\"main\");}\n",From::source,2);
CHECK(twice.noted=="main on_exit main on_exit ");
// A stop belongs to one run.
const Played again=play("void on_exit(){note(\"on_exit\");}\nvoid main(){note(\"main\");stop();note(\"never\");}\n",From::source,2);
CHECK(again.stopped);
CHECK(again.noted=="main on_exit main on_exit ");
}

TEST_CASE("on_exit declared otherwise is an error where it stands")
{
const std::string text=": error: on_exit() must be declared as \"void on_exit()\"\n";
for(const std::string declaration:{"int on_exit(){return 0;}","void on_exit(int code){}","void on_exit(int code=0){}","bool on_exit(string text){return true;}"}){
CAPTURE(declaration);
const Played played=play("void main(){note(\"main\");}\n\n"+declaration+"\n");
CHECK(played.build==1);
CHECK(played.noted.empty());
CHECK(played.lines=="main.zs:3:1"+text);
}
// One beside the right one is the script's own business, and so is one that is not global.
for(const std::string other:{"void on_exit(int code){note(\"other\");}","class door{int on_exit(){note(\"door\");return 1;}}","namespace level{int on_exit(){note(\"level\");return 1;}}"}){
CAPTURE(other);
const Played beside=play(other+"\nvoid on_exit(){note(\"on_exit\");}\nvoid main(){}\n");
CHECK(beside.run==0);
CHECK(beside.noted=="on_exit ");
CHECK(beside.lines.empty());
}
for(const std::string other:{"class door{int on_exit(){note(\"door\");return 1;}}","namespace level{void on_exit(){note(\"level\");}}"}){
CAPTURE(other);
const Played alone=play(other+"\nvoid main(){}\n");
CHECK(alone.run==0);
CHECK(alone.noted.empty());
CHECK(alone.lines.empty());
}
}

TEST_CASE("on_exit does not run when the game has not begun")
{
const std::string last="void on_exit(){note(\"on_exit\");}\n";
for(const std::string broken:{"void main(){nothing();}\n","int early(){throw(\"early\");return 1;}\nint g_early=early();\nvoid main(){}\n","void start(){}\n"}){
CAPTURE(broken);
const Played played=play(last+broken);
CHECK(played.build==1);
CHECK(played.noted.empty());
}
}

TEST_CASE("nothing waits or starts in on_exit")
{
const Played played=play(
"void job(){note(\"job\");}\n"
"string text_of(int which){try{if(which==0)wait(5);else if(which==1)yield();else coroutine(job);}catch{return exception_info();}return \"none\";}\n"
"void on_exit(){try{wait(5);}catch{note(exception_info());}try{yield();}catch{note(exception_info());}note(text_of(2));array<int> a={2,1};try{a.sort(function(x,y){wait(5);return x<y;});}catch{note(exception_info());}}\n"
"void main(){}\n");
CHECK(played.run==0);
CHECK(played.noted=="wait() cannot be used in on_exit() yield() cannot be used in on_exit() coroutine() cannot be used after main() has ended wait() cannot be used inside a callback called by native code ");
CHECK(played.lines.empty());
}

TEST_CASE("what ended the game first decides its code, whatever on_exit does")
{
struct Case{
const char* main;
int code;
};
for(const Case& one:{Case{"return 5;",5},Case{"exit(6);return 5;",6},Case{"throw(\"broken\");return 5;",1}}){
CAPTURE(one.code);
const std::string main=std::string("int main(){")+one.main+"}\n";
// exit() ends on_exit alone.
const Played left=play("void on_exit(){note(\"before\");exit(9);note(\"never\");}\n"+main);
CHECK(left.run==one.code);
CHECK(left.noted=="before ");
CHECK_FALSE(left.lines.contains("on_exit"));
// A crash is reported, behind main()'s own.
const Played crashed=play("void on_exit(){throw(\"cannot save\");}\n"+main);
CHECK(crashed.run==one.code);
CHECK(crashed.lines==std::string(one.code==1?"main.zs:2: runtime error: broken\n  at main (main.zs:2)\n":"")+"main.zs:1: runtime error: cannot save\n  at on_exit (main.zs:1)\n");
// So is anything else that keeps it from its end.
const Played aborted=play("void on_exit(){abort_context();}\n"+main);
CHECK(aborted.run==one.code);
CHECK(aborted.lines.ends_with("runtime error: on_exit() did not finish (execution state 2)\n"));
// A stop that comes now changes nothing, and on_exit comes to its end.
const Played stopped=play("void on_exit(){stop();int n=0;for(int i=0;i<1000;++i)++n;note(\"\"+n);}\n"+main);
CHECK(stopped.run==one.code);
CHECK_FALSE(stopped.stopped);
CHECK(stopped.noted=="1000 ");
}
}

TEST_CASE("a stop ends a script at its next statement, wherever that is")
{
const std::string classes=
"class ender{~ender(){note(\"in\");stop();note(\"never\");}}\n"
"void drop(){ender e;}\n"
"void on_exit(){note(\"on_exit\");}\n";
for(const std::string body:{
"note(\"in\");stop();note(\"never\");",
"note(\"in\");stop();while(true){}",
// No catch block takes it.
"try{note(\"in\");stop();note(\"never\");}catch{note(\"caught\");}note(\"never\");",
// Within calls of native code, on this context and on one of their own.
"array<int> a={3,2,1};a.sort(function(x,y){note(\"in\");stop();note(\"never\");return x<y;});note(\"never\");",
"run_apart(function(){note(\"in\");stop();note(\"never\");});note(\"never\");",
"run_apart(function(){run_apart(function(){note(\"in\");stop();note(\"never\");});note(\"never\");});note(\"never\");",
// Between two scripts: before the one on a context of its own begins, and when it has ended without another statement.
"note(\"in\");stop_and_run_apart(function(){note(\"never\");});note(\"never\");",
"note(\"in\");run_apart(stop);note(\"never\");",
// In destructors.
"{ender e;}note(\"never\");",
"run_apart(drop);note(\"never\");",
"ender@ e=ender();@e=null;note(\"never\");",
// In another coroutine.
"coroutine(function(){note(\"in\");stop();note(\"never\");});while(true)wait(100000);",
"coroutine(function(){note(\"in\");stop();while(true)yield();});while(true)yield();",
}){
CAPTURE(body);
const Played played=play(classes+"int main(){"+body+"return 5;}\n");
CHECK(played.stopped);
CHECK(played.run==0);
CHECK(played.noted=="in on_exit ");
CHECK(played.lines.empty());
}
}

TEST_CASE("exit, too, stops every script below it, however many contexts native code made for them")
{
const Played played=play("void on_exit(){note(\"on_exit\");}\nint main(){run_apart(function(){run_apart(function(){note(\"in\");exit(6);note(\"never\");});note(\"never\");});note(\"never\");return 5;}\n");
CHECK(played.run==6);
CHECK(played.noted=="in on_exit ");
CHECK(played.lines.empty());
}

TEST_CASE("a stop from another thread reaches a game that waits and one that never does")
{
for(const std::string body:{
"wait(1000000000);",
"coroutine(function(){wait(1000000000);});wait(1000000000);",
"while(true)wait(1);",
"while(true)yield();",
"while(true){}",
"int64 n=0;while(true)++n;",
"try{while(true){}}catch{note(\"caught\");}",
// Executions that begin and end all the time.
"while(true)run_apart(function(){});",
"array<int> a={3,2,1};while(true)a.sort(function(x,y){return x<y;});",
"while(true)run_apart(function(){int n=0;for(int i=0;i<50;++i)++n;});",
"while(true){busy b;}",
}){
CAPTURE(body);
const Played played=play("class busy{~busy(){int n=0;for(int i=0;i<20;++i)++n;}}\nvoid on_exit(){note(\"on_exit\");}\nint main(){stop_soon();"+body+"return 5;}\n");
CHECK(played.stopped);
CHECK(played.run==0);
CHECK(played.noted=="on_exit ");
CHECK(played.lines.empty());
}
}

TEST_CASE("a stop behind a crash or behind main's return changes neither")
{
// The clean-up of a crash and of the coroutines that are left.
const std::string ender="class ender{~ender(){stop();note(\"done\");}}\nvoid on_exit(){note(\"on_exit\");}\n";
const Played crashed=play(ender+"void job(){ender e;wait(100000);}\nvoid main(){coroutine(job);wait(1);throw(\"broken\");}\n");
CHECK(crashed.run==1);
CHECK_FALSE(crashed.stopped);
CHECK(crashed.noted=="done on_exit ");
CHECK(crashed.lines.starts_with("main.zs:4: runtime error: broken\n"));
const Played returned=play(ender+"void job(){ender e;wait(100000);}\nint main(){coroutine(job);wait(1);return 5;}\n");
CHECK(returned.run==5);
CHECK_FALSE(returned.stopped);
CHECK(returned.noted=="done on_exit ");
CHECK(returned.lines.empty());
}

#ifndef _WIN32
namespace {
using Handler=void(*)(int);
Handler handler_of(int signal)
{
struct sigaction action{};
REQUIRE(::sigaction(signal,nullptr,&action)==0);
return action.sa_handler;
}
std::atomic<int> g_game_calls{0};
std::atomic<int> g_other_calls{0};
// The signals as a game's process has them, without doctest's handlers for as long as this lives.
class OwnSignals{
public:
OwnSignals()
{
for(int i=0;i<4;++i)REQUIRE((before_[i]=::signal(signals[i],SIG_DFL))!=SIG_ERR);
}
~OwnSignals()
{
for(int i=0;i<4;++i)::signal(signals[i],before_[i]);
}
private:
static constexpr int signals[]{SIGTERM,SIGINT,SIGHUP,SIGPIPE};
Handler before_[4]{};
};
}

TEST_CASE("a signal that another thread gets is told on the game's thread too, once, and only while the game wants it")
{
const OwnSignals own;
static const pthread_t game=::pthread_self();
g_game_calls=0;
g_other_calls=0;
{
zodiac::platform::StopRequests stops;
CHECK(handler_of(SIGTERM)==SIG_DFL);
int target=0;
stops.listen([](void*) noexcept{++(::pthread_equal(::pthread_self(),game)?g_game_calls:g_other_calls);},&target);
CHECK(stops.received()==0);
// raise sends it to the thread that calls.
std::thread([]{::raise(SIGTERM);}).join();
CHECK(g_other_calls==1);
CHECK(g_game_calls==1);
CHECK(stops.received()==SIGTERM);
}
CHECK(handler_of(SIGTERM)==SIG_DFL);
{
zodiac::platform::StopRequests stops;
int target=0;
stops.listen([](void*) noexcept{++g_game_calls;},&target);
stops.let_go();
::raise(SIGINT);
CHECK(stops.received()==SIGINT);
CHECK(g_game_calls==1);
}
}

TEST_CASE("signals that are ignored or that a plugin takes are left alone, and the others come back as they were")
{
const OwnSignals own;
const Handler plugin=[](int){};
REQUIRE(::signal(SIGHUP,SIG_IGN)!=SIG_ERR);
REQUIRE(::signal(SIGINT,plugin)!=SIG_ERR);
{
zodiac::platform::StopRequests stops;
int target=0;
stops.listen([](void*) noexcept{},&target);
CHECK(handler_of(SIGHUP)==SIG_IGN);
CHECK(handler_of(SIGINT)==plugin);
CHECK(handler_of(SIGTERM)!=SIG_DFL);
}
CHECK(handler_of(SIGHUP)==SIG_IGN);
CHECK(handler_of(SIGINT)==plugin);
CHECK(handler_of(SIGTERM)==SIG_DFL);
}

TEST_CASE("a pipe nobody reads any more stops the game once and never ends the process, also when nothing listens any more")
{
const OwnSignals own;
int target=0;
for(int i=0;i<2;++i){
g_game_calls=0;
{
zodiac::platform::StopRequests stops;
stops.listen([](void*) noexcept{++g_game_calls;},&target);
::raise(SIGPIPE);
CHECK(stops.received()==SIGPIPE);
CHECK(g_game_calls==1);
// Late enough for a second request. The next real one is the first of its kind, and does not end the process either.
std::this_thread::sleep_for(std::chrono::milliseconds(1100));
::raise(SIGPIPE);
CHECK(g_game_calls==1);
::raise(SIGTERM);
CHECK(stops.received()==SIGPIPE);
}
CHECK(handler_of(SIGTERM)==SIG_DFL);
::raise(SIGPIPE);
CHECK(g_game_calls==1);
}
}

TEST_CASE("a request that has come when a pipe breaks is what stops the game")
{
const OwnSignals own;
zodiac::platform::StopRequests stops;
int target=0;
stops.listen([](void*) noexcept{},&target);
// Both wait, and the system hands over the one with the lower number first.
sigset_t both;
sigset_t before;
::sigemptyset(&both);
::sigaddset(&both,SIGPIPE);
::sigaddset(&both,SIGTERM);
REQUIRE(::pthread_sigmask(SIG_BLOCK,&both,&before)==0);
::raise(SIGTERM);
::raise(SIGPIPE);
REQUIRE(::pthread_sigmask(SIG_SETMASK,&before,nullptr)==0);
CHECK(stops.received()==SIGTERM);
}

TEST_CASE("a request that reaches the game's thread before the signal sent on to it does is counted")
{
const OwnSignals own;
const pid_t child=::fork();
REQUIRE(child>=0);
if(child==0){
// Exit codes: 1 the first request was taken for the signal sent on, 2 and 3 that signal went astray, 4 the second one did not end the process.
g_game_calls=0;
zodiac::platform::StopRequests stops;
int target=0;
stops.listen([](void*) noexcept{++g_game_calls;},&target);
// Blocked, the signal sent on waits, as it does for a moment between the two system calls of the handler that sends it.
sigset_t pipe;
::sigemptyset(&pipe);
::sigaddset(&pipe,SIGPIPE);
::pthread_sigmask(SIG_BLOCK,&pipe,nullptr);
std::thread([&pipe]{
::pthread_sigmask(SIG_UNBLOCK,&pipe,nullptr);
::raise(SIGPIPE);
}).join();
if(g_game_calls!=1||stops.received()!=SIGPIPE)::_exit(2);
::raise(SIGTERM);
if(g_game_calls!=1)::_exit(1);
::pthread_sigmask(SIG_UNBLOCK,&pipe,nullptr);
if(g_game_calls!=2)::_exit(3);
std::this_thread::sleep_for(std::chrono::milliseconds(1100));
::raise(SIGTERM);
::_exit(4);
}
int status=0;
REQUIRE(::waitpid(child,&status,0)==child);
CAPTURE(status);
CHECK(WIFSIGNALED(status));
CHECK(WTERMSIG(status)==SIGTERM);
}

TEST_CASE("the signal sent on to the game's thread is forgotten once it came, so the same one again ends the process")
{
const OwnSignals own;
const pid_t child=::fork();
REQUIRE(child>=0);
if(child==0){
// Exit codes: 2 the first request was not counted once, 4 the second one did not end the process.
g_game_calls=0;
zodiac::platform::StopRequests stops;
int target=0;
stops.listen([](void*) noexcept{++g_game_calls;},&target);
std::thread([]{::raise(SIGTERM);}).join();
// Two calls: the thread's own, and the one that interrupts the game's thread.
for(int i=0;i<1000&&g_game_calls<2;++i)std::this_thread::sleep_for(std::chrono::milliseconds(1));
if(g_game_calls!=2||stops.received()!=SIGTERM)::_exit(2);
std::this_thread::sleep_for(std::chrono::milliseconds(1100));
::raise(SIGTERM);
::_exit(4);
}
int status=0;
REQUIRE(::waitpid(child,&status,0)==child);
CAPTURE(status);
CHECK(WIFSIGNALED(status));
CHECK(WTERMSIG(status)==SIGTERM);
}

TEST_CASE("a SIGPIPE that is ignored or that a plugin takes is left alone")
{
const OwnSignals own;
for(const Handler other:{Handler{SIG_IGN},Handler{[](int){}}}){
REQUIRE(::signal(SIGPIPE,other)!=SIG_ERR);
{
zodiac::platform::StopRequests stops;
int target=0;
stops.listen([](void*) noexcept{},&target);
CHECK(handler_of(SIGPIPE)==other);
}
CHECK(handler_of(SIGPIPE)==other);
}
}
#endif

TEST_CASE("a stop that comes before main begins keeps it from beginning and on_exit from running, and a new build forgets it")
{
Player player;
const fs::path folder=zodiac_test::unique_temp_folder();
fs::create_directories(folder);
{
std::ofstream out(folder/"main.zs",std::ios::binary);
out<<"void on_exit(){note(\"on_exit\");}\nvoid main(){note(\"main\");}\n";
REQUIRE(out.good());
}
{
zodiac::Project project;
project.root=folder;
project.main_script=folder/"main.zs";
zodiac::Diagnostics diagnostics;
zodiac::ScriptRuntime runtime(diagnostics,{});
player.prepare(runtime);
REQUIRE(runtime.build(project)==0);
runtime.loop().request_stop();
CHECK(runtime.run()==0);
CHECK(runtime.stopped());
// It would find the first values of the global variables, and could write them over a good save.
CHECK(player.played.noted.empty());
runtime.loop().request_stop();
REQUIRE(runtime.build(project)==0);
CHECK(runtime.run()==0);
CHECK_FALSE(runtime.stopped());
CHECK(player.played.noted=="main on_exit ");
}
std::error_code error;
fs::remove_all(folder,error);
}
