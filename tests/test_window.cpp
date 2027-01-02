// Tests the game's window: what scripts get (core/loop/game_host.hpp) through a ScriptRuntime on a window part that only records, and the
// part on SDL itself (src/window) on SDL's dummy driver, so nothing here needs a display. On Windows the last tests open a real window.
// The waits' figures with a window open are printed (the machine may be shared, so only a gross error fails).
#include "scoped_env.hpp"
#include "script_fixture.hpp"
#include <core/diagnostics.hpp>
#include <core/loop/game_host.hpp>
#include <core/project_file.hpp>
#include <core/script_runtime.hpp>
#include <platform/clock.hpp>
#include <window/key_origins.hpp>
#include <window/window_part.hpp>
#include <SDL3/SDL.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

namespace {
namespace fs=std::filesystem;
using zodiac::window::InputEvent;
using zodiac::window::WindowPart;

class MemorySink final:public zodiac::DiagnosticSink{
public:
explicit MemorySink(std::vector<std::string>& lines):lines_(lines){}
void write(zodiac_log_level,std::string_view line) noexcept override{lines_.emplace_back(line);}
private:
std::vector<std::string>& lines_;
};

// What the fake part was told, and what it answers; reset by each Played.
struct Fake{
std::vector<std::string> calls;
std::string failure;
std::vector<InputEvent::Kind> events;
std::string clipboard;
int parts=0;
bool open=false;
} g_fake;

class FakePart final:public WindowPart{
public:
FakePart(){++g_fake.parts;}
~FakePart() override{close();}
std::expected<void,std::string> show(std::string_view title) override
{
g_fake.calls.push_back("show "+std::string(title));
if(!g_fake.failure.empty())return std::unexpected(g_fake.failure);
g_fake.open=true;
return {};
}
void close() noexcept override
{
if(g_fake.open)g_fake.calls.push_back("close");
g_fake.open=false;
}
bool is_open() const noexcept override{return g_fake.open;}
bool is_active() const noexcept override{return true;}
std::string clipboard_text() override{return g_fake.clipboard;}
bool set_clipboard_text(const std::string& text) override
{
g_fake.clipboard=text;
return true;
}
void poll(std::vector<InputEvent>& out) override
{
for(const InputEvent::Kind kind:g_fake.events)out.push_back({kind,0,{},0});
g_fake.events.clear();
}
void sleep_until(std::int64_t deadline_us) noexcept override{sleeper_.sleep_until(deadline_us);}
void wake() noexcept override{sleeper_.wake();}
private:
zodiac::platform::Sleeper sleeper_;
};
std::unique_ptr<WindowPart> make_fake_part(){return std::make_unique<FakePart>();}

void note(const zodiac::String& text){g_fake.calls.push_back("note "+std::string(text.bytes()));}
void ask_to_close(){g_fake.events.push_back(InputEvent::Kind::close_request);}

struct Played{
int build=-1;
int run=-1;
std::vector<std::string> lines;
// The fake's calls and the script's notes, in order, one a line.
std::string calls;
};
struct Options{
int runs=1;
zodiac::window::WindowPartFactory part=make_fake_part;
std::vector<std::string> exclude;
// Fixture modules.
std::vector<std::string> modules;
// For more functions of a test's own.
std::function<void(asIScriptEngine*)> configure;
};
Played play(std::string_view script,const Options& options={})
{
const fs::path folder=zodiac_test::unique_temp_folder();
fs::create_directories(folder);
{
std::ofstream out(folder/"main.zs",std::ios::binary);
out<<script;
REQUIRE(out.good());
}
Played played;
g_fake.calls.clear();
g_fake.events.clear();
g_fake.parts=0;
{
zodiac::Project project;
project.root=folder;
project.main_script=folder/"main.zs";
project.name="window_test";
project.core_exclude=options.exclude;
project.dynamic_modules=options.modules;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(played.lines));
zodiac::ScriptRuntime runtime(diagnostics,zodiac::ModuleSearchPaths{{fs::path(ZODIAC_TEST_FIXTURE_DIR)}});
runtime.set_window_part(options.part);
asIScriptEngine* const engine=runtime.host().engine();
REQUIRE(engine->RegisterGlobalFunction("void note(const string&in text)",asFUNCTION(note),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void ask_to_close()",asFUNCTION(ask_to_close),asCALL_CDECL)>=0);
if(options.configure)options.configure(engine);
for(int i=0;i<options.runs;++i){
played.build=runtime.build(project);
if(played.build==0)played.run=runtime.run();
}
}
for(const std::string& call:g_fake.calls)played.calls.append(call).push_back('\n');
g_fake.failure.clear();
std::error_code error;
fs::remove_all(folder,error);
return played;
}
std::string joined(const std::vector<std::string>& lines)
{
std::string text;
for(const std::string& line:lines)text.append(line).push_back('\n');
return text;
}
std::string failed(std::string_view reason){return "warning: show_window() cannot open the window: "+std::string(reason)+"\n";}

// The part on SDL's dummy driver.
struct DummyWindow{
zodiac_test::ScopedEnv driver{"SDL_VIDEO_DRIVER","dummy"};
std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
std::vector<InputEvent> events;
DummyWindow(){REQUIRE(part->show("test").has_value());}
int count(InputEvent::Kind kind){return static_cast<int>(std::ranges::count(events,kind,&InputEvent::kind));}
void poll()
{
events.clear();
part->poll(events);
}
};
void push(SDL_EventType type)
{
SDL_Event event{};
event.type=type;
CHECK(SDL_PushEvent(&event));
}
// A key's event as SDL's drivers make it. timestamp is on SDL's clock; 0 is now.
void push_key(int scancode,bool down,bool repeat,std::uint64_t timestamp=0)
{
SDL_Event event{};
event.common.timestamp=timestamp;
event.type=down?SDL_EVENT_KEY_DOWN:SDL_EVENT_KEY_UP;
event.key.scancode=static_cast<SDL_Scancode>(scancode);
event.key.down=down;
event.key.repeat=repeat;
CHECK(SDL_PushEvent(&event));
}
// text must stay until the event is polled.
void push_text(const char* text)
{
SDL_Event event{};
event.type=SDL_EVENT_TEXT_INPUT;
event.text.text=text;
CHECK(SDL_PushEvent(&event));
}
// The game's window, of any driver.
SDL_Window* sdl_window()
{
int count=0;
SDL_Window** const windows=SDL_GetWindows(&count);
REQUIRE(count==1);
SDL_Window* const window=windows[0];
SDL_free(windows);
return window;
}
// The events' kinds and keys, or their text: "down 4 text a up 4".
std::string told(const std::vector<InputEvent>& events)
{
std::string text;
for(const InputEvent& event:events){
if(!text.empty())text.push_back(' ');
switch(event.kind){
case InputEvent::Kind::key_down:
text+="down "+std::to_string(event.key);
break;
case InputEvent::Kind::key_repeat:
text+="repeat "+std::to_string(event.key);
break;
case InputEvent::Kind::key_up:
text+="up "+std::to_string(event.key);
break;
case InputEvent::Kind::text:
text+="text "+event.text;
break;
case InputEvent::Kind::focus_gained:
text+="gained";
break;
case InputEvent::Kind::focus_lost:
text+="lost";
break;
case InputEvent::Kind::close_request:
text+="close";
break;
}
}
return text;
}
}

TEST_CASE("show_window opens, renames and close_window closes")
{
const Played played=play(R"(void main()
{
note(is_window_active()?"active":"no window");
if(!show_window("One"))note("failed");
note(is_window_active()?"active":"no window");
if(!show_window("Two"))note("failed");
close_window();
close_window();
note(is_window_active()?"active":"no window");
if(!show_window("Three"))note("failed");
}
)");
INFO(joined(played.lines));
CHECK(played.run==0);
CHECK(played.calls=="note no window\nshow One\nnote active\nshow Two\nclose\nnote no window\nshow Three\nclose\n");
CHECK(g_fake.parts==1);
}

TEST_CASE("a game that opens no window makes no part")
{
const Played played=play("void main(){close_window();is_window_active();window_close_requested();clipboard_get_text();clipboard_set_text(\"a\");wait(1);}");
CHECK(played.run==0);
CHECK(g_fake.parts==0);
CHECK(played.lines.empty());
}

TEST_CASE("a failed show_window returns false with one warning and the loop goes on")
{
g_fake.failure="no display";
const Played played=play(R"(void main()
{
for(int i=0;i<3;++i){
if(show_window("One"))note("opened");
wait(1);
}
note("went on");
}
)");
CHECK(played.run==0);
CHECK(joined(played.lines)==failed("no display"));
CHECK(played.calls=="show One\nshow One\nshow One\nnote went on\n");
}

TEST_CASE("window_close_requested is true once per request, and nothing else happens")
{
const Played played=play(R"(void main()
{
show_window("One");
ask_to_close();
ask_to_close();
wait(1);
note(window_close_requested()?"asked":"not asked");
note(window_close_requested()?"asked":"not asked");
wait(1);
note(window_close_requested()?"asked":"not asked");
ask_to_close();
wait(1);
note(is_window_active()?"still open":"closed");
close_window();
show_window("Two");
note(window_close_requested()?"asked":"not asked");
}
)");
CHECK(played.run==0);
CHECK(played.calls=="show One\nnote asked\nnote not asked\nnote not asked\nnote still open\nclose\nshow Two\nnote not asked\nclose\n");
}

TEST_CASE("show_window in a global initializer raises the before-main text")
{
const Played played=play("bool g_shown=show_window(\"One\");\nvoid main(){}\n");
CHECK(played.build!=0);
INFO(joined(played.lines));
CHECK(joined(played.lines).find("show_window() cannot be used before main() starts")!=std::string::npos);
CHECK(g_fake.parts==0);
// The others are harmless there.
const Played others=play("bool g_other=is_window_active()||window_close_requested()||clipboard_set_text(\"a\")||clipboard_get_text()!=\"\";\nvoid main(){note(g_other?\"true\":\"false\");close_window();}\n");
CHECK(others.run==0);
CHECK(others.calls=="note false\n");
}

TEST_CASE("the window closes when the game ends, however it ends")
{
SUBCASE("exit")
{
const Played played=play("class last{~last(){note(\"local\");}}\nvoid main(){last l;show_window(\"One\");exit(3);}");
CHECK(played.run==3);
CHECK(played.calls=="show One\nnote local\nclose\n");
}
SUBCASE("a crash")
{
const Played played=play("void main(){show_window(\"One\");throw(\"broken\");}");
CHECK(played.run==1);
CHECK(played.calls=="show One\nclose\n");
}
SUBCASE("on_exit, which still has the window and the clipboard, but cannot open one")
{
const std::string last="void on_exit(){note(is_window_active()?\"open\":\"none\");clipboard_set_text(\"kept\");note(clipboard_get_text());show_window(\"Two\");close_window();note(show_window(\"Three\")?\"opened\":\"refused\");}\n";
for(const std::string end:{"","exit(3);","throw(\"broken\");"}){
CAPTURE(end);
const Played played=play(last+"void main(){show_window(\"One\");"+end+"}\n");
CHECK(played.calls=="show One\nnote open\nnote kept\nclose\nnote refused\n");
CHECK(joined(played.lines).ends_with(failed("the game has ended")));
}
}
SUBCASE("a coroutine still running")
{
const Played played=play("void other(){show_window(\"One\");while(true)wait(1);}\nvoid main(){coroutine c(other);wait(20);}");
CHECK(played.run==0);
CHECK(played.calls=="show One\nclose\n");
}
SUBCASE("a second run starts without a window")
{
Options options;
options.runs=2;
const Played played=play("void main(){note(is_window_active()?\"open\":\"none\");note(window_close_requested()?\"asked\":\"not asked\");show_window(\"One\");ask_to_close();wait(1);}",options);
CHECK(played.run==0);
CHECK(played.calls=="note none\nnote not asked\nshow One\nclose\nnote none\nnote not asked\nshow One\nclose\n");
}
SUBCASE("a global's destructor cannot open another")
{
const Played played=play("class last{~last(){note(show_window(\"Late\")?\"opened\":\"refused\");}}\nlast g_last;\nvoid main(){show_window(\"One\");}");
CHECK(played.run==0);
CHECK(played.calls=="show One\nclose\nnote refused\n");
CHECK(joined(played.lines)==failed("the game has ended"));
}
}

namespace {
// Whether the fixture module larger_info is in the process.
bool module_loaded()
{
const fs::path file=fs::path(ZODIAC_TEST_FIXTURE_DIR)/("zodiac_mod_larger_info" ZODIAC_TEST_MODULE_SUFFIX);
#ifdef _WIN32
return GetModuleHandleW(file.filename().c_str())!=nullptr;
#else
void* const handle=::dlopen(file.c_str(),RTLD_NOW|RTLD_NOLOAD);
if(handle)::dlclose(handle);
return handle!=nullptr;
#endif
}
}

// What a part that keeps Windows waiting at a shutdown relies on (window_part.hpp).
TEST_CASE("the part goes behind everything a game may still save in")
{
class EndingPart final:public WindowPart{
public:
~EndingPart() override{g_fake.calls.push_back(module_loaded()?"part gone before the module":"part gone");}
std::expected<void,std::string> show(std::string_view) override
{
g_fake.calls.push_back(module_loaded()?"module there":"no module");
return {};
}
void close() noexcept override{}
bool is_open() const noexcept override{return true;}
bool is_active() const noexcept override{return true;}
std::string clipboard_text() override{return {};}
bool set_clipboard_text(const std::string&) override{return true;}
void poll(std::vector<InputEvent>&) override{}
void sleep_until(std::int64_t) noexcept override{}
void wake() noexcept override{}
};
Options options;
options.part=[]()->std::unique_ptr<WindowPart>{return std::make_unique<EndingPart>();};
options.modules={"larger_info"};
// The engine tells its clean-up when it shuts down, behind the modules' own; their code is unloaded later still.
options.configure=[](asIScriptEngine* engine){
engine->SetUserData(&g_fake,0x5A540001);
engine->SetEngineUserDataCleanupCallback([](asIScriptEngine*){g_fake.calls.push_back("engine gone");},0x5A540001);
};
const Played played=play("class last{~last(){note(\"global\");}}\nlast g_last;\nvoid main(){show_window(\"One\");}",options);
CHECK(played.run==0);
CHECK(played.calls=="module there\nnote global\nengine gone\npart gone\n");
}

TEST_CASE("titles and clipboard texts are always well-formed UTF-8 without a zero character")
{
const Played played=play(R"(void main()
{
show_window("Şehir\0of\nlights\xFF");
note(clipboard_set_text("İğdır\tçay\n")?"set":"refused");
note(clipboard_set_text("a\0b")?"set":"refused");
note(clipboard_set_text("a\xFF")?"set":"refused");
note(clipboard_get_text());
note(clipboard_set_text("")?"set":"refused");
}
)");
INFO(joined(played.lines));
CHECK(played.run==0);
CHECK(played.calls=="show Şehir of lights\xEF\xBF\xBD\nnote set\nnote refused\nnote refused\nnote İğdır\tçay\n\nnote set\nclose\n");
// Every control character and line break: the first and last of each range, next to characters that stay.
const Played breaks=play("void main(){show_window(\"a\x01" "b\x1F" "c d~\x7F" "e\xC2\x80" "f\xC2\x85" "g\xC2\x9F" "h\xC2\xA0" "i\xE2\x80\xA8" "j\xE2\x80\xA9" "k\xE2\x80\xAA" "l\");}");
INFO(joined(breaks.lines));
CHECK(breaks.calls=="show a b c d~ e f g h\xC2\xA0" "i j k\xE2\x80\xAA" "l\nclose\n");
g_fake.clipboard="one\r\ntwo\rthree\xC5";
const Played read=play("void main(){show_window(\"One\");note(clipboard_get_text());}");
CHECK(read.calls=="show One\nnote one\ntwo\rthree\xEF\xBF\xBD\nclose\n");
}

TEST_CASE("the window functions are there only with a factory and a project that keeps the window")
{
const std::string script="void main(){show_window(\"One\");}";
Options excluded;
excluded.exclude={"window"};
CHECK(play(script,excluded).build!=0);
Options keyboard;
keyboard.exclude={"keyboard"};
CHECK(play(script,keyboard).run==0);
Options none;
none.part=nullptr;
CHECK(play(script,none).build!=0);
}

TEST_CASE("no wake is lost while the first window opens")
{
zodiac::Diagnostics diagnostics;
const std::int64_t start_us=zodiac::platform::monotonic_us();
for(int i=0;i<200;++i){
zodiac::loop::GameHost host(diagnostics);
host.set_window_part(make_fake_part);
std::thread other([&]{host.wake();});
CHECK(host.show_window("One",nullptr));
host.sleep_until(start_us+600000000);
other.join();
}
CHECK(zodiac::platform::monotonic_us()-start_us<60000000);
// For certain between the two: before there was a part to tell. It ends one sleep only.
zodiac::loop::GameHost host(diagnostics);
host.set_window_part(make_fake_part);
host.wake();
CHECK(host.show_window("One",nullptr));
std::int64_t begun_us=zodiac::platform::monotonic_us();
host.sleep_until(begun_us+60000000);
CHECK(zodiac::platform::monotonic_us()-begun_us<30000000);
begun_us=zodiac::platform::monotonic_us();
host.sleep_until(begun_us+20000);
CHECK(zodiac::platform::monotonic_us()-begun_us>=20000);
}

TEST_CASE("the SDL part tells when the focus goes and comes back")
{
DummyWindow window;
window.poll();
SDL_Window* const shown=sdl_window();
// The dummy driver has no other window to give the focus to; a hidden one cannot keep it.
REQUIRE(SDL_HideWindow(shown));
CHECK(window.part->is_active());
window.poll();
CHECK(window.count(InputEvent::Kind::focus_lost)==1);
CHECK(window.count(InputEvent::Kind::focus_gained)==0);
CHECK_FALSE(window.part->is_active());
REQUIRE(SDL_ShowWindow(shown));
window.poll();
CHECK(window.count(InputEvent::Kind::focus_lost)==0);
CHECK(window.count(InputEvent::Kind::focus_gained)==1);
CHECK(window.part->is_active());
}

TEST_CASE("the SDL part opens on SDL's dummy driver, passes on events and wakes from another thread")
{
DummyWindow window;
CHECK(window.part->is_open());
CHECK(window.part->is_active());
window.poll();
CHECK(window.count(InputEvent::Kind::focus_gained)==1);
CHECK(window.count(InputEvent::Kind::close_request)==0);
CHECK(window.part->show("Yeni ad: ığüşöç").has_value());
window.poll();
CHECK(window.events.empty());

push(SDL_EVENT_WINDOW_CLOSE_REQUESTED);
window.poll();
CHECK(window.count(InputEvent::Kind::close_request)==1);
CHECK(window.part->is_open());
// An event that is there already ends the sleep at once, and one another thread adds ends it when it comes.
const std::int64_t second_us=1000000;
push(SDL_EVENT_WINDOW_CLOSE_REQUESTED);
std::int64_t start_us=zodiac::platform::monotonic_us();
window.part->sleep_until(start_us+60*second_us);
CHECK(zodiac::platform::monotonic_us()-start_us<10*second_us);
window.poll();
for(const bool event:{true,false}){
CAPTURE(event);
std::thread other([&]{
std::this_thread::sleep_for(std::chrono::milliseconds(50));
if(event)push(SDL_EVENT_WINDOW_CLOSE_REQUESTED);
else window.part->wake();
});
start_us=zodiac::platform::monotonic_us();
window.part->sleep_until(start_us+60*second_us);
CHECK(zodiac::platform::monotonic_us()-start_us<10*second_us);
other.join();
window.poll();
CHECK(window.count(InputEvent::Kind::close_request)==(event?1:0));
}
// Times are on the loop's clock.
start_us=zodiac::platform::monotonic_us();
push(SDL_EVENT_WINDOW_CLOSE_REQUESTED);
window.poll();
REQUIRE(window.events.size()==1);
CHECK(window.events[0].time_us>=start_us-1000);
CHECK(window.events[0].time_us<=zodiac::platform::monotonic_us()+1000);

window.part->close();
CHECK_FALSE(window.part->is_open());
CHECK_FALSE(window.part->is_active());
CHECK(SDL_WasInit(0)==0);
window.poll();
CHECK(window.events.empty());
CHECK(window.part->show("again").has_value());
CHECK(window.part->is_active());
}

TEST_CASE("the SDL part tells keys and typed text in their order, and takes in text from the start")
{
DummyWindow window;
CHECK(SDL_TextInputActive(sdl_window()));
window.poll();
const std::int64_t start_us=zodiac::platform::monotonic_us();
push_key(SDL_SCANCODE_A,true,false);
push_text("a");
push_key(SDL_SCANCODE_A,true,true);
push_text("ığ");
push_key(SDL_SCANCODE_A,false,false);
// What another program makes up without a place on the keyboard.
push_key(SDL_SCANCODE_UNKNOWN,true,false);
push_key(SDL_SCANCODE_UNKNOWN,false,false);
push_key(SDL_SCANCODE_ENDCALL,true,false);
window.poll();
CHECK(told(window.events)=="down 4 text a repeat 4 text ığ up 4 down 290");
for(const InputEvent& event:window.events){
CHECK(event.time_us>=start_us-1000);
CHECK(event.time_us<=zodiac::platform::monotonic_us()+1000);
}
// Events of a closed window are lost, and the next one takes in text as well.
push_key(SDL_SCANCODE_B,true,false);
window.part->close();
REQUIRE(window.part->show("again").has_value());
CHECK(SDL_TextInputActive(sdl_window()));
window.poll();
CHECK(told(window.events)=="gained");
}

// On Windows, SDL works out an event's time from the message's own clock, which drifts away from SDL's (WIN_GetEventTimestamp).
TEST_CASE("an event is never told as older than it can be, however old SDL says it is")
{
DummyWindow window;
const auto pause=[](int ms){std::this_thread::sleep_for(std::chrono::milliseconds(ms));};
const auto now_us=zodiac::platform::monotonic_us;
// So that the start of SDL's clock is long ago.
pause(200);
SUBCASE("it came behind the start of the poll before")
{
const std::int64_t before_us=now_us();
window.poll();
pause(50);
push_key(SDL_SCANCODE_A,true,false,1);
window.poll();
REQUIRE(told(window.events)=="down 4");
CHECK(window.events[0].time_us>=before_us);
CHECK(window.events[0].time_us<=now_us()-49000);
}
SUBCASE("what came during a slow turn keeps its time, also when a sleep finds it first")
{
for(const bool sleeps:{false,true}){
CAPTURE(sleeps);
window.poll();
pause(100);
const std::int64_t happened_us=now_us();
const std::uint64_t timestamp=SDL_GetTicksNS();
pause(100);
push_key(SDL_SCANCODE_A,true,false,timestamp);
if(sleeps)window.part->sleep_until(now_us()+60000000);
window.poll();
REQUIRE(told(window.events)=="down 4");
CHECK(window.events[0].time_us>=happened_us-1000);
CHECK(window.events[0].time_us<=now_us()-99000);
}
}
SUBCASE("what ends a long sleep is new")
{
window.poll();
std::atomic<std::int64_t> pushed_us{0};
std::thread other([&]{
pause(700);
pushed_us.store(now_us());
push_key(SDL_SCANCODE_A,true,false,1);
});
window.part->sleep_until(now_us()+60000000);
other.join();
window.poll();
REQUIRE(told(window.events)=="down 4");
CHECK(window.events[0].time_us>=pushed_us.load()-100000);
CHECK(window.events[0].time_us<=now_us());
}
}

TEST_CASE("the first messages of a key tell whether it is held since before the focus came")
{
using Key=zodiac::window::KeyOrigins::Key;
zodiac::window::KeyOrigins keys;
constexpr Key enter{0x0D,0x1C,false};
constexpr Key numpad_enter{0x0D,0x1C,true};
constexpr Key a{'A',0x1E,false};
SUBCASE("one key")
{
CHECK(keys.goes_down(enter,true));
CHECK(keys.goes_down(enter,true));
keys.comes_up(enter);
CHECK_FALSE(keys.goes_down(enter,false));
CHECK_FALSE(keys.goes_down(enter,true));
CHECK(keys.goes_down(a,true));
// Let go and pressed again where its messages went elsewhere.
CHECK_FALSE(keys.goes_down(a,false));
CHECK_FALSE(keys.goes_down(a,true));
keys.forget();
CHECK(keys.goes_down(enter,true));
}
SUBCASE("the second key of a code counts as down before when it is pressed")
{
CHECK_FALSE(keys.goes_down(enter,false));
CHECK_FALSE(keys.goes_down(numpad_enter,true));
SUBCASE("and goes on repeating when the first is let go")
{
keys.comes_up(enter);
CHECK_FALSE(keys.goes_down(numpad_enter,true));
}
SUBCASE("and the first when the second is let go")
{
keys.comes_up(numpad_enter);
CHECK_FALSE(keys.goes_down(enter,true));
}
keys.comes_up(enter);
keys.comes_up(numpad_enter);
CHECK(keys.goes_down(enter,true));
}
SUBCASE("a key of the same code as one held over is pressed, once that one has repeated")
{
CHECK(keys.goes_down(enter,true));
CHECK_FALSE(keys.goes_down(numpad_enter,true));
CHECK_FALSE(keys.goes_down(numpad_enter,true));
CHECK(keys.goes_down(enter,true));
// Held over no longer, and pressed behind the other one.
SUBCASE("let go")
{
keys.comes_up(enter);
}
SUBCASE("or forgotten")
{
keys.forget();
CHECK_FALSE(keys.goes_down(numpad_enter,false));
}
CHECK_FALSE(keys.goes_down(enter,true));
}
SUBCASE("an input method takes the press, and the key goes on under its own code")
{
constexpr std::uint8_t taken=0xE5;
CHECK_FALSE(keys.goes_down({taken,a.scan_code,false},false));
CHECK_FALSE(keys.goes_down(a,true));
keys.comes_up(a);
CHECK(keys.goes_down({taken,0x30,false},true));
}
SUBCASE("messages without a scan code are told apart by their codes")
{
CHECK_FALSE(keys.goes_down({0xAF,0,false},false));
CHECK(keys.goes_down({0xAE,0,false},true));
CHECK_FALSE(keys.goes_down({0xAF,0,false},true));
}
SUBCASE("the on-screen keyboard may set the high bit of a scan code")
{
CHECK_FALSE(keys.goes_down(a,false));
CHECK_FALSE(keys.goes_down({'A',0x9E,false},true));
keys.comes_up({'A',0x9E,false});
CHECK(keys.goes_down(a,true));
}
}

namespace {
struct NamedKey{
const char* name;
int scancode;
};
#define SAME(name) {"KEY_" #name,SDL_SCANCODE_##name}
#define NUMPAD(name) {"KEY_NUMPAD_" #name,SDL_SCANCODE_KP_##name}
constexpr NamedKey named_keys[]{
SAME(UNKNOWN),
SAME(A),SAME(B),SAME(C),SAME(D),SAME(E),SAME(F),SAME(G),SAME(H),SAME(I),SAME(J),SAME(K),SAME(L),SAME(M),SAME(N),SAME(O),SAME(P),SAME(Q),
SAME(R),SAME(S),SAME(T),SAME(U),SAME(V),SAME(W),SAME(X),SAME(Y),SAME(Z),
SAME(1),SAME(2),SAME(3),SAME(4),SAME(5),SAME(6),SAME(7),SAME(8),SAME(9),SAME(0),
SAME(RETURN),SAME(ESCAPE),{"KEY_BACK",SDL_SCANCODE_BACKSPACE},SAME(TAB),SAME(SPACE),SAME(MINUS),SAME(EQUALS),SAME(LEFTBRACKET),SAME(RIGHTBRACKET),
SAME(BACKSLASH),SAME(NONUSHASH),SAME(SEMICOLON),SAME(APOSTROPHE),SAME(GRAVE),SAME(COMMA),SAME(PERIOD),SAME(SLASH),SAME(CAPSLOCK),
SAME(F1),SAME(F2),SAME(F3),SAME(F4),SAME(F5),SAME(F6),SAME(F7),SAME(F8),SAME(F9),SAME(F10),SAME(F11),SAME(F12),
SAME(PRINTSCREEN),SAME(SCROLLLOCK),SAME(PAUSE),SAME(INSERT),SAME(HOME),SAME(PAGEUP),SAME(DELETE),SAME(END),SAME(PAGEDOWN),SAME(RIGHT),SAME(LEFT),
SAME(DOWN),SAME(UP),SAME(NUMLOCKCLEAR),
NUMPAD(DIVIDE),NUMPAD(MULTIPLY),NUMPAD(MINUS),NUMPAD(PLUS),NUMPAD(ENTER),NUMPAD(1),NUMPAD(2),NUMPAD(3),NUMPAD(4),NUMPAD(5),NUMPAD(6),NUMPAD(7),
NUMPAD(8),NUMPAD(9),NUMPAD(0),NUMPAD(PERIOD),
SAME(NONUSBACKSLASH),SAME(APPLICATION),SAME(POWER),NUMPAD(EQUALS),
SAME(F13),SAME(F14),SAME(F15),SAME(F16),SAME(F17),SAME(F18),SAME(F19),SAME(F20),SAME(F21),SAME(F22),SAME(F23),SAME(F24),
SAME(EXECUTE),SAME(HELP),SAME(MENU),SAME(SELECT),SAME(STOP),SAME(AGAIN),SAME(UNDO),SAME(CUT),SAME(COPY),SAME(PASTE),SAME(FIND),SAME(MUTE),
SAME(VOLUMEUP),SAME(VOLUMEDOWN),
NUMPAD(COMMA),NUMPAD(EQUALSAS400),
SAME(INTERNATIONAL1),SAME(INTERNATIONAL2),SAME(INTERNATIONAL3),SAME(INTERNATIONAL4),SAME(INTERNATIONAL5),SAME(INTERNATIONAL6),SAME(INTERNATIONAL7),
SAME(INTERNATIONAL8),SAME(INTERNATIONAL9),SAME(LANG1),SAME(LANG2),SAME(LANG3),SAME(LANG4),SAME(LANG5),SAME(LANG6),SAME(LANG7),SAME(LANG8),SAME(LANG9),
SAME(ALTERASE),SAME(SYSREQ),SAME(CANCEL),SAME(CLEAR),{"KEY_SDL_PRIOR",SDL_SCANCODE_PRIOR},SAME(RETURN2),SAME(SEPARATOR),SAME(OUT),SAME(OPER),
SAME(CLEARAGAIN),SAME(CRSEL),SAME(EXSEL),
NUMPAD(00),NUMPAD(000),SAME(THOUSANDSSEPARATOR),SAME(DECIMALSEPARATOR),SAME(CURRENCYUNIT),SAME(CURRENCYSUBUNIT),
NUMPAD(LEFTPAREN),NUMPAD(RIGHTPAREN),NUMPAD(LEFTBRACE),NUMPAD(RIGHTBRACE),NUMPAD(TAB),NUMPAD(BACKSPACE),NUMPAD(A),NUMPAD(B),NUMPAD(C),NUMPAD(D),
NUMPAD(E),NUMPAD(F),NUMPAD(XOR),NUMPAD(POWER),NUMPAD(PERCENT),NUMPAD(LESS),NUMPAD(GREATER),NUMPAD(AMPERSAND),NUMPAD(DBLAMPERSAND),
NUMPAD(VERTICALBAR),NUMPAD(DBLVERTICALBAR),NUMPAD(COLON),NUMPAD(HASH),NUMPAD(SPACE),NUMPAD(AT),NUMPAD(EXCLAM),NUMPAD(MEMSTORE),NUMPAD(MEMRECALL),
NUMPAD(MEMCLEAR),NUMPAD(MEMADD),NUMPAD(MEMSUBTRACT),NUMPAD(MEMMULTIPLY),NUMPAD(MEMDIVIDE),NUMPAD(PLUSMINUS),NUMPAD(CLEAR),NUMPAD(CLEARENTRY),
NUMPAD(BINARY),NUMPAD(OCTAL),NUMPAD(DECIMAL),NUMPAD(HEXADECIMAL),
SAME(LCTRL),SAME(LSHIFT),SAME(LALT),SAME(LGUI),SAME(RCTRL),SAME(RSHIFT),SAME(RALT),SAME(RGUI),SAME(MODE),SAME(SLEEP),
SAME(MEDIA_PLAY),SAME(MEDIA_FAST_FORWARD),SAME(MEDIA_REWIND),SAME(MEDIA_NEXT_TRACK),SAME(MEDIA_PREVIOUS_TRACK),SAME(MEDIA_STOP),SAME(MEDIA_EJECT),
SAME(MEDIA_SELECT),SAME(AC_SEARCH),SAME(AC_HOME),SAME(AC_BACK),SAME(AC_FORWARD),SAME(AC_STOP),SAME(AC_REFRESH),SAME(AC_BOOKMARKS),
SAME(SOFTLEFT),SAME(SOFTRIGHT),SAME(CALL),SAME(ENDCALL),
};
#undef SAME
#undef NUMPAD
}

TEST_CASE("every key_code is SDL's scancode of that key")
{
static std::vector<std::pair<std::string,std::int64_t>> registered;
registered.clear();
Options options;
options.configure=[](asIScriptEngine* engine){
REQUIRE(engine->RegisterGlobalFunction("void read_codes()",asFUNCTION(+[]{
const asITypeInfo* const codes=asGetActiveContext()->GetEngine()->GetTypeInfoByName("key_code");
for(asUINT i=0;codes&&i<codes->GetEnumValueCount();++i){
asINT64 value=-1;
const char* const name=codes->GetEnumValueByIndex(i,&value);
registered.emplace_back(name,value);
}
}),asCALL_CDECL)>=0);
};
CHECK(play("void main(){read_codes();}",options).run==0);
CHECK(registered.size()==std::size(named_keys));
for(const NamedKey& key:named_keys){
CAPTURE(key.name);
const auto found=std::ranges::find(registered,key.name,&std::pair<std::string,std::int64_t>::first);
REQUIRE(found!=registered.end());
CHECK(found->second==key.scancode);
}
CHECK(int{SDL_SCANCODE_COUNT}==int{zodiac::loop::InputState::key_count});
}

TEST_CASE("SDL events on the dummy driver reach key_pressed and get_characters")
{
const zodiac_test::ScopedEnv driver("SDL_VIDEO_DRIVER","dummy");
Options options;
options.part=zodiac::window::make_window_part;
options.configure=[](asIScriptEngine* engine){
const auto function=[engine](const char* declaration,const asSFuncPtr& pointer){REQUIRE(engine->RegisterGlobalFunction(declaration,pointer,asCALL_CDECL)>=0);};
function("void key_event(int key, bool down, bool repeat)",asFUNCTION(push_key));
function("void type()",asFUNCTION(+[]{push_text("ğüşıöçİ");}));
function("void focus(bool here)",asFUNCTION(+[](bool here){CHECK((here?SDL_ShowWindow(sdl_window()):SDL_HideWindow(sdl_window())));}));
};
const Played played=play(R"(string yes(bool answer){return answer?"yes":"no";}
void main()
{
if(!show_window("t"))note("failed");
key_event(KEY_RETURN,true,false);
key_event(KEY_RETURN,true,true);
key_event(KEY_LEFT,true,false);
key_event(KEY_LEFT,false,false);
type();
wait(5);
note(yes(key_down(KEY_RETURN))+yes(key_repeating(KEY_RETURN))+yes(key_pressed(KEY_LEFT))+yes(key_released(KEY_LEFT))+yes(key_down(KEY_LEFT)));
note(get_characters()+"|"+get_characters());
key_event(KEY_A,true,false);
type();
focus(false);
wait(5);
note(yes(is_window_active())+yes(key_down(KEY_RETURN))+yes(key_pressed(KEY_A))+yes(key_released(KEY_RETURN))+get_characters());
focus(true);
key_event(KEY_A,true,false);
type();
wait(5);
note(yes(is_window_active())+yes(key_down(KEY_RETURN))+yes(key_pressed(KEY_A))+get_characters());
}
)",options);
INFO(joined(played.lines));
CHECK(played.run==0);
CHECK(played.calls=="note yesyesyesyesno\nnote ğüşıöçİ|\nnote nononono\nnote yesnoyesğüşıöçİ\n");
}

// A game of examples/loop_demo with a player who knows it: each answer comes when the game has printed the line it is for, so no machine is too
// slow for it. The door opens 3 seconds after the start, whatever the player does meanwhile, so its line is counted apart from the others.
struct Answer{
std::string_view line;
std::function<void()> act;
bool door_open=false;
};
struct DemoGame{
std::vector<Answer> answers;
std::vector<std::string> lines;
std::size_t answered=0;
int door=0;
};
DemoGame* g_demo=nullptr;
void demo_print(const zodiac::String& text)
{
const std::string line(text.bytes());
if(line=="The door opens.")++g_demo->door;
else g_demo->lines.push_back(line);
if(g_demo->answered==g_demo->answers.size()||g_demo->lines.empty())return;
const Answer& next=g_demo->answers[g_demo->answered];
if(next.line!=g_demo->lines.back()||(next.door_open&&g_demo->door==0))return;
++g_demo->answered;
next.act();
}
void tap(int scancode)
{
push_key(scancode,true,false);
push_key(scancode,false,false);
}

TEST_CASE("the example game with a game loop is played through with the keys, its menus and its typed text, and prints each change once")
{
const zodiac_test::ScopedEnv driver("SDL_VIDEO_DRIVER","dummy");
std::ifstream in(ZODIAC_LOOP_DEMO,std::ios::binary);
REQUIRE(in.good());
const std::string script{std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
const std::string start="You stand in front of a closed door. Enter tries the door, Escape opens the menu.";
const std::string back="You stand in front of the door again.";
const std::string menu="Menu. Up and Down choose, Enter takes the choice, Escape goes back.";
const auto key=[](int scancode){return [scancode]{tap(scancode);};};
const auto text=[](const char* typed){return [typed]{push_text(typed);};};
const auto close=[]{
SDL_Event event{};
event.type=SDL_EVENT_WINDOW_CLOSE_REQUESTED;
CHECK(SDL_PushEvent(&event));
};
const auto enter=key(SDL_SCANCODE_RETURN);
const auto escape=key(SDL_SCANCODE_ESCAPE);
struct Game{
std::vector<Answer> answers;
std::vector<std::string> lines;
int door;
};
// What one answer pushes comes to the game in one wait, in this order.
const Game games[]={
// Out through the door, with a name typed, two letters of it taken back with Backspace held. A letter typed in the menu is not in the name,
// and the Escape that came while the name was typed does not open the menu behind it.
{{{start,enter},{"The door is still closed.",escape},{"Go on",key(SDL_SCANCODE_DOWN)},{"Change your name",[]{push_text("x");tap(SDL_SCANCODE_RETURN);}},{"Type your name, then press Enter.",text("Ayşık")},{"Ayşık",[]{push_key(SDL_SCANCODE_BACKSPACE,true,false);}},{"Ayşı",[]{push_key(SDL_SCANCODE_BACKSPACE,true,true);}},{"Ayş",[]{push_key(SDL_SCANCODE_BACKSPACE,false,false);push_text("e");}},{"Ayşe",[]{tap(SDL_SCANCODE_ESCAPE);tap(SDL_SCANCODE_RETURN);}},{back,enter,true}},
{start,"The door is still closed.",menu,"Go on","Change your name","Type your name, then press Enter.","Ayşık","Ayşı","Ayş","Ayşe","Your name is Ayşe.",back,"You walk through the door. Well done, Ayşe!"},1},
// The Enter that leaves the menu does not try the door. A held arrow goes on, and Down from the last entry is the first one.
{{{start,escape},{"Go on",enter},{back,escape},{"Go on",[]{push_key(SDL_SCANCODE_DOWN,true,false);}},{"Change your name",[]{push_key(SDL_SCANCODE_DOWN,true,true);}},{"Quit",[]{push_key(SDL_SCANCODE_DOWN,true,true);}},{"Go on",key(SDL_SCANCODE_UP)},{"Quit",enter}},
{start,menu,"Go on",back,menu,"Go on","Change your name","Quit","Go on","Quit","Goodbye."},0},
// The Escape that leaves the menu does not open it again. Up from the first entry is the last one, and goes on while it is held.
// Backspace has nothing to take back from an empty name, and an empty name changes nothing.
{{{start,escape},{"Go on",escape},{back,escape},{"Go on",[]{push_key(SDL_SCANCODE_UP,true,false);}},{"Quit",[]{push_key(SDL_SCANCODE_UP,true,true);}},{"Change your name",enter},{"Type your name, then press Enter.",text("a")},{"a",key(SDL_SCANCODE_BACKSPACE)},{"Empty.",[]{tap(SDL_SCANCODE_BACKSPACE);tap(SDL_SCANCODE_RETURN);}},{back,enter,true}},
{start,menu,"Go on",back,menu,"Go on","Quit","Change your name","Type your name, then press Enter.","a","Empty.","Your name is traveller.",back,"You walk through the door. Well done, traveller!"},1},
// The window can be closed in the innermost loop.
{{{start,escape},{"Go on",key(SDL_SCANCODE_DOWN)},{"Change your name",enter},{"Type your name, then press Enter.",close}},
{start,menu,"Go on","Change your name","Type your name, then press Enter.","You close the window. Goodbye."},0}
};
for(const Game& wanted:games){
CAPTURE(wanted.lines.back());
DemoGame game;
game.answers=wanted.answers;
g_demo=&game;
Options options;
options.part=zodiac::window::make_window_part;
options.configure=[](asIScriptEngine* engine){REQUIRE(engine->RegisterGlobalFunction("void example_print(const string&in)",asFUNCTION(demo_print),asCALL_CDECL)>=0);};
// A game that printed something else waits for a key that never comes. Only a failing test reaches this.
std::promise<void> ended;
std::thread patience([&close,end=ended.get_future()]{if(end.wait_for(std::chrono::seconds(60))!=std::future_status::ready)close();});
const Played played=play(script,options);
ended.set_value();
patience.join();
INFO(joined(played.lines));
CHECK(played.lines.empty());
CHECK(played.run==0);
CHECK(joined(game.lines)==joined(wanted.lines));
// On a busy machine the door can open before the player has left.
CHECK(game.door>=wanted.door);
CHECK(game.door<=1);
}
g_demo=nullptr;
}

TEST_CASE("a key press ends the sleep")
{
const zodiac_test::ScopedEnv driver("SDL_VIDEO_DRIVER","dummy");
zodiac::Diagnostics diagnostics;
zodiac::loop::GameHost host(diagnostics);
host.set_window_part(zodiac::window::make_window_part);
CHECK(host.show_window("t",nullptr));
host.begin_turn(host.now_us());
host.end_turn(true);
std::thread other([]{
std::this_thread::sleep_for(std::chrono::milliseconds(50));
push_key(SDL_SCANCODE_A,true,false);
});
const std::int64_t begun_us=zodiac::platform::monotonic_us();
host.sleep_until(begun_us+60000000);
CHECK(zodiac::platform::monotonic_us()-begun_us<30000000);
other.join();
// Without the keyboard functions there is nothing that keeps it.
host.begin_turn(host.now_us());
CHECK_FALSE(host.key_down(SDL_SCANCODE_A));
}

TEST_CASE("SDL does nothing behind the game's back while a window is open")
{
DummyWindow window;
CHECK(SDL_ScreenSaverEnabled());
CHECK_FALSE(SDL_GetHintBoolean(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE,true));
CHECK_FALSE(SDL_GetHintBoolean(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS,true));
CHECK_FALSE(SDL_GetHintBoolean(SDL_HINT_WINDOWS_CLOSE_ON_ALT_F4,true));
CHECK_FALSE(SDL_GetHintBoolean(SDL_HINT_WINDOWS_ENABLE_MENU_MNEMONICS,true));
CHECK_FALSE(SDL_GetHintBoolean(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR,true));
CHECK_FALSE(SDL_GetHintBoolean("SDL_WINDOWS_DETECT_DEVICE_HOTPLUG",true));
CHECK_FALSE(SDL_GetHintBoolean(SDL_HINT_WINDOWS_RAW_KEYBOARD,true));
CHECK_FALSE(SDL_GetHintBoolean(SDL_HINT_WINDOWS_GAMEINPUT,true));
CHECK(SDL_GetHintBoolean(SDL_HINT_NO_SIGNAL_HANDLERS,false));
CHECK(SDL_GetHintBoolean(SDL_HINT_VIDEO_ALLOW_SCREENSAVER,false));
CHECK(SDL_GetHintBoolean(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN,false));
CHECK(SDL_GetHintBoolean(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED,false));
CHECK(std::string_view(SDL_GetHint(SDL_HINT_TIMER_RESOLUTION))=="0");
const char* const awareness=SDL_GetHint("SDL_WINDOWS_DPI_AWARENESS");
CHECK((awareness&&awareness==std::string_view("unchanged")));
// Only the video part and the events it brings run.
CHECK(SDL_WasInit(0)==(SDL_INIT_VIDEO|SDL_INIT_EVENTS));
}

TEST_CASE("objects that hold each other do not pile up while a window is open")
{
// The loop sleeps in SDL then. 200 turns leave 100 such objects each.
const zodiac_test::ScopedEnv driver("SDL_VIDEO_DRIVER","dummy");
Options options;
options.part=zodiac::window::make_window_part;
options.configure=[](asIScriptEngine* engine){
REQUIRE(engine->RegisterGlobalFunction("int known_objects()",asFUNCTION(+[]{
asUINT count=0;
asGetActiveContext()->GetEngine()->GetGCStatistics(&count);
return static_cast<int>(count);
}),asCALL_CDECL)>=0);
};
const Played played=play("class player{player@ enemy;}\n"
"void pairs(){for(int i=0;i<50;++i){player a;player b;@a.enemy=b;@b.enemy=a;}}\n"
"int main(){if(!show_window(\"t\"))return 1;int most=0;for(int i=0;i<200;++i){pairs();if(known_objects()>most)most=known_objects();wait(1);}return most<8000?7:3;}\n",options);
INFO(joined(played.lines));
CHECK(played.run==7);
}

TEST_CASE("the clipboard gives back the Turkish text it was given; without a window it is empty and false; a zero character is refused")
{
const zodiac_test::ScopedEnv driver("SDL_VIDEO_DRIVER","dummy");
Options options;
options.part=zodiac::window::make_window_part;
const Played played=play(R"(void main()
{
note(clipboard_set_text("a")?"set":"refused");
note("["+clipboard_get_text()+"]");
if(!show_window("Pano"))note("failed");
note(clipboard_set_text("Şişli İstasyonu, ığüöç")?"set":"refused");
note(clipboard_set_text("a\0b")?"set":"refused");
note("["+clipboard_get_text()+"]");
close_window();
note("["+clipboard_get_text()+"]");
}
)",options);
INFO(joined(played.lines));
CHECK(played.run==0);
CHECK(played.calls=="note refused\nnote []\nnote set\nnote refused\nnote [Şişli İstasyonu, ığüöç]\nnote []\n");
}

TEST_CASE("a window that cannot open gives false and SDL's reason, and leaves nothing of SDL running")
{
const zodiac_test::ScopedEnv driver("SDL_VIDEO_DRIVER","no_such_driver");
Options options;
options.part=zodiac::window::make_window_part;
const Played played=play("void main(){for(int i=0;i<3;++i){note(show_window(\"One\")?\"opened\":\"failed\");wait(1);}}",options);
CHECK(played.run==0);
CHECK(played.calls=="note failed\nnote failed\nnote failed\n");
REQUIRE(played.lines.size()==1);
INFO(played.lines[0]);
CHECK(played.lines[0].starts_with(failed("").substr(0,failed("").size()-1)));
CHECK(played.lines[0].find("no_such_driver")!=std::string::npos);
CHECK(SDL_WasInit(0)==0);
}

TEST_CASE("waits are as exact with a window open")
{
const auto measure=[](const std::string& name,const std::function<void(std::int64_t)>& sleep_until){
constexpr std::int64_t length_us=5000;
std::vector<std::int64_t> taken;
for(int i=0;i<200;++i){
const std::int64_t start_us=zodiac::platform::monotonic_us();
while(zodiac::platform::monotonic_us()<start_us+length_us)sleep_until(start_us+length_us);
taken.push_back(zodiac::platform::monotonic_us()-start_us);
}
std::ranges::sort(taken);
MESSAGE(name,": 200 waits of ",length_us," us took ",taken.front()," us at least, ",taken[taken.size()/2]," us median, ",taken.back()," us at most");
CHECK(taken.front()>=length_us);
CHECK(taken[taken.size()/2]<length_us+15000);
};
zodiac::platform::Sleeper sleeper;
measure("without a window",[&](std::int64_t deadline_us){sleeper.sleep_until(deadline_us);});
DummyWindow window;
measure("dummy window open",[&](std::int64_t deadline_us){
window.poll();
window.part->sleep_until(deadline_us);
});
// From another thread's wake to the loop thread's return.
std::vector<std::int64_t> late;
for(const bool event:{false,true}){
late.clear();
for(int i=0;i<200;++i){
window.poll();
std::atomic<std::int64_t> woken_us{0};
std::thread other([&]{
std::this_thread::sleep_for(std::chrono::milliseconds(1));
woken_us.store(zodiac::platform::monotonic_us());
if(event)push(SDL_EVENT_USER);
else window.part->wake();
});
window.part->sleep_until(zodiac::platform::monotonic_us()+10000000);
const std::int64_t returned_us=zodiac::platform::monotonic_us();
other.join();
late.push_back(returned_us-woken_us.load());
}
std::ranges::sort(late);
MESSAGE(std::string(event?"an event":"wake()")," from another thread ended the sleep after ",late[late.size()/2]," us median, ",late.back()," us at most");
CHECK(late[late.size()/2]<15000);
}
}

#ifdef _WIN32
// A real window of SDL's Windows driver. Nothing here needs the focus, which a machine without a user may not give.
TEST_CASE("on Windows, Alt+F4 and the close button only ask")
{
// From Windows 10 version 1607 on; before it, there is nothing to compare.
const auto dpi_context=reinterpret_cast<void*(WINAPI*)()>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetThreadDpiAwarenessContext")));
void* const dpi=dpi_context?dpi_context():nullptr;
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
const auto shown=part->show("Zodiac window test");
INFO(shown.error_or(""));
REQUIRE(shown.has_value());
const HWND window=FindWindowW(nullptr,L"Zodiac window test");
REQUIRE(window!=nullptr);
// What a screen reader and the task switcher see: a visible top-level window with a title bar, no owner and no tool window.
CHECK(IsWindowVisible(window));
CHECK(GetWindow(window,GW_OWNER)==nullptr);
CHECK((GetWindowLongPtrW(window,GWL_STYLE)&(WS_CAPTION|WS_SYSMENU))==(WS_CAPTION|WS_SYSMENU));
CHECK((GetWindowLongPtrW(window,GWL_EXSTYLE)&(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE))==0);
std::vector<InputEvent> events;
const auto requests=[&]{
events.clear();
part->poll(events);
part->poll(events);
return std::ranges::count(events,InputEvent::Kind::close_request,&InputEvent::kind);
};
CHECK(requests()==0);
PostMessageW(window,WM_CLOSE,0,0);
CHECK(requests()==1);
PostMessageW(window,WM_SYSCOMMAND,SC_CLOSE,0);
CHECK(requests()==1);
// Alt+F4 as Windows sends it, held long enough to repeat: one request each time it is pressed.
const auto key=[&](UINT message,WPARAM code,LPARAM scancode,LPARAM flags){PostMessageW(window,message,code,1|(scancode<<16)|flags);};
constexpr LPARAM alt_down=LPARAM{1}<<29;
constexpr LPARAM was_down=LPARAM{1}<<30;
constexpr LPARAM released=LPARAM{3}<<30;
key(WM_SYSKEYDOWN,VK_MENU,0x38,alt_down);
for(int press=0;press<2;++press){
key(WM_SYSKEYDOWN,VK_F4,0x3E,alt_down);
CHECK(requests()==1);
// The repeats come while the game goes on, after it has seen the first.
for(int i=0;i<3;++i){
key(WM_SYSKEYDOWN,VK_F4,0x3E,alt_down|was_down);
CHECK(requests()==0);
}
key(WM_SYSKEYUP,VK_F4,0x3E,alt_down|released);
CHECK(requests()==0);
}
key(WM_KEYUP,VK_MENU,0x38,released);
key(WM_KEYDOWN,VK_F4,0x3E,0);
key(WM_KEYUP,VK_F4,0x3E,released);
CHECK(requests()==0);
// Alt went down while another window had the focus, so this one only sees F4.
for(int press=0;press<2;++press){
key(WM_SYSKEYDOWN,VK_F4,0x3E,alt_down);
CHECK(requests()==1);
key(WM_SYSKEYDOWN,VK_F4,0x3E,alt_down|was_down);
key(WM_SYSKEYUP,VK_F4,0x3E,alt_down|released);
CHECK(requests()==0);
}
key(WM_KEYUP,VK_MENU,0x38,released);
// AltGr is Ctrl and Alt to Windows, which then sends no system key; Ctrl+Alt+F4 looks the same but for the right Alt's extended bit.
for(const LPARAM extended:{LPARAM{1}<<24,LPARAM{0}}){
key(WM_KEYDOWN,VK_CONTROL,0x1D,0);
key(WM_KEYDOWN,VK_MENU,0x38,extended|alt_down);
key(WM_KEYDOWN,VK_F4,0x3E,alt_down);
key(WM_KEYUP,VK_F4,0x3E,alt_down|released);
key(WM_KEYUP,VK_CONTROL,0x1D,alt_down|released);
key(WM_SYSKEYUP,VK_MENU,0x38,extended|released);
CHECK(requests()==0);
}
// With no window focused, Windows sends every key as a system key, without the Alt bit.
key(WM_SYSKEYDOWN,VK_F4,0x3E,0);
key(WM_SYSKEYUP,VK_F4,0x3E,released);
CHECK(requests()==0);
CHECK(IsWindow(window));
// Alt alone opens no window menu, in which the thread would stay until the player left it.
PostMessageW(window,WM_SYSCOMMAND,SC_KEYMENU,0);
bool in_menu=false;
{
std::atomic<bool> polled{false};
std::thread watch([&,game=GetCurrentThreadId()]{
for(int i=0;i<200&&!polled.load();++i){
Sleep(10);
GUITHREADINFO info{};
info.cbSize=sizeof info;
if(!GetGUIThreadInfo(game,&info)||!(info.flags&GUI_INMENUMODE))continue;
in_menu=true;
PostMessageW(window,WM_CANCELMODE,0,0);
}
});
CHECK(requests()==0);
polled.store(true);
watch.join();
}
CHECK_FALSE(in_menu);
// A message to the window ends a long sleep when it comes.
{
const std::int64_t minute_us=60000000;
std::thread other([&]{
Sleep(50);
PostMessageW(window,WM_CLOSE,0,0);
});
const std::int64_t begun_us=zodiac::platform::monotonic_us();
int asked=0;
int sleeps=0;
while(asked==0&&zodiac::platform::monotonic_us()-begun_us<minute_us/2){
part->sleep_until(begun_us+minute_us);
asked=static_cast<int>(requests());
++sleeps;
}
other.join();
CHECK(asked==1);
CHECK(sleeps<100);
CHECK(zodiac::platform::monotonic_us()-begun_us<minute_us/2);
}
CHECK((dpi_context?dpi_context():nullptr)==dpi);
part->close();
CHECK_FALSE(IsWindow(window));
}

TEST_CASE("on Windows, keys and text come as the window's messages tell them")
{
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac keyboard test").has_value());
const HWND window=FindWindowW(nullptr,L"Zodiac keyboard test");
REQUIRE(window!=nullptr);
constexpr LPARAM extended=LPARAM{1}<<24;
constexpr LPARAM alt_down=LPARAM{1}<<29;
constexpr LPARAM was_down=LPARAM{1}<<30;
constexpr LPARAM released=LPARAM{3}<<30;
const auto key=[&](UINT message,WPARAM code,LPARAM scancode,LPARAM flags=0){PostMessageW(window,message,code,1|(scancode<<16)|flags);};
bool texts=false;
// What the messages so far became. The focus is not this test's matter: a machine without a user may give it or not, and SDL tells of texts
// only with it, among them those Windows makes of the keys here.
const auto became=[&]{
std::vector<InputEvent> events;
for(int i=0;i<5;++i)part->poll(events);
std::erase_if(events,[&](const InputEvent& event){return event.kind==InputEvent::Kind::focus_gained||event.kind==InputEvent::Kind::focus_lost||(!texts&&event.kind==InputEvent::Kind::text);});
return told(events);
};
became();
SUBCASE("a press, its repeats and its release")
{
key(WM_KEYDOWN,VK_RETURN,0x1C);
key(WM_KEYDOWN,VK_RETURN,0x1C,was_down);
key(WM_KEYUP,VK_RETURN,0x1C,released);
CHECK(became()=="down 40 repeat 40 up 40");
key(WM_KEYDOWN,VK_LEFT,0x4B,extended);
key(WM_KEYUP,VK_LEFT,0x4B,extended|released);
CHECK(became()=="down 80 up 80");
key(WM_SYSKEYDOWN,VK_MENU,0x38,alt_down);
key(WM_SYSKEYUP,VK_MENU,0x38,released);
CHECK(became()=="down 226 up 226");
// The place counts, not the letter: Turkish keyboards have this code elsewhere.
key(WM_KEYDOWN,VK_OEM_1,0x27);
key(WM_KEYUP,VK_OEM_1,0x27,released);
key(WM_KEYDOWN,VK_OEM_2,0x27);
key(WM_KEYUP,VK_OEM_2,0x27,released);
CHECK(became()=="down 51 up 51 down 51 up 51");
}
SUBCASE("a key held as the focus came is no press until it is pressed again")
{
for(int i=0;i<3;++i)key(WM_KEYDOWN,VK_RETURN,0x1C,was_down);
CHECK(became()=="");
key(WM_KEYUP,VK_RETURN,0x1C,released);
// The release says nothing without a press (input_state.hpp).
CHECK(became()=="up 40");
key(WM_KEYDOWN,VK_RETURN,0x1C);
key(WM_KEYDOWN,VK_RETURN,0x1C,was_down);
CHECK(became()=="down 40 repeat 40");
// Away and back.
push(SDL_EVENT_WINDOW_FOCUS_LOST);
key(WM_KEYDOWN,VK_RETURN,0x1C,was_down);
CHECK(became()=="");
// A key that is pressed meanwhile counts.
key(WM_KEYDOWN,VK_SPACE,0x39);
CHECK(became()=="down 44");
// A window opened again knows nothing of the first.
part->close();
REQUIRE(part->show("Zodiac keyboard test").has_value());
const HWND second=FindWindowW(nullptr,L"Zodiac keyboard test");
REQUIRE(second!=nullptr);
PostMessageW(second,WM_KEYDOWN,VK_SPACE,1|(0x39<<16)|was_down);
CHECK(became()=="");
}
SUBCASE("two keys of one code")
{
// For Windows, the second Enter was down before.
key(WM_KEYDOWN,VK_RETURN,0x1C);
key(WM_KEYDOWN,VK_RETURN,0x1C,extended|was_down);
key(WM_KEYUP,VK_RETURN,0x1C,extended|released);
key(WM_KEYUP,VK_RETURN,0x1C,released);
CHECK(became()=="down 40 down 88 up 88 up 40");
// The first Ctrl let go, the second still repeats.
key(WM_KEYDOWN,VK_CONTROL,0x1D);
key(WM_KEYDOWN,VK_CONTROL,0x1D,extended|was_down);
key(WM_KEYUP,VK_CONTROL,0x1D,released);
key(WM_KEYDOWN,VK_CONTROL,0x1D,extended|was_down);
key(WM_KEYUP,VK_CONTROL,0x1D,extended|released);
CHECK(became()=="down 224 down 228 up 224 repeat 228 up 228");
// The first Enter is held since before the focus came.
key(WM_KEYDOWN,VK_RETURN,0x1C,was_down);
key(WM_KEYDOWN,VK_RETURN,0x1C,extended|was_down);
key(WM_KEYDOWN,VK_RETURN,0x1C,extended|was_down);
CHECK(became()=="down 88 repeat 88");
}
SUBCASE("a press that an input method takes goes on under the key's own code")
{
key(WM_KEYDOWN,VK_PROCESSKEY,0x1E);
for(int i=0;i<2;++i)key(WM_KEYDOWN,'A',0x1E,was_down);
key(WM_KEYUP,'A',0x1E,released);
// Where Windows has input methods on and the window has the focus, SDL keeps the press they take from the game (WIN_HandleIMEMessage), and
// the first message behind it is the press. A machine without them tells the press at once. The repeats go on in both.
const std::string events=became();
CAPTURE(events);
CHECK((events=="down 4 repeat 4 up 4"||events=="down 4 repeat 4 repeat 4 up 4"));
}
SUBCASE("a key without a place on the keyboard")
{
key(WM_KEYDOWN,0xFF,0);
key(WM_KEYUP,0xFF,0,released);
CHECK(became()=="");
}
SUBCASE("typed text, which needs the focus")
{
// CI shows one of these two lines (ci.yml).
if(!part->is_active()){
MESSAGE("typed text checks left out: the test window did not get the focus");
return;
}
MESSAGE("typed text checks ran: the test window has the focus");
texts=true;
const auto character=[&](WPARAM code){PostMessageW(window,WM_CHAR,code,1);};
for(const wchar_t letter:std::wstring_view(L"ğüşıöçİ"))character(letter);
// Outside the first plane, in two halves.
character(0xD83D);
character(0xDE00);
// Enter, Backspace, Escape, Tab and Ctrl+A.
for(const WPARAM control:{0x0D,0x08,0x1B,0x09,0x01})character(control);
CHECK(became()=="text ğ text ü text ş text ı text ö text ç text İ text \xF0\x9F\x98\x80");
// The letters of a key pressed elsewhere are dropped with it.
key(WM_KEYDOWN,'A',0x1E,was_down);
character(L'b');
CHECK(became()=="");
key(WM_KEYUP,'A',0x1E,released);
character(L'c');
CHECK(became()=="up 4 text c");
}
}

namespace {
constexpr const wchar_t* guard_class=L"Zodiac session guard";
// Windows' part in a shutdown, played by a thread of its own: it asks every top-level window of the program, tells each the end as soon as
// all have answered, and notes when the last one did. That means Windows may end the program.
class SessionEnd{
public:
enum class Kind{ends,called_off,unasked};
// Windows does not say which window it takes first, so the tests try the game's in both places.
explicit SessionEnd(bool game_first=true,Kind kind=Kind::ends):game_first_(game_first),kind_(kind){}
// The thread ends when the windows are gone, so a part is declared behind this.
~SessionEnd(){join();}
// Begins with the window of this title. Behind it the question waits for the game's thread, which takes no message in here.
void ask(const wchar_t* title)
{
window_=FindWindowW(nullptr,title);
REQUIRE(window_!=nullptr);
EnumWindows([](HWND window,LPARAM self){
DWORD process=0;
GetWindowThreadProcessId(window,&process);
SessionEnd& end=*reinterpret_cast<SessionEnd*>(self);
if(process==GetCurrentProcessId()&&window!=end.window_)end.windows_.push_back(window);
return TRUE;
},reinterpret_cast<LPARAM>(this));
// Not behind another window of the game's thread, which would answer only when that thread is out of here.
const auto rest=std::ranges::partition(windows_,[](HWND window){return GetWindowThreadProcessId(window,nullptr)!=GetCurrentThreadId();});
windows_.insert(game_first_?windows_.begin():rest.begin(),window_);
asked_us_=zodiac::platform::monotonic_us();
thread_=std::thread([this]{
if(!run())gave_up_.store(true);
waits_for_game_.store(true);
done_.store(true);
});
while(!waits_for_game_.load())Sleep(1);
}
// Takes in what is sent to this thread's windows meanwhile, as Windows' part may wait for their answer. That part gives up on its own when a
// window does not answer, which fails the test here.
void join()
{
if(!thread_.joinable())return;
while(!done_.load()){
MSG message;
PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE|PM_QS_SENDMESSAGE);
Sleep(1);
}
thread_.join();
INFO("A window of the program did not answer Windows within 20 seconds.");
CHECK_FALSE(gave_up_.load());
}
HWND window() const{return window_;}
// Every window that is still there said yes.
bool allowed() const{return allowed_.load();}
bool all_asked() const{return all_asked_.load();}
// The game's window, or the lack of it, has let the end pass.
bool game_answered() const{return game_answered_.load();}
// Windows has begun to tell the end.
bool telling() const{return telling_.load();}
bool answered() const{return answered_us_.load()!=0;}
// Windows still waits, or did so until the time to save was over: a busy machine may take longer than that to get here.
bool kept() const{return !answered()||taken_us()>3500000;}
std::int64_t answered_us() const{return answered_us_.load();}
std::int64_t taken_us() const{return answered_us_.load()-asked_us_;}
private:
struct Answer{
LRESULT value=0;
bool there=false;
};
// No window may keep this thread for ever: one that is just being destroyed may leave a message without an answer.
static constexpr UINT patience_ms=20000;
// False when a window did not answer in time.
bool run()
{
// All stay until the end: that a window is gone may be told as its answer when the next one is asked already.
std::vector<Answer> answers(windows_.size());
if(kind_!=Kind::unasked)for(std::size_t i=0;i<windows_.size();++i){
const HWND window=windows_[i];
Answer& answer=answers[i];
SendMessageCallbackW(window,WM_QUERYENDSESSION,0,0,[](HWND,UINT,ULONG_PTR to,LRESULT value){*reinterpret_cast<Answer*>(to)={value,true};},reinterpret_cast<ULONG_PTR>(&answer));
if(window==window_)waits_for_game_.store(true);
// The answer comes while this thread looks for messages; a window that is gone may give none.
for(const std::int64_t start_us=zodiac::platform::monotonic_us();!answer.there&&IsWindow(window);){
if(zodiac::platform::monotonic_us()-start_us>std::int64_t{patience_ms}*1000)return false;
MSG message;
PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE);
if(!answer.there)Sleep(1);
}
if(answer.there&&answer.value!=TRUE&&IsWindow(window))allowed_.store(false);
}
all_asked_.store(true);
waits_for_game_.store(true);
telling_.store(true);
for(const HWND window:windows_){
SetLastError(ERROR_SUCCESS);
if(!SendMessageTimeoutW(window,WM_ENDSESSION,kind_!=Kind::called_off,0,SMTO_NORMAL,patience_ms,nullptr)&&GetLastError()==ERROR_TIMEOUT)return false;
if(window==window_)game_answered_.store(true);
}
answered_us_.store(zodiac::platform::monotonic_us());
return true;
}
const bool game_first_;
const Kind kind_;
HWND window_=nullptr;
std::vector<HWND> windows_;
std::int64_t asked_us_=0;
std::atomic<bool> waits_for_game_{false};
std::atomic<bool> allowed_{true};
std::atomic<bool> all_asked_{false};
std::atomic<bool> telling_{false};
std::atomic<bool> game_answered_{false};
std::atomic<bool> gave_up_{false};
std::atomic<bool> done_{false};
std::atomic<std::int64_t> answered_us_{0};
std::thread thread_;
};
SessionEnd* g_session=nullptr;
void announce(){g_session->ask(L"Zodiac session");}
// Waits until condition holds, for 20 seconds at most, without taking in messages.
template<class Condition>
bool wait_until(Condition condition)
{
for(const std::int64_t start_us=zodiac::platform::monotonic_us();!condition();Sleep(1))if(zodiac::platform::monotonic_us()-start_us>20000000)return false;
return true;
}
// Says whether Windows still waits, after time for it to notice that it need not any more.
void still_waiting(const zodiac::String& where)
{
Sleep(300);
g_fake.calls.push_back(std::string(where.bytes())+(g_session->window()&&g_session->kept()?" waits":" LOST"));
}
std::ptrdiff_t requests_in(const std::vector<InputEvent>& events){return std::ranges::count(events,InputEvent::Kind::close_request,&InputEvent::kind);}
// Sleeps and polls until condition holds, for 20 seconds at most. Gives the number of requests that came.
template<class Condition>
std::ptrdiff_t play_until(WindowPart& part,Condition condition)
{
std::vector<InputEvent> events;
const std::int64_t start_us=zodiac::platform::monotonic_us();
while(!condition(requests_in(events))&&zodiac::platform::monotonic_us()-start_us<20000000){
part.sleep_until(zodiac::platform::monotonic_us()+100000);
part.poll(events);
}
return requests_in(events);
}
std::ptrdiff_t wait_for_request(WindowPart& part)
{
return play_until(part,[](std::ptrdiff_t requests){return requests>0;});
}
// Goes on for a while: messages that could still come have come. Gives the number of requests.
std::ptrdiff_t play_on(WindowPart& part)
{
return play_until(part,[until_us=zodiac::platform::monotonic_us()+100000](std::ptrdiff_t){return zodiac::platform::monotonic_us()>=until_us;});
}
// Goes on until the guard has been told the end and holds it, so it answers nothing else, or until it let the end pass. Gives the number of
// requests.
std::ptrdiff_t play_until_held(WindowPart& part,const SessionEnd& session)
{
return play_until(part,[&](std::ptrdiff_t){
if(session.answered())return true;
const HWND guard=FindWindowW(guard_class,nullptr);
return session.telling()&&guard&&!SendMessageTimeoutW(guard,WM_NULL,0,0,SMTO_NORMAL,200,nullptr);
});
}
// A window class of the test's own, for windows no player and no shutdown sees.
class WindowKind{
public:
WindowKind(const wchar_t* name,WNDPROC procedure):name_(name)
{
WNDCLASSW kind{};
kind.lpfnWndProc=procedure;
kind.lpszClassName=name;
kind.hInstance=GetModuleHandleW(nullptr);
REQUIRE(RegisterClassW(&kind)!=0);
}
~WindowKind(){UnregisterClassW(name_,GetModuleHandleW(nullptr));}
HWND make() const{return CreateWindowW(name_,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);}
private:
const wchar_t* const name_;
};
// Takes in messages within one, as Windows itself does while the title bar is held or a menu is open, until the game's window has let the
// end of the session pass.
LRESULT CALLBACK nested_loop(HWND window,UINT message,WPARAM wparam,LPARAM lparam)
{
if(message!=WM_APP)return DefWindowProcW(window,message,wparam,lparam);
wait_until([]{
MSG nested;
while(PeekMessageW(&nested,nullptr,0,0,PM_REMOVE)){
TranslateMessage(&nested);
DispatchMessageW(&nested);
}
return g_session->game_answered();
});
return 0;
}
// Owns the clipboard and is asked for its text only when somebody reads it. The shutdown begins then, and the text comes late.
std::atomic<bool> g_rendered{false};
LRESULT CALLBACK slow_owner(HWND window,UINT message,WPARAM wparam,LPARAM lparam)
{
if(message!=WM_RENDERFORMAT)return DefWindowProcW(window,message,wparam,lparam);
if(!g_rendered.load()){
announce();
wait_until([]{return g_session->game_answered();});
}
if(const HGLOBAL memory=GlobalAlloc(GMEM_MOVEABLE,8)){
if(auto* const text=static_cast<wchar_t*>(GlobalLock(memory))){
std::copy_n(L"abc",4,text);
GlobalUnlock(memory);
}
SetClipboardData(CF_UNICODETEXT,memory);
}
g_rendered.store(true);
return 0;
}
}

TEST_CASE("on Windows, the end of the session told directly behind the answer waits for the game, every time")
{
for(int round=0;round<10;++round){
for(const bool game_first:{true,false}){
CAPTURE(round);
CAPTURE(game_first);
SessionEnd session(game_first);
std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
session.ask(L"Zodiac session");
CHECK(wait_for_request(*part)==1);
// The game's window works on, so it lets the end pass, or would.
CHECK(play_until_held(*part,session)==0);
CHECK(session.telling());
CHECK(session.all_asked());
CHECK(session.allowed());
CHECK(session.kept());
CHECK(part->is_open());
part.reset();
session.join();
}
}
}

TEST_CASE("on Windows, the end of the session waits also when it comes within a loop of Windows' own")
{
const WindowKind kind(L"Zodiac nested loop",nested_loop);
SessionEnd session;
g_session=&session;
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
const HWND nested=kind.make();
REQUIRE(nested!=nullptr);
session.ask(L"Zodiac session");
PostMessageW(nested,WM_APP,0,0);
CHECK(wait_for_request(*part)==1);
CHECK(session.game_answered());
CHECK(play_until_held(*part,session)==0);
CHECK(session.kept());
DestroyWindow(nested);
}

TEST_CASE("on Windows, the end of the session waits also when it comes while the game reads the clipboard")
{
const WindowKind kind(L"Zodiac slow owner",slow_owner);
SessionEnd session;
g_session=&session;
g_rendered.store(false);
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
std::atomic<bool> owned{false};
std::atomic<bool> done{false};
std::thread owner([&]{
const HWND window=kind.make();
owned.store(wait_until([&]{return OpenClipboard(window);})&&EmptyClipboard());
SetClipboardData(CF_UNICODETEXT,nullptr);
CloseClipboard();
wait_until([&]{
MSG message;
while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE))DispatchMessageW(&message);
return done.load();
});
DestroyWindow(window);
});
CHECK(wait_until([&]{return owned.load();}));
std::string text;
CHECK(wait_until([&]{
text=part->clipboard_text();
return g_rendered.load();
}));
// Another program that opens the clipboard at the wrong moment is not this test's matter.
WARN(text=="abc");
CHECK(wait_for_request(*part)==1);
CHECK(play_until_held(*part,session)==0);
CHECK(session.game_answered());
CHECK(session.kept());
done.store(true);
owner.join();
}

TEST_CASE("on Windows, a request the game has not read is forgotten when it closes the window, and the time to save is not")
{
for(const bool game_first:{true,false}){
CAPTURE(game_first);
SessionEnd session(game_first);
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
session.ask(L"Zodiac session");
// Once the game has slept but not polled since, once the question goes with the window it was sent to.
if(!game_first)part->sleep_until(zodiac::platform::monotonic_us()+100000);
push(SDL_EVENT_QUIT);
part->close();
CHECK_FALSE(part->is_open());
CHECK_FALSE(part->is_active());
CHECK_FALSE(IsWindow(session.window()));
CHECK(wait_until([&]{return session.all_asked();}));
REQUIRE(part->show("Zodiac again").has_value());
CHECK(play_until_held(*part,session)==0);
CHECK(session.kept());
// Once the time is over, the new window is there and works.
CHECK(play_until(*part,[&](std::ptrdiff_t){return session.answered();})==0);
CHECK(session.taken_us()>3000000);
CHECK(part->is_open());
const HWND window=FindWindowW(nullptr,L"Zodiac again");
REQUIRE(window!=nullptr);
PostMessageW(window,WM_CLOSE,0,0);
CHECK(wait_for_request(*part)==1);
}
}

TEST_CASE("on Windows, a shutdown that is called off leaves nothing behind")
{
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
{
SessionEnd session(true,SessionEnd::Kind::called_off);
session.ask(L"Zodiac session");
CHECK(wait_for_request(*part)==1);
CHECK(play_until(*part,[&](std::ptrdiff_t){return session.answered();})==0);
CHECK(session.taken_us()<3000000);
}
const HWND window=FindWindowW(nullptr,L"Zodiac session");
PostMessageW(window,WM_CLOSE,0,0);
CHECK(wait_for_request(*part)==1);
// The next one, right behind it, is a new one.
SessionEnd session;
session.ask(L"Zodiac session");
CHECK(wait_for_request(*part)==1);
CHECK(play_until_held(*part,session)==0);
CHECK(session.kept());
CHECK(play_until(*part,[&](std::ptrdiff_t){return session.answered();})==0);
}

// The messages one by one, sent from the game's own thread, so nothing here depends on time or on another thread.
TEST_CASE("on Windows, a shutdown called off before the game's window has answered leaves the next one its request")
{
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
const HWND window=FindWindowW(nullptr,L"Zodiac session");
const HWND guard=FindWindowW(guard_class,nullptr);
REQUIRE(window!=nullptr);
REQUIRE(guard!=nullptr);
CHECK(play_on(*part)==0);
// The guard has heard of the call-off already when the game's window takes in the question.
SendMessageW(guard,WM_QUERYENDSESSION,0,0);
CHECK(wait_for_request(*part)==1);
SendMessageW(guard,WM_ENDSESSION,FALSE,0);
SendMessageW(window,WM_QUERYENDSESSION,0,0);
SendMessageW(window,WM_ENDSESSION,FALSE,0);
CHECK(play_on(*part)==1);
// Within the 4 seconds.
SendMessageW(guard,WM_QUERYENDSESSION,0,0);
CHECK(play_on(*part)==1);
SendMessageW(window,WM_QUERYENDSESSION,0,0);
CHECK(play_on(*part)==0);
SendMessageW(window,WM_ENDSESSION,FALSE,0);
SendMessageW(guard,WM_ENDSESSION,FALSE,0);
}

TEST_CASE("on Windows, a window that opens has no request from before it")
{
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
const HWND guard=FindWindowW(guard_class,nullptr);
REQUIRE(guard!=nullptr);
SUBCASE("one its predecessor had and nobody took")
{
SendMessageW(guard,WM_QUERYENDSESSION,0,0);
part->close();
}
SUBCASE("one that came while there was none")
{
part->close();
SendMessageW(guard,WM_QUERYENDSESSION,0,0);
}
REQUIRE(part->show("Zodiac again").has_value());
CHECK(play_on(*part)==0);
SendMessageW(guard,WM_ENDSESSION,FALSE,0);
SendMessageW(guard,WM_QUERYENDSESSION,0,0);
CHECK(play_on(*part)==1);
SendMessageW(guard,WM_ENDSESSION,FALSE,0);
}

namespace {
// The windows this thread has made since the hook was set, and those of them made while the guard was not there.
int g_made=0;
int g_made_without_guard=0;
LRESULT CALLBACK window_made(int code,WPARAM wparam,LPARAM lparam)
{
if(code==HCBT_CREATEWND){
++g_made;
if(!FindWindowW(guard_class,nullptr))++g_made_without_guard;
}
return CallNextHookEx(nullptr,code,wparam,lparam);
}
}

TEST_CASE("on Windows, the guard of the session is there before the window opens")
{
g_made=0;
g_made_without_guard=0;
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
// Of this thread only; the guard is made on its own.
const HHOOK hook=SetWindowsHookExW(WH_CBT,window_made,nullptr,GetCurrentThreadId());
REQUIRE(hook!=nullptr);
const bool shown=part->show("Zodiac session").has_value();
UnhookWindowsHookEx(hook);
CHECK(shown);
CHECK(g_made>0);
CHECK(g_made_without_guard==0);
}

TEST_CASE("on Windows, the end of the session gives its time once, from the game's own answer on")
{
SUBCASE("a game that takes in the question late has the whole time")
{
SessionEnd session(false);
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
session.ask(L"Zodiac session");
Sleep(2000);
const std::int64_t taken_in_us=zodiac::platform::monotonic_us();
CHECK(wait_for_request(*part)==1);
CHECK(play_until(*part,[&](std::ptrdiff_t){return session.answered();})==0);
CHECK(session.answered_us()-taken_in_us>3500000);
}
SUBCASE("a game that works on without a wait until the time is over gets no second one")
{
SessionEnd session;
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
session.ask(L"Zodiac session");
CHECK(wait_for_request(*part)==1);
Sleep(4500);
const std::int64_t over_us=zodiac::platform::monotonic_us();
CHECK(play_until(*part,[&](std::ptrdiff_t){return session.answered();})==0);
CHECK(session.answered_us()-over_us<3000000);
CHECK(part->is_open());
}
SUBCASE("an end without a question asks and waits as well")
{
SessionEnd session(true,SessionEnd::Kind::unasked);
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
session.ask(L"Zodiac session");
CHECK(wait_for_request(*part)==1);
CHECK(play_until_held(*part,session)==0);
CHECK(session.kept());
}
}

TEST_CASE("on Windows, the guard of the session is a window nobody meets, from the first show until the part goes")
{
std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
CHECK(FindWindowW(guard_class,nullptr)==nullptr);
REQUIRE(part->show("Zodiac session").has_value());
const HWND guard=FindWindowW(guard_class,nullptr);
REQUIRE(guard!=nullptr);
CHECK(GetWindowThreadProcessId(guard,nullptr)!=GetCurrentThreadId());
CHECK_FALSE(IsWindowVisible(guard));
CHECK((GetWindowLongPtrW(guard,GWL_EXSTYLE)&(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_APPWINDOW))==(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE));
CHECK(GetWindowTextLengthW(guard)==0);
CHECK(GetForegroundWindow()!=guard);
// As a program does that closes another one's windows.
SendMessageW(guard,WM_CLOSE,0,0);
CHECK(IsWindow(guard));
CHECK(play_on(*part)==0);
part->close();
CHECK(IsWindow(guard));
REQUIRE(part->show("Zodiac session").has_value());
CHECK(FindWindowW(guard_class,nullptr)==guard);
part.reset();
CHECK(FindWindowW(guard_class,nullptr)==nullptr);
}

// On the dummy driver, whose window gets no messages that would end a sleep as well.
TEST_CASE("on Windows, a question to the guard alone ends the game's sleeps until the request is taken")
{
DummyWindow window;
const HWND guard=FindWindowW(guard_class,nullptr);
REQUIRE(guard!=nullptr);
CHECK(play_on(*window.part)==0);
std::thread other([&]{
Sleep(50);
SendMessageW(guard,WM_QUERYENDSESSION,0,0);
});
const std::int64_t begun_us=zodiac::platform::monotonic_us();
for(int i=0;i<20;++i)window.part->sleep_until(begun_us+10000000);
CHECK(zodiac::platform::monotonic_us()-begun_us<8000000);
other.join();
SendMessageW(guard,WM_ENDSESSION,FALSE,0);
CHECK(play_on(*window.part)==1);
}

TEST_CASE("on Windows, a game whose guard cannot be made still has its window and the request")
{
std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
{
// The class's name is taken.
const WindowKind taken(guard_class,DefWindowProcW);
REQUIRE(part->show("Zodiac session").has_value());
CHECK(FindWindowW(guard_class,nullptr)==nullptr);
SessionEnd session(true,SessionEnd::Kind::called_off);
session.ask(L"Zodiac session");
CHECK(wait_for_request(*part)==1);
CHECK(play_until(*part,[&](std::ptrdiff_t){return session.answered();})==0);
part->close();
}
// The next window tries again.
REQUIRE(part->show("Zodiac session").has_value());
CHECK(FindWindowW(guard_class,nullptr)!=nullptr);
}

TEST_CASE("on Windows, the end of the session waits until global objects, modules and the engine are done, however the game ends")
{
const std::string script=
"class save{string name;save(){}save(string n){name=n;}~save(){still_waiting(name);}}\n"
"save g_save(\"global\");\n"
"void asked(){announce();for(int i=0;i<2000&&!window_close_requested();++i)wait(5);}\n";
Options options;
options.part=zodiac::window::make_window_part;
options.configure=[](asIScriptEngine* engine){
REQUIRE(engine->RegisterGlobalFunction("void still_waiting(const string&in where)",asFUNCTION(still_waiting),asCALL_CDECL)>=0);
engine->SetUserData(&g_fake,0x5A540001);
engine->SetEngineUserDataCleanupCallback([](asIScriptEngine*){still_waiting(zodiac::String("engine"));},0x5A540001);
};
struct Case{
std::string main;
int run;
std::string calls;
int runs=1;
};
std::int64_t fastest_us=INT64_MAX;
for(const Case& one:{
Case{"void main(){save l(\"local\");show_window(\"Zodiac session\");asked();}",0,"local waits\nglobal waits\nengine waits\n"},
Case{"void main(){save l(\"local\");show_window(\"Zodiac session\");asked();exit(3);}",3,"local waits\nglobal waits\nengine waits\n"},
Case{"void main(){save l(\"local\");show_window(\"Zodiac session\");asked();throw(\"crash\");}",1,"local waits\nglobal waits\nengine waits\n"},
// The script closes the window itself, and saves then.
Case{"void main(){show_window(\"Zodiac session\");asked();close_window();note(is_window_active()?\"active\":\"closed\");wait(100);still_waiting(\"main\");exit(4);}",4,"note closed\nmain waits\nglobal waits\nengine waits\n"},
// It closes the window while the question is still on its way: no poll has seen it.
Case{"void main(){show_window(\"Zodiac session\");announce();close_window();still_waiting(\"main\");}",0,"main waits\nglobal waits\nengine waits\n"},
// The next run in the same process has a window of its own, and Windows still waits: the part is the host's.
Case{"int g_run=next_run();\nvoid main(){if(g_run==1){show_window(\"Zodiac session\");asked();return;}note(show_window(\"Second\")?\"open\":\"failed\");wait(1);still_waiting(\"second\");}",0,
"global waits\nnote open\nsecond waits\nglobal waits\nengine waits\n",2}}){
CAPTURE(one.main);
static int run_number=0;
run_number=0;
Options with=options;
with.runs=one.runs;
with.configure=[&](asIScriptEngine* engine){
options.configure(engine);
REQUIRE(engine->RegisterGlobalFunction("int next_run()",asFUNCTION(+[]{return ++run_number;}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void announce()",asFUNCTION(announce),asCALL_CDECL)>=0);
};
SessionEnd session;
g_session=&session;
const Played played=play(script+one.main,with);
INFO(joined(played.lines));
CHECK(played.run==one.run);
CHECK(played.calls==one.calls);
CHECK_FALSE(IsWindow(session.window()));
session.join();
CHECK(session.answered());
fastest_us=std::min(fastest_us,session.taken_us());
}
// It is the game's end that lets Windows go on, not the end of the time. The fastest run tells, as a busy machine may hold up any of them.
CHECK(fastest_us<3900000);
}

TEST_CASE("on Windows, a window closed during the end of the session goes at once, and the time to save ends without the game's help")
{
for(const bool game_first:{true,false}){
CAPTURE(game_first);
SessionEnd session(game_first);
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
session.ask(L"Zodiac session");
REQUIRE(wait_for_request(*part)==1);
part->close();
CHECK_FALSE(IsWindow(session.window()));
CHECK(SDL_WasInit(0)==0);
// The part is still there and is not called.
session.join();
CHECK(session.taken_us()>3500000);
CHECK(session.taken_us()<10000000);
// A window opened then is a new one.
CHECK(part->show("Zodiac again").has_value());
CHECK(play_on(*part)==0);
CHECK(part->is_open());
}
}
#endif
