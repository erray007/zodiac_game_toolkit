// StopRequests on POSIX systems (see platform/stop_requests.hpp): a signal handler. All it touches is lock free, and what it calls is on
// POSIX's list of async-signal-safe functions: clock_gettime, pthread_kill, sigaction, pthread_sigmask, raise and _exit.
#include <platform/stop_requests.hpp>
#include <cerrno>
#include <cstdio>
#include <sched.h>
#include <unistd.h>

namespace zodiac::platform {
namespace {
constexpr int signals[]{SIGTERM,SIGINT,SIGHUP};
// The object that listens, and how many threads are in the handler: it may only go when that is none.
constinit std::atomic<StopRequests*> listener{nullptr};
constinit std::atomic<int> handling{0};
static_assert(std::atomic<StopRequests*>::is_always_lock_free&&std::atomic<void*>::is_always_lock_free&&std::atomic<int>::is_always_lock_free
&&std::atomic<std::int64_t>::is_always_lock_free&&std::atomic<bool>::is_always_lock_free);

void wait_for_handlers() noexcept
{
while(handling.load()!=0)::sched_yield();
}

// Ends the process by the signal's own effect. Returns only when that has none, as for the first process of a container.
void end_by(int signal) noexcept
{
struct sigaction usual{};
usual.sa_handler=SIG_DFL;
::sigaction(signal,&usual,nullptr);
sigset_t only;
::sigemptyset(&only);
::sigaddset(&only,signal);
// Blocked within its handler, or by whoever started the process. raise sends it to this thread, so it has come when the call returns.
::pthread_sigmask(SIG_UNBLOCK,&only,nullptr);
::raise(signal);
}
}

struct StopRequests::Handler{
static void handle(int signal) noexcept
{
const int error=errno;
handling.fetch_add(1);
if(StopRequests* const stop=listener.load())came(*stop,signal);
handling.fetch_sub(1);
errno=error;
}

static void came(StopRequests& stop,int signal) noexcept
{
const bool on_game_thread=::pthread_equal(::pthread_self(),stop.game_)!=0;
if(on_game_thread&&stop.sent_on_.exchange(false)){
stop.tell();
return;
}
switch(stop.take(signal)){
case Kind::first:
stop.tell();
// The callback reaches a script that runs just now for certain only from the script's own thread (asInterruptScripts).
if(!on_game_thread){
stop.sent_on_.store(true);
::pthread_kill(stop.game_,signal);
}
break;
case Kind::same:
break;
case Kind::second:
end_by(signal);
::_exit(128+signal);
}
}
};

void StopRequests::listen(Callback callback,void* target) noexcept
{
callback_=callback;
target_.store(target);
if(listening_)return;
listening_=true;
game_=::pthread_self();
// Its first call is not for a signal handler: it looks for the clock to use.
monotonic_us();
listener.store(this);
struct sigaction ours{};
ours.sa_handler=Handler::handle;
// A system call of a plugin or of the C library goes on behind the handler instead of failing (the sleeper's ends all the same), and a
// thread of a plugin that has a small stack and one for signals gets the handler on that.
ours.sa_flags=SA_RESTART|SA_ONSTACK;
::sigemptyset(&ours.sa_mask);
for(const int signal:signals)::sigaddset(&ours.sa_mask,signal);
for(int i=0;i<count;++i){
if(::sigaction(signals[i],nullptr,&before_[i])!=0)continue;
// Ignored, or a plugin's.
if((before_[i].sa_flags&SA_SIGINFO)||before_[i].sa_handler!=SIG_DFL)continue;
installed_[i]=::sigaction(signals[i],&ours,nullptr)==0;
}
}

void StopRequests::let_go() noexcept
{
target_.store(nullptr);
wait_for_handlers();
}

StopRequests::~StopRequests()
{
if(!listening_)return;
for(int i=0;i<count;++i){
if(!installed_[i])continue;
struct sigaction now{};
if(::sigaction(signals[i],nullptr,&now)==0&&!(now.sa_flags&SA_SIGINFO)&&now.sa_handler==Handler::handle)::sigaction(signals[i],&before_[i],nullptr);
}
listener.store(nullptr);
wait_for_handlers();
}

int end_stopped_process(int received) noexcept
{
std::fflush(nullptr);
end_by(received);
return 128+received;
}
}
