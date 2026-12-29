// The game loop's scheduler (contract in scheduler.hpp).
#include <core/loop/scheduler.hpp>
#include <core/diagnostics.hpp>
#include <core/loop/coroutine.hpp>
#if !defined(ZODIAC_RELEASE)
#include <core/loop/watchdog.hpp>
#endif
#include <core/types/dictionary.hpp>
#include <core/types/script_guard.hpp>
#include <angelscript.h>
#include <algorithm>
#include <cstdio>
#include <string>

namespace zodiac::loop {
namespace {
// The garbage collection between the turns (scheduler.hpp). A piece of work is about 5 microseconds.
constexpr asUINT piece=64;
constexpr std::int64_t margin_us=100;
constexpr std::int64_t idle_slice_us=2000;
// Without idle time: a quarter of what the game took, so a fifth of all, and not worth beginning for less than the least.
constexpr std::int64_t busy_part=4;
constexpr std::int64_t busy_slice_us=1000;
constexpr std::int64_t busy_least_us=50;
// Between two searches: this many times as long as the last one took, without the pieces in which something went, but at least a second and
// at most a minute.
constexpr std::int64_t search_pause_us=1000000;
constexpr std::int64_t search_pause_most_us=60000000;
constexpr std::int64_t search_rest=200;

// milliseconds after now_us, at most the last moment of the clock. milliseconds is positive.
std::int64_t deadline_after(std::int64_t now_us,std::int64_t milliseconds) noexcept
{
std::int64_t span=0;
std::int64_t deadline=0;
if(__builtin_mul_overflow(milliseconds,std::int64_t{1000},&span)||__builtin_add_overflow(now_us,span,&deadline))return std::numeric_limits<std::int64_t>::max();
return deadline;
}
#if !defined(ZODIAC_RELEASE)
// Tells the watchdog, if there is one, that scripts may run for as long as it lives.
class Stretch{
public:
explicit Stretch(Watchdog* watchdog) noexcept:watchdog_(watchdog)
{
if(watchdog_)watchdog_->begin();
}
~Stretch()
{
if(watchdog_)watchdog_->end();
}
Stretch(const Stretch&)=delete;
Stretch& operator=(const Stretch&)=delete;
private:
Watchdog* const watchdog_;
};
#endif
}

Scheduler::Scheduler(asIScriptEngine* engine,Diagnostics& diagnostics,LoopHost& host) noexcept
:engine_(engine),diagnostics_(diagnostics),host_(host)
{
}

Scheduler::~Scheduler()
{
release();
}

void Scheduler::release() noexcept
{
// Only a C++ exception out of run_main leaves any.
end_all();
asIScriptContext* const context=main_context_;
if(!context)return;
// Out of reach first: releasing it runs the destructors of what its stack holds.
main_context_=nullptr;
context->Release();
}

void Scheduler::reset() noexcept
{
release();
phase_=Phase::before;
stop_requested_=false;
}

void Scheduler::request_stop() noexcept
{
stop_requested_=true;
asInterruptScripts(interrupted);
host_.wake();
}

void Scheduler::interrupted(asIScriptContext* context) noexcept
{
#if !defined(ZODIAC_RELEASE)
// While the watchdog wants every statement, the request stays, so none that comes meanwhile can be lost.
Scheduler* const traced=scheduler_of(*context->GetEngine());
if(traced&&traced->watchdog_&&traced->watchdog_->tracing()&&!traced->stop_requested()&&traced->watchdog_->at_statement(*context,traced->current_context_))return;
#endif
// Once is enough, also when there is nothing to stop any more.
asInterruptScripts(nullptr);
Scheduler* const scheduler=scheduler_of(*context->GetEngine());
#if !defined(ZODIAC_RELEASE)
// What is asked from here on interrupts again, and what was asked before is seen here, by whichever of the two: both set their flag before
// they interrupt, and all these accesses are sequentially consistent.
if(scheduler&&scheduler->watchdog_&&!scheduler->stop_requested()&&scheduler->watchdog_->at_statement(*context,scheduler->current_context_))asInterruptScripts(interrupted);
#endif
if(scheduler&&scheduler->phase_==Phase::running&&scheduler->ended())asAbortScripts();
}

#if !defined(ZODIAC_RELEASE)
void Scheduler::interrupt_script() noexcept
{
asInterruptScripts(interrupted);
}
#endif

bool Scheduler::ended() noexcept
{
if(phase_==Phase::running&&stop_requested_.load(std::memory_order_relaxed)){
phase_=Phase::over;
exited_=true;
stopped_=true;
}
return exited_;
}

int Scheduler::resume(std::size_t index,asIScriptContext& context)
{
// A coroutine something else suspended goes on in the next turn; wait() sets its deadline.
entries_[index].wake_us=next_turn;
current_=index;
current_context_=&context;
const int state=context.Execute();
current_=nobody;
current_context_=nullptr;
return state;
}

MainEnd Scheduler::run_main(asIScriptFunction* main_function)
{
if(!main_context_)main_context_=engine_->CreateContext();
if(!main_context_||main_context_->Prepare(main_function)<0){
if(main_context_)main_context_->Unprepare();
diagnostics_.report(ZODIAC_LOG_ERROR,"error: cannot prepare main() for execution");
return MainEnd::aborted;
}
entries_.assign(1,Entry{next_turn,nullptr});
collection_={};
phase_=Phase::running;
exited_=false;
stopped_=false;
int state=asEXECUTION_SUSPENDED;
for(;;){
const std::int64_t now_us=host_.now_us();
host_.begin_turn(now_us);
bool ran=false;
// Those main() or another coroutine starts from here on have their first turn in the next one.
const std::size_t count=entries_.size();
if(entries_[main_index].wake_us<=now_us&&!ended()){
ran=true;
#if !defined(ZODIAC_RELEASE)
const Stretch stretch(watchdog_);
#endif
state=resume(main_index,*main_context_);
}
if(state==asEXECUTION_SUSPENDED){
for(std::size_t index=main_index+1;index<count&&!ended();++index){
// An entry that ends during the walk is due never, which a turn at the clock's last moment reaches too.
if(entries_[index].wake_us>now_us||!entries_[index].coroutine)continue;
ran=true;
run_coroutine(index);
}
}
host_.end_turn(ran);
if(state!=asEXECUTION_SUSPENDED||ended())break;
compact();
std::int64_t wake_us=earliest();
if(has_garbage_work(now_us,ran)){
const bool unfinished=collect(now_us,wake_us);
if(ended())break;
// A destructor may have started a coroutine.
wake_us=earliest();
if(unfinished)continue;
}
if(wake_us>now_us)host_.sleep_until(wake_us);
}
main_state_=state;
if(state==asEXECUTION_EXCEPTION)report(*main_context_);
end_all();
switch(state){
// main()'s own end came first when it returned or crashed: an exit() then came from its clean-up or the garbage collection behind it.
case asEXECUTION_FINISHED:
return MainEnd::finished;
case asEXECUTION_EXCEPTION:
return MainEnd::exception;
case asEXECUTION_SUSPENDED:
// A coroutine exited or the game was stopped while main() waited. Aborted, main()'s context can be unprepared like any other that has
// ended. One that has not begun can as it is.
if(main_context_->GetState()==asEXECUTION_SUSPENDED)main_context_->Abort();
break;
default:
break;
}
if(stopped_)return MainEnd::stopped;
return exited_?MainEnd::exited:MainEnd::aborted;
}

void Scheduler::run_on_exit(asIScriptFunction* function)
{
if(main_context_->Prepare(function)<0){
main_context_->Unprepare();
diagnostics_.report(ZODIAC_LOG_ERROR,"error: cannot prepare on_exit() for execution");
return;
}
in_on_exit_=true;
left_on_exit_=false;
current_context_=main_context_;
const int state=main_context_->Execute();
current_context_=nullptr;
if(state==asEXECUTION_EXCEPTION)report(*main_context_);
else if(state!=asEXECUTION_FINISHED&&!left_on_exit_){
char line[80];
std::snprintf(line,sizeof line,"runtime error: on_exit() did not finish (execution state %d)",state);
diagnostics_.report(ZODIAC_LOG_ERROR,line);
}
main_context_->Unprepare();
in_on_exit_=false;
}

void Scheduler::run_coroutine(std::size_t index)
{
#if !defined(ZODIAC_RELEASE)
const Stretch stretch(watchdog_);
#endif
// The list's reference holds it: while it executes, cancel() only marks it.
Coroutine& coroutine=*entries_[index].coroutine;
if(!coroutine.context_&&!prepare(coroutine)){
fail(coroutine,coroutine.function_,"cannot be prepared for execution");
end(coroutine);
return;
}
asIScriptContext& context=*coroutine.context_;
const int state=resume(index,context);
if(state==asEXECUTION_SUSPENDED&&!coroutine.cancelled_)return;
// A crash is told even when the clean-up behind it cancelled the coroutine.
if(state==asEXECUTION_EXCEPTION){
const char* const text=context.GetExceptionString();
try{
coroutine.error_=text&&*text?text:"unknown exception";
}
catch(...){
// Short enough to need no memory.
coroutine.error_="out of memory";
}
report(context);
}else if(state!=asEXECUTION_FINISHED&&!coroutine.cancelled_&&!exited_){
char what[64];
std::snprintf(what,sizeof what,"did not finish (execution state %d)",state);
const asUINT frames=context.GetCallstackSize();
fail(coroutine,frames?context.GetFunction(frames-1):nullptr,what);
}
end(coroutine);
}

bool Scheduler::prepare(Coroutine& coroutine) noexcept
{
asIScriptContext* const context=engine_->RequestContext();
if(!context)return false;
if(context->Prepare(coroutine.function_)<0||(coroutine.args_&&context->SetArgObject(0,coroutine.args_)<0)){
engine_->ReturnContext(context);
return false;
}
coroutine.context_=context;
// The context has counted both for itself, so nothing is destroyed here.
std::exchange(coroutine.function_,nullptr)->Release();
if(coroutine.args_)std::exchange(coroutine.args_,nullptr)->release();
return true;
}

void Scheduler::fail(Coroutine& coroutine,const asIScriptFunction* function,const char* what) noexcept
{
try{
if(function&&function->GetDelegateFunction())function=function->GetDelegateFunction();
coroutine.error_=std::string("the coroutine ")+what;
diagnostics_.report(ZODIAC_LOG_ERROR,std::string("runtime error: the coroutine ")+(function?function->GetName():"")+"() "+what);
}
catch(...){
coroutine.error_="out of memory";
}
}

void Scheduler::report(asIScriptContext& context) noexcept
{
if(!report_)return;
try{
report_(context);
}
catch(...){
}
}

void Scheduler::end(Coroutine& coroutine) noexcept
{
// It has ended before the first destructor runs. The list's reference goes over to the cleanup.
entries_[coroutine.index_]={never,nullptr};
++ended_;
coroutine.scheduler_=nullptr;
if(last_to_clean_){
// A destructor of the cleanup below ended it.
last_to_clean_->next_to_clean_=&coroutine;
last_to_clean_=&coroutine;
return;
}
last_to_clean_=&coroutine;
for(Coroutine* cleaned=&coroutine;cleaned;){
if(asIScriptContext* const context=std::exchange(cleaned->context_,nullptr)){
// A suspended context can only be cleaned up once it is aborted.
if(context->GetState()==asEXECUTION_SUSPENDED)context->Abort();
engine_->ReturnContext(context);
}
if(asIScriptFunction* const function=std::exchange(cleaned->function_,nullptr))function->Release();
if(Dictionary* const args=std::exchange(cleaned->args_,nullptr))args->release();
Coroutine* const next=cleaned->next_to_clean_;
if(!next)last_to_clean_=nullptr;
cleaned->release();
cleaned=next;
}
}

void Scheduler::end_all() noexcept
{
if(phase_==Phase::running)phase_=Phase::over;
// Destructors may end others of them meanwhile, but start none.
for(std::size_t index=main_index+1;index<entries_.size();++index)if(Coroutine* const coroutine=entries_[index].coroutine)end(*coroutine);
entries_={};
ended_=0;
}

void Scheduler::compact() noexcept
{
if(ended_*2<=entries_.size())return;
std::size_t kept=main_index+1;
for(std::size_t index=kept;index<entries_.size();++index){
const Entry entry=entries_[index];
if(!entry.coroutine)continue;
entry.coroutine->index_=kept;
entries_[kept++]=entry;
}
entries_.erase(entries_.begin()+static_cast<std::ptrdiff_t>(kept),entries_.end());
ended_=0;
}

std::int64_t Scheduler::earliest() const noexcept
{
std::int64_t wake_us=never;
for(const Entry& entry:entries_)wake_us=std::min(wake_us,entry.wake_us);
return wake_us;
}

bool Scheduler::has_garbage_work(std::int64_t now_us,bool ran) noexcept
{
if(ran){
asUINT objects=0;
engine_->GetGCStatistics(&objects);
if(objects==0){
collection_.work=false;
return false;
}
// The first turn with such objects, too, has nothing yet that is worth a search.
if(collection_.next_search_us==0){
collection_.next_search_us=now_us+search_pause_us;
collection_.last_us=now_us;
}
collection_.work=true;
collection_.look=true;
if(!collection_.searching&&now_us>=collection_.next_search_us)collection_.start_search=true;
}
return collection_.work;
}

bool Scheduler::collect(std::int64_t now_us,std::int64_t wake_us) noexcept
{
#if !defined(ZODIAC_RELEASE)
const Stretch stretch(watchdog_);
#endif
// The latest moment to stop. next_turn stays what it is.
const std::int64_t latest_us=wake_us>now_us?wake_us-margin_us:wake_us;
std::int64_t clock_us=wake_us>now_us?host_.now_us():now_us;
std::int64_t until_us=0;
if(latest_us>clock_us){
until_us=std::min(clock_us+idle_slice_us,latest_us);
}else{
// Too little time to begin something. The loop sleeps up to the deadline.
if(wake_us>clock_us)return false;
// There is none: a part of what has passed since the last work.
const std::int64_t earned_us=std::min((clock_us-collection_.last_us)/busy_part,busy_slice_us);
if(earned_us<busy_least_us)return false;
clock_us=host_.now_us();
until_us=clock_us+earned_us;
}
// Those whose destructor has run and those that are freed.
const auto gone=[this]{
asUINT freed=0;
asUINT found=0;
engine_->GetGCStatistics(nullptr,&freed,&found);
return freed+found;
};
asUINT gone_before=gone();
while(collection_.work){
const bool look=collection_.look;
const bool start=!look&&std::exchange(collection_.start_search,false);
const bool more=engine_->GarbageCollect(look?asGC_NEW_OBJECTS:start?asGC_OLD_OBJECTS|asGC_START_SEARCH:asGC_OLD_OBJECTS,piece)==1;
const std::int64_t before_us=std::exchange(clock_us,host_.now_us());
const asUINT gone_now=gone();
const bool useful=gone_now!=std::exchange(gone_before,gone_now);
if(look){
collection_.look=more;
}else{
if(!useful)collection_.search_us+=clock_us-before_us;
if(!more){
collection_.work=false;
if(start||collection_.searching)collection_.next_search_us=clock_us+std::clamp(collection_.search_us*search_rest,search_pause_us,search_pause_most_us);
collection_.search_us=0;
}
collection_.searching=more;
}
if(exited_||clock_us>=until_us)break;
}
collection_.last_us=clock_us;
return collection_.work&&latest_us>clock_us;
}

const char* Scheduler::start_refusal() const noexcept
{
switch(phase_){
case Phase::before:
return "coroutine() cannot be used before main() starts";
case Phase::running:
return nullptr;
case Phase::over:
break;
}
return "coroutine() cannot be used after main() has ended";
}

void Scheduler::start(Coroutine& coroutine)
{
entries_.push_back({next_turn,&coroutine});
coroutine.add_ref();
coroutine.index_=entries_.size()-1;
coroutine.scheduler_=this;
}

void Scheduler::cancel(Coroutine& coroutine) noexcept
{
if(coroutine.index_==current_){
// Its context stops where it goes on after this call, and the abort passes through every nested call around it. run_coroutine then
// ends it. A destructor on a context of its own (run while the coroutine's stack is unwound to a catch block) finishes first; the
// catch block does not begin. When the call comes from the clean-up behind an exception nothing would have caught, the engine keeps
// the exception, and run_coroutine reports it.
coroutine.cancelled_=true;
current_context_->Abort();
return;
}
end(coroutine);
}

void Scheduler::exit(int code) noexcept
{
if(phase_==Phase::before){
raise_script_exception("exit() cannot be used before main() starts");
return;
}
if(phase_==Phase::running){
// run_main ends the game even when nothing executes below the caller, where the engine drops the request to stop: a destructor run
// while an ended coroutine is cleaned up.
phase_=Phase::over;
exited_=true;
exit_code_=code;
}
left_on_exit_=in_on_exit_;
// The script that called stops here, and the engine passes the request on to those it interrupted, in its order with a crash (cancel()).
// Those below it on other contexts are told as well, for native code in between that ran a context of its own and does not pass an abort on.
// When a crash on such a context is what runs this destructor, the engine puts the request behind that crash, which native code may still
// pass on.
asAbortScripts();
}

void Scheduler::wait(std::int64_t milliseconds,const char* name) noexcept
{
asIScriptContext* const active=asGetActiveContext();
const bool own=active&&active==current_context_&&!active->IsNested();
if(own&&!in_on_exit_){
if(milliseconds>0)entries_[current_].wake_us=deadline_after(host_.now_us(),milliseconds);
// Takes effect when this call returns to the context, which run_main resumes behind it.
active->Suspend();
return;
}
char text[128];
std::snprintf(text,sizeof text,phase_==Phase::before?"%s() cannot be used before main() starts":own?"%s() cannot be used in on_exit()":"%s() cannot be used inside a callback called by native code",name);
raise_script_exception(text);
}
}
