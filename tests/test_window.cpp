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
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(played.lines));
zodiac::ScriptRuntime runtime(diagnostics,{});
runtime.set_window_part(options.part);
asIScriptEngine* const engine=runtime.host().engine();
REQUIRE(engine->RegisterGlobalFunction("void note(const string&in text)",asFUNCTION(note),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void ask_to_close()",asFUNCTION(ask_to_close),asCALL_CDECL)>=0);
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
CHECK(SDL_GetHintBoolean(SDL_HINT_NO_SIGNAL_HANDLERS,false));
CHECK(std::string_view(SDL_GetHint(SDL_HINT_TIMER_RESOLUTION))=="0");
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
for(int i=0;i<3;++i)key(WM_SYSKEYDOWN,VK_F4,0x3E,alt_down|was_down);
key(WM_SYSKEYUP,VK_F4,0x3E,alt_down|released);
CHECK(requests()==1);
}
key(WM_KEYUP,VK_MENU,0x38,released);
key(WM_KEYDOWN,VK_F4,0x3E,0);
key(WM_KEYUP,VK_F4,0x3E,released);
CHECK(requests()==0);
CHECK(IsWindow(window));
CHECK((dpi_context?dpi_context():nullptr)==dpi);

// The answer to the session's end is yes and comes from this thread's poll; the message after it waits, so that the script has time.
std::atomic<LRESULT> answer{-1};
std::atomic<bool> ended{false};
std::thread session([&]{
answer.store(SendMessageW(window,WM_QUERYENDSESSION,0,0));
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
#endif
