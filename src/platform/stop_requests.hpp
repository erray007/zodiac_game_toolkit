// zodiac::platform::StopRequests: tells a running game that it is to end when somebody asks the process to from outside, implemented per
// platform in src/platform/<os>/stop_requests.cpp. zodiac run and the release stub make one; nothing else does, so the other tools and the
// tests keep the system's way, in which the process ends at once.
// - On POSIX these are the signals SIGTERM, SIGINT (Ctrl+C) and SIGHUP (the terminal is gone). One that the process ignores when the game
//   starts stays ignored: nohup and the background jobs of a shell script rely on it. One that a plugin already takes stays the plugin's.
//   SIGPIPE is taken under the same conditions: whoever read what the process writes to a pipe or a socket is gone, which would end it in the
//   middle of a write. It is a request to end only while nothing else has ended the game. After that it does nothing, ever: writes just fail.
// - On Windows, Ctrl+C and Ctrl+Break in the console and the console's closing, for a program that has a console. When the console closes,
//   Windows ends the process about 5 seconds later, whatever it is doing.
//
// - listen(callback, target) begins to watch, on the thread it is called on, the game's. The first request makes callback(target) run, on any
//   thread and on POSIX within a signal handler, so it may only do what is async-signal-safe there. It may run more than once for one
//   request, and shortly after another.
// - let_go(): the callback does not run any more, and has ended when this returns. Requests are still taken, so nothing cuts off what the
//   game does at its end.
// - A second request ends the process at once, as the system would have, whatever the game is doing, so one that hangs can be stopped. One
//   that comes within a second of the first belongs to that: a terminal that closes and programs such as timeout ask twice in a row. SIGPIPE
//   does not count here, neither as the first nor as the second.
// - received(): what came first, 0 when nothing has. Its number means something to end_stopped_process only.
// - The destructor gives the system its way back, unless something else (a plugin) has taken it over meanwhile. Only SIGPIPE goes on doing
//   nothing, so what the process still prints cannot end it, and it keeps its exit code.
// - The constructor does nothing. One object at a time may listen.
// end_stopped_process(received) ends the process the way the request would have, so whoever started it sees the real cause: on POSIX by the
// same signal, which a shell shows as 128 and its number and systemd takes for a clean stop. Where that does not work (the first process of a
// container cannot end itself so) and on Windows it returns the exit code that says the same. Everything must be written by then: nothing
// but the C streams is flushed.
#pragma once
#include <platform/clock.hpp>
#include <atomic>
#include <cstdint>
#ifndef _WIN32
#include <pthread.h>
#include <signal.h>
#endif

namespace zodiac::platform {
class StopRequests{
public:
using Callback=void(*)(void* target) noexcept;
StopRequests()=default;
~StopRequests();
StopRequests(const StopRequests&)=delete;
StopRequests& operator=(const StopRequests&)=delete;
void listen(Callback callback,void* target) noexcept;
void let_go() noexcept;
int received() const noexcept{return received_.load();}
private:
// What the system calls.
struct Handler;
// What a request is to the game: the one that ends it, one that belongs to that, or one that ends the process.
enum class Kind{first,same,second};
static constexpr std::int64_t same_request_us=1000000;
Kind take(int request) noexcept
{
const std::int64_t now_us=monotonic_us();
// On POSIX a lost pipe may have been there before the first request.
int nothing=0;
const bool ends_the_game=received_.compare_exchange_strong(nothing,request);
std::int64_t first_us=0;
const bool first=first_us_.compare_exchange_strong(first_us,now_us);
if(ends_the_game)return Kind::first;
return first||now_us-first_us<same_request_us?Kind::same:Kind::second;
}
void tell() noexcept
{
if(void* const target=target_.load())callback_(target);
}
Callback callback_=nullptr;
std::atomic<void*> target_{nullptr};
std::atomic<int> received_{0};
// When the first that take() was given came, on monotonic_us's clock; 0 before.
std::atomic<std::int64_t> first_us_{0};
#ifndef _WIN32
bool listening_=false;
static constexpr int count=4;
pthread_t game_{};
// The first came on another thread, which has sent it on to the game's: its number until it gets there, 0 before and after.
std::atomic<int> sent_on_{0};
bool installed_[count]{};
struct sigaction before_[count]{};
#endif
};
[[nodiscard]] int end_stopped_process(int received) noexcept;
}
