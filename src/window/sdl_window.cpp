// WindowPart on SDL 3 (contract in window_part.hpp). The first show() starts SDL's video part and close() ends all of SDL, so a game
// without an open window has nothing of it running.
//
// What SDL may do on its own is decided in configure(): it only tells what happens to the window. It never ends the game, minimizes the
// window, holds off the screen saver, catches signals, or changes the process's timer frequency or DPI awareness. Two things cannot be
// switched off: while a window is open, COM runs in the game thread's single-threaded apartment on Windows, and a second thread of SDL
// waits there for devices to come and go. On X11, losing the X server ends the process (Xlib's rule).
//
// The window is an ordinary top-level one with a title and nothing drawn in it, which is what a screen reader needs: it takes the keyboard
// focus when it opens, and its title is read out. Renaming it does not take the focus again.
#include <window/window_part.hpp>
#include <platform/clock.hpp>
#include <platform/sleeper.hpp>
#include <SDL3/SDL.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <window/wayland_content.hpp>
#include <X11/Xlib.h>
#endif
#include <algorithm>
#include <cstdlib>
#include <utility>

namespace zodiac::window {
namespace {
constexpr int window_width=400;
constexpr int window_height=200;
#ifdef _WIN32
// How long the script has to save and exit after Windows announced its end: just under the 5 seconds after which Windows takes a window
// that answers no message for a hung one.
constexpr std::int64_t session_end_us=4000000;
#else
// The drivers to try. X11 first, also where Wayland offers it: there a window can take the focus when it opens. Without XDG_RUNTIME_DIR
// there is no Wayland, and its library would say so on standard error. SDL_VIDEO_DRIVER in the environment wins over these, which is how
// the tests choose the dummy driver.
constexpr const char* any_display="x11,wayland";
constexpr const char* x11_only="x11";
#endif

void SDLCALL discard_log(void*,int,SDL_LogPriority,const char*) {}

// Before every start of SDL, which forgets its hints when it ends. Override: an environment variable does not change these.
void configure() noexcept
{
SDL_SetLogOutputFunction(discard_log,nullptr);
constexpr std::pair<const char*,const char*> hints[]{
{SDL_HINT_NO_SIGNAL_HANDLERS,"1"},
{SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE,"0"},
{SDL_HINT_VIDEO_ALLOW_SCREENSAVER,"1"},
{SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS,"0"},
{SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN,"1"},
{SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED,"1"},
{SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR,"0"},
// "0" leaves the system's timer frequency alone; the sleeper needs no help from it.
{SDL_HINT_TIMER_RESOLUTION,"0"},
// A value SDL does not know leaves the process as its manifest says.
{"SDL_WINDOWS_DPI_AWARENESS","unchanged"},
{"SDL_WINDOWS_DETECT_DEVICE_HOTPLUG","0"},
// SDL asks to close again for every repeat of a held Alt+F4; poll() asks once.
{SDL_HINT_WINDOWS_CLOSE_ON_ALT_F4,"0"},
// Alt alone must not open the window menu: the game would stand still in it.
{SDL_HINT_WINDOWS_ENABLE_MENU_MNEMONICS,"0"},
};
for(const auto& [name,value]:hints)SDL_SetHintWithPriority(name,value,SDL_HINT_OVERRIDE);
#ifndef _WIN32
SDL_SetHint(SDL_HINT_VIDEO_DRIVER,std::getenv("XDG_RUNTIME_DIR")?any_display:x11_only);
#endif
}
#ifndef _WIN32
// SDL names the drivers it tried, which says nothing to a player.
bool has_no_display() noexcept
{
const char* const drivers=SDL_GetHint(SDL_HINT_VIDEO_DRIVER);
return drivers&&(drivers==std::string_view(any_display)||drivers==std::string_view(x11_only));
}
#endif

std::unexpected<std::string> sdl_failure()
{
std::string reason=SDL_GetError();
while(reason.ends_with('.')||reason.ends_with('\n')||reason.ends_with(' '))reason.pop_back();
if(reason.empty())reason="unknown reason";
return std::unexpected(std::move(reason));
}

class SdlWindow final:public WindowPart{
public:
~SdlWindow() override{close();}

std::expected<void,std::string> show(std::string_view title) override
{
const std::string text(title);
if(window_){
if(!SDL_SetWindowTitle(window_,text.c_str()))return sdl_failure();
return {};
}
started_=true;
configure();
std::expected<void,std::string> opened=open(text.c_str());
if(!opened)close();
return opened;
}

void close() noexcept override
{
if(!std::exchange(started_,false))return;
#ifdef _WIN32
if(procedure_)SetWindowLongPtrW(handle(),GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(procedure_));
procedure_=nullptr;
session_window=nullptr;
hold_until_us_=0;
#endif
SDL_RemoveEventWatch(event_added,this);
if(window_)SDL_DestroyWindow(window_);
window_=nullptr;
#ifndef _WIN32
wayland_.release();
#endif
SDL_Quit();
sleep_events_={};
active_=false;
close_request_=false;
}

bool is_open() const noexcept override{return window_!=nullptr;}
bool is_active() const noexcept override{return active_;}

std::string clipboard_text() override
{
if(!window_)return {};
char* const text=SDL_GetClipboardText();
if(!text)return {};
struct Freed{
char* text;
~Freed(){SDL_free(text);}
} const freed{text};
return text;
}

bool set_clipboard_text(const std::string& text) override
{
return window_&&SDL_SetClipboardText(text.c_str());
}

void poll(std::vector<InputEvent>& out) override
{
if(!window_)return;
#ifdef _WIN32
if(!is_held())SDL_PumpEvents();
#else
SDL_PumpEvents();
#endif
// SDL's clock counts nanoseconds from its start.
const std::int64_t clock_us=platform::monotonic_us()-static_cast<std::int64_t>(SDL_GetTicksNS()/1000);
SDL_Event event;
while(SDL_PeepEvents(&event,1,SDL_GETEVENT,SDL_EVENT_FIRST,SDL_EVENT_LAST)>0){
const std::int64_t time_us=clock_us+static_cast<std::int64_t>(event.common.timestamp/1000);
switch(event.type){
case SDL_EVENT_WINDOW_FOCUS_GAINED:
out.push_back({InputEvent::Kind::focus_gained,0,{},time_us});
break;
case SDL_EVENT_WINDOW_FOCUS_LOST:
out.push_back({InputEvent::Kind::focus_lost,0,{},time_us});
break;
// SDL sends a quit of its own when the display's connection is lost.
case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
case SDL_EVENT_QUIT:
out.push_back({InputEvent::Kind::close_request,0,{},time_us});
break;
#ifdef _WIN32
case SDL_EVENT_KEY_DOWN:
if(event.key.scancode==SDL_SCANCODE_F4&&!event.key.repeat&&(event.key.mod&SDL_KMOD_ALT)&&!(event.key.mod&SDL_KMOD_CTRL))out.push_back({InputEvent::Kind::close_request,0,{},time_us});
break;
#endif
default:
break;
}
}
if(std::exchange(close_request_,false))out.push_back({InputEvent::Kind::close_request,0,{},platform::monotonic_us()});
active_=(SDL_GetWindowFlags(window_)&SDL_WINDOW_INPUT_FOCUS)!=0;
}

void sleep_until(std::int64_t deadline_us) noexcept override
{
#ifdef _WIN32
if(is_held()){
sleeper_.sleep_until(std::min(deadline_us,hold_until_us_));
return;
}
#endif
// The library behind the window may have read an event already, which nothing would then wake the sleep for.
if(window_){
SDL_PumpEvents();
if(close_request_||SDL_HasEvents(SDL_EVENT_FIRST,SDL_EVENT_LAST))return;
}
sleeper_.sleep_until(deadline_us,sleep_events_);
}

void wake() noexcept override{sleeper_.wake();}

private:
std::expected<void,std::string> open(const char* title)
{
if(!SDL_InitSubSystem(SDL_INIT_VIDEO)){
#ifndef _WIN32
if(has_no_display())return std::unexpected("there is no X11 or Wayland display");
#endif
return sdl_failure();
}
thread_=SDL_GetCurrentThreadID();
SDL_AddEventWatch(event_added,this);
window_=SDL_CreateWindow(title,window_width,window_height,0);
if(!window_)return sdl_failure();
#ifdef _WIN32
if(handle()){
sleep_events_.messages=true;
session_window=this;
procedure_=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(handle(),GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(window_procedure)));
}
#else
const SDL_PropertiesID properties=SDL_GetWindowProperties(window_);
if(void* const display=SDL_GetPointerProperty(properties,SDL_PROP_WINDOW_X11_DISPLAY_POINTER,nullptr))sleep_events_.descriptor=ConnectionNumber(static_cast<Display*>(display));
if(void* const display=SDL_GetPointerProperty(properties,SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER,nullptr)){
if(auto shown=wayland_.attach(display,SDL_GetPointerProperty(properties,SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER,nullptr),window_width,window_height);!shown)return shown;
sleep_events_.descriptor=wayland_.descriptor();
}
#endif
SDL_RaiseWindow(window_);
active_=(SDL_GetWindowFlags(window_)&SDL_WINDOW_INPUT_FOCUS)!=0;
return {};
}

// SDL's own threads and any other that adds an event end the game thread's sleep.
static bool SDLCALL event_added(void* self,SDL_Event*) noexcept
{
SdlWindow& window=*static_cast<SdlWindow*>(self);
if(SDL_GetCurrentThreadID()!=window.thread_)window.sleeper_.wake();
return true;
}

#ifdef _WIN32
HWND handle() const noexcept
{
return static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window_),SDL_PROP_WINDOW_WIN32_HWND_POINTER,nullptr));
}
// Windows ends the program soon after the window has answered WM_ENDSESSION, which follows the answer to WM_QUERYENDSESSION. So the answer
// to the first is yes, the script gets a close request, and for a few seconds no further message is taken in, WM_ENDSESSION included.
static LRESULT CALLBACK window_procedure(HWND window,UINT message,WPARAM wparam,LPARAM lparam) noexcept
{
if(message==WM_QUERYENDSESSION){
session_window->close_request_=true;
session_window->hold_until_us_=platform::monotonic_us()+session_end_us;
return TRUE;
}
return CallWindowProcW(session_window->procedure_,window,message,wparam,lparam);
}
bool is_held() const noexcept{return hold_until_us_!=0&&platform::monotonic_us()<hold_until_us_;}
// SDL has one window procedure for all its windows, and there is one window.
static inline SdlWindow* session_window=nullptr;
WNDPROC procedure_=nullptr;
std::int64_t hold_until_us_=0;
#else
WaylandContent wayland_;
#endif

SDL_Window* window_=nullptr;
SDL_ThreadID thread_=0;
// Since the start of show() that close() has to undo.
bool started_=false;
bool active_=false;
// Asked for by something else than an SDL event.
bool close_request_=false;
platform::Sleeper sleeper_;
platform::SleepEvents sleep_events_;
};
}

std::unique_ptr<WindowPart> make_window_part()
{
return std::make_unique<SdlWindow>();
}
}
