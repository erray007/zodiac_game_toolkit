// The game loop's scheduler (contract in scheduler.hpp).
#include <core/loop/scheduler.hpp>
#include <core/diagnostics.hpp>
#include <core/types/script_guard.hpp>
#include <angelscript.h>
#include <cstdio>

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
asIScriptContext* const context=main_.context;
if(!context)return;
// Out of reach first: releasing it runs the destructors of what its stack holds.
main_={};
context->Release();
}

void Scheduler::reset() noexcept
{
release();
started_=false;
}

int Scheduler::resume(Coroutine& coroutine)
{
// A coroutine something else suspended goes on in the next turn; wait() sets its deadline.
coroutine.wake_us=next_turn;
current_=&coroutine;
const int state=coroutine.context->Execute();
current_=nullptr;
return state;
}

MainEnd Scheduler::run_main(asIScriptFunction* main_function)
{
if(!main_.context)main_.context=engine_->CreateContext();
if(!main_.context||main_.context->Prepare(main_function)<0){
if(main_.context)main_.context->Unprepare();
diagnostics_.report(ZODIAC_LOG_ERROR,"error: cannot prepare main() for execution");
return MainEnd::aborted;
}
main_.wake_us=next_turn;
started_=true;
for(;;){
const std::int64_t now_us=host_.now_us();
host_.begin_turn(now_us);
const bool due=main_.wake_us<=now_us;
const int state=due?resume(main_):asEXECUTION_SUSPENDED;
host_.end_turn(due);
switch(state){
case asEXECUTION_SUSPENDED:
break;
case asEXECUTION_FINISHED:
return MainEnd::finished;
case asEXECUTION_EXCEPTION:
return MainEnd::exception;
default:
return MainEnd::aborted;
}
if(main_.wake_us>now_us)host_.sleep_until(main_.wake_us);
}
}

void Scheduler::wait(std::int64_t milliseconds,const char* name) noexcept
{
asIScriptContext* const active=asGetActiveContext();
if(active&&current_&&active==current_->context&&!active->IsNested()){
if(milliseconds>0)current_->wake_us=deadline_after(host_.now_us(),milliseconds);
// Takes effect when this call returns to the context, which run_main resumes behind it.
active->Suspend();
return;
}
char text[128];
std::snprintf(text,sizeof text,started_?"%s() cannot be used inside a callback called by native code":"%s() cannot be used before main() starts",name);
raise_script_exception(text);
}
}
