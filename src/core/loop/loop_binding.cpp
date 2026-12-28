// The script functions and types of the game loop (contract in scheduler.hpp and coroutine.hpp): wait, yield, exit and coroutine. Native
// functions, which find their scheduler through the engine's user data.
#include <core/loop/coroutine.hpp>
#include <core/loop/scheduler.hpp>
#include <core/types/dictionary.hpp>
#include <core/types/script_guard.hpp>
#include <core/types/string.hpp>
#include <angelscript.h>
#include <memory>
#include <stdexcept>
#include <string>

namespace zodiac::loop {
namespace {
// Engine user data slot of the scheduler (Zodiac's own slots spell their owner).
constexpr asPWORD scheduler_slot=0x5A4C4F50;

// Only called by scripts, so a context is active.
Scheduler& active_scheduler() noexcept
{
return *scheduler_of(*asGetActiveContext()->GetEngine());
}
void wait(int milliseconds) noexcept
{
active_scheduler().wait(milliseconds,"wait");
}
void yield() noexcept
{
active_scheduler().wait(0,"yield");
}
void exit(int code) noexcept
{
active_scheduler().exit(code);
}

struct Release{
void operator()(asIScriptFunction* function) const noexcept{function->Release();}
void operator()(Dictionary* dictionary) const noexcept{dictionary->release();}
void operator()(Coroutine* coroutine) const noexcept{coroutine->release();}
};
template<class T>
using Counted=std::unique_ptr<T,Release>;

// The factories. They own a reference to each argument, as the engine passes handles, and return one to the coroutine. A refused start
// lets go of the arguments before it raises the exception, since that may run destructors.
Coroutine* start(asIScriptFunction* function,Dictionary* args) noexcept
{
Counted<asIScriptFunction> held_function(function);
Counted<Dictionary> held_args(args);
Scheduler& scheduler=active_scheduler();
const char* refusal=scheduler.start_refusal();
if(!refusal&&!function)refusal="the function of the coroutine is null";
if(!refusal){
try{
Counted<Coroutine> coroutine(new Coroutine(function,args));
held_function.release();
held_args.release();
scheduler.start(*coroutine);
return coroutine.release();
}
catch(...){
refusal="out of memory";
}
}
held_args.reset();
held_function.reset();
raise_script_exception(refusal);
return nullptr;
}
Coroutine* start_plain(asIScriptFunction* function) noexcept
{
return start(function,nullptr);
}
bool running(const Coroutine& coroutine) noexcept
{
return coroutine.running();
}
String error(const Coroutine& coroutine)
{
return String(std::string_view(coroutine.error()));
}

void check(int result,const char* declaration)
{
if(result<0)throw std::runtime_error(std::string("cannot register \"")+declaration+"\" (angelscript error "+std::to_string(result)+")");
}
}

Scheduler* scheduler_of(const asIScriptEngine& engine) noexcept
{
return static_cast<Scheduler*>(engine.GetUserData(scheduler_slot));
}

void register_loop(asIScriptEngine* engine,Scheduler& scheduler)
{
engine->SetUserData(&scheduler,scheduler_slot);
check(engine->RegisterGlobalFunction("void wait(int ms)",asFUNCTION(wait),asCALL_CDECL),"void wait(int ms)");
check(engine->RegisterGlobalFunction("void yield()",asFUNCTION(yield),asCALL_CDECL),"void yield()");
check(engine->RegisterGlobalFunction("void exit(int code = 0)",asFUNCTION(exit),asCALL_CDECL),"void exit(int code = 0)");
check(engine->RegisterFuncdef("void coroutine_function()"),"coroutine_function");
check(engine->RegisterFuncdef("void coroutine_args_function(dictionary@ args)"),"coroutine_args_function");
// Not garbage collected: an ended coroutine refers to nothing, and one that runs is no garbage (coroutine.hpp).
check(engine->RegisterObjectType("coroutine",0,asOBJ_REF),"coroutine");
const auto behaviour=[engine](asEBehaviours kind,const char* declaration,const asSFuncPtr& function,asDWORD convention){
check(engine->RegisterObjectBehaviour("coroutine",kind,declaration,function,convention),declaration);
};
const auto method=[engine](const char* declaration,const asSFuncPtr& function,asDWORD convention){
check(engine->RegisterObjectMethod("coroutine",declaration,function,convention),declaration);
};
behaviour(asBEHAVE_FACTORY,"coroutine@ f(coroutine_function@ func)",asFUNCTION(start_plain),asCALL_CDECL);
behaviour(asBEHAVE_FACTORY,"coroutine@ f(coroutine_args_function@ func, dictionary@ args)",asFUNCTION(start),asCALL_CDECL);
behaviour(asBEHAVE_ADDREF,"void f()",asMETHOD(Coroutine,add_ref),asCALL_THISCALL);
behaviour(asBEHAVE_RELEASE,"void f()",asMETHOD(Coroutine,release),asCALL_THISCALL);
method("bool get_running() const property",asFUNCTION(running),asCALL_CDECL_OBJFIRST);
method("string get_error() const property",asFUNCTION(guarded<&error>::call),asCALL_CDECL_OBJFIRST);
method("void cancel()",asMETHOD(Coroutine,cancel),asCALL_THISCALL);
}
}
