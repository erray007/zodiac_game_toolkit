// The game loop's scheduler (contract in scheduler.hpp).
#include <core/loop/scheduler.hpp>
#include <core/diagnostics.hpp>
#include <core/loop/coroutine.hpp>
#include <core/types/dictionary.hpp>
#include <core/types/script_guard.hpp>
#include <angelscript.h>
#include <algorithm>
#include <cstdio>
#include <string>

namespace zodiac::loop {
namespace {
// milliseconds after now_us, at most the last moment of the clock. milliseconds is positive.
std::int64_t deadline_after(std::int64_t now_us,std::int64_t milliseconds) noexcept
{
std::int64_t span=0;
std::int64_t deadline=0;
if(__builtin_mul_overflow(milliseconds,std::int64_t{1000},&span)||__builtin_add_overflow(now_us,span,&deadline))return std::numeric_limits<std::int64_t>::max();
return deadline;
}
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
phase_=Phase::running;
int state=asEXECUTION_SUSPENDED;
for(;;){
const std::int64_t now_us=host_.now_us();
host_.begin_turn(now_us);
bool ran=false;
// Those main() or another coroutine starts from here on have their first turn in the next one.
const std::size_t count=entries_.size();
if(entries_[main_index].wake_us<=now_us){
ran=true;
state=resume(main_index,*main_context_);
}
if(state==asEXECUTION_SUSPENDED){
for(std::size_t index=main_index+1;index<count;++index){
// An entry that ends during the walk is due never, which a turn at the clock's last moment reaches too.
if(entries_[index].wake_us>now_us||!entries_[index].coroutine)continue;
ran=true;
run_coroutine(index);
}
}
host_.end_turn(ran);
if(state!=asEXECUTION_SUSPENDED)break;
compact();
std::int64_t wake_us=never;
for(const Entry& entry:entries_)wake_us=std::min(wake_us,entry.wake_us);
if(wake_us>now_us)host_.sleep_until(wake_us);
}
if(state==asEXECUTION_EXCEPTION)report(*main_context_);
end_all();
switch(state){
case asEXECUTION_FINISHED:
return MainEnd::finished;
case asEXECUTION_EXCEPTION:
return MainEnd::exception;
default:
return MainEnd::aborted;
}
}

void Scheduler::run_coroutine(std::size_t index)
{
// The list's reference holds it: while it executes, cancel() only marks it.
Coroutine& coroutine=*entries_[index].coroutine;
if(!coroutine.context_&&!prepare(coroutine)){
fail(coroutine,coroutine.function_,"cannot be prepared for execution");
end(coroutine);
return;
}
asIScriptContext& context=*coroutine.context_;
const int state=resume(index,context);
if(!coroutine.cancelled_){
if(state==asEXECUTION_SUSPENDED)return;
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
}else if(state!=asEXECUTION_FINISHED){
char what[64];
std::snprintf(what,sizeof what,"did not finish (execution state %d)",state);
const asUINT frames=context.GetCallstackSize();
fail(coroutine,frames?context.GetFunction(frames-1):nullptr,what);
}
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
// The call can come from a destructor the engine's garbage collection runs right after the coroutine returned or crashed: it has ended
// then, and run_coroutine is about to say how.
const asEContextState state=current_context_->GetState();
if(!current_context_->IsNested()&&(state==asEXECUTION_FINISHED||(state==asEXECUTION_EXCEPTION&&!current_context_->WillExceptionBeCaught())))return;
// Its context stops where it goes on after this call, and the abort passes through every nested call around it. run_coroutine then
// ends it. A destructor on a context of its own (run while the coroutine's stack is unwound to a catch block) finishes first; the
// catch block does not begin.
coroutine.cancelled_=true;
current_context_->Abort();
return;
}
end(coroutine);
}

void Scheduler::wait(std::int64_t milliseconds,const char* name) noexcept
{
asIScriptContext* const active=asGetActiveContext();
if(active&&active==current_context_&&!active->IsNested()){
if(milliseconds>0)entries_[current_].wake_us=deadline_after(host_.now_us(),milliseconds);
// Takes effect when this call returns to the context, which run_main resumes behind it.
active->Suspend();
return;
}
char text[128];
std::snprintf(text,sizeof text,phase_==Phase::before?"%s() cannot be used before main() starts":"%s() cannot be used inside a callback called by native code",name);
raise_script_exception(text);
}
}
