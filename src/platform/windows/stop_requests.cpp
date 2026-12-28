// StopRequests on Windows (see platform/stop_requests.hpp): a console control handler, which Windows runs on a thread of its own.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <platform/stop_requests.hpp>
#include <windows.h>
#include <cstdio>

namespace zodiac::platform {
namespace {
// The callback runs again after this long: it may miss a script that begins or ends a call at that very moment (asInterruptScripts).
constexpr DWORD again_ms=20;
// The object that listens, and how many threads use it just now: it may only go when that is none.
constinit std::atomic<StopRequests*> listener{nullptr};
constinit std::atomic<int> handling{0};

void wait_for_handlers() noexcept
{
while(handling.load()!=0)Sleep(0);
}
}

struct StopRequests::Handler{
// Calls use(the listener), which cannot go meanwhile. False when there is none.
template<class Use>
static bool with_listener(Use use) noexcept
{
handling.fetch_add(1);
StopRequests* const stop=listener.load();
if(stop)use(*stop);
handling.fetch_sub(1);
return stop!=nullptr;
}

static BOOL WINAPI handle(DWORD event) noexcept
{
const bool closing=event==CTRL_CLOSE_EVENT||event==CTRL_SHUTDOWN_EVENT;
// A service hears of the user's signing out, which is none of its business.
if(!closing&&event!=CTRL_C_EVENT&&event!=CTRL_BREAK_EVENT)return FALSE;
Kind kind=Kind::same;
const bool taken=with_listener([&](StopRequests& stop){
kind=stop.take(static_cast<int>(event)+1);
if(kind==Kind::first)stop.tell();
});
// FALSE passes it on to Windows' own handler, which ends the process.
if(!taken||(kind==Kind::second&&!closing))return FALSE;
if(kind==Kind::first){
Sleep(again_ms);
with_listener([](StopRequests& stop){stop.tell();});
}
// The process ends when this returns, or after about 5 seconds; or by itself before that, once the game has ended.
if(closing)Sleep(INFINITE);
return TRUE;
}
};

void StopRequests::listen(Callback callback,void* target) noexcept
{
callback_=callback;
target_.store(target);
listener.store(this);
// It stays for the rest of the process and passes everything on while nobody listens. To remove it would wait for one that runs, and the
// one that holds up the console's closing runs until the process ends.
static const BOOL installed=SetConsoleCtrlHandler(Handler::handle,TRUE);
static_cast<void>(installed);
}

void StopRequests::let_go() noexcept
{
target_.store(nullptr);
wait_for_handlers();
}

StopRequests::~StopRequests()
{
StopRequests* self=this;
listener.compare_exchange_strong(self,nullptr);
wait_for_handlers();
}

int end_stopped_process(int) noexcept
{
std::fflush(nullptr);
// What Windows' own handler ends the process with.
return static_cast<int>(STATUS_CONTROL_C_EXIT);
}
}
