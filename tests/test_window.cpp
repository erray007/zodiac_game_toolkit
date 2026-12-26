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
// The polls and sleeps the part got while its window was closed.
int closed_polls=0;
int closed_sleeps=0;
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
if(g_fake.open)for(const InputEvent::Kind kind:g_fake.events)out.push_back({kind,0,{},0});
else ++g_fake.closed_polls;
g_fake.events.clear();
}
void sleep_until(std::int64_t deadline_us) noexcept override
{
if(!g_fake.open)++g_fake.closed_sleeps;
sleeper_.sleep_until(deadline_us);
}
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
g_fake.closed_polls=0;
g_fake.closed_sleeps=0;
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
TEST_CASE("the part goes behind everything a game may still save in, and has its turns while its window is closed")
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

CHECK(play("void main(){show_window(\"One\");close_window();for(int i=0;i<3;++i)wait(1);}").run==0);
CHECK(g_fake.closed_polls>=3);
CHECK(g_fake.closed_sleeps>=3);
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
int count=0;
SDL_Window** const windows=SDL_GetWindows(&count);
REQUIRE(count==1);
SDL_Window* const shown=windows[0];
SDL_free(windows);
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
TEST_CASE("on Windows, Alt+F4, the close button and the end of the session only ask")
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

// The answer to the session's end is yes and comes from this thread's poll; the message after it waits, so that the script has time.
std::atomic<LRESULT> answer{-1};
std::atomic<bool> polled{false};
std::atomic<bool> ended{false};
std::thread session([&]{
answer.store(SendMessageW(window,WM_QUERYENDSESSION,0,0));
// Windows asks every program before it tells the first one, so the poll that took the question in is over by then.
while(!polled.load())Sleep(1);
SendMessageW(window,WM_ENDSESSION,TRUE,0);
ended.store(true);
});
std::int64_t asked_us=0;
const std::int64_t start_us=zodiac::platform::monotonic_us();
while(asked_us==0&&zodiac::platform::monotonic_us()-start_us<20000000){
part->sleep_until(zodiac::platform::monotonic_us()+100000);
if(requests()!=0)asked_us=zodiac::platform::monotonic_us();
}
REQUIRE(asked_us!=0);
polled.store(true);
while(zodiac::platform::monotonic_us()-asked_us<2000000){
part->sleep_until(zodiac::platform::monotonic_us()+100000);
CHECK(requests()==0);
CHECK_FALSE(ended.load());
}
while(!ended.load()&&zodiac::platform::monotonic_us()-asked_us<20000000){
part->sleep_until(zodiac::platform::monotonic_us()+100000);
requests();
}
session.join();
CHECK(answer.load()==TRUE);
CHECK(part->is_open());
part->close();
CHECK_FALSE(IsWindow(window));
}

namespace {
// Windows' part in a shutdown, played by a thread of its own: it asks, then tells the end, and notes when that was answered. An answer means
// Windows may end the program. The game's thread calls ask() and tell_end(), so what is on its way at which moment does not hang on time.
class SessionEnd{
public:
~SessionEnd(){join();}
// Asks the window with this title. Behind it the question waits for the game's thread, which takes no message in here; so do messages
// that have nothing to do with it, as other programs may send at any time.
void ask(const wchar_t* title)
{
window_=FindWindowW(nullptr,title);
REQUIRE(window_!=nullptr);
asked_us_=zodiac::platform::monotonic_us();
thread_=std::thread([this]{
bool queued=SendNotifyMessageW(window_,WM_NULL,0,0)&&PostMessageW(window_,WM_NULL,0,0);
queued=queued&&SendNotifyMessageW(window_,WM_QUERYENDSESSION,0,0)&&SendNotifyMessageW(window_,WM_NULL,0,0);
stage_.store(queued?Stage::asked:Stage::failed);
while(!told_.load())Sleep(1);
SendNotifyMessageW(window_,WM_ENDSESSION,TRUE,0);
stage_.store(Stage::ending);
// Messages a thread sends are taken in one after the other, so the answer to this one tells that the end was answered.
SendMessageW(window_,WM_NULL,0,0);
answered_us_.store(zodiac::platform::monotonic_us());
});
while(stage_.load()==Stage::none)Sleep(1);
REQUIRE(stage_.load()==Stage::asked);
}
// Tells the end; behind it that is on its way too. Windows does so when every program has answered the question, so this is for after the
// game's thread has taken it in.
void tell_end()
{
told_.store(true);
while(thread_.joinable()&&stage_.load()!=Stage::ending)Sleep(1);
}
void join()
{
told_.store(true);
if(thread_.joinable())thread_.join();
}
HWND window() const{return window_;}
bool answered() const{return answered_us_.load()!=0;}
std::int64_t taken_us() const{return answered_us_.load()-asked_us_;}
private:
enum class Stage{none,asked,failed,ending};
HWND window_=nullptr;
std::int64_t asked_us_=0;
std::atomic<Stage> stage_{Stage::none};
std::atomic<bool> told_{false};
std::atomic<std::int64_t> answered_us_{0};
std::thread thread_;
};
SessionEnd* g_session=nullptr;
void announce(){g_session->ask(L"Zodiac session");}
void tell_end(){g_session->tell_end();}
// Says whether Windows still waits, after time for it to notice that it need not any more.
void still_waiting(const zodiac::String& where)
{
g_session->tell_end();
Sleep(300);
g_fake.calls.push_back(std::string(where.bytes())+(g_session->window()&&!g_session->answered()?" waits":" LOST"));
}
std::ptrdiff_t requests_in(const std::vector<InputEvent>& events){return std::ranges::count(events,InputEvent::Kind::close_request,&InputEvent::kind);}
// Sleeps and polls until a request comes, for 20 seconds at most. Gives the number of requests.
std::ptrdiff_t wait_for_request(WindowPart& part)
{
std::vector<InputEvent> events;
const std::int64_t start_us=zodiac::platform::monotonic_us();
while(requests_in(events)==0&&zodiac::platform::monotonic_us()-start_us<20000000){
part.sleep_until(zodiac::platform::monotonic_us()+100000);
part.poll(events);
}
return requests_in(events);
}
// A window of the game's thread whose only posted message tells the end of the session.
int g_ends_told=0;
LRESULT CALLBACK end_teller(HWND window,UINT message,WPARAM wparam,LPARAM lparam)
{
if(message!=WM_APP)return DefWindowProcW(window,message,wparam,lparam);
++g_ends_told;
g_session->tell_end();
return 0;
}
}

TEST_CASE("on Windows, no message behind the question about the session's end is taken in with it")
{
WNDCLASSW kind{};
kind.lpfnWndProc=end_teller;
kind.lpszClassName=L"Zodiac end teller";
kind.hInstance=GetModuleHandleW(nullptr);
REQUIRE(RegisterClassW(&kind)!=0);
for(const bool in_sleep:{false,true}){
CAPTURE(in_sleep);
SessionEnd session;
g_session=&session;
g_ends_told=0;
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
const HWND teller=CreateWindowW(kind.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,kind.hInstance,nullptr);
REQUIRE(teller!=nullptr);
session.ask(L"Zodiac session");
// Whoever goes on to the posted messages has the end on its way at once, and takes it in with the next one.
PostMessageW(teller,WM_APP,0,0);
std::vector<InputEvent> events;
if(in_sleep)part->sleep_until(zodiac::platform::monotonic_us()+60000000);
part->poll(events);
CHECK(requests_in(events)==1);
CHECK(g_ends_told==0);
session.tell_end();
part->poll(events);
CHECK(requests_in(events)==1);
Sleep(100);
CHECK_FALSE(session.answered());
DestroyWindow(teller);
}
UnregisterClassW(kind.lpszClassName,kind.hInstance);
}

// Windows sends the end when all programs have answered, but nothing keeps it from coming directly behind this one's answer. Then it may be
// answered within the same call (sdl_window.cpp, answer_sent_messages); all but always it is not.
TEST_CASE("on Windows, the end of the session told directly behind the answer finds the game with its request")
{
constexpr int rounds=10;
int kept=0;
for(int round=0;round<rounds;++round){
std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
const HWND window=FindWindowW(nullptr,L"Zodiac session");
REQUIRE(window!=nullptr);
std::atomic<bool> ended{false};
std::thread session([&]{
SendMessageW(window,WM_QUERYENDSESSION,0,0);
SendMessageW(window,WM_ENDSESSION,TRUE,0);
ended.store(true);
});
CHECK(wait_for_request(*part)==1);
Sleep(50);
if(!ended.load())++kept;
CHECK(part->is_open());
part.reset();
session.join();
}
MESSAGE("the end waited in ",kept," of ",rounds," rounds");
CHECK(kept>0);
}

TEST_CASE("on Windows, a window opened again during the end of the session is the game's own")
{
SessionEnd session;
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
// Another program may hold the clipboard; without this text the check of the empty one below says less.
WARN(part->set_clipboard_text("before"));
session.ask(L"Zodiac session");
REQUIRE(wait_for_request(*part)==1);
session.tell_end();
CHECK_FALSE(part->set_clipboard_text("during"));
CHECK(part->clipboard_text().empty());
// A machine without a user may not give the window the focus; it is as it was all the same.
const bool active=part->is_active();
MESSAGE("the window has the focus: ",active);
push(SDL_EVENT_QUIT);
part->close();
CHECK_FALSE(part->is_open());
CHECK_FALSE(part->is_active());
REQUIRE(part->show("Zodiac again").has_value());
CHECK(FindWindowW(nullptr,L"Zodiac again")==session.window());
CHECK(part->is_open());
CHECK(part->is_active()==active);
// The request before close() is forgotten.
std::vector<InputEvent> events;
part->poll(events);
CHECK(events.empty());
CHECK(part->is_active()==active);
CHECK_FALSE(session.answered());
// Once the time is over, it stays and works.
const std::int64_t start_us=zodiac::platform::monotonic_us();
while(!session.answered()&&zodiac::platform::monotonic_us()-start_us<20000000){
part->sleep_until(zodiac::platform::monotonic_us()+100000);
part->poll(events);
}
CHECK(session.answered());
CHECK(requests_in(events)==0);
CHECK(part->is_open());
CHECK(IsWindow(session.window()));
PostMessageW(session.window(),WM_CLOSE,0,0);
CHECK(wait_for_request(*part)==1);
}

TEST_CASE("on Windows, whatever the game does next lets a closed window go whose time to save is over")
{
enum class Next{poll,sleep,show};
for(const Next next:{Next::poll,Next::sleep,Next::show}){
CAPTURE(static_cast<int>(next));
SessionEnd session;
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
session.ask(L"Zodiac session");
REQUIRE(wait_for_request(*part)==1);
const std::int64_t asked_us=zodiac::platform::monotonic_us();
session.tell_end();
part->close();
// Work without a wait, for longer than the time to save.
while(zodiac::platform::monotonic_us()-asked_us<4100000)Sleep(50);
CHECK(IsWindow(session.window()));
CHECK_FALSE(session.answered());
std::vector<InputEvent> events;
if(next==Next::poll)part->poll(events);
else if(next==Next::sleep)part->sleep_until(zodiac::platform::monotonic_us()+1000);
else CHECK(part->show("Zodiac again").has_value());
CHECK(events.empty());
CHECK_FALSE(IsWindow(session.window()));
CHECK(part->is_open()==(next==Next::show));
}
}

TEST_CASE("on Windows, the end of the session waits until global objects, modules and the engine are done, however the game ends")
{
const std::string script=
"class save{string name;save(){}save(string n){name=n;}~save(){still_waiting(name);}}\n"
"save g_save(\"global\");\n"
"void asked(){announce();for(int i=0;i<2000&&!window_close_requested();++i)wait(5);tell_end();}\n";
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
// It closes the window while the question is still on its way, behind another program's message: no poll has seen it.
Case{"void main(){show_window(\"Zodiac session\");announce();close_window();still_waiting(\"main\");}",0,"main waits\nglobal waits\nengine waits\n"},
// The next run in the same process gets the window that waited, under its own title.
Case{"int g_run=next_run();\nvoid main(){if(g_run==1){show_window(\"Zodiac session\");asked();return;}note(show_window(\"Second\")?\"open\":\"failed\");note(title_is(\"Second\")?\"renamed\":\"not renamed\");wait(1);still_waiting(\"second\");}",0,
"global waits\nnote open\nnote renamed\nsecond waits\nglobal waits\nengine waits\n",2}}){
CAPTURE(one.main);
static int run_number=0;
run_number=0;
Options with=options;
with.runs=one.runs;
with.configure=[&](asIScriptEngine* engine){
options.configure(engine);
REQUIRE(engine->RegisterGlobalFunction("int next_run()",asFUNCTION(+[]{return ++run_number;}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void announce()",asFUNCTION(announce),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void tell_end()",asFUNCTION(tell_end),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("bool title_is(const string&in title)",asFUNCTION(+[](const zodiac::String& title){
char text[64]{};
GetWindowTextA(g_session->window(),text,sizeof text);
return title.bytes()==text;
}),asCALL_CDECL)>=0);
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

TEST_CASE("on Windows, a window closed during the end of the session goes when the time to save is over")
{
// The session's thread ends when the window is gone, so the part goes first.
SessionEnd session;
const std::unique_ptr<WindowPart> part=zodiac::window::make_window_part();
REQUIRE(part->show("Zodiac session").has_value());
session.ask(L"Zodiac session");
REQUIRE(wait_for_request(*part)==1);
session.tell_end();
part->close();
CHECK_FALSE(part->is_open());
CHECK_FALSE(part->is_active());
CHECK_FALSE(part->set_clipboard_text("a"));
CHECK(IsWindow(session.window()));
std::vector<InputEvent> events;
// One long wait of the script's, which must not keep Windows waiting longer.
const std::int64_t closed_us=zodiac::platform::monotonic_us();
while(IsWindow(session.window())&&zodiac::platform::monotonic_us()-closed_us<20000000){
part->sleep_until(closed_us+60000000);
part->poll(events);
}
session.join();
CHECK(events.empty());
CHECK(session.taken_us()>3000000);
CHECK(session.taken_us()<10000000);
CHECK(SDL_WasInit(0)==0);
// A window opened then is a new one.
CHECK(part->show("Zodiac again").has_value());
CHECK(part->is_open());
}
#endif
