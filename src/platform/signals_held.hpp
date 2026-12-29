// What a thread keeps from being told by signals, for a while. On Windows there are none and both do nothing. Implemented per platform in
// src/platform/<os>/signals_held.cpp.
// - zodiac::platform::SignalsHeld: while it lives, the calling thread takes no signals that somebody sends the process, and a thread it starts
//   meanwhile never does. So they go on reaching the game's thread, one after the other, as StopRequests (platform/stop_requests.hpp)
//   expects. Those a thread causes itself by a fault, such as SIGSEGV, are not held.
// - zodiac::platform::BrokenPipeHeld: while it lives, what the calling thread writes to a pipe nobody reads any more is only lost. It neither
//   ends the process nor stops the game, now or later. For lines that must not change what the game does; what the game writes itself stops
//   it, as StopRequests says.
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
class BrokenPipeHeld{
public:
BrokenPipeHeld() noexcept;
~BrokenPipeHeld();
BrokenPipeHeld(const BrokenPipeHeld&)=delete;
BrokenPipeHeld& operator=(const BrokenPipeHeld&)=delete;
private:
#ifndef _WIN32
sigset_t before_;
// One that waited already is somebody else's.
bool waited_;
#endif
};
}
