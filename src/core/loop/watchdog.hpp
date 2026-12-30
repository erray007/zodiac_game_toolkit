// zodiac::loop::Watchdog tells the game's developer where a script works for too long without waiting, while everything else stands still. It
// is for zodiac run: only the development core has it (src/core/CMakeLists.txt), and a ScriptRuntime makes one when it is asked to
// (set_watchdog).
//
// What it reports, as a warning in the Diagnostics: "<file>:<line>: warning: the script ran for more than <n> ms without wait()". Nothing is
// stopped, and the script cannot tell: its results are the same, and a reader of the output who is gone does not stop the game because of
// this line (platform::BrokenPipeHeld).
//
// What is watched is a stretch: the time from the moment the scheduler lets scripts run to the moment it goes on itself. That is the turn of
// main() or of a coroutine, with the clean-up behind a coroutine that ended, or the destructors that one round of the garbage collection
// runs. Not watched is what cannot wait and holds up no game: the global initializers, the clean-up once the game is over, and on_exit().
//
// When it checks: once a stretch has lasted 1, 2, 4, 10, 20, 40, 100, 200, 400 and 1000 times the limit (checks). That number, the longest
// that is over, is the <n> of the text. The checks begin afresh each time, so a loop that comes behind something slow in the same stretch is
// found, too. Which of them report (known_):
// - The first ones, and those between, say what is new: a place near no other one that was reported (near).
// - Those at 10 and at 100 times the limit (grade) say it also of a place that is known, unless that very place was reported for so long a
//   time before. So a loop that never ends is reported even where a short one was, a load of some seconds in every turn is not reported in
//   every turn, and one loop that never ends gives three lines, not a stream. A loop is that very place when it begins at the same line, so
//   another one that never ends, within a known place or around it, is reported at 100 times the limit at the latest. That can take so long
//   when the script works mostly in a place that was reported at 10 times the limit before. Only when that place was reported at 100 times
//   the limit, and one round of the other loop takes longer than the tracing sees, there is no line.
//
// How the time is measured: the game's thread only counts up a number when a stretch begins and when it ends (begin, end), so a script that is
// never slow pays for two stores and a look a turn. Another thread (WatchdogThread) looks at that number eight times within the limit, but
// at least every 100 ms and at most every millisecond, and adds up how long it has been the same (look). One look counts for two periods at
// the most: when a debugger holds the process, the computer sleeps or the system lets nobody run, the time that passed is not taken for
// the script's.
//
// How the place is found: the looks ask the script to call back at a statement (Scheduler::interrupt_script), on the game's thread, whatever
// context it is on. A request that gets lost, as asInterruptScripts says it may, is made again by the next look. While a native function runs
// there is no statement: the script is asked behind it. A check goes through three phases:
// - sampling, for the last limit before it is due: each look asks for one statement, whose call stack is noted (narrow). They show how far out
//   the time is shared: the innermost function that was on the stack at all of them, called from the same lines, and its lines.
// - tracing, for half a limit, for four at 10 times the limit and for twenty at 100 times: the script calls back at every statement (trace),
//   and the tightest loop runs about 15 times slower meanwhile. A loop shows by a statement that comes again within one and the same call of a
//   function, which samples cannot tell from a function that is called again. The outermost loop that went round is what the script does
//   without waiting, so its first line is the one to name. A jump back alone is not enough: a loop that waits in every round has one in each
//   turn, too. Native code that calls the same function again and again, such as a sort, is a loop as well, at the line that calls it.
//   The tracing is left out where the script is at a known place, so one that is slow in every turn is not slowed down further each time. In
//   a function that a known place calls, the check at 10 times the limit cannot tell at once whether that is the usual work or something that
//   never ends. So it traces, and stops when the script comes back to the place (back_at_known_), which takes one round of that loop at most.
//   The check at 100 times the limit always traces to its end, because it is the last that reports a known place: a loop around it may never
//   end. When it began at a place that was reported for so long before, it reports only a loop, not a sampled line, which would be another
//   one in each turn (from_known_).
// - deciding (decide): the loop that took the most statements, when that was at least half of them all, unless the samples show that the
//   function around it came back to an earlier line, which means a round that takes longer than the tracing. Then that function is named, by the
//   first of its lines seen. Without such a loop, it is the line the last sample was at. The end of the stretch decides at once.
// What the tracing cannot find is a loop whose round it does not see to its end, at that slower speed: a round of plain statements may take
// about a fiftieth of the limit at the first checks, a seventh at 10 times the limit and half of it at 100 times. Of a longer one, a line
// within the round is named, or the first one the samples saw. The same holds when a busy machine lets the script do nothing while it is
// traced. The statements are counted, not their time, so between slow native calls a small loop that happens to run just then can be named.
//
// So a report never comes before the time it names, and at most about three quarters of the limit behind it, or four and a half limits at 10
// times the limit and twenty and a half at 100 times. With a limit below 8 ms the looks are further apart than an eighth of it, so it can be
// some milliseconds more, and the first time a report names can be a longer one. Behind a check the script is left alone and runs at its full
// speed until the samples for the next one.
//
// The line behind a long native call is that of the next statement, which may be the wait() itself.
//
// A stop from outside goes through the same callback (Scheduler::request_stop), so neither takes the other's place. It comes first at every
// statement, also while tracing: a stretch that is to be stopped is not reported any more. A look also repeats a stop that no script has
// seen yet.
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
void end() noexcept
{
if(tracing_)finish();
count();
}
// The script has come to a statement on context after an interrupt, and no stop is requested. coroutine is the context of main() or of the
// coroutine whose turn it is, or null. Whether to call back at the next statement as well.
bool at_statement(asIScriptContext& context,asIScriptContext* coroutine) noexcept;
// Whether the last at_statement of this stretch wanted the next statement.
bool tracing() const noexcept{return tracing_;}
// Looks at the script at now_us, on a clock that never goes back, and returns when to look again. The first look starts the clock.
std::int64_t look(std::int64_t now_us) noexcept;
private:
enum class Phase:std::uint64_t{sampling,tracing,deciding};
struct Frame{
const asIScriptFunction* function;
const char* section;
int line;
// The size of the call stack in it.
std::uint32_t depth;
};
// With a deeper stack, the last frame is the innermost and some before it are left out.
static constexpr std::size_t most_frames=64;
struct Place{
// Outermost first. The last one, at depth, is the function the place is in.
std::array<Frame,most_frames> frames;
std::size_t depth;
// The lines of that function that belong to it.
int first;
int last;
// The highest grade it was reported at.
int grade;
// Whether it is a loop, and not only the lines that were seen of a function.
bool looped;
};
// A statement that the script jumped back to, and where from and at which step it last did.
struct Head{
std::uint32_t position;
std::uint32_t from;
std::uint64_t step;
};
// One call of a function that the tracing has seen statements of. A loop shows by a statement that comes again after a jump back. Not every
// statement is remembered for that, but two kinds: the first one seen, which finds most loops within one round, and those that were jumped
// back to, among which is one of every loop that goes round. So the length of the function plays no part.
struct Call{
// The size of the call stack in it.
std::uint32_t depth;
asIScriptFunction* function;
// Where the latest statement is in its bytecode. Only the entry of a function, and at most its first statement, are at 0.
std::uint32_t position;
std::uint32_t entries;
// It came to position 0 again, where its first statement is. Either a loop at the beginning of the function went back there, or native code
// called it again. The next statement shows which: a function that is entered has two at 0.
bool at_start;
// How often native code called this function again behind it, without a statement of its caller between, and the step of the first call.
std::uint32_t again;
std::uint64_t begun;
// The first statement seen, its step, and how far the jumps back since then went; jumped_from is 0 while there was none.
std::uint32_t start;
std::uint32_t jumped_to;
std::uint32_t jumped_from;
std::uint32_t head_count;
std::uint64_t start_step;
// What the jumps back went to, without those within a loop that went round since. With more than there is room for, the loops that lie
// further out stay.
std::array<Head,16> heads;
// The loop that went round, from its first to its last statement seen, and the step its first round began at. None while last is 0.
std::uint32_t first;
std::uint32_t last;
std::uint64_t loop_begun;
};
// A loop the tracing has found: its place and its positions, both 0 for a native one, and its steps from the first round to the last statement
// in it or in what it called. before is how many it took in earlier calls of its function.
struct Loop{
Place place;
std::uint32_t first;
std::uint32_t last;
std::uint64_t begun;
std::uint64_t ended;
std::uint64_t before;
std::uint64_t steps() const noexcept{return before+(ended-begun);}
};
void count() noexcept{stretch_.store(stretch_.load(std::memory_order_relaxed)+1,std::memory_order_relaxed);}
// Writes the script functions of the call stack to frames, outermost first, and returns how many. Here and below, coroutine is the one whose
// native call runs context, or null.
static std::size_t read_stack(asIScriptContext& context,asIScriptContext* coroutine,std::array<Frame,most_frames>& frames) noexcept;
// Takes the stack at one more sample of check, as in placed_, into place_.
void narrow(const std::array<Frame,most_frames>& frames,std::size_t count,std::uint64_t check) noexcept;
void start_trace(std::uint32_t inside_known) noexcept;
void trace(asIScriptContext& context,asIScriptContext* coroutine) noexcept;
// Takes the next statement of call, at position, and widens or replaces its loop when one went round.
void follow(Call& call,std::uint32_t position) const noexcept;
// Notes a jump back of call to position, and returns the step of the last one to there, or 0.
std::uint64_t jump_back(Call& call,std::uint32_t position) const noexcept;
// Makes a loop the one to name: that of call, which is on top of the stack, or the native one that calls it.
void found_loop(asIScriptContext& context,asIScriptContext* coroutine,const Call& call) noexcept;
void found_native_loop(asIScriptContext& context,asIScriptContext* coroutine,const Call& call) noexcept;
// Makes room in loop_ for one that began at step begun: one it had within itself goes, and of others the longest is kept.
void begin_loop(std::uint64_t begun) noexcept;
void decide() noexcept;
// Decides at the end of a stretch.
void finish() noexcept;
// Whether a function on a's stack is at a line of b, and whether both are in one function and share a line.
static bool within(const Place& a,const Place& b) noexcept;
static bool overlap(const Place& a,const Place& b) noexcept;
// Which function of this stack is at a place that this check would not report, the innermost if there are several. count if none is.
std::size_t known_frame(const std::array<Frame,most_frames>& frames,std::size_t count,int grade) const noexcept;
Scheduler& scheduler_;
Diagnostics& diagnostics_;
const int limit_ms_;
const std::int64_t period_us_;
// Odd while a stretch runs. Written by the game's thread.
std::atomic<std::uint64_t> stretch_{0};
// The stretch, the check and the phase the last look asked for (key in watchdog.cpp). Written by the looking thread.
std::atomic<std::uint64_t> asked_{0};
// The last check that is done, as asked_ with the first phase. Written by the game's thread.
std::atomic<std::uint64_t> settled_{0};
// The looking thread's: the stretch seen last, how long it has run, its next check, and when the last look was.
std::uint64_t seen_=0;
std::int64_t worked_us_=0;
std::size_t check_=0;
std::int64_t last_look_us_=0;
// The game's thread's, from here on. The check that place_ is of, as asked_ without the phase bits, and what its samples have in common;
// came_back_ when that function went back to an earlier line.
std::uint64_t placed_=0;
Place place_{};
bool came_back_=false;
bool tracing_=false;
// The calls on the stack that the tracing has seen statements of, outermost first. When there are too many, the inner half goes, because
// the loop to name is an outer one, and may call functions of any depth in each round. One further in is seen again from there on.
std::array<Call,most_frames> calls_{};
std::size_t call_count_=0;
// The depth of the call whose loop is running: what is called from there says nothing new. The largest number while there is none.
std::uint32_t live_depth_=0;
// While the script is traced in a function that a known place calls, the depth of that function, otherwise 0. back_at_known_ when the script has
// left it since, be it for the next call.
std::uint32_t inside_known_=0;
bool back_at_known_=false;
// Whether the tracing began at a place that was reported at 100 times the limit before, so that only a loop is worth a line.
bool from_known_=false;
// How many statements the tracing has seen, the latest loop, and the longest of those that were over before it began.
std::uint64_t steps_=0;
bool has_loop_=false;
bool has_longest_=false;
Loop loop_{};
Loop longest_{};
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
