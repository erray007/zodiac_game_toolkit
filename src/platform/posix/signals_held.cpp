// SignalsHeld on POSIX systems (see platform/signals_held.hpp).
#include <platform/signals_held.hpp>

namespace zodiac::platform {
namespace {
constexpr int faults[]{SIGSEGV,SIGBUS,SIGFPE,SIGILL,SIGTRAP,SIGABRT};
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
}
