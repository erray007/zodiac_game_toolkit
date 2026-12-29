// WindowPart on SDL 3 (contract in window_part.hpp). The first show() starts SDL's video part and close() ends all of SDL, so a game
// without an open window has nothing of it running. On Windows the first show() starts the SessionGuard as well, which stays until the part
// goes: it gives the game its time to save when Windows shuts down, also behind close().
//
// What SDL may do on its own is decided in configure(): it only tells what happens to the window. It never ends the game, minimizes the
// window, holds off the screen saver, catches signals, or changes the process's timer frequency or DPI awareness. Two things cannot be
// switched off: while a window is open, COM runs in the game thread's single-threaded apartment on Windows, and a second thread of SDL
// waits there for devices to come and go. On X11, losing the X server ends the process (Xlib's rule).
//
// The window is an ordinary top-level one with a title and nothing drawn in it, which is what a screen reader needs: it takes the keyboard
// focus when it opens, and its title is read out. Renaming it does not take the focus again.
//
// The keyboard: SDL's scancodes are the key_code values, and text input is on as long as the window is open. The keys come as messages of the
// window and never from the devices, so what a screen reader keeps for itself never reaches the game, and what it passes on or sends does. A
// key that has no place on the keyboard (SDL_SCANCODE_UNKNOWN), such as one another program makes up, is not told.
//
// A key held while the focus comes, such as the Enter that started the game, is no press. On Windows SDL takes its first repeat for one, but
// the message says that the key was down before (key_origins.hpp). X11 does not say it, so there the first repeat is a press; and
// on X11 and Wayland, Shift, Ctrl, Alt and the Windows key held as the focus comes are told as pressed.
#include <window/window_part.hpp>
#include <platform/clock.hpp>
#include <platform/sleeper.hpp>
#include <SDL3/SDL.h>
#ifdef _WIN32
#include <window/key_origins.hpp>
#include <window/session_guard.hpp>
#include <windows.h>
#else
#include <window/wayland_content.hpp>
#include <X11/Xlib.h>
#endif
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <utility>

namespace zodiac::window {
namespace {
constexpr int window_width=400;
constexpr int window_height=200;
#ifndef _WIN32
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
// SDL asks to close again for every repeat of a held Alt+F4; window_procedure asks once.
{SDL_HINT_WINDOWS_CLOSE_ON_ALT_F4,"0"},
// Alt alone must not open the window menu: the game would stand still in it.
{SDL_HINT_WINDOWS_ENABLE_MENU_MNEMONICS,"0"},
// Keys straight from the devices would pass the screen reader by.
{SDL_HINT_WINDOWS_RAW_KEYBOARD,"0"},
{SDL_HINT_WINDOWS_GAMEINPUT,"0"},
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
// A request that came to an earlier window, or while there was none, is not this one's.
close_request_.store(false);
#ifdef _WIN32
session_guard_.start();
#endif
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
hooked_window=nullptr;
#endif
SDL_RemoveEventWatch(event_added,this);
#ifdef _WIN32
SDL_SetEventFilter(nullptr,nullptr);
forget_keys();
#endif
if(window_)SDL_DestroyWindow(window_);
window_=nullptr;
#ifndef _WIN32
wayland_.release();
#endif
SDL_Quit();
sleep_events_={};
active_=false;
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
const std::int64_t earliest_us=std::exchange(earliest_us_,platform::monotonic_us());
SDL_PumpEvents();
// SDL's clock counts nanoseconds from its start.
const std::int64_t clock_us=platform::monotonic_us()-static_cast<std::int64_t>(SDL_GetTicksNS()/1000);
SDL_Event event;
while(SDL_PeepEvents(&event,1,SDL_GETEVENT,SDL_EVENT_FIRST,SDL_EVENT_LAST)>0){
const std::int64_t time_us=std::max(earliest_us,clock_us+static_cast<std::int64_t>(event.common.timestamp/1000));
switch(event.type){
case SDL_EVENT_KEY_DOWN:
case SDL_EVENT_KEY_UP:
if(event.key.scancode!=SDL_SCANCODE_UNKNOWN)out.push_back({event.type==SDL_EVENT_KEY_UP?InputEvent::Kind::key_up:event.key.repeat?InputEvent::Kind::key_repeat:InputEvent::Kind::key_down,static_cast<std::uint16_t>(event.key.scancode),{},time_us});
break;
case SDL_EVENT_TEXT_INPUT:
if(event.text.text)out.push_back({InputEvent::Kind::text,0,event.text.text,time_us});
break;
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
default:
break;
}
}
if(close_request_.exchange(false))out.push_back({InputEvent::Kind::close_request,0,{},platform::monotonic_us()});
active_=has_focus();
}

void sleep_until(std::int64_t deadline_us) noexcept override
{
// The library behind the window may have read an event already, which nothing would then wake the sleep for.
if(window_){
SDL_PumpEvents();
if(close_request_.load()||SDL_HasEvents(SDL_EVENT_FIRST,SDL_EVENT_LAST))return;
}
const std::int64_t begun_us=platform::monotonic_us();
sleeper_.sleep_until(deadline_us,sleep_events_);
// Nothing was there as the sleep began, and an event ends it at once.
earliest_us_=std::max(begun_us,platform::monotonic_us()-wake_us);
}

void wake() noexcept override{sleeper_.wake();}

private:
bool has_focus() const noexcept{return (SDL_GetWindowFlags(window_)&SDL_WINDOW_INPUT_FOCUS)!=0;}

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
#ifdef _WIN32
SDL_SetEventFilter(is_wanted,this);
#endif
window_=SDL_CreateWindow(title,window_width,window_height,0);
if(!window_)return sdl_failure();
#ifdef _WIN32
if(handle()){
sleep_events_.messages=true;
hooked_window=this;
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
// A window without typed text is still better than none.
SDL_StartTextInput(window_);
active_=has_focus();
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
// The end of the session is the guard's matter; this window answers at once, as SDL and Windows do on their own, and only tells the guard
// when it was asked and when the shutdown is called off, which this window may hear of long after the guard.
//
// Alt+F4 is Windows' own idea of it, not SDL's: SDL forgets an Alt that was down before the window had the focus, and takes AltGr, which
// is Ctrl and Alt to Windows, for Alt alone. Windows sends WM_SYSKEYDOWN with the Alt bit (29) for Alt without Ctrl only; bit 30 marks the
// repeats of a held key.
static LRESULT CALLBACK window_procedure(HWND window,UINT message,WPARAM wparam,LPARAM lparam) noexcept
{
if(message==WM_QUERYENDSESSION)hooked_window->session_guard_.asked();
if(message==WM_ENDSESSION&&!wparam)hooked_window->session_guard_.called_off();
if(message==WM_SYSKEYDOWN&&wparam==VK_F4&&(lparam&alt_down)&&!(lparam&was_down))hooked_window->close_request_.store(true);
const KeyOrigins::Key key{LOBYTE(wparam),LOBYTE(HIWORD(lparam)),(lparam&extended)!=0};
if(message==WM_KEYDOWN||message==WM_SYSKEYDOWN)hooked_window->key_held_over_=hooked_window->key_origins_.goes_down(key,(lparam&was_down)!=0);
if(message==WM_KEYUP||message==WM_SYSKEYUP){
hooked_window->key_origins_.comes_up(key);
hooked_window->key_held_over_=false;
}
return CallWindowProcW(hooked_window->procedure_,window,message,wparam,lparam);
}
static constexpr LPARAM extended=LPARAM{1}<<24;
static constexpr LPARAM alt_down=LPARAM{1}<<29;
static constexpr LPARAM was_down=LPARAM{1}<<30;

void forget_keys() noexcept
{
key_origins_.forget();
key_held_over_=false;
}
// SDL adds a key's event while the window takes in the key's message, and the text of the key while it takes in the next. An event that is
// not wanted is dropped, and SDL counts the key as held from then on.
static bool SDLCALL is_wanted(void* self,SDL_Event* event) noexcept
{
SdlWindow& window=*static_cast<SdlWindow*>(self);
// The window's messages come on its own thread.
if(SDL_GetCurrentThreadID()!=window.thread_)return true;
switch(event->type){
case SDL_EVENT_WINDOW_FOCUS_LOST:
window.forget_keys();
return true;
case SDL_EVENT_KEY_DOWN:
case SDL_EVENT_TEXT_INPUT:
return !window.key_held_over_;
default:
return true;
}
}
KeyOrigins key_origins_;
// The last key message was the repeat of a key held since before the focus came.
bool key_held_over_=false;
// SDL has one window procedure for all its windows, and there is one window.
static inline SdlWindow* hooked_window=nullptr;
WNDPROC procedure_=nullptr;
#else
WaylandContent wayland_;
#endif

SDL_Window* window_=nullptr;
SDL_ThreadID thread_=0;
// Since the start of show() that close() has to undo.
bool started_=false;
bool active_=false;
// No event the next poll() takes in happened before this. On Windows SDL adds a fixed offset to the time in a message, which comes from
// another clock, and corrects it only when the sum lies in the future. While that clock falls behind, events seem older and older, and after
// some hours a key press would be too old to count as soon as it comes. The start of the last poll is a safe bound, as that took in all
// there was; an event of a long turn keeps its own time.
std::int64_t earliest_us_=0;
// More than a thread takes to wake up when its sleep ends.
static constexpr std::int64_t wake_us=20000;
// Asked for by something else than an SDL event, from any thread.
std::atomic<bool> close_request_{false};
platform::Sleeper sleeper_;
platform::SleepEvents sleep_events_;
#ifdef _WIN32
SessionGuard session_guard_{close_request_,sleeper_};
#endif
};
}

std::unique_ptr<WindowPart> make_window_part()
{
return std::make_unique<SdlWindow>();
}
}
