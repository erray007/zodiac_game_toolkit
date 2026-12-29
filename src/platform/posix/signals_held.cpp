// SignalsHeld and BrokenPipeHeld on POSIX systems (see platform/signals_held.hpp).
#include <platform/signals_held.hpp>
#include <time.h>

namespace zodiac::platform {
namespace {
constexpr int faults[]{SIGSEGV,SIGBUS,SIGFPE,SIGILL,SIGTRAP,SIGABRT};

bool broken_pipe_waits() noexcept
{
sigset_t waiting;
return ::sigpending(&waiting)==0&&::sigismember(&waiting,SIGPIPE)==1;
}
}

SignalsHeld::SignalsHeld() noexcept
{
sigset_t held;
::sigfillset(&held);
for(const int fault:faults)::sigdelset(&held,fault);
::pthread_sigmask(SIG_SETMASK,&held,&before_);
}

SignalsHeld::~SignalsHeld()
{
::pthread_sigmask(SIG_SETMASK,&before_,nullptr);
}

BrokenPipeHeld::BrokenPipeHeld() noexcept:waited_(broken_pipe_waits())
{
sigset_t held;
::sigemptyset(&held);
::sigaddset(&held,SIGPIPE);
::pthread_sigmask(SIG_BLOCK,&held,&before_);
}

BrokenPipeHeld::~BrokenPipeHeld()
{
if(!waited_&&broken_pipe_waits()){
sigset_t held;
::sigemptyset(&held);
::sigaddset(&held,SIGPIPE);
const timespec at_once{};
::sigtimedwait(&held,nullptr,&at_once);
}
::pthread_sigmask(SIG_SETMASK,&before_,nullptr);
}
}
