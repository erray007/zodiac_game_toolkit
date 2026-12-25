// zodiac::loop::Coroutine: the object behind the script type coroutine, a job the Scheduler runs beside main().
//
// A coroutine is running from start() until it has ended, whether or not it has had its first turn. It ends when its function returns,
// with an uncaught exception, by cancel(), or when the game ends (scheduler.hpp). Ended, it is only its error text: it has given up its
// context, its function and its arguments, so nothing a script object holds can be reached through it any more.
//
// Reference cycles: while it runs, the scheduler holds a coroutine, and with it everything on its stack, so nothing there is garbage,
// and the collector sees references it cannot follow and leaves those objects alone. Once it has ended it refers to nothing. So a cycle
// through a coroutine lasts as long as the job and no longer, and the type needs no garbage collection.
//
// Threads: the game's thread only.
#pragma once
#include <cstddef>
#include <string>

class asIScriptContext;
class asIScriptFunction;

namespace zodiac {
class Dictionary;
}
namespace zodiac::loop {
class Scheduler;
class Coroutine{
public:
// One reference, the caller's. Takes over one reference to function and one to args, its only parameter (null: none, or a null
// handle). Not running before Scheduler::start.
Coroutine(asIScriptFunction* function,Dictionary* args) noexcept:function_(function),args_(args){}
Coroutine(const Coroutine&)=delete;
Coroutine& operator=(const Coroutine&)=delete;
void add_ref() noexcept{++references_;}
void release() noexcept{if(--references_==0)delete this;}
bool running() const noexcept{return scheduler_!=nullptr;}
// What ended it: the uncaught exception's text ("unknown exception" when that is empty), or why it did not finish; otherwise empty.
const std::string& error() const noexcept{return error_;}
// Ends it: its stack is cleaned up and its function and arguments are released before this returns, which may run script destructors.
// Called by such a destructor, this only marks the coroutine as ended, and it is cleaned up before the outermost call returns. One
// that is executing (it cancels itself) ends when this call returns to its script. An ended one stays as it is.
void cancel() noexcept;
private:
friend class Scheduler;
~Coroutine();
// Its scheduler while it runs.
Scheduler* scheduler_=nullptr;
// Its place in the scheduler's list while it runs.
std::size_t index_=0;
// Null before its first turn: it takes one of the engine's contexts only then.
asIScriptContext* context_=nullptr;
// Held until the first turn, when the context takes them over.
asIScriptFunction* function_;
Dictionary* args_;
// Once it has ended: the next one Scheduler::end has to clean up.
Coroutine* next_to_clean_=nullptr;
std::string error_;
int references_=1;
// It cancelled itself and still has to come to a stop.
bool cancelled_=false;
};
}
