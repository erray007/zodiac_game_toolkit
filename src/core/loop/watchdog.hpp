// zodiac::loop::Watchdog tells the game's developer where a script works for too long without waiting, while everything else stands still. It
// is for zodiac run: only the development core has it (src/core/CMakeLists.txt), and a ScriptRuntime makes one when it is asked to
// (set_watchdog).
//
// What it reports, as a warning in the Diagnostics: "<file>:<line>: warning: the script ran for more than <n> ms without wait()", once per
// place, while the script still runs. Nothing is stopped, and the script cannot tell.
//
// What is watched is a stretch: the time from the moment the scheduler lets scripts run to the moment it goes on itself. That is the turn of
// main() or of a coroutine, with the clean-up behind a coroutine that ended, or the destructors that one round of the garbage collection
// runs. Not watched is what cannot wait and holds up no game: the global initializers, the clean-up once the game is over, and on_exit().
//
// How the time is measured: the game's thread only counts up a number when a stretch begins and when it ends (begin, end), so a script that is
// never slow pays for two stores a turn. Another thread (WatchdogThread) looks at that number eight times within the limit, at least every
// 100 ms, and adds up how long it has been the same (look). So a stretch is reported between one time and about one and a quarter times the
// limit, and never before the limit. One look counts for two periods at the most: when a debugger holds the process, the computer sleeps or
// the system lets nobody run, the time that passed is not taken for the script's.
//
// How the place is found: from the second look at a stretch on, each one asks the script to call back at its next statement
// (Scheduler::interrupt_script), on the game's thread, whatever context it is on. The one behind the limit reports, and then the stretch is
// left alone, so a loop that never ends runs at its full speed again. A request that gets lost, as asInterruptScripts says it may, is made
// again by the next look. While a native function runs there is no statement: the script is asked behind it, so the line is that of the
// next statement. That one may be the wait() itself.
//
// Which place it is: the call stack at each of these moments shows how far out the slow work goes. The place is the innermost function that
// was on the stack at all of them, called from the same lines, and in it the lines from the first to the last that were seen (Place). A slow
// loop is therefore one place, whichever of its lines and of the functions it calls happen to be running, and the line reported is the
// one of this function. A stretch is not reported when its place overlaps one that was, lies within it, or has it within itself.
//
// A stop from outside goes through the same callback (Scheduler::request_stop), so neither takes the other's place. It comes first: a stretch
// that is to be stopped is not reported any more. A look also repeats a stop that no script has seen yet.
//
// Threads: look() on one thread of its own, everything else on the game's. Errors: none reach the caller. When the thread cannot be
// started, "warning: the watchdog cannot start: <reason>" is reported and the game runs without one.
#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <platform/sleeper.hpp>
#include <thread>
#include <vector>

class asIScriptContext;
class asIScriptFunction;

namespace zodiac {
class Diagnostics;
}
namespace zodiac::loop {
class Scheduler;
class Watchdog{
public:
// limit_ms is positive. The scheduler, which must outlive it, tells it from now on until it goes. Not while run_main runs.
Watchdog(Scheduler& scheduler,Diagnostics& diagnostics,int limit_ms) noexcept;
~Watchdog();
Watchdog(const Watchdog&)=delete;
Watchdog& operator=(const Watchdog&)=delete;
// Around each stretch.
void begin() noexcept{count();}
void end() noexcept{count();}
// The script has come to a statement on context after an interrupt. coroutine is the context of the coroutine whose turn it is, or null.
void at_statement(asIScriptContext& context,asIScriptContext* coroutine) noexcept;
// Looks at the script at now_us, on a clock that never goes back, and returns when to look again. The first look starts the clock.
std::int64_t look(std::int64_t now_us) noexcept;
private:
struct Frame{
const asIScriptFunction* function;
const char* section;
int line;
};
// Deeper than this, only the outermost are told apart.
static constexpr std::size_t most_frames=64;
struct Place{
// Outermost first. The last one, at depth, is the function the place is in, with the line seen last.
std::array<Frame,most_frames> frames;
std::size_t depth;
// The lines seen in it.
int first;
int last;
};
void count() noexcept{stretch_.store(stretch_.load(std::memory_order_relaxed)+1,std::memory_order_relaxed);}
// Writes the script functions of the call stack to frames, outermost first, and returns how many.
static std::size_t read_stack(asIScriptContext& context,asIScriptContext* coroutine,std::array<Frame,most_frames>& frames) noexcept;
// Takes the stack at one more moment of the stretch into place_.
void narrow(const std::array<Frame,most_frames>& frames,std::size_t count) noexcept;
// Whether a function on a's stack is at a line of b.
static bool within(const Place& a,const Place& b) noexcept;
// Whether place_ was reported before. One that overlaps it then has its lines, too.
bool is_known() noexcept;
Scheduler& scheduler_;
Diagnostics& diagnostics_;
const int limit_ms_;
const std::int64_t period_us_;
// Odd while a stretch runs. Written by the game's thread.
std::atomic<std::uint64_t> stretch_{0};
// The stretch the last look asked about, times two, and one more when it is over the limit. Written by the looking thread.
std::atomic<std::uint64_t> asked_{0};
// The last stretch that is settled: reported, or known. Written by the game's thread.
std::atomic<std::uint64_t> settled_{0};
// The looking thread's: the stretch seen last, how long it has run, and when that was.
std::uint64_t seen_=0;
std::int64_t worked_us_=0;
std::int64_t last_look_us_=0;
// The game's thread's: where the stretch placed_ has been so far, and what has been reported.
std::uint64_t placed_=0;
Place place_{};
std::vector<Place> known_;
};
// Looks through watchdog, on the system's clock, for as long as it lives.
class WatchdogThread{
public:
WatchdogThread(Watchdog& watchdog,Diagnostics& diagnostics) noexcept;
~WatchdogThread();
WatchdogThread(const WatchdogThread&)=delete;
WatchdogThread& operator=(const WatchdogThread&)=delete;
private:
platform::Sleeper sleeper_;
std::atomic<bool> done_{false};
std::thread thread_;
};
}
