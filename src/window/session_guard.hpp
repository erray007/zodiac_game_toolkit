// zodiac::window::SessionGuard: gives a game about 4 seconds to save when Windows shuts down or signs the player out. Windows only.
//
// Windows asks each window of a program (WM_QUERYENDSESSION), then tells each the end (WM_ENDSESSION), and ends the program once all have
// answered. That can come at any moment the game's thread takes in messages, also within Windows' own calls, so its window cannot hold the
// answer back while the script saves. The guard is a second window, never shown, on a thread of its own: it answers the question at once and
// the end only when the guard is destroyed or the time is over. The game's window and its messages go on as always meanwhile.
// - start() makes the thread and the window, or does nothing when they are there. It never fails: where the system refuses them, the game
//   only gets no time to save; asked() from its own window still brings the request.
// - asked() tells of a question to a window of the program. The first one of a shutdown sets request and wakes the sleeper; each one starts
//   the time anew, as the game's window may answer late. The guard calls it for its own window.
// - When the shutdown is called off, all is as before at once, and the next question brings a new request.
// - The destructor lets Windows go on, so it comes behind everything a game may still save in.
// Threads: the game's thread, except asked(), which any thread may call.
#pragma once
#include <platform/sleeper.hpp>
#include <atomic>
#include <cstdint>

namespace zodiac::window {
class SessionGuard{
public:
// Both must outlive the guard.
SessionGuard(std::atomic<bool>& request,platform::Sleeper& sleeper) noexcept:request_(request),sleeper_(sleeper){}
~SessionGuard();
SessionGuard(const SessionGuard&)=delete;
SessionGuard& operator=(const SessionGuard&)=delete;
void start() noexcept;
void asked() noexcept;
private:
struct Thread;
void stop() noexcept;
std::atomic<bool>& request_;
platform::Sleeper& sleeper_;
// When the time to save is over; 0 while no shutdown is announced.
std::atomic<std::int64_t> until_us_{0};
// HANDLEs. The event is signalled when the game has saved.
void* thread_=nullptr;
void* saved_=nullptr;
unsigned long thread_id_=0;
};
}
