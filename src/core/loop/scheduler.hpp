// zodiac::loop::Scheduler runs main() turn by turn, so a script can wait without holding up the rest of the game, and register_loop
// gives scripts wait and yield. It knows no clock, no sleep and no window: a LoopHost supplies them, so tests drive it with a fake one.
//
// One turn: read the host's clock, begin_turn, resume main() when its time has come, end_turn; then, unless main() is due again at
// once, sleep_until its deadline. A sleep may end early (an event, wake()): the next turn then runs without main(), whose deadline
// stands. A script that never waits takes one turn: one clock reading and two calls of the host more than running it directly.
//
// wait(milliseconds, name) suspends the coroutine that calls it until milliseconds after the call; 0 or less makes it due on the next
// turn, without a sleep. Where the caller cannot be suspended, it raises a script exception and nothing waits:
// - "<name>() cannot be used before main() starts": before run_main, which is to say in a global variable's initializer;
// - "<name>() cannot be used inside a callback called by native code": in a call nested in the coroutine's context (a sort's
//   comparator, a destructor), and on any context that is not the running coroutine's own (a destructor run while a stack is cleaned
//   up, or after main() has ended).
//
// Results: run_main leaves main()'s context as it stopped, so its return value or its exception and call stack can be read from
// main_context() until the caller unprepares it, or release(), reset() or the next run_main. A main() that cannot be prepared is
// reported here ("error: cannot prepare main() for execution"); run_main then returns MainEnd::aborted and main_context() is null or
// in the state asEXECUTION_UNINITIALIZED.
//
// Lifetime: the scheduler must outlive every script call of its engine (a destructor may call wait), but release() must be called
// before the script module is discarded. Threads: the game's thread only, except LoopHost::wake.
#pragma once
#include <cstdint>
#include <limits>

class asIScriptContext;
class asIScriptEngine;
class asIScriptFunction;

namespace zodiac {
class Diagnostics;
}
namespace zodiac::loop {
// What the loop needs from outside: the clock, the sleep and the events.
class LoopHost{
public:
virtual ~LoopHost()=default;
// Microseconds on a clock that never goes back.
virtual std::int64_t now_us() noexcept=0;
// Takes in waiting events, when there is a window. Called once at the start of every turn.
virtual void begin_turn(std::int64_t now_us) noexcept=0;
// ran: whether any coroutine ran in this turn.
virtual void end_turn(bool ran) noexcept=0;
// Returns at deadline_us, at an event, or after wake(), whichever is first.
virtual void sleep_until(std::int64_t deadline_us) noexcept=0;
// From any thread: ends the current or the next sleep.
virtual void wake() noexcept=0;
};
// How main() ended: it returned, an exception nobody caught, exit() (which no script can call yet), or anything else that stopped it.
enum class MainEnd{finished,exception,exited,aborted};
class Scheduler{
public:
Scheduler(asIScriptEngine* engine,Diagnostics& diagnostics,LoopHost& host) noexcept;
~Scheduler();
Scheduler(const Scheduler&)=delete;
Scheduler& operator=(const Scheduler&)=delete;
// Runs main_function as the first coroutine until it ends. Not from a script call.
MainEnd run_main(asIScriptFunction* main_function);
// main()'s context; null before the first run_main and after release() or reset().
asIScriptContext* main_context() const noexcept{return main_.context;}
// Where main_context() is kept (SystemLibrary::main_context).
asIScriptContext* const* main_context_slot() const noexcept{return &main_.context;}
// Gives up main()'s context, destroying what its stack still holds. Not while run_main runs.
void release() noexcept;
// release(), and main() counts as not started: before scripts are built again.
void reset() noexcept;
// The script functions wait and yield; name is the one in the error text.
void wait(std::int64_t milliseconds,const char* name) noexcept;
private:
// A wake_us that every turn has reached: due on the next turn.
static constexpr std::int64_t next_turn=std::numeric_limits<std::int64_t>::min();
struct Coroutine{
asIScriptContext* context=nullptr;
// When it runs next, on the host's clock.
std::int64_t wake_us=next_turn;
};
// Runs coroutine until it waits or ends; its context's state (asEContextState), or a negative error.
int resume(Coroutine& coroutine);
asIScriptEngine* engine_;
Diagnostics& diagnostics_;
LoopHost& host_;
Coroutine main_;
// The coroutine whose context is executing, null between them.
Coroutine* current_=nullptr;
bool started_=false;
};
// Registers void wait(int ms) and void yield() on scheduler, which must be the engine's only one. Throws std::runtime_error naming the
// declaration when the engine refuses one.
void register_loop(asIScriptEngine* engine,Scheduler& scheduler);
}
