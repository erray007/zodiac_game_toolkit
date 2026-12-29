// zodiac::loop::Scheduler runs main() and the coroutines beside it turn by turn, so a script can wait without holding up the rest of
// the game, and register_loop gives scripts wait, yield, exit and the type coroutine. It knows no clock, no sleep and no window: a
// LoopHost supplies them, so tests drive it with a fake one.
//
// One turn: read the host's clock, begin_turn, resume main() and then, in the order they were started, every coroutine whose time had
// come at the start of the turn, end_turn; then, unless something is due again at once, sleep_until the next deadline. A sleep may end
// early (an event, wake()): the next turn then runs only what is due, and the other deadlines stand. A script that never waits takes
// one turn: one clock reading and two calls of the host more than running it directly.
//
// Coroutines (coroutine.hpp): start() puts one at the end of the list; its first turn is the next one, never the running one. One that
// something else than wait() suspended goes on in the next turn. When one ends, its stack, function and arguments are released at once,
// and its context goes back to the engine's pool (core/types/script_calls.hpp). An uncaught exception ends the coroutine alone: its text
// becomes the coroutine's error, and the exception report gets the context while the stack still stands. One that is stopped in any
// other way but cancel(), or cannot be prepared, gets an error as well and a line "runtime error: the coroutine <function>() ...".
// Cleaning up runs script destructors, which may start and cancel coroutines, throw, or try to wait, at any of these moments. So the
// list may grow, and its entries may end, while it is walked; it only gets shorter between two turns.
//
// The end: once main() has ended, or a script has called exit(), no other coroutine runs again. An exception of main()'s goes to the
// exception report first; then the others are cancelled in the order they were started, and starting one is refused from then on.
//
// exit(code) ends the game from any script call, main()'s, a coroutine's, a callback's or a destructor's: what called it stops at that
// call, and so does everything that called it, as by an abort, which no try catches and behind which no catch block begins. From then on
// only destructors run. The first thing that ends the game decides how it ended:
// - main() returned, or crashed: that stands. An exit() out of the clean-up or the garbage collection behind it changes nothing. main()
//   has returned only once its own local objects are gone: an exit() in a destructor of one of those comes first and counts, and a
//   coroutine can still be started there, though it never gets a turn.
// - exit(): its code. A later one, from a destructor, only stops that destructor.
// A coroutine that crashes does not end the game, so an exit() from the clean-up behind its crash does; the crash is reported as ever.
// One that exits itself has no error, like a cancelled one.
//
// request_stop() ends the game from outside, whatever it is doing: a sleep ends at once, and a script stops at its next statement as if it
// had called exit() there, also in a loop that never waits, a callback or a destructor (cmake/patches/angelscript-interrupt.patch). A
// native function that takes long is not interrupted; the script stops behind it. It counts among the things above that end the game, so
// once the game is over it changes nothing: what cleans up comes to its own end.
//
// run_on_exit(function) runs what the game does last, once run_main has returned and its caller has let go of main()'s stack. The game is
// over by then: no coroutine can be started, wait() raises "<name>() cannot be used in on_exit()", exit() only ends the function, and a
// crash is reported like main()'s.
//
// wait(milliseconds, name) suspends the coroutine that calls it, main() included, until milliseconds after the call; 0 or less makes it
// due on the next turn, without a sleep. Where the caller cannot be suspended, it raises a script exception and nothing waits:
// - "<name>() cannot be used before main() starts": before run_main, which is to say in a global variable's initializer;
// - "<name>() cannot be used inside a callback called by native code": in a call nested in the coroutine's context (a sort's
//   comparator, a destructor), and on any context that is not the running coroutine's own (a destructor run while a stack is cleaned
//   up, or after main() has ended).
//
// Garbage collection: the engine counts references, but an object whose type can be part of a ring goes only when its collection finds it.
// The scheduler does that work between two turns, in pieces of a few microseconds (asGC_NEW_OBJECTS and asGC_OLD_OBJECTS,
// cmake/patches/angelscript-paced-collection.patch), and looks at the clock behind each piece and behind each object that goes:
// - It uses the time in which nothing is due, up to 100 microseconds before the next deadline, so no wait ends late, and 2 milliseconds at a
//   time, so events are taken in between. A turn follows each time, in which nobody runs.
// - Where the loop never has such time, it takes a fifth of the running time, at most a millisecond at once.
// - The work: a look at the objects made not long ago, once behind every turn in which a script ran; and a search for rings among the
//   others, when many have been added or the memory of the objects, arrays, strings and dictionaries has grown much (the engine decides, see
//   the patch and heap::resized), or when 200 times as long has passed as the last search took to look (to clean up does not count), but not
//   within a second of it, and after a minute at the latest. So where nothing new is made, searches of up to 0.3 seconds cost half a percent
//   of the time. Without such objects there is no work and no look at the clock, and as long as no script runs nothing begins, so a waiting
//   game sleeps.
// - One piece is not divided: one object's destructor, and the references of one object. An array of 100 000 handles takes some milliseconds,
//   and so does a dictionary with as many entries, whatever they are; each counts as work.
// - The engine's own collection stays on and works on the same search. It takes part each time a script makes an object, and when this falls
//   behind, each new object pays its part of the work that is left, so the search ends before more than a set amount has been added. So
//   memory stays bounded in a script that never waits too, as long as its destructors come to an end with making objects. A search begins
//   when half as much has been added as the last one left (at least 1024 objects or 16 MB), the objects pay from twice that on, and the
//   search ends within as much again, or within a sixteenth of the handles there are, or 512 bytes for each object and 8 for each handle, if
//   that is more. So with what is alive there are about two and a half times the objects and the memory in use, or a few thousand objects and
//   some 50 MB more; with very many objects or handles alive more, as the search then has more to do. Where destructors make objects there may
//   be M times that more, M being the objects that come of one the script makes, itself included. The worst of 119 random mixes, in which
//   no destructor makes any, held about 440 MB, with 3500 objects and 9 million handles alive that take some 70 MB themselves. PayForObject
//   in the patch says why this holds. Not counted: what heap::resized leaves out, and the memory of plugins.
// - An object that a destructor keeps, such as the item of a dying enemy, stays whole, with all it holds. In a ring, and for an object that
//   keeps itself, its own destructor may have run by then; it does not run again. All destructors of the garbage run before any of it is
//   broken, so one search ends whatever they keep. What they kept or made does not count as left before a search has found it alive, and then
//   only as far as objects have been added since. Where each one hands on the next, a line of G objects takes G searches, and is garbage as
//   long. One search runs the destructors of all the garbage it finds, about half as many objects as are in use, or about as many where the loop
//   never has idle time, or a thousand if that is more, so what these make may be there at once. An object that waits counts with the bytes destructors made for each before, so the next search
//   comes sooner. In a loop without idle time one new object may pay for all of these destructors, and a turn take that long.
// Destructors run there as in the clean-up of an ended coroutine: no coroutine is current, they may start, cancel and exit, and cannot
// wait. The engine begins no collection within one.
//
// In the development core, a Watchdog (watchdog.hpp) may be told of each stretch in which scripts run without a wait() in between. It and
// request_stop interrupt the script through one and the same callback, which looks at what both want, so neither can lose the other's request.
//
// Results: run_main leaves main()'s context as it stopped, so its return value or its exception and call stack can be read from
// main_context() until the caller unprepares it, or release(), reset() or the next run_main. Its objects go then, after those of the
// coroutines. A main() that was waiting when a coroutine exited is aborted. A main() that cannot be prepared is reported here ("error:
// cannot prepare main() for execution"); run_main then returns MainEnd::aborted and main_context() is null or in the state
// asEXECUTION_UNINITIALIZED.
//
// Lifetime: the scheduler must outlive every script call of its engine (a destructor may call wait), but release() must be called
// before the script module is discarded. Threads: the game's thread only, except LoopHost::wake, request_stop,
// interrupt_script and stop_requested.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

class asIScriptContext;
class asIScriptEngine;
class asIScriptFunction;

namespace zodiac {
class Diagnostics;
}
namespace zodiac::loop {
class Coroutine;
#if !defined(ZODIAC_RELEASE)
class Watchdog;
#endif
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
// From any thread, and on POSIX from a signal handler: ends the current or the next sleep.
virtual void wake() noexcept=0;
};
// How the game ended: main() returned, an exception of main()'s nobody caught, exit(), request_stop(), or anything else that stopped main().
enum class MainEnd{finished,exception,exited,stopped,aborted};
class Scheduler{
public:
// Gets the context of every uncaught exception, main()'s included, before anything on its stack is cleaned up. Must not run scripts.
using ExceptionReport=std::function<void(asIScriptContext& context)>;
Scheduler(asIScriptEngine* engine,Diagnostics& diagnostics,LoopHost& host) noexcept;
~Scheduler();
Scheduler(const Scheduler&)=delete;
Scheduler& operator=(const Scheduler&)=delete;
// Without a report, an exception is only in the coroutine's error and in main()'s context.
void set_exception_report(ExceptionReport report) noexcept{report_=std::move(report);}
// Runs main_function as the first coroutine until it ends or a script exits, then cancels all others. Not from a script call.
MainEnd run_main(asIScriptFunction* main_function);
// Runs function, a void on_exit(), on main()'s context (see above). After run_main, once that context is unprepared; it is so again behind it.
void run_on_exit(asIScriptFunction* function);
// Ends the game from outside (see above). From any thread and, on POSIX, from a signal handler. From another thread than the game's, a
// request that comes at the very moment a call of a script begins or ends may miss that script: ask again a little later. One that comes
// before run_main keeps main() from beginning; reset() forgets it.
void request_stop() noexcept;
// main()'s context; null before the first run_main and after release() or reset().
asIScriptContext* main_context() const noexcept{return main_context_;}
// What main()'s last execution in the last run_main returned: an asEContextState, or the engine's negative error when it could not go
// on. The context's own state may differ: it stays at finished or exception when main() was aborted in its last destructor, or before an
// exception.
int main_state() const noexcept{return main_state_;}
// Where main_context() is kept (SystemLibrary::main_context).
asIScriptContext* const* main_context_slot() const noexcept{return &main_context_;}
// Gives up main()'s context, destroying what its stack still holds. Not while run_main runs.
void release() noexcept;
// release(), and main() counts as not started: before scripts are built again.
void reset() noexcept;
// The script functions wait and yield; name is the one in the error text.
void wait(std::int64_t milliseconds,const char* name) noexcept;
// The script function exit (see above). Before run_main it raises "exit() cannot be used before main() starts" and ends nothing. Only
// from a script call.
void exit(int code) noexcept;
// The code of the exit() that ended the last run_main; only meaningful after MainEnd::exited.
int exit_code() const noexcept{return exit_code_;}
// Whether main() has not started yet since the construction or the last reset(), and whether the game is over: main() has ended or a
// script has exited. Neither while the game runs.
bool before_main() const noexcept{return phase_==Phase::before;}
bool is_over() const noexcept{return phase_==Phase::over;}
// Null while a coroutine can be started, otherwise the text of the exception that says why not:
// "coroutine() cannot be used before main() starts" or "coroutine() cannot be used after main() has ended".
const char* start_refusal() const noexcept;
// Makes coroutine, which was never started, run from the next turn on, and keeps a reference to it until it has ended. Only while
// start_refusal() is null. Throws std::bad_alloc, and then nothing has changed.
void start(Coroutine& coroutine);
// Coroutine::cancel for one that runs on this scheduler. It may be destroyed when this returns.
void cancel(Coroutine& coroutine) noexcept;
// How many entries the list has, with main()'s and those of ended coroutines not dropped yet (for tests).
std::size_t entry_count() const noexcept{return entries_.size();}
#if !defined(ZODIAC_RELEASE)
// Who is told of the stretches from now on, or null. Not while run_main runs. The Watchdog calls it itself.
void set_watchdog(Watchdog* watchdog) noexcept{watchdog_=watchdog;}
// Makes the script that runs call the watchdog back at its next statement (Watchdog::at_statement), unless a stop comes first. From any
// thread; as with request_stop, one from another thread may miss the script.
void interrupt_script() noexcept;
// Whether request_stop was called since the last reset. From any thread.
bool stop_requested() const noexcept{return stop_requested_.load();}
#endif
private:
// A wake_us that every turn has reached: due on the next turn.
static constexpr std::int64_t next_turn=std::numeric_limits<std::int64_t>::min();
// The wake_us of an entry whose coroutine has ended.
static constexpr std::int64_t never=std::numeric_limits<std::int64_t>::max();
static constexpr std::size_t main_index=0;
static constexpr std::size_t nobody=std::numeric_limits<std::size_t>::max();
// Before main() starts, while it runs, and after it has ended or a script has exited.
enum class Phase{before,running,over};
// What a turn looks at for each coroutine, side by side in memory.
struct Entry{
// When it runs next, on the host's clock.
std::int64_t wake_us;
// Counted. Null for main(), and once the coroutine has ended.
Coroutine* coroutine;
};
// Called at the statement a script stops at, on context.
static void interrupted(asIScriptContext* context) noexcept;
// Takes the request to stop, if there is one and the game still runs. Whether a script exited or the game was stopped.
bool ended() noexcept;
// Executes context, the one of entry index, until it waits or ends; its state (asEContextState), or a negative error.
int resume(std::size_t index,asIScriptContext& context);
// Gives the coroutine of entry index its turn, and ends it unless it waits.
void run_coroutine(std::size_t index);
// Gives coroutine a context with its function and arguments; false when none can be had.
bool prepare(Coroutine& coroutine) noexcept;
// Sets coroutine's error to "the coroutine <what>" and reports it with the name of function.
void fail(Coroutine& coroutine,const asIScriptFunction* function,const char* what) noexcept;
void report(asIScriptContext& context) noexcept;
// Takes coroutine out of the list, then releases all it holds and, last, the list's reference, which may destroy it. Those the
// destructors run here end are cleaned up one after the other behind it, before this returns, not inside each other: the engine
// allows only so many nested calls, and leaves out the destructors beyond.
void end(Coroutine& coroutine) noexcept;
// Refuses new coroutines, then ends every one but main().
void end_all() noexcept;
// Drops the entries of ended coroutines once they are the larger part, so a turn costs what the living ones do. Between turns only.
void compact() noexcept;
// When the next coroutine is due.
std::int64_t earliest() const noexcept;
// Notes what the turn that began at now_us leaves to collect. Whether there is anything.
bool has_garbage_work(std::int64_t now_us,bool ran) noexcept;
// Collects garbage for as long as there is time before wake_us. True when there is work left and time for it: the next turn then follows
// without a sleep. Runs script destructors, so coroutines may have been started, and the game may be over.
bool collect(std::int64_t now_us,std::int64_t wake_us) noexcept;
asIScriptEngine* engine_;
Diagnostics& diagnostics_;
LoopHost& host_;
ExceptionReport report_;
asIScriptContext* main_context_=nullptr;
int main_state_=0;
// Whether a script exited or the game was stopped in the running or the last run_main while the game still ran, which of the two, and the
// code the script gave.
bool exited_=false;
bool stopped_=false;
int exit_code_=0;
// Set by request_stop.
std::atomic<bool> stop_requested_{false};
static_assert(std::atomic<bool>::is_always_lock_free);
// While run_on_exit runs, and whether its function has called exit().
bool in_on_exit_=false;
bool left_on_exit_=false;
// While run_main runs: main() first, then the others in the order they were started.
std::vector<Entry> entries_;
// How many entries belong to ended coroutines.
std::size_t ended_=0;
// The entry whose context is executing, and that context.
std::size_t current_=nobody;
asIScriptContext* current_context_=nullptr;
// The garbage collection between the turns: whether it has work, and which.
struct Collection{
bool work=false;
// A look at the new objects has not come to its end.
bool look=false;
// The next piece begins a search, however few objects were added, or one is under way.
bool start_search=false;
bool searching=false;
// When the next search may begin, and the time the one under way has taken to look.
std::int64_t next_search_us=0;
std::int64_t search_us=0;
// When the last work ended.
std::int64_t last_us=0;
};
Collection collection_;
// While end() cleans up: the last one it has to do (Coroutine::next_to_clean_ links them).
Coroutine* last_to_clean_=nullptr;
Phase phase_=Phase::before;
#if !defined(ZODIAC_RELEASE)
Watchdog* watchdog_=nullptr;
#endif
};
// Registers void wait(int ms), void yield(), void exit(int code = 0), the funcdefs coroutine_function and coroutine_args_function and the
// type coroutine on scheduler, which must be the engine's only one. After the string and the dictionary. Throws std::runtime_error naming
// the declaration when the engine refuses one.
void register_loop(asIScriptEngine* engine,Scheduler& scheduler);
// The scheduler register_loop was given for engine, or null.
Scheduler* scheduler_of(const asIScriptEngine& engine) noexcept;
}
