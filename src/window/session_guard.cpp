#include <window/session_guard.hpp>
#include <platform/clock.hpp>
#include <windows.h>

namespace zodiac::window {
namespace {
// Just under the 5 seconds after which Windows takes a window for one that does not respond.
constexpr std::int64_t time_to_save_us=4000000;
constexpr const wchar_t* class_name=L"Zodiac session guard";
constexpr SIZE_T stack_bytes=256*1024;
}

struct SessionGuard::Thread{
SessionGuard& guard;
// Signalled once the window is there.
HANDLE ready;

static LRESULT CALLBACK procedure(HWND window,UINT message,WPARAM wparam,LPARAM lparam) noexcept
{
SessionGuard* const guard=reinterpret_cast<SessionGuard*>(GetWindowLongPtrW(window,GWLP_USERDATA));
if(guard)switch(message){
case WM_QUERYENDSESSION:
guard->asked();
return TRUE;
case WM_ENDSESSION:
if(!wparam){
guard->until_us_.store(0);
return 0;
}
// Told without a question.
if(guard->until_us_.load()==0)guard->asked();
if(const std::int64_t left_us=guard->until_us_.load()-platform::monotonic_us();left_us>0)WaitForSingleObject(guard->saved_,static_cast<DWORD>((left_us+999)/1000));
return 0;
// Programs that close another one ask all its windows; the game's own window answers for the game.
case WM_CLOSE:
return 0;
default:
break;
}
return DefWindowProcW(window,message,wparam,lparam);
}

static DWORD WINAPI run(void* parameter) noexcept
{
const Thread& start=*static_cast<const Thread*>(parameter);
WNDCLASSW kind{};
kind.lpfnWndProc=procedure;
kind.hInstance=GetModuleHandleW(nullptr);
kind.lpszClassName=class_name;
if(!RegisterClassW(&kind))return 0;
// Never shown and without a title, so the taskbar, Alt+Tab and screen readers know nothing of it. A message-only window would not be told
// of the session's end.
const HWND window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,class_name,L"",WS_POPUP,0,0,0,0,nullptr,nullptr,kind.hInstance,nullptr);
if(window){
SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&start.guard));
// start is gone behind this.
SetEvent(start.ready);
MSG message;
while(GetMessageW(&message,nullptr,0,0)>0)DispatchMessageW(&message);
DestroyWindow(window);
}
UnregisterClassW(class_name,kind.hInstance);
return 0;
}
};

SessionGuard::~SessionGuard()
{
stop();
}

void SessionGuard::start() noexcept
{
if(thread_)return;
saved_=CreateEventW(nullptr,TRUE,FALSE,nullptr);
Thread start{*this,CreateEventW(nullptr,TRUE,FALSE,nullptr)};
if(saved_&&start.ready)thread_=CreateThread(nullptr,stack_bytes,Thread::run,&start,STACK_SIZE_PARAM_IS_A_RESERVATION,&thread_id_);
bool there=false;
if(thread_){
const HANDLE either[]{start.ready,thread_};
there=WaitForMultipleObjects(2,either,FALSE,INFINITE)==WAIT_OBJECT_0;
}
if(start.ready)CloseHandle(start.ready);
if(!there)stop();
}

void SessionGuard::asked() noexcept
{
const std::int64_t now_us=platform::monotonic_us();
if(now_us<until_us_.exchange(now_us+time_to_save_us))return;
request_.store(true);
sleeper_.wake();
}

void SessionGuard::stop() noexcept
{
if(saved_)SetEvent(saved_);
if(thread_){
PostThreadMessageW(thread_id_,WM_QUIT,0,0);
WaitForSingleObject(thread_,INFINITE);
CloseHandle(thread_);
}
if(saved_)CloseHandle(saved_);
thread_=nullptr;
saved_=nullptr;
}
}
