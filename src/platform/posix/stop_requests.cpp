// StopRequests on POSIX systems (see platform/stop_requests.hpp): a signal handler. All it touches is lock free, and what it calls is on
// POSIX's list of async-signal-safe functions: clock_gettime, sigpending, pthread_kill, sigaction, pthread_sigmask, raise and _exit.
#include <platform/stop_requests.hpp>
#include <cerrno>
#include <cstdio>
#include <sched.h>
#include <unistd.h>

namespace zodiac::platform {
namespace {
// SIGPIPE is the last, so that its handler finds in installed_ what became of the others.
constexpr int signals[]{SIGTERM,SIGINT,SIGHUP,SIGPIPE};
// The object that listens, and how many threads are in the handler: it may only go when that is none.
constinit std::atomic<StopRequests*> listener{nullptr};
constinit std::atomic<int> handling{0};
static_assert(std::atomic<StopRequests*>::is_always_lock_free&&std::atomic<void*>::is_always_lock_free&&std::atomic<int>::is_always_lock_free
&&std::atomic<std::int64_t>::is_always_lock_free);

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
// Any other signal that comes before the one sent on is a request of its own.
if(int sent=signal;on_game_thread&&stop.sent_on_.compare_exchange_strong(sent,0)){
stop.tell();
return;
}
switch(signal==SIGPIPE?take_broken_pipe(stop):stop.take(signal)){
case Kind::first:
stop.tell();
// The callback reaches a script that runs just now for certain only from the script's own thread (asInterruptScripts).
if(!on_game_thread){
stop.sent_on_.store(signal);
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

// Nobody asked for anything, so it is never a second request, and the next real one is the first of its kind. It only stops a game that nothing
// has stopped yet; the write that caused it fails, and so does each one after it.
static Kind take_broken_pipe(StopRequests& stop) noexcept
{
// Ctrl+C in a pipeline also ends the reader. When the game was writing at that moment, both signals are here, this one first. The other waits
// while this handler runs; it is what stops the game, so its own handler takes it.
sigset_t waiting;
if(::sigpending(&waiting)==0){
for(int i=0;i<count;++i)if(stop.installed_[i]&&signals[i]!=SIGPIPE&&::sigismember(&waiting,signals[i])==1)return Kind::same;
}
int nothing=0;
return stop.received_.compare_exchange_strong(nothing,SIGPIPE)?Kind::first:Kind::same;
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
// Ignored, or a plugin's. SIGPIPE may also still be ours from an object before this one, and needs nothing then.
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
// Our handler does nothing once nobody listens, and that is what SIGPIPE needs until the process has written its last line. Ignored, it would
// be so in the programs this one starts, too.
if(!installed_[i]||signals[i]==SIGPIPE)continue;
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
