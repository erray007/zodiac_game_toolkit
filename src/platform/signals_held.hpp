// zodiac::platform::SignalsHeld: while it lives, the calling thread takes no signals that somebody sends the process, and a thread it starts
// meanwhile never does. So they go on reaching the game's thread, one after the other, as StopRequests (platform/stop_requests.hpp)
// expects. Those a thread causes itself by a fault, such as SIGSEGV, are not held. Implemented per platform in
// src/platform/<os>/signals_held.cpp; on Windows there are no signals and it does nothing.
#pragma once
#ifndef _WIN32
#include <signal.h>
#endif

namespace zodiac::platform {
class SignalsHeld{
public:
SignalsHeld() noexcept;
~SignalsHeld();
SignalsHeld(const SignalsHeld&)=delete;
SignalsHeld& operator=(const SignalsHeld&)=delete;
private:
#ifndef _WIN32
sigset_t before_;
#endif
};
}
